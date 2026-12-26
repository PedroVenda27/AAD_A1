//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 5: a server and many clients --- the SERVER
//
// the server prepares the job, listens for client connections, hands out ranges of the counter space,
// aggregates the attempt counts, and writes the output file when a client reports a solution
//
// usage:
//   ./a1_server [-t seconds] [-z zero_bits] [-s start] [-u unit] [-p port] input_file output_file
//     -u unit    counters per work unit handed to a client (default 2^26)
//     -p port    TCP port to listen on (default 24601)
//   (the other options are the same as a1_cpu; without -t the server stops at the first solution)
//
// it uses a single thread with poll(); it scales to many clients, each of which may itself use SIMD/OpenMP
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include "common.h"
#include "net.h"

#define MAX_CLIENTS 128

int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;
  u64_t unit = A1_UNIT_DEFAULT;
  const char *port = A1_DEFAULT_PORT;
  int opt;

  o.max_seconds = 1.0e30;
  o.zero_bits = 32;
  o.start = 0ul;
  while((opt = getopt(argc,argv,"t:z:s:u:p:")) != -1)
    switch(opt)
    {
      case 't': o.max_seconds = atof(optarg); break;
      case 'z': o.zero_bits = atoi(optarg); break;
      case 's': o.start = strtoul(optarg,NULL,0); break;
      case 'u': unit = strtoull(optarg,NULL,0); break;
      case 'p': port = optarg; break;
      default: o.zero_bits = -1; break;
    }
  if(argc - optind != 2 || o.zero_bits < 1 || o.zero_bits > 32 || o.max_seconds <= 0.0 || unit < 1ull)
  {
    fprintf(stderr,"usage: %s [-t seconds] [-z zero_bits] [-s start] [-u unit] [-p port] input_file output_file\n",argv[0]);
    return 1;
  }
  o.benchmark = (o.max_seconds < 1.0e29);
  o.mask = (o.zero_bits == 32) ? 0xFFFFFFFFu : (1u << o.zero_bits) - 1u;
  o.input = argv[optind];
  o.output = argv[optind + 1];

  if(prepare_job(&job,o.input) != 0)
    return 1;
  printf("implementation ... server + clients (unit = %llu attempts)\n",(unsigned long long)unit);
  print_job(&job);

  // serialize the job once (sent to every client that connects)
  u08_t *jobmsg;
  u32_t jobmsg_size;
  if(job_to_net(&job,o.mask,&jobmsg,&jobmsg_size) != 0)
    return 1;

  // create the listening socket
  struct addrinfo hints,*res;
  memset(&hints,0,sizeof(hints));
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  if(getaddrinfo(NULL,port,&hints,&res) != 0)
  {
    fprintf(stderr,"a1_server: getaddrinfo failed\n");
    return 1;
  }
  int lfd = socket(res->ai_family,res->ai_socktype,res->ai_protocol);
  int one = 1;
  setsockopt(lfd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
  if(lfd < 0 || bind(lfd,res->ai_addr,res->ai_addrlen) != 0 || listen(lfd,16) != 0)
  {
    fprintf(stderr,"a1_server: unable to listen on port %s\n",port);
    return 1;
  }
  freeaddrinfo(res);
  printf("a1_server: listening on port %s, waiting for clients ...\n",port);
  print_search_start(&o);

  struct pollfd pfd[MAX_CLIENTS + 1];
  int nfds = 1;
  pfd[0].fd = lfd;
  pfd[0].events = POLLIN;

  u64_t next_base = o.start;
  u64_t total_attempts = 0ul;
  int found = 0, stopping = 0;
  double t0 = now_seconds();

  while(1)
  {
    int timeout_ms = o.benchmark ? 200 : 1000;
    int pr = poll(pfd,(nfds_t)nfds,timeout_ms);
    (void)pr;
    double elapsed = now_seconds() - t0;
    if(o.benchmark && !stopping && elapsed >= o.max_seconds)
      stopping = 1;            // time is up: stop handing out work
    if((found || stopping))
    { // once we are stopping, leave as soon as every client has been told to stop and disconnected
      int active = 0;
      for(int i = 1;i < nfds;i++)
        if(pfd[i].fd >= 0)
          active++;
      if(active == 0)
        break;
    }

    // new connection
    if(pfd[0].revents & POLLIN)
    {
      int cfd = accept(lfd,NULL,NULL);
      if(cfd >= 0 && nfds <= MAX_CLIENTS)
      {
        setsockopt(cfd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));
        if(send_msg(cfd,MSG_JOB,jobmsg,jobmsg_size) == 0)
        {
          pfd[nfds].fd = cfd;
          pfd[nfds].events = POLLIN;
          nfds++;
          printf("a1_server: client connected (%d active)\n",nfds - 1);
        }
        else
          close(cfd);
      }
      else if(cfd >= 0)
        close(cfd);
    }

    // client messages
    for(int i = 1;i < nfds;i++)
    {
      if(pfd[i].fd < 0 || !(pfd[i].revents & (POLLIN | POLLHUP | POLLERR)))
        continue;
      u08_t payload[16];
      u32_t type = recv_msg(pfd[i].fd,payload,(u32_t)sizeof(payload),NULL);
      if(type == 0)
      { // client closed
        close(pfd[i].fd);
        pfd[i].fd = -1;
        continue;
      }
      if(type == MSG_REQUEST)
      {
        if(!found && !stopping)
        {
          u64_t w[2] = { next_base,unit };
          next_base += unit;
          send_msg(pfd[i].fd,MSG_WORK,w,(u32_t)sizeof(w));
        }
        else
          send_msg(pfd[i].fd,MSG_STOP,NULL,0);
      }
      else if(type == MSG_DONE)
      {
        u64_t a;
        memcpy(&a,&payload[0],sizeof(a));
        total_attempts += a;
      }
      else if(type == MSG_FOUND)
      {
        u64_t counter,a;
        memcpy(&counter,&payload[0],sizeof(counter));
        memcpy(&a,&payload[8],sizeof(a));
        total_attempts += a;
        if(!found)
        {
          found = 1;
          r.counter = counter;
          load_tail(&job,r.tail);
          set_nonce(&job,r.tail,counter);
          fix_crc(&job,r.tail);
          printf("a1_server: solution found by a client (counter %llu)\n",(unsigned long long)counter);
        }
        if(!o.benchmark)
          stopping = 1;
      }
    }
  }

  r.attempts = total_attempts;
  r.solutions = found ? 1ul : 0ul;
  r.seconds = now_seconds() - t0;
  close(lfd);
  free(jobmsg);

  int status = report_and_write(&job,&r,&o);
  free(job.msg);
  return status;
}

//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 5: a server and many clients --- the CLIENT
//
// the client connects to the server, receives the job description, and then repeatedly asks for a range
// of the counter space, searches it with AVX2, and reports the result (a solution, or just the attempt count)
//
// usage:
//   ./a1_client [host] [port]        (defaults: 127.0.0.1 24601)
//
// run as many clients as you want, on this machine or on others (they all point at the same server)
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"
#include "net.h"

// SIMD configuration (AVX2 by default, same macros as a1_simd.c)
#if defined(USE_AVX)
# define N_LANES 4
# define ALIGNMENT 16
# define VEC_T v4si
# define SHA1_SIMD sha1_update_avx
#else
# define N_LANES 8
# define ALIGNMENT 32
# define VEC_T v8si
# define SHA1_SIMD sha1_update_avx2
#endif

// a reduced job_t, holding only what the client needs to search (rebuilt from the network message)
static job_t job;
static u32_t mask;

static void build_local_job(const u08_t *buf)
{
  const job_net_t *p = (const job_net_t *)buf;
  memset((void *)&job,0,sizeof(job));
  mask = p->mask;
  job.n_tail = (int)p->n_tail;
  job.tail_start = 0;                 // the client works with the tail only; offsets are relative to it
  job.nonce_offset = (int)p->nonce_rel;
  job.nonce_len = (int)p->nonce_len;
  job.nonce_kind = (p->nonce_kind == 1) ? NONCE_LSB : NONCE_CHARSET;
  job.has_crc = (int)p->has_crc;
  job.crc_offset = (int)p->crc_rel;
  job.crc_base = p->crc_base;
  for(int i = 0;i < 5;i++)
    job.base_hash[i] = p->base_hash[i];
  // the raw tail bytes follow the fixed part; copy them into msg so the common load_tail/set_nonce/fix_crc work
  job.msg_size = 64 * job.n_tail;
  job.msg = (u08_t *)malloc((size_t)job.msg_size);
  memcpy((void *)job.msg,(const void *)(buf + sizeof(job_net_t)),(size_t)job.msg_size);
  // note: png_crc_table in a1_common.h is already correct on the client, so fix_crc() works directly
}

// search [base, base+count): returns attempts done and, if found, the winning counter (via *out)
static u64_t search_range(u64_t base,u64_t count,int *found,u64_t *out)
{
  static u32_t data[16 * MAX_TAIL_CHUNKS][N_LANES] __attribute__((aligned(ALIGNMENT)));
  static u32_t hash[5][N_LANES] __attribute__((aligned(ALIGNMENT)));
  static lane_t lanes[N_LANES];
  int vary[MAX_VARYING_WORDS];
  int n_vary = varying_words(&job,vary);
  int n_words = 16 * job.n_tail;
  u64_t done = 0ul;

  *found = 0;
  for(int l = 0;l < N_LANES;l++)
  {
    lane_init(&job,&lanes[l],base + (u64_t)l);
    for(int w = 0;w < n_words;w++)
      data[w][l] = lanes[l].tail[w];
  }
  while(done < count)
  {
    for(int v = 0;v < n_vary;v++)
      for(int l = 0;l < N_LANES;l++)
        data[vary[v]][l] = lanes[l].tail[vary[v]];
    for(int i = 0;i < 5;i++)
      for(int l = 0;l < N_LANES;l++)
        hash[i][l] = job.base_hash[i];
    for(int k = 0;k < job.n_tail;k++)
      SHA1_SIMD((VEC_T *)&data[16 * k][0],(VEC_T *)&hash[0][0]);
    done += N_LANES;
    for(int l = 0;l < N_LANES;l++)
      if((hash[4][l] & mask) == 0u)
      {
        *found = 1;
        *out = lanes[l].counter;
        return done;
      }
    for(int l = 0;l < N_LANES;l++)
      lane_advance(&job,&lanes[l],(u64_t)N_LANES);
  }
  return done;
}

int main(int argc,char **argv)
{
  const char *host = (argc > 1) ? argv[1] : "127.0.0.1";
  const char *port = (argc > 2) ? argv[2] : A1_DEFAULT_PORT;

  // connect
  struct addrinfo hints,*res,*rp;
  memset(&hints,0,sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if(getaddrinfo(host,port,&hints,&res) != 0)
  {
    fprintf(stderr,"a1_client: getaddrinfo(%s,%s) failed\n",host,port);
    return 1;
  }
  int fd = -1;
  for(rp = res;rp != NULL;rp = rp->ai_next)
  {
    fd = socket(rp->ai_family,rp->ai_socktype,rp->ai_protocol);
    if(fd < 0)
      continue;
    if(connect(fd,rp->ai_addr,rp->ai_addrlen) == 0)
      break;
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  if(fd < 0)
  {
    fprintf(stderr,"a1_client: unable to connect to %s:%s\n",host,port);
    return 1;
  }
  int one = 1;
  setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));
  printf("a1_client: connected to %s:%s\n",host,port);

  // receive the job description
  static u08_t jobbuf[sizeof(job_net_t) + (16 * MAX_TAIL_CHUNKS + 256) * sizeof(u32_t)];
  if(recv_msg(fd,jobbuf,(u32_t)sizeof(jobbuf),NULL) != MSG_JOB)
  {
    fprintf(stderr,"a1_client: did not receive a job\n");
    close(fd);
    return 1;
  }
  build_local_job(jobbuf);
  printf("a1_client: job received (%d tail chunk%s, %s nonce)\n",
         job.n_tail,(job.n_tail == 1) ? "" : "s",(job.nonce_kind == NONCE_LSB) ? "LSB" : "charset");

  // work loop
  u64_t last_attempts = 0ul;
  for(;;)
  {
    if(send_msg(fd,MSG_REQUEST,&last_attempts,(u32_t)sizeof(last_attempts)) != 0)
      break;
    u08_t payload[16];
    u32_t type = recv_msg(fd,payload,(u32_t)sizeof(payload),NULL);
    if(type == MSG_STOP || type == 0)
      break;
    if(type != MSG_WORK)
      continue;
    u64_t base,count;
    memcpy(&base,&payload[0],sizeof(base));
    memcpy(&count,&payload[8],sizeof(count));
    int found;
    u64_t winner;
    last_attempts = search_range(base,count,&found,&winner);
    if(found)
    {
      u64_t fp[2] = { winner,last_attempts };
      send_msg(fd,MSG_FOUND,fp,(u32_t)sizeof(fp));
    }
    else
      send_msg(fd,MSG_DONE,&last_attempts,(u32_t)sizeof(last_attempts));
  }
  printf("a1_client: done\n");
  close(fd);
  free(job.msg);
  return 0;
}

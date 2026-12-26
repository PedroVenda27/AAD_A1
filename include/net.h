//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// TCP protocol shared by the server (a1_server) and the clients (a1_client)
//
// the server prepares the job (reads the file, computes the base SHA1 state and the tail template) and
// hands out ranges of the counter space to the clients; each client searches its range and reports back.
// the clients do not need the input file: the server sends them the whole job description.
//
// all integers are exchanged in the native (little endian) byte order --- fine for a set of x86-64 machines;
// for mixed architectures one would add htonl()/ntohl() conversions
//

#ifndef A1_NET
#define A1_NET

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "common.h"

#define A1_DEFAULT_PORT   "24601"
#define A1_UNIT_DEFAULT   (1ull << 26)  // counters searched per work unit (~67 million)

// message types
enum
{
  MSG_JOB     = 1,  // server -> client: the job description (once, right after connecting)
  MSG_REQUEST = 2,  // client -> server: give me work (payload: u64 attempts done since last request)
  MSG_WORK    = 3,  // server -> client: search this range (payload: u64 base, u64 count)
  MSG_STOP    = 4,  // server -> client: stop, no more work
  MSG_FOUND   = 5,  // client -> server: a solution (payload: u64 counter, u64 attempts in this unit)
  MSG_DONE    = 6   // client -> server: range finished, no solution (payload: u64 attempts)
};

typedef struct
{
  u32_t type;
  u32_t len;   // number of payload bytes that follow
}
msg_header_t;

// the fixed part of the job description (followed by template[16*n_tail] and crc_table[256])
typedef struct
{
  u32_t mask;
  u32_t n_tail;
  u32_t nonce_rel;
  u32_t nonce_len;
  u32_t nonce_kind;
  u32_t has_crc;
  u32_t crc_rel;
  u32_t crc_base;
  u32_t base_hash[5];
}
job_net_t;


//
// robust send/recv of exactly n bytes (returns 0 on success, -1 on error or closed connection)
//

static int send_all(int fd,const void *buf,size_t n)
{
  const char *p = (const char *)buf;
  while(n > 0)
  {
    ssize_t k = send(fd,p,n,0);
    if(k <= 0)
    {
      if(k < 0 && errno == EINTR)
        continue;
      return -1;
    }
    p += k;
    n -= (size_t)k;
  }
  return 0;
}

static int recv_all(int fd,void *buf,size_t n)
{
  char *p = (char *)buf;
  while(n > 0)
  {
    ssize_t k = recv(fd,p,n,0);
    if(k <= 0)
    {
      if(k < 0 && errno == EINTR)
        continue;
      return -1;
    }
    p += k;
    n -= (size_t)k;
  }
  return 0;
}

static int send_msg(int fd,u32_t type,const void *payload,u32_t len)
{
  msg_header_t h = { type,len };
  if(send_all(fd,&h,sizeof(h)) != 0)
    return -1;
  if(len > 0 && send_all(fd,payload,(size_t)len) != 0)
    return -1;
  return 0;
}

// receive a header plus up to max_len payload bytes; returns the type (0 on error/closed)
static u32_t recv_msg(int fd,void *payload,u32_t max_len,u32_t *out_len)
{
  msg_header_t h;
  if(recv_all(fd,&h,sizeof(h)) != 0)
    return 0;
  if(h.len > max_len)
    return 0;
  if(h.len > 0 && recv_all(fd,payload,(size_t)h.len) != 0)
    return 0;
  if(out_len != NULL)
    *out_len = h.len;
  return h.type;
}


//
// serialize / deserialize the job description
//

__attribute__((unused))
static int job_to_net(const job_t *job,u32_t mask,u08_t **buf,u32_t *size)
{ // buffer layout: job_net_t, then the raw tail bytes (64 * n_tail), so the client can rebuild its msg directly
  u32_t tail_bytes = 64u * (u32_t)job->n_tail;
  u32_t n = (u32_t)sizeof(job_net_t) + tail_bytes;
  u08_t *b = (u08_t *)malloc((size_t)n);
  if(b == NULL)
    return -1;
  job_net_t *p = (job_net_t *)b;
  p->mask = mask;
  p->n_tail = (u32_t)job->n_tail;
  p->nonce_rel = (u32_t)(job->nonce_offset - job->tail_start);
  p->nonce_len = (u32_t)job->nonce_len;
  p->nonce_kind = (u32_t)((job->nonce_kind == NONCE_LSB) ? 1 : 0);
  p->has_crc = (u32_t)job->has_crc;
  p->crc_rel = (u32_t)(job->has_crc ? job->crc_offset - job->tail_start : 0);
  p->crc_base = job->crc_base;
  for(int i = 0;i < 5;i++)
    p->base_hash[i] = job->base_hash[i];
  // the raw tail bytes of the file (the nonce positions hold placeholder values; they are overwritten per attempt)
  memcpy((void *)(b + sizeof(job_net_t)),(const void *)&job->msg[job->tail_start],(size_t)tail_bytes);
  *buf = b;
  *size = n;
  return 0;
}

#endif

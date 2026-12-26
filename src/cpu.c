//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 1: a single CPU core, no SIMD instructions
//
// usage:
//   ./a1_cpu [-t seconds] [-z zero_bits] [-s start] input_file output_file
//     -t seconds   benchmark mode: search during this time (e.g. 60), count attempts and solutions
//                  (the first solution found is written to output_file); without -t, stops at the first solution
//     -z bits      number of zero bits required at the end of the hash (1..32, default 32; use less for quick tests)
//     -s start     initial value of the counter (default 0), to search different parts of the search space
//
// attempts: number of modified files tested; chunk updates: attempts times the number of tail chunks
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"

#define TIME_CHECK_MASK 0xFFFFul  // check the elapsed time every 65536 attempts


//
// one attempt: compute the SHA1 state of the tail chunks, starting from the precomputed state
//

static inline u32_t attempt(const job_t *job,u32_t *tail)
{
  u32_t h[5];
  h[0] = job->base_hash[0];
  h[1] = job->base_hash[1];
  h[2] = job->base_hash[2];
  h[3] = job->base_hash[3];
  h[4] = job->base_hash[4];
  for(int k = 0;k < job->n_tail;k++)
    sha1_update(&tail[16 * k],h);
  return h[4]; // the last 32 bits of the hash
}


//
// text based nonce (PDF, PNG, GIF): base 64 odometer, the last character changes fastest
//

static void search_charset(const job_t *job,u64_t start,double max_seconds,u32_t mask,int stop_at_first,result_t *r)
{
  u32_t tail[16 * MAX_TAIL_CHUNKS];
  int digit[NONCE_CHARS];
  int rel = job->nonce_offset - job->tail_start;
  int last = rel + job->nonce_len - 1;
  int crc_rel = job->crc_offset - job->tail_start;
  u32_t crc_prefix = 0;
  double t0 = now_seconds();

  load_tail(job,tail);
  set_nonce(job,tail,start);
  for(int i = job->nonce_len - 1,s = 0;i >= 0;i--,s += 6)
    digit[i] = (s < 64) ? (int)((start >> s) & 63ul) : 0;
  // CRC state up to (but not including) the last nonce character
#define UPDATE_CRC_PREFIX()                                                                       \
  do                                                                                              \
  {                                                                                               \
    crc_prefix = job->crc_base;                                                                   \
    for(int i_ = 0;i_ < job->nonce_len - 1;i_++)                                                  \
      crc_prefix = png_crc_table[(crc_prefix ^ (u32_t)word_get_byte(tail,rel + i_)) & 0xFFu] ^ (crc_prefix >> 8); \
  }                                                                                               \
  while(0)
  if(job->has_crc)
    UPDATE_CRC_PREFIX();
  r->attempts = 0;
  r->solutions = 0;
  for(;;)
  {
    if(job->has_crc)
    { // only the last character changed (most of the time), so only one table lookup is needed
      u32_t crc = png_crc_table[(crc_prefix ^ (u32_t)word_get_byte(tail,last)) & 0xFFu] ^ (crc_prefix >> 8);
      crc ^= 0xFFFFFFFFu;
      word_set_byte(tail,crc_rel + 0,(u08_t)(crc >> 24));
      word_set_byte(tail,crc_rel + 1,(u08_t)(crc >> 16));
      word_set_byte(tail,crc_rel + 2,(u08_t)(crc >> 8));
      word_set_byte(tail,crc_rel + 3,(u08_t)(crc >> 0));
    }
    u32_t h4 = attempt(job,tail);
    r->attempts++;
    if((h4 & mask) == 0u)
    {
      if(r->solutions++ == 0u)
      {
        memcpy((void *)r->tail,(const void *)tail,sizeof(tail));
        r->counter = start + r->attempts - 1ul;
      }
      if(stop_at_first)
        break;
    }
    // next nonce
    int i = job->nonce_len - 1;
    if(++digit[i] < 64)
      word_set_byte(tail,rel + i,(u08_t)nonce_charset[digit[i]]);
    else
    {
      while(i >= 0 && digit[i] >= 64)
      {
        digit[i] = 0;
        word_set_byte(tail,rel + i,(u08_t)nonce_charset[0]);
        if(--i >= 0)
        {
          digit[i]++;
          if(digit[i] < 64)
            word_set_byte(tail,rel + i,(u08_t)nonce_charset[digit[i]]);
        }
      }
      if(job->has_crc)
        UPDATE_CRC_PREFIX();
    }
    if((r->attempts & TIME_CHECK_MASK) == 0ul && now_seconds() - t0 >= max_seconds)
      break;
  }
#undef UPDATE_CRC_PREFIX
  r->seconds = now_seconds() - t0;
}


//
// binary nonce (PPM): the least significant bits of the last bytes form a binary counter
//

static void search_lsb(const job_t *job,u64_t start,double max_seconds,u32_t mask,int stop_at_first,result_t *r)
{
  u32_t tail[16 * MAX_TAIL_CHUNKS];
  int rel_end = job->nonce_offset - job->tail_start + job->nonce_len - 1; // byte holding bit 0
  u64_t counter = start;
  double t0 = now_seconds();

  load_tail(job,tail);
  set_nonce(job,tail,start);
  r->attempts = 0;
  r->solutions = 0;
  for(;;)
  {
    u32_t h4 = attempt(job,tail);
    r->attempts++;
    if((h4 & mask) == 0u)
    {
      if(r->solutions++ == 0u)
      {
        memcpy((void *)r->tail,(const void *)tail,sizeof(tail));
        r->counter = counter;
      }
      if(stop_at_first)
        break;
    }
    // next counter value: flip only the bits that change
    u64_t diff = counter ^ (counter + 1ul);
    counter++;
    while(diff != 0ul)
    {
      int b = __builtin_ctzl(diff);
      diff &= diff - 1ul;
      if(b < job->nonce_len)
        ((u08_t *)tail)[(rel_end - b) ^ 3] ^= 1u;
    }
    if((r->attempts & TIME_CHECK_MASK) == 0ul && now_seconds() - t0 >= max_seconds)
      break;
  }
  r->seconds = now_seconds() - t0;
}


int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;

  if(parse_options(argc,argv,&o) != 0)
    return 1;
  if(prepare_job(&job,o.input) != 0)
    return 1;
  printf("implementation ... cpu (1 core, no SIMD)\n");
  print_job(&job);
  print_search_start(&o);
  if(job.nonce_kind == NONCE_LSB)
    search_lsb(&job,o.start,o.max_seconds,o.mask,!o.benchmark,&r);
  else
    search_charset(&job,o.start,o.max_seconds,o.mask,!o.benchmark,&r);
  int status = report_and_write(&job,&r,&o);
  free(job.msg);
  return status;
}

//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 2: a single CPU core using SIMD instructions (several attempts at the same time, one per lane)
//
// the SIMD instruction set is chosen at compile time:
//   -DUSE_AVX     --- AVX, 128-bit vectors, 4 lanes (Intel/AMD)
//   -DUSE_AVX2    --- AVX2, 256-bit vectors, 8 lanes (Intel/AMD)
//   -DUSE_AVX512  --- AVX512F, 512-bit vectors, 16 lanes (Intel/AMD, if available)
//   -DUSE_NEON    --- NEON, 128-bit vectors, 4 lanes (ARM, e.g. Apple silicon)
//
// usage: same as a1_cpu
//   ./a1_avx [-t seconds] [-z zero_bits] [-s start] input_file output_file
//
// data layout (as in aad_sha1_cpu_tests.c): data[word][lane], i.e. each 32-bit word of the chunk is a vector
// holding that word for all lanes; lane l tests counter values start + l, start + l + N_LANES, ...
// only the words holding nonce (or CRC) bytes differ between lanes, so only those are copied for each attempt
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"

#if defined(USE_AVX512)
# define N_LANES      16
# define ALIGNMENT    64
# define VEC_T        v16si
# define SHA1_SIMD    sha1_update_avx512f
# define IMPL_NAME    "avx512f (1 core, 16 lanes)"
#elif defined(USE_AVX2)
# define N_LANES      8
# define ALIGNMENT    32
# define VEC_T        v8si
# define SHA1_SIMD    sha1_update_avx2
# define IMPL_NAME    "avx2 (1 core, 8 lanes)"
#elif defined(USE_AVX)
# define N_LANES      4
# define ALIGNMENT    16
# define VEC_T        v4si
# define SHA1_SIMD    sha1_update_avx
# define IMPL_NAME    "avx (1 core, 4 lanes)"
#elif defined(USE_NEON)
# define N_LANES      4
# define ALIGNMENT    16
# define VEC_T        uint32x4_t
# define SHA1_SIMD    sha1_update_neon
# define IMPL_NAME    "neon (1 core, 4 lanes)"
#else
# error "define one of USE_AVX, USE_AVX2, USE_AVX512, or USE_NEON"
#endif

#define TIME_CHECK_MASK 0x3FFFul  // check the elapsed time every 16384 SIMD iterations

static void search_simd(const job_t *job,const options_t *o,result_t *r)
{
  static u32_t data[16 * MAX_TAIL_CHUNKS][N_LANES] __attribute__((aligned(ALIGNMENT)));
  static u32_t hash[5][N_LANES] __attribute__((aligned(ALIGNMENT)));
  static lane_t lanes[N_LANES];
  int vary[MAX_VARYING_WORDS];
  int n_vary = varying_words(job,vary);
  int n_words = 16 * job->n_tail;
  int stop_at_first = !o->benchmark;
  u64_t iterations = 0ul;
  double t0 = now_seconds();

  // initialize the lanes and the interleaved data (the words that do not vary are written only once)
  for(int l = 0;l < N_LANES;l++)
  {
    lane_init(job,&lanes[l],o->start + (u64_t)l);
    for(int w = 0;w < n_words;w++)
      data[w][l] = lanes[l].tail[w];
  }
  r->attempts = 0ul;
  r->solutions = 0ul;
  for(;;)
  {
    // copy the words that vary between lanes
    for(int v = 0;v < n_vary;v++)
      for(int l = 0;l < N_LANES;l++)
        data[vary[v]][l] = lanes[l].tail[vary[v]];
    // N_LANES attempts at once, starting from the precomputed state
    for(int i = 0;i < 5;i++)
      for(int l = 0;l < N_LANES;l++)
        hash[i][l] = job->base_hash[i];
    for(int k = 0;k < job->n_tail;k++)
      SHA1_SIMD((VEC_T *)&data[16 * k][0],(VEC_T *)&hash[0][0]);
    r->attempts += N_LANES;
    iterations++;
    // check all lanes
    u32_t any_zero = 0u;
    for(int l = 0;l < N_LANES;l++)
      any_zero |= ((hash[4][l] & o->mask) == 0u);
    if(any_zero)
    {
      int stop = 0;
      for(int l = 0;l < N_LANES;l++)
        if((hash[4][l] & o->mask) == 0u)
        {
          if(r->solutions++ == 0ul)
          {
            memcpy((void *)r->tail,(const void *)lanes[l].tail,sizeof(r->tail));
            r->counter = lanes[l].counter;
          }
          if(stop_at_first)
            stop = 1;
        }
      if(stop)
        break;
    }
    // next counter values
    for(int l = 0;l < N_LANES;l++)
      lane_advance(job,&lanes[l],(u64_t)N_LANES);
    if((iterations & TIME_CHECK_MASK) == 0ul && now_seconds() - t0 >= o->max_seconds)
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
  printf("implementation ... %s\n",IMPL_NAME);
  print_job(&job);
  print_search_start(&o);
  search_simd(&job,&o,&r);
  int status = report_and_write(&job,&r,&o);
  free(job.msg);
  return status;
}

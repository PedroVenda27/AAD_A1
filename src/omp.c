//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 4: a single computer, all CPU cores, using SIMD instructions and OpenMP
//
// each OpenMP thread runs an independent SIMD search (like a1_simd.c) over a disjoint part of the
// search space; the total number of attempts in flight is (number of threads) x (SIMD lanes)
//
// the SIMD instruction set is chosen at compile time (same macros as a1_simd.c):
//   -DUSE_AVX (4 lanes), -DUSE_AVX2 (8 lanes, the default here), -DUSE_AVX512 (16 lanes), -DUSE_NEON (4 lanes)
//
// usage (same options as a1_cpu, plus OMP_NUM_THREADS to pick the number of threads):
//   OMP_NUM_THREADS=16 ./a1_omp [-t seconds] [-z zero_bits] [-s start] input_file output_file
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <omp.h>
#include "common.h"

#if defined(USE_AVX512)
# define N_LANES   16
# define ALIGNMENT 64
# define VEC_T     v16si
# define SHA1_SIMD sha1_update_avx512f
# define SIMD_NAME "avx512f"
#elif defined(USE_AVX)
# define N_LANES   4
# define ALIGNMENT 16
# define VEC_T     v4si
# define SHA1_SIMD sha1_update_avx
# define SIMD_NAME "avx"
#elif defined(USE_NEON)
# define N_LANES   4
# define ALIGNMENT 16
# define VEC_T     uint32x4_t
# define SHA1_SIMD sha1_update_neon
# define SIMD_NAME "neon"
#else // default
# define N_LANES   8
# define ALIGNMENT 32
# define VEC_T     v8si
# define SHA1_SIMD sha1_update_avx2
# define SIMD_NAME "avx2"
#endif

#define TIME_CHECK_MASK 0x3FFFul  // check time / stop flag every 16384 SIMD iterations

// shared search state (written inside a critical section)
static int   shared_found = 0;
static u64_t shared_counter = 0ul;
static u32_t shared_tail[16 * MAX_TAIL_CHUNKS];

static void search_omp(const job_t *job,const options_t *o,result_t *r)
{
  u64_t total_attempts = 0ul;
  u64_t total_solutions = 0ul;
  double t0 = now_seconds();

  shared_found = 0;

  #pragma omp parallel reduction(+:total_attempts,total_solutions)
  {
    int tnum = omp_get_thread_num();
    int nthreads = omp_get_num_threads();
    u64_t stride = (u64_t)nthreads * (u64_t)N_LANES; // global number of lanes

    // this thread's SIMD lanes: global lane index = tnum * N_LANES + l, stepping by stride
    u32_t data[16 * MAX_TAIL_CHUNKS][N_LANES] __attribute__((aligned(ALIGNMENT)));
    u32_t hash[5][N_LANES] __attribute__((aligned(ALIGNMENT)));
    lane_t lanes[N_LANES];
    int vary[MAX_VARYING_WORDS];
    int n_vary = varying_words(job,vary);
    int n_words = 16 * job->n_tail;
    u64_t my_attempts = 0ul;
    u64_t my_solutions = 0ul;
    u64_t iterations = 0ul;

    for(int l = 0;l < N_LANES;l++)
    {
      lane_init(job,&lanes[l],o->start + (u64_t)(tnum * N_LANES + l));
      for(int w = 0;w < n_words;w++)
        data[w][l] = lanes[l].tail[w];
    }
    for(;;)
    {
      for(int v = 0;v < n_vary;v++)
        for(int l = 0;l < N_LANES;l++)
          data[vary[v]][l] = lanes[l].tail[vary[v]];
      for(int i = 0;i < 5;i++)
        for(int l = 0;l < N_LANES;l++)
          hash[i][l] = job->base_hash[i];
      for(int k = 0;k < job->n_tail;k++)
        SHA1_SIMD((VEC_T *)&data[16 * k][0],(VEC_T *)&hash[0][0]);
      my_attempts += N_LANES;
      iterations++;
      for(int l = 0;l < N_LANES;l++)
        if((hash[4][l] & o->mask) == 0u)
        {
          my_solutions++;
          #pragma omp critical
          {
            if(!shared_found || lanes[l].counter < shared_counter)
            {
              shared_found = 1;
              shared_counter = lanes[l].counter;
              memcpy((void *)shared_tail,(const void *)lanes[l].tail,sizeof(shared_tail));
            }
          }
        }
      if(!o->benchmark && shared_found)
        break;
      for(int l = 0;l < N_LANES;l++)
        lane_advance(job,&lanes[l],stride);
      if((iterations & TIME_CHECK_MASK) == 0ul)
      {
        if(o->benchmark && now_seconds() - t0 >= o->max_seconds)
          break;
        if(!o->benchmark && shared_found)
          break;
      }
    }
    total_attempts += my_attempts;
    total_solutions += my_solutions;
  }

  r->attempts = total_attempts;
  r->solutions = total_solutions;
  r->seconds = now_seconds() - t0;
  r->counter = shared_counter;
  if(shared_found)
    memcpy((void *)r->tail,(const void *)shared_tail,sizeof(r->tail));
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
  int n_threads = omp_get_max_threads();
  printf("implementation ... openmp + %s (%d threads x %d lanes = %d attempts in flight)\n",
         SIMD_NAME,n_threads,N_LANES,n_threads * N_LANES);
  print_job(&job);
  print_search_start(&o);
  search_omp(&job,&o,&r);
  int status = report_and_write(&job,&r,&o);
  free(job.msg);
  return status;
}

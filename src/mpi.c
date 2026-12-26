//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 6: MPI + SIMD --- several processes (ranks), each searching a disjoint part of the space with AVX2
//
// the counter space is split statically: with R ranks and L SIMD lanes each, the global lane
// (rank r, lane l) tests counters  start + (r*L + l) + i*(R*L)  for i = 0, 1, 2, ...
// so every counter is tested by exactly one (rank, lane) pair
//
// coordination:
//   full search --- after each block of attempts every rank does an MPI_Allreduce to learn whether anyone
//                   found a solution; when one did, all ranks stop and the smallest winning counter is reduced
//   benchmark   --- each rank searches for the given wall time, then the attempt counts are reduced to rank 0
//
// usage (run with mpirun):
//   mpirun -np 4 ./a1_mpi [-t seconds] [-z zero_bits] [-s start] input_file output_file
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <mpi.h>
#include "common.h"

#if defined(USE_AVX)
# define N_LANES 4
# define ALIGNMENT 16
# define VEC_T v4si
# define SHA1_SIMD sha1_update_avx
# define SIMD_NAME "avx"
#elif defined(USE_NEON)
# define N_LANES 4
# define ALIGNMENT 16
# define VEC_T uint32x4_t
# define SHA1_SIMD sha1_update_neon
# define SIMD_NAME "neon"
#else
# define N_LANES 8
# define ALIGNMENT 32
# define VEC_T v8si
# define SHA1_SIMD sha1_update_avx2
# define SIMD_NAME "avx2"
#endif

#define BLOCK_ITERS (1u << 20)  // SIMD iterations between coordination points (~8M attempts per rank)

// search one block of up to BLOCK_ITERS SIMD iterations; returns attempts done; sets *found/*winner on a hit
static u64_t search_block(const job_t *job,const options_t *o,lane_t *lanes,
                          u32_t data[][N_LANES],u32_t hash[][N_LANES],
                          const int *vary,int n_vary,u64_t stride,int *found,u64_t *winner)
{
  u64_t done = 0ul;
  for(u32_t it = 0u;it < BLOCK_ITERS;it++)
  {
    for(int v = 0;v < n_vary;v++)
      for(int l = 0;l < N_LANES;l++)
        data[vary[v]][l] = lanes[l].tail[vary[v]];
    for(int i = 0;i < 5;i++)
      for(int l = 0;l < N_LANES;l++)
        hash[i][l] = job->base_hash[i];
    for(int k = 0;k < job->n_tail;k++)
      SHA1_SIMD((VEC_T *)&data[16 * k][0],(VEC_T *)&hash[0][0]);
    done += N_LANES;
    for(int l = 0;l < N_LANES;l++)
      if((hash[4][l] & o->mask) == 0u)
      {
        *found = 1;
        if(*winner == UINT64_MAX || lanes[l].counter < *winner)
          *winner = lanes[l].counter;
      }
    for(int l = 0;l < N_LANES;l++)
      lane_advance(job,&lanes[l],stride);
  }
  return done;
}

int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;
  int rank,size;

  MPI_Init(&argc,&argv);
  MPI_Comm_rank(MPI_COMM_WORLD,&rank);
  MPI_Comm_size(MPI_COMM_WORLD,&size);

  if(parse_options(argc,argv,&o) != 0)
  {
    MPI_Finalize();
    return 1;
  }
  if(prepare_job(&job,o.input) != 0)
  {
    MPI_Finalize();
    return 1;
  }

  if(rank == 0)
  {
    printf("implementation ... mpi + %s (%d ranks x %d lanes = %d attempts in flight)\n",
           SIMD_NAME,size,N_LANES,size * N_LANES);
    print_job(&job);
    print_search_start(&o);
  }

  static u32_t data[16 * MAX_TAIL_CHUNKS][N_LANES] __attribute__((aligned(ALIGNMENT)));
  static u32_t hash[5][N_LANES] __attribute__((aligned(ALIGNMENT)));
  static lane_t lanes[N_LANES];
  int vary[MAX_VARYING_WORDS];
  int n_vary = varying_words(&job,vary);
  int n_words = 16 * job.n_tail;
  u64_t stride = (u64_t)size * (u64_t)N_LANES; // total number of global lanes

  for(int l = 0;l < N_LANES;l++)
  {
    lane_init(&job,&lanes[l],o.start + (u64_t)(rank * N_LANES + l));
    for(int w = 0;w < n_words;w++)
      data[w][l] = lanes[l].tail[w];
  }

  int found = 0;
  u64_t winner = UINT64_MAX;
  u64_t my_attempts = 0ul;
  double t0 = now_seconds();

  if(o.benchmark)
  { // each rank searches for the given wall time (no collective inside the loop)
    while(now_seconds() - t0 < o.max_seconds)
      my_attempts += search_block(&job,&o,lanes,data,hash,vary,n_vary,stride,&found,&winner);
  }
  else
  { // full search: coordinate after every block
    int global_found = 0;
    while(!global_found)
    {
      my_attempts += search_block(&job,&o,lanes,data,hash,vary,n_vary,stride,&found,&winner);
      MPI_Allreduce(&found,&global_found,1,MPI_INT,MPI_LOR,MPI_COMM_WORLD);
    }
  }

  // aggregate: total attempts and, for the full search, the smallest winning counter
  u64_t total_attempts = 0ul;
  MPI_Reduce(&my_attempts,&total_attempts,1,MPI_UNSIGNED_LONG_LONG,MPI_SUM,0,MPI_COMM_WORLD);
  u64_t best = UINT64_MAX;
  MPI_Allreduce(&winner,&best,1,MPI_UNSIGNED_LONG_LONG,MPI_MIN,MPI_COMM_WORLD);

  int status = 0;
  if(rank == 0)
  {
    r.attempts = total_attempts;
    r.solutions = (best != UINT64_MAX) ? 1ul : 0ul;
    r.seconds = now_seconds() - t0;
    if(!o.benchmark && best != UINT64_MAX)
    {
      r.counter = best;
      load_tail(&job,r.tail);
      set_nonce(&job,r.tail,best);
      fix_crc(&job,r.tail);
    }
    else
      r.solutions = 0ul; // benchmark mode: report throughput only
    status = report_and_write(&job,&r,&o);
  }
  free(job.msg);
  MPI_Finalize();
  return status;
}

//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 3: CUDA (the search runs on the GPU; each thread generates its own nonce and tests it)
//
// usage:
//   ./a1_cuda [-t seconds] [-z zero_bits] [-s start] [-k iters] input_file output_file
//     -k iters   number of attempts performed by each GPU thread per kernel launch (default 64)
//   (the other options are the same as a1_cpu)
//
// the job (parameters, base hash, CRC table, tail template) is uploaded to the device only once;
// only the small storage area with the solutions is copied back after each kernel launch (see a1_cuda_kernel.cu)
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"
#include "aad_cuda_utilities.h"

// these offsets MUST match the ones in a1_cuda_kernel.cu
#define HASH_OFF    10
#define TABLE_OFF   15
#define TEMPL_OFF   271
#define ST_FIRST    8
#define ST_SIZE     1024

#define N_THREADS   (1u << 20)   // total number of GPU threads per launch

int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;
  u32_t iters = 64u;
  int opt;

  // parse options (a1_cuda has one extra option, -k, so we do not use parse_options directly)
  o.max_seconds = 1.0e30;
  o.zero_bits = 32;
  o.start = 0ul;
  while((opt = getopt(argc,argv,"t:z:s:k:")) != -1)
    switch(opt)
    {
      case 't': o.max_seconds = atof(optarg); break;
      case 'z': o.zero_bits = atoi(optarg); break;
      case 's': o.start = strtoul(optarg,NULL,0); break;
      case 'k': iters = (u32_t)strtoul(optarg,NULL,0); break;
      default: o.zero_bits = -1; break;
    }
  if(argc - optind != 2 || o.zero_bits < 1 || o.zero_bits > 32 || o.max_seconds <= 0.0 || iters < 1u)
  {
    fprintf(stderr,"usage: %s [-t seconds] [-z zero_bits] [-s start] [-k iters] input_file output_file\n",argv[0]);
    return 1;
  }
  o.benchmark = (o.max_seconds < 1.0e29);
  o.mask = (o.zero_bits == 32) ? 0xFFFFFFFFu : (1u << o.zero_bits) - 1u;
  o.input = argv[optind];
  o.output = argv[optind + 1];

  if(prepare_job(&job,o.input) != 0)
    return 1;
  printf("implementation ... cuda (GPU)\n");
  print_job(&job);

  // initialize CUDA
  cuda_data_t cd;
  int n_words = TEMPL_OFF + 16 * job.n_tail;
  cd.device_number = 0;
  cd.cubin_file_name = "cuda_kernel.cubin";
  cd.kernel_name = "a1_search_kernel";
  cd.data_size[0] = (u32_t)n_words * (u32_t)sizeof(u32_t); // the input array (uploaded once)
  cd.data_size[1] = (u32_t)ST_SIZE * (u32_t)sizeof(u32_t); // the storage area
  initialize_cuda(&cd);

  // fill the input array
  u32_t *in = (u32_t *)cd.host_data[0];
  u32_t *st = (u32_t *)cd.host_data[1];
  memset((void *)in,0,(size_t)cd.data_size[0]);
  in[0] = (u32_t)job.n_tail;
  in[1] = o.mask;
  in[2] = (u32_t)(job.nonce_offset - job.tail_start);
  in[3] = (u32_t)job.nonce_len;
  in[4] = (u32_t)((job.nonce_kind == NONCE_LSB) ? 1 : 0);
  in[5] = (u32_t)job.has_crc;
  in[6] = (u32_t)(job.has_crc ? job.crc_offset - job.tail_start : 0);
  in[7] = iters;
  in[8] = job.crc_base;
  for(int i = 0;i < 5;i++)
    in[HASH_OFF + i] = job.base_hash[i];
  for(int i = 0;i < 256;i++)
    in[TABLE_OFF + i] = png_crc_table[i];
  load_tail(&job,&in[TEMPL_OFF]);
  host_to_device_copy(&cd,0); // upload the input array ONCE

  // kernel launch configuration
  cd.block_dim_x = (u32_t)RECOMENDED_CUDA_BLOCK_SIZE;
  cd.grid_dim_x = N_THREADS / cd.block_dim_x;
  cd.n_kernel_arguments = 2;
  cd.arg[0] = &cd.device_data[0];
  cd.arg[1] = &cd.device_data[1];
  u64_t per_launch = (u64_t)N_THREADS * (u64_t)iters;

  printf("implementation ... cuda (%u threads x %u iters = %lu attempts per launch)\n",N_THREADS,iters,per_launch);
  print_search_start(&o);

  r.attempts = 0ul;
  r.solutions = 0ul;
  int found = 0;
  u64_t best_counter = 0ul;
  double t0 = now_seconds();
  u64_t base = o.start;
  for(;;)
  {
    // reset the storage header and set the base counter for this launch
    st[0] = (u32_t)ST_FIRST;
    st[1] = (u32_t)(base & 0xFFFFFFFFull);
    st[2] = (u32_t)(base >> 32);
    host_to_device_copy(&cd,1);
    launch_kernel(&cd);
    device_to_host_copy(&cd,1);
    r.attempts += per_launch;
    // collect the solutions found in this launch
    u32_t used = st[0];
    if(used > (u32_t)ST_SIZE)
      used = (u32_t)ST_SIZE;
    for(u32_t idx = (u32_t)ST_FIRST;idx + 1u <= used;idx += 2u)
    {
      u64_t counter = (u64_t)st[idx] | ((u64_t)st[idx + 1] << 32);
      r.solutions++;
      if(!found || counter < best_counter)
      {
        found = 1;
        best_counter = counter;
      }
    }
    if(found && !o.benchmark)
      break;
    base += per_launch;
    if(o.benchmark && now_seconds() - t0 >= o.max_seconds)
      break;
  }
  r.seconds = now_seconds() - t0;

  // rebuild the winning tail on the host and let report_and_write() verify and save it
  if(found)
  {
    r.counter = best_counter;
    load_tail(&job,r.tail);
    set_nonce(&job,r.tail,best_counter);
    fix_crc(&job,r.tail);
  }
  int status = report_and_write(&job,&r,&o);
  terminate_cuda(&cd);
  free(job.msg);
  return status;
}

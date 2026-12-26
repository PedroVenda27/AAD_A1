//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version (optional): ROCm / HIP --- for AMD GPUs. HIP is almost identical to CUDA, so this is a direct port
// of the CUDA version (both kernel and host in a single .cpp file, compiled with hipcc)
//
// UNTESTED on this machine (no AMD GPU here); written by porting the working CUDA version. Build and run it on
// a machine with ROCm/HIP installed:
//   hipcc -O3 -I../common -I../src_base a1_hip.cpp -o a1_hip
//   ./a1_hip [-t seconds] [-z zero_bits] [-s start] [-k iters] input_file output_file
//
// each GPU thread generates its own nonce and reports solutions via atomicAdd into a small storage area,
// so host<->device transfers are tiny (see the note in aad_sha1_cuda_test.c)
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <hip/hip_runtime.h>

extern "C" {
#include "common.h"
}

#define HASH_OFF   10u
#define TABLE_OFF  15u
#define TEMPL_OFF  271u   // raw tail bytes follow (16*n_tail words)
#define ST_FIRST   8u
#define ST_SIZE    1024u
#define BLOCK      128u
#define N_THREADS  (1u << 20)

#define HIP_CHECK(x) do { hipError_t _e = (x); if(_e != hipSuccess) { fprintf(stderr,"%s failed: %s (line %d)\n",#x,hipGetErrorString(_e),__LINE__); exit(1); } } while(0)

__device__ __constant__ char d_charset[65] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";

__device__ static inline unsigned int rotl(unsigned int x,int n){ return (x << n) | (x >> (32 - n)); }

__global__ void a1_search_kernel(const unsigned int *in,volatile unsigned int *st)
{
  int n_tail = (int)in[0];
  unsigned int mask = in[1];
  int nonce_rel = (int)in[2];
  int nonce_len = (int)in[3];
  int nonce_kind = (int)in[4];
  int has_crc = (int)in[5];
  int crc_rel = (int)in[6];
  unsigned int iters = in[7];
  unsigned int crc_base = in[8];
  const unsigned int *base_hash = in + HASH_OFF;
  const unsigned int *crc_table = in + TABLE_OFF;
  const unsigned int *templ = in + TEMPL_OFF;

  unsigned int gid = blockIdx.x * blockDim.x + threadIdx.x;
  unsigned int nthreads = gridDim.x * blockDim.x;
  unsigned long long base = ((unsigned long long)st[2] << 32) | (unsigned long long)st[1];

  unsigned char full[64 * MAX_TAIL_CHUNKS];
  int nbytes = 64 * n_tail;

  for(unsigned int it = 0;it < iters;it++)
  {
    unsigned long long counter = base + (unsigned long long)gid + (unsigned long long)it * nthreads;
    for(int i = 0;i < nbytes;i++)
      full[i] = (unsigned char)(templ[i >> 2] >> ((i & 3) * 8));
    if(nonce_kind == 0)
    {
      unsigned long long c = counter;
      for(int i = nonce_len - 1;i >= 0;i--){ full[nonce_rel + i] = (unsigned char)d_charset[c & 63ULL]; c >>= 6; }
    }
    else
      for(int i = 0;i < nonce_len;i++)
      {
        int idx = nonce_rel + nonce_len - 1 - i;
        unsigned char bit = (i < 64) ? (unsigned char)((counter >> i) & 1ULL) : 0;
        full[idx] = (unsigned char)((full[idx] & 0xFE) | bit);
      }
    if(has_crc)
    {
      unsigned int crc = crc_base;
      for(int i = 0;i < nonce_len;i++)
        crc = crc_table[(crc ^ (unsigned int)full[nonce_rel + i]) & 0xFFu] ^ (crc >> 8);
      crc ^= 0xFFFFFFFFu;
      full[crc_rel + 0] = (unsigned char)(crc >> 24);
      full[crc_rel + 1] = (unsigned char)(crc >> 16);
      full[crc_rel + 2] = (unsigned char)(crc >> 8);
      full[crc_rel + 3] = (unsigned char)(crc >> 0);
    }
    unsigned int h0 = base_hash[0],h1 = base_hash[1],h2 = base_hash[2],h3 = base_hash[3],h4 = base_hash[4];
    for(int k = 0;k < n_tail;k++)
    {
      unsigned int w[16];
      for(int j = 0;j < 16;j++)
      {
        int o = 64 * k + 4 * j;
        w[j] = ((unsigned int)full[o] << 24) | ((unsigned int)full[o+1] << 16) | ((unsigned int)full[o+2] << 8) | (unsigned int)full[o+3];
      }
      unsigned int a = h0,b = h1,c = h2,d = h3,e = h4;
      for(int t = 0;t < 80;t++)
      {
        if(t >= 16)
          w[t & 15] = rotl(w[(t-3)&15] ^ w[(t-8)&15] ^ w[(t-14)&15] ^ w[(t-16)&15],1);
        unsigned int f,kc;
        if(t < 20)      { f = (b & c) | (~b & d);          kc = 0x5A827999u; }
        else if(t < 40) { f = b ^ c ^ d;                   kc = 0x6ED9EBA1u; }
        else if(t < 60) { f = (b & c) | (b & d) | (c & d); kc = 0x8F1BBCDCu; }
        else            { f = b ^ c ^ d;                   kc = 0xCA62C1D6u; }
        unsigned int tmp = rotl(a,5) + f + e + w[t & 15] + kc;
        e = d; d = c; c = rotl(b,30); b = a; a = tmp;
      }
      h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }
    if((h4 & mask) == 0u)
    {
      unsigned int idx = atomicAdd((unsigned int *)&st[0],2u);
      if(idx + 1u < ST_SIZE)
      {
        st[idx + 0] = (unsigned int)(counter & 0xFFFFFFFFULL);
        st[idx + 1] = (unsigned int)(counter >> 32);
      }
    }
  }
}

int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;
  unsigned int iters = 64u;
  int opt;

  o.max_seconds = 1.0e30; o.zero_bits = 32; o.start = 0ul;
  while((opt = getopt(argc,argv,"t:z:s:k:")) != -1)
    switch(opt)
    {
      case 't': o.max_seconds = atof(optarg); break;
      case 'z': o.zero_bits = atoi(optarg); break;
      case 's': o.start = strtoul(optarg,NULL,0); break;
      case 'k': iters = (unsigned int)strtoul(optarg,NULL,0); break;
      default: o.zero_bits = -1; break;
    }
  if(argc - optind != 2 || o.zero_bits < 1 || o.zero_bits > 32 || o.max_seconds <= 0.0 || iters < 1u)
  {
    fprintf(stderr,"usage: %s [-t seconds] [-z zero_bits] [-s start] [-k iters] input output\n",argv[0]);
    return 1;
  }
  o.benchmark = (o.max_seconds < 1.0e29);
  o.mask = (o.zero_bits == 32) ? 0xFFFFFFFFu : (1u << o.zero_bits) - 1u;
  o.input = argv[optind]; o.output = argv[optind + 1];

  if(prepare_job(&job,o.input) != 0)
    return 1;

  int n_words = TEMPL_OFF + 16 * job.n_tail;
  unsigned int *in = (unsigned int *)calloc((size_t)n_words,sizeof(unsigned int));
  in[0] = (unsigned int)job.n_tail; in[1] = o.mask;
  in[2] = (unsigned int)(job.nonce_offset - job.tail_start);
  in[3] = (unsigned int)job.nonce_len;
  in[4] = (unsigned int)((job.nonce_kind == NONCE_LSB) ? 1 : 0);
  in[5] = (unsigned int)job.has_crc;
  in[6] = (unsigned int)(job.has_crc ? job.crc_offset - job.tail_start : 0);
  in[7] = iters; in[8] = job.crc_base;
  for(int i = 0;i < 5;i++) in[HASH_OFF + i] = job.base_hash[i];
  for(int i = 0;i < 256;i++) in[TABLE_OFF + i] = png_crc_table[i];
  memcpy((void *)&in[TEMPL_OFF],(const void *)&job.msg[job.tail_start],(size_t)(64 * job.n_tail));

  static unsigned int st[ST_SIZE];
  unsigned int *d_in,*d_st;
  HIP_CHECK(hipMalloc(&d_in,(size_t)n_words * sizeof(unsigned int)));
  HIP_CHECK(hipMalloc(&d_st,sizeof(st)));
  HIP_CHECK(hipMemcpy(d_in,in,(size_t)n_words * sizeof(unsigned int),hipMemcpyHostToDevice));

  printf("implementation ... hip/rocm (AMD GPU)\n");
  print_job(&job);
  print_search_start(&o);

  unsigned long long per_launch = (unsigned long long)N_THREADS * iters;
  r.attempts = 0; r.solutions = 0;
  int found = 0; unsigned long long best = 0ull;
  double t0 = now_seconds();
  unsigned long long base = o.start;
  for(;;)
  {
    st[0] = ST_FIRST; st[1] = (unsigned int)(base & 0xFFFFFFFFull); st[2] = (unsigned int)(base >> 32);
    HIP_CHECK(hipMemcpy(d_st,st,sizeof(st),hipMemcpyHostToDevice));
    hipLaunchKernelGGL(a1_search_kernel,dim3(N_THREADS / BLOCK),dim3(BLOCK),0,0,d_in,d_st);
    HIP_CHECK(hipDeviceSynchronize());
    HIP_CHECK(hipMemcpy(st,d_st,sizeof(st),hipMemcpyDeviceToHost));
    r.attempts += per_launch;
    unsigned int used = st[0] > ST_SIZE ? ST_SIZE : st[0];
    for(unsigned int idx = ST_FIRST;idx + 1u <= used;idx += 2u)
    {
      unsigned long long counter = (unsigned long long)st[idx] | ((unsigned long long)st[idx + 1] << 32);
      r.solutions++;
      if(!found || counter < best) { found = 1; best = counter; }
    }
    if(found && !o.benchmark) break;
    base += per_launch;
    if(o.benchmark && now_seconds() - t0 >= o.max_seconds) break;
  }
  r.seconds = now_seconds() - t0;
  if(found)
  {
    r.counter = best;
    load_tail(&job,r.tail); set_nonce(&job,r.tail,best); fix_crc(&job,r.tail);
  }
  int status = report_and_write(&job,&r,&o);
  HIP_CHECK(hipFree(d_in)); HIP_CHECK(hipFree(d_st)); free(in); free(job.msg);
  return status;
}

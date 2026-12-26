//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// Metal host (Objective-C++), for Apple GPUs on macOS. Compiles the .metal kernel at runtime.
//
// UNTESTED on this machine (no macOS here); written by porting the working CUDA/OpenCL host. Build on a Mac:
//   make metal
//   ./metal [-t seconds] [-z zero_bits] [-s start] [-k iters] input_file output_file
//
// the .metal file (metal.metal, copied from src/ by make) must be in the working directory (loaded at runtime)
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>

extern "C" {
#include "common.h"
}

#define HASH_OFF   10
#define TABLE_OFF  15
#define TEMPL_OFF  271
#define ST_FIRST   8
#define ST_SIZE    1024
#define N_THREADS  (1u << 20)

static char *read_file(const char *name,size_t *len)
{
  FILE *fp = fopen(name,"rb");
  if(fp == NULL) { fprintf(stderr,"a1_metal: cannot open %s\n",name); exit(1); }
  fseek(fp,0,SEEK_END); long n = ftell(fp); fseek(fp,0,SEEK_SET);
  char *b = (char *)malloc((size_t)n + 1);
  if(fread(b,1,(size_t)n,fp) != (size_t)n) exit(1);
  b[n] = '\0'; *len = (size_t)n; fclose(fp);
  return b;
}

int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;
  unsigned iters = 64u;
  int opt;

  o.max_seconds = 1.0e30; o.zero_bits = 32; o.start = 0ul;
  while((opt = getopt(argc,argv,"t:z:s:k:")) != -1)
    switch(opt)
    {
      case 't': o.max_seconds = atof(optarg); break;
      case 'z': o.zero_bits = atoi(optarg); break;
      case 's': o.start = strtoul(optarg,NULL,0); break;
      case 'k': iters = (unsigned)strtoul(optarg,NULL,0); break;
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
  unsigned *host_in = (unsigned *)calloc((size_t)n_words,sizeof(unsigned));
  host_in[0] = (unsigned)job.n_tail; host_in[1] = o.mask;
  host_in[2] = (unsigned)(job.nonce_offset - job.tail_start);
  host_in[3] = (unsigned)job.nonce_len;
  host_in[4] = (unsigned)((job.nonce_kind == NONCE_LSB) ? 1 : 0);
  host_in[5] = (unsigned)job.has_crc;
  host_in[6] = (unsigned)(job.has_crc ? job.crc_offset - job.tail_start : 0);
  host_in[7] = iters; host_in[8] = job.crc_base;
  for(int i = 0;i < 5;i++) host_in[HASH_OFF + i] = job.base_hash[i];
  for(int i = 0;i < 256;i++) host_in[TABLE_OFF + i] = png_crc_table[i];
  memcpy(&host_in[TEMPL_OFF],&job.msg[job.tail_start],(size_t)(64 * job.n_tail));

  @autoreleasepool {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if(dev == nil) { fprintf(stderr,"a1_metal: no Metal device\n"); return 1; }
    size_t srclen; char *src = read_file("metal.metal",&srclen);
    NSError *err = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:src] options:nil error:&err];
    if(lib == nil) { fprintf(stderr,"a1_metal: compile error: %s\n",err.localizedDescription.UTF8String); return 1; }
    id<MTLFunction> fn = [lib newFunctionWithName:@"a1_search"];
    if(fn == nil) { fprintf(stderr,"a1_metal: kernel function 'a1_search' not found in the .metal file\n"); return 1; }
    id<MTLComputePipelineState> pso = [dev newComputePipelineStateWithFunction:fn error:&err];
    if(pso == nil) { fprintf(stderr,"a1_metal: cannot create compute pipeline: %s\n",err.localizedDescription.UTF8String); return 1; }
    id<MTLCommandQueue> queue = [dev newCommandQueue];
    if(queue == nil) { fprintf(stderr,"a1_metal: cannot create command queue\n"); return 1; }

    id<MTLBuffer> d_in = [dev newBufferWithBytes:host_in length:n_words * sizeof(unsigned) options:MTLResourceStorageModeShared];
    id<MTLBuffer> d_st = [dev newBufferWithLength:ST_SIZE * sizeof(unsigned) options:MTLResourceStorageModeShared];
    unsigned *st = (unsigned *)d_st.contents;

    printf("implementation ... metal (%s)\n",dev.name.UTF8String);
    print_job(&job);
    print_search_start(&o);

    unsigned long long per_launch = (unsigned long long)N_THREADS * iters;
    r.attempts = 0; r.solutions = 0;
    int found = 0; unsigned long long best = 0ull;
    double t0 = now_seconds();
    unsigned long long base = o.start;
    for(;;)
    {
      st[0] = ST_FIRST; st[1] = (unsigned)(base & 0xFFFFFFFFull); st[2] = (unsigned)(base >> 32);
      id<MTLCommandBuffer> cb = [queue commandBuffer];
      id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
      [enc setComputePipelineState:pso];
      [enc setBuffer:d_in offset:0 atIndex:0];
      [enc setBuffer:d_st offset:0 atIndex:1];
      NSUInteger tg = pso.maxTotalThreadsPerThreadgroup; if(tg > 256) tg = 256;
      [enc dispatchThreads:MTLSizeMake(N_THREADS,1,1) threadsPerThreadgroup:MTLSizeMake(tg,1,1)];
      [enc endEncoding];
      [cb commit];
      [cb waitUntilCompleted];
      r.attempts += per_launch;
      unsigned used = st[0] > ST_SIZE ? ST_SIZE : st[0];
      for(unsigned idx = ST_FIRST;idx + 1u <= used;idx += 2u){
        unsigned long long counter = (unsigned long long)st[idx] | ((unsigned long long)st[idx+1] << 32);
        r.solutions++; if(!found || counter < best){ found = 1; best = counter; } }
      if(found && !o.benchmark) break;
      base += per_launch;
      if(o.benchmark && now_seconds() - t0 >= o.max_seconds) break;
    }
    r.seconds = now_seconds() - t0;
    if(found){ r.counter = best; load_tail(&job,r.tail); set_nonce(&job,r.tail,best); fix_crc(&job,r.tail); }
    (void)report_and_write(&job,&r,&o);
    free(src);
  }
  free(host_in); free(job.msg);
  return 0;
}

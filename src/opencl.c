//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 9 (optional): OpenCL --- the search runs on an OpenCL device (GPU if available, otherwise the CPU)
//
// mirrors the CUDA version: the job is uploaded once, each work-item generates its own nonce, and only the
// small storage area (with the solutions) is read back after each kernel launch
//
// usage:
//   ./a1_opencl [-t seconds] [-z zero_bits] [-s start] [-k iters] [-g globalsize] input_file output_file
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CL_TARGET_OPENCL_VERSION 120
#ifdef __APPLE__
#include <OpenCL/opencl.h>
#else
#include <CL/cl.h>
#endif
#include "common.h"

#define HASH_OFF   10
#define TABLE_OFF  15
#define TEMPL_OFF  271
#define ST_FIRST   8
#define ST_SIZE    1024

#define CL_CHECK(x) do { cl_int _e = (x); if(_e != CL_SUCCESS) { fprintf(stderr,"%s failed: %d (line %d)\n",#x,_e,__LINE__); exit(1); } } while(0)

static char *read_file(const char *name,size_t *len)
{
  FILE *fp = fopen(name,"rb");
  if(fp == NULL) { fprintf(stderr,"a1_opencl: cannot open kernel %s\n",name); exit(1); }
  fseek(fp,0,SEEK_END); long n = ftell(fp); fseek(fp,0,SEEK_SET);
  char *b = (char *)malloc((size_t)n + 1);
  if(fread(b,1,(size_t)n,fp) != (size_t)n) { fprintf(stderr,"a1_opencl: read error\n"); exit(1); }
  b[n] = '\0'; *len = (size_t)n; fclose(fp);
  return b;
}

int main(int argc,char **argv)
{
  options_t o;
  job_t job;
  static result_t r;
  cl_uint iters = 256u;
  size_t global = 1u << 16;
  int opt;

  o.max_seconds = 1.0e30; o.zero_bits = 32; o.start = 0ul;
  while((opt = getopt(argc,argv,"t:z:s:k:g:")) != -1)
    switch(opt)
    {
      case 't': o.max_seconds = atof(optarg); break;
      case 'z': o.zero_bits = atoi(optarg); break;
      case 's': o.start = strtoul(optarg,NULL,0); break;
      case 'k': iters = (cl_uint)strtoul(optarg,NULL,0); break;
      case 'g': global = (size_t)strtoul(optarg,NULL,0); break;
      default: o.zero_bits = -1; break;
    }
  if(argc - optind != 2 || o.zero_bits < 1 || o.zero_bits > 32 || o.max_seconds <= 0.0 || iters < 1u)
  {
    fprintf(stderr,"usage: %s [-t seconds] [-z zero_bits] [-s start] [-k iters] [-g globalsize] input output\n",argv[0]);
    return 1;
  }
  o.benchmark = (o.max_seconds < 1.0e29);
  o.mask = (o.zero_bits == 32) ? 0xFFFFFFFFu : (1u << o.zero_bits) - 1u;
  o.input = argv[optind]; o.output = argv[optind + 1];

  if(prepare_job(&job,o.input) != 0)
    return 1;

  // pick a device (prefer a GPU, fall back to any)
  cl_platform_id plats[8]; cl_uint nplat = 0;
  CL_CHECK(clGetPlatformIDs(8,plats,&nplat));
  cl_device_id dev = NULL; char devname[256] = "?";
  for(cl_uint type = 0;type < 2 && dev == NULL;type++)
    for(cl_uint p = 0;p < nplat && dev == NULL;p++)
    {
      cl_device_id d; cl_uint nd = 0;
      if(clGetDeviceIDs(plats[p],(type == 0) ? CL_DEVICE_TYPE_GPU : CL_DEVICE_TYPE_ALL,1,&d,&nd) == CL_SUCCESS && nd > 0)
        dev = d;
    }
  if(dev == NULL) { fprintf(stderr,"a1_opencl: no OpenCL device\n"); return 1; }
  clGetDeviceInfo(dev,CL_DEVICE_NAME,sizeof(devname),devname,NULL);

  cl_int err;
  cl_context ctx = clCreateContext(NULL,1,&dev,NULL,NULL,&err); CL_CHECK(err);
  cl_command_queue q = clCreateCommandQueue(ctx,dev,0,&err); CL_CHECK(err);
  size_t srclen; char *src = read_file("src/opencl_kernel.cl",&srclen);
  cl_program prog = clCreateProgramWithSource(ctx,1,(const char **)&src,&srclen,&err); CL_CHECK(err);
  if(clBuildProgram(prog,1,&dev,"",NULL,NULL) != CL_SUCCESS)
  {
    char log[8192]; clGetProgramBuildInfo(prog,dev,CL_PROGRAM_BUILD_LOG,sizeof(log),log,NULL);
    fprintf(stderr,"a1_opencl: build failed:\n%s\n",log); return 1;
  }
  cl_kernel kern = clCreateKernel(prog,"a1_search_kernel",&err); CL_CHECK(err);

  // build the input array (raw tail bytes)
  int n_words = TEMPL_OFF + 16 * job.n_tail;
  u32_t *in = (u32_t *)calloc((size_t)n_words,sizeof(u32_t));
  in[0] = (u32_t)job.n_tail;
  in[1] = o.mask;
  in[2] = (u32_t)(job.nonce_offset - job.tail_start);
  in[3] = (u32_t)job.nonce_len;
  in[4] = (u32_t)((job.nonce_kind == NONCE_LSB) ? 1 : 0);
  in[5] = (u32_t)job.has_crc;
  in[6] = (u32_t)(job.has_crc ? job.crc_offset - job.tail_start : 0);
  in[7] = iters;
  in[8] = job.crc_base;
  for(int i = 0;i < 5;i++) in[HASH_OFF + i] = job.base_hash[i];
  for(int i = 0;i < 256;i++) in[TABLE_OFF + i] = png_crc_table[i];
  memcpy((void *)&in[TEMPL_OFF],(const void *)&job.msg[job.tail_start],(size_t)(64 * job.n_tail));

  static u32_t st[ST_SIZE];
  cl_mem d_in = clCreateBuffer(ctx,CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,(size_t)n_words * sizeof(u32_t),in,&err); CL_CHECK(err);
  cl_mem d_st = clCreateBuffer(ctx,CL_MEM_READ_WRITE,sizeof(st),NULL,&err); CL_CHECK(err);
  CL_CHECK(clSetKernelArg(kern,0,sizeof(cl_mem),&d_in));
  CL_CHECK(clSetKernelArg(kern,1,sizeof(cl_mem),&d_st));

  printf("implementation ... opencl (%s)\n",devname);
  printf("implementation ... opencl (%zu work-items x %u iters = %zu attempts per launch)\n",global,iters,global * (size_t)iters);
  print_job(&job);
  print_search_start(&o);

  u64_t per_launch = (u64_t)global * (u64_t)iters;
  r.attempts = 0; r.solutions = 0;
  int found = 0; u64_t best = 0ul;
  double t0 = now_seconds();
  u64_t base = o.start;
  for(;;)
  {
    st[0] = (u32_t)ST_FIRST; st[1] = (u32_t)(base & 0xFFFFFFFFull); st[2] = (u32_t)(base >> 32);
    CL_CHECK(clEnqueueWriteBuffer(q,d_st,CL_TRUE,0,sizeof(st),st,0,NULL,NULL));
    CL_CHECK(clEnqueueNDRangeKernel(q,kern,1,NULL,&global,NULL,0,NULL,NULL));
    CL_CHECK(clFinish(q));
    CL_CHECK(clEnqueueReadBuffer(q,d_st,CL_TRUE,0,sizeof(st),st,0,NULL,NULL));
    r.attempts += per_launch;
    u32_t used = st[0] > (u32_t)ST_SIZE ? (u32_t)ST_SIZE : st[0];
    for(u32_t idx = (u32_t)ST_FIRST;idx + 1u <= used;idx += 2u)
    {
      u64_t counter = (u64_t)st[idx] | ((u64_t)st[idx + 1] << 32);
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

  clReleaseMemObject(d_in); clReleaseMemObject(d_st); clReleaseKernel(kern);
  clReleaseProgram(prog); clReleaseCommandQueue(q); clReleaseContext(ctx);
  free(src); free(in); free(job.msg);
  return status;
}

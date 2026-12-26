//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version (optional): oneAPI / SYCL --- single-source C++ for Intel GPUs/CPUs (and others via SYCL plugins)
//
// UNTESTED on this machine (no oneAPI toolchain here); written by porting the working CUDA/OpenCL versions.
// Build and run it on a machine with the Intel oneAPI DPC++ compiler:
//   icpx -fsycl -O3 -I../common -I../src_base a1_sycl.cpp -o a1_sycl
//   ./a1_sycl [-t seconds] [-z zero_bits] [-s start] [-k iters] input_file output_file
//
// each work-item generates its own nonce and reports solutions with an atomic_ref into a small storage area
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sycl/sycl.hpp>

extern "C" {
#include "common.h"
}

#define HASH_OFF   10u
#define TABLE_OFF  15u
#define TEMPL_OFF  271u
#define ST_FIRST   8u
#define ST_SIZE    1024u
#define N_THREADS  (1u << 20)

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
  unsigned *in = (unsigned *)calloc((size_t)n_words,sizeof(unsigned));
  in[0] = (unsigned)job.n_tail; in[1] = o.mask;
  in[2] = (unsigned)(job.nonce_offset - job.tail_start);
  in[3] = (unsigned)job.nonce_len;
  in[4] = (unsigned)((job.nonce_kind == NONCE_LSB) ? 1 : 0);
  in[5] = (unsigned)job.has_crc;
  in[6] = (unsigned)(job.has_crc ? job.crc_offset - job.tail_start : 0);
  in[7] = iters; in[8] = job.crc_base;
  for(int i = 0;i < 5;i++) in[HASH_OFF + i] = job.base_hash[i];
  for(int i = 0;i < 256;i++) in[TABLE_OFF + i] = png_crc_table[i];
  memcpy(&in[TEMPL_OFF],&job.msg[job.tail_start],(size_t)(64 * job.n_tail));

  sycl::queue q;
  printf("implementation ... sycl (%s)\n",q.get_device().get_info<sycl::info::device::name>().c_str());
  print_job(&job);
  print_search_start(&o);

  unsigned *d_in = sycl::malloc_device<unsigned>((size_t)n_words,q);
  unsigned *d_st = sycl::malloc_device<unsigned>(ST_SIZE,q);
  q.memcpy(d_in,in,(size_t)n_words * sizeof(unsigned)).wait();
  unsigned st[ST_SIZE];

  unsigned long long per_launch = (unsigned long long)N_THREADS * iters;
  r.attempts = 0; r.solutions = 0;
  int found = 0; unsigned long long best = 0ull;
  double t0 = now_seconds();
  unsigned long long base = o.start;
  for(;;)
  {
    st[0] = ST_FIRST; st[1] = (unsigned)(base & 0xFFFFFFFFull); st[2] = (unsigned)(base >> 32);
    q.memcpy(d_st,st,sizeof(st)).wait();
    q.parallel_for(sycl::range<1>(N_THREADS),[=](sycl::id<1> gid_){
      unsigned gid = (unsigned)gid_[0];
      int n_tail = (int)d_in[0];
      unsigned mask = d_in[1];
      int nonce_rel = (int)d_in[2], nonce_len = (int)d_in[3], nonce_kind = (int)d_in[4];
      int has_crc = (int)d_in[5], crc_rel = (int)d_in[6];
      unsigned crc_base = d_in[8];
      const unsigned *base_hash = d_in + HASH_OFF, *crc_table = d_in + TABLE_OFF, *templ = d_in + TEMPL_OFF;
      unsigned long long bc = ((unsigned long long)d_st[2] << 32) | (unsigned long long)d_st[1];
      unsigned char full[64 * MAX_TAIL_CHUNKS];
      int nbytes = 64 * n_tail;
      for(unsigned it = 0;it < d_in[7];it++)
      {
        unsigned long long counter = bc + (unsigned long long)gid + (unsigned long long)it * N_THREADS;
        for(int i = 0;i < nbytes;i++) full[i] = (unsigned char)(templ[i >> 2] >> ((i & 3) * 8));
        if(nonce_kind == 0){ unsigned long long c = counter;
          const char *cs = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
          for(int i = nonce_len - 1;i >= 0;i--){ full[nonce_rel + i] = (unsigned char)cs[c & 63ULL]; c >>= 6; } }
        else for(int i = 0;i < nonce_len;i++){ int idx = nonce_rel + nonce_len - 1 - i;
          unsigned char bit = (i < 64) ? (unsigned char)((counter >> i) & 1ULL) : 0;
          full[idx] = (unsigned char)((full[idx] & 0xFE) | bit); }
        if(has_crc){ unsigned crc = crc_base;
          for(int i = 0;i < nonce_len;i++) crc = crc_table[(crc ^ (unsigned)full[nonce_rel + i]) & 0xFFu] ^ (crc >> 8);
          crc ^= 0xFFFFFFFFu;
          full[crc_rel+0]=(unsigned char)(crc>>24); full[crc_rel+1]=(unsigned char)(crc>>16);
          full[crc_rel+2]=(unsigned char)(crc>>8);  full[crc_rel+3]=(unsigned char)(crc>>0); }
        unsigned h0=base_hash[0],h1=base_hash[1],h2=base_hash[2],h3=base_hash[3],h4=base_hash[4];
        for(int k = 0;k < n_tail;k++){
          unsigned w[16];
          for(int j = 0;j < 16;j++){ int oo = 64*k+4*j;
            w[j]=((unsigned)full[oo]<<24)|((unsigned)full[oo+1]<<16)|((unsigned)full[oo+2]<<8)|(unsigned)full[oo+3]; }
          unsigned a=h0,b=h1,c=h2,d=h3,e=h4;
          for(int t = 0;t < 80;t++){
            if(t>=16){ unsigned x=w[(t-3)&15]^w[(t-8)&15]^w[(t-14)&15]^w[(t-16)&15]; w[t&15]=(x<<1)|(x>>31); }
            unsigned f,kc;
            if(t<20){f=(b&c)|(~b&d);kc=0x5A827999u;} else if(t<40){f=b^c^d;kc=0x6ED9EBA1u;}
            else if(t<60){f=(b&c)|(b&d)|(c&d);kc=0x8F1BBCDCu;} else {f=b^c^d;kc=0xCA62C1D6u;}
            unsigned tmp=((a<<5)|(a>>27))+f+e+w[t&15]+kc; e=d; d=c; c=(b<<30)|(b>>2); b=a; a=tmp; }
          h0+=a;h1+=b;h2+=c;h3+=d;h4+=e; }
        if((h4 & mask) == 0u){
          sycl::atomic_ref<unsigned,sycl::memory_order::relaxed,sycl::memory_scope::device,
            sycl::access::address_space::global_space> idxr(d_st[0]);
          unsigned idx = idxr.fetch_add(2u);
          if(idx + 1u < ST_SIZE){ d_st[idx+0]=(unsigned)(counter & 0xFFFFFFFFULL); d_st[idx+1]=(unsigned)(counter>>32); } }
      }
    }).wait();
    q.memcpy(st,d_st,sizeof(st)).wait();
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
  int status = report_and_write(&job,&r,&o);
  sycl::free(d_in,q); sycl::free(d_st,q); free(in); free(job.msg);
  return status;
}

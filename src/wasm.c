//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 7: WebAssembly --- the search runs in the browser (or in node.js) compiled with emscripten
//
// the job is prepared on the host side (in C, reusing common.h) and its description is written to a
// small binary file; the WebAssembly module loads that description and searches ranges of the counter space
//
// this file is compiled TWICE:
//   - as a normal host program (define A1_WASM_HOST): reads the input file, prepares the job and writes the
//     job description (<output>.a1job) plus the modified file once a solution is known
//   - with emcc (no A1_WASM_HOST): the WebAssembly search module, exporting wasm_search()
//
// with -msimd128 the compiler auto-vectorizes the scalar code to WebAssembly SIMD (optional task)
//

#include <stdint.h>

typedef uint32_t u32;
typedef uint64_t u64;

// ---- the SHA1 chunk update (scalar), independent of a1_common.h so emcc can build this file alone ----

#define ROTL(x,n) (((x) << (n)) | ((x) >> (32 - (n))))

static void sha1_chunk(const u32 *w16,u32 *h)
{
  u32 a = h[0],b = h[1],c = h[2],d = h[3],e = h[4],w[16];
  for(int i = 0;i < 16;i++)
    w[i] = w16[i];
#define MIX(t) (w[(t)&15] = ROTL(w[((t)-3)&15]^w[((t)-8)&15]^w[((t)-14)&15]^w[((t)-16)&15],1))
#define ST(f,k,t) do { u32 tmp = ROTL(a,5) + (f) + e + w[(t)&15] + (k); e=d; d=c; c=ROTL(b,30); b=a; a=tmp; } while(0)
  for(int t = 0;t < 16;t++) ST((b&c)|(~b&d),0x5A827999u,t);
  for(int t = 16;t < 20;t++){ MIX(t); ST((b&c)|(~b&d),0x5A827999u,t); }
  for(int t = 20;t < 40;t++){ MIX(t); ST(b^c^d,0x6ED9EBA1u,t); }
  for(int t = 40;t < 60;t++){ MIX(t); ST((b&c)|(b&d)|(c&d),0x8F1BBCDCu,t); }
  for(int t = 60;t < 80;t++){ MIX(t); ST(b^c^d,0xCA62C1D6u,t); }
#undef MIX
#undef ST
  h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e;
}

// byte access inside the 32-bit big-endian SHA1 words (little endian machine)
static inline unsigned char gb(const u32 *w,int i){ return ((const unsigned char *)w)[i^3]; }
static inline void sb(u32 *w,int i,unsigned char v){ ((unsigned char *)w)[i^3] = v; }

// the base 64 alphabet (must match nonce_charset[] in a1_common.h)
static const char charset[65] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";

//
// the job description layout (shared with the host side), all 32-bit words:
//   [0]=n_tail [1]=mask [2]=nonce_rel [3]=nonce_len [4]=nonce_kind [5]=has_crc [6]=crc_rel [7]=crc_base
//   [8..12]=base_hash[5]   [13..268]=crc_table[256]   [269..]=tail bytes (16*n_tail words)
//
#define J_HASH 8
#define J_TABLE 13
#define J_TAIL 269

// search counters [base, base+count); returns 1 and sets *out_lo/*out_hi if a solution is found, else 0
#ifndef A1_WASM_HOST
__attribute__((visibility("default")))
#endif
int wasm_search(const u32 *job,u64 base,u64 count,u32 *out_lo,u32 *out_hi)
{
  int n_tail = (int)job[0];
  u32 mask = job[1];
  int nonce_rel = (int)job[2];
  int nonce_len = (int)job[3];
  int nonce_kind = (int)job[4];
  int has_crc = (int)job[5];
  int crc_rel = (int)job[6];
  u32 crc_base = job[7];
  const u32 *base_hash = &job[J_HASH];
  const u32 *crc_table = &job[J_TABLE];
  const u32 *templ = &job[J_TAIL];
  u32 full[16 * 4];

  for(u64 n = 0;n < count;n++)
  {
    u64 counter = base + n;
    for(int i = 0;i < 16 * n_tail;i++)
      full[i] = templ[i];
    if(nonce_kind == 0)
    {
      u64 c = counter;
      for(int i = nonce_len - 1;i >= 0;i--){ sb(full,nonce_rel + i,(unsigned char)charset[c & 63]); c >>= 6; }
    }
    else
      for(int i = 0;i < nonce_len;i++)
      {
        int idx = nonce_rel + nonce_len - 1 - i;
        unsigned char bit = (i < 64) ? (unsigned char)((counter >> i) & 1) : 0;
        sb(full,idx,(unsigned char)((gb(full,idx) & 0xFE) | bit));
      }
    if(has_crc)
    {
      u32 crc = crc_base;
      for(int i = 0;i < nonce_len;i++)
        crc = crc_table[(crc ^ (u32)gb(full,nonce_rel + i)) & 0xFF] ^ (crc >> 8);
      crc ^= 0xFFFFFFFFu;
      sb(full,crc_rel + 0,(unsigned char)(crc >> 24));
      sb(full,crc_rel + 1,(unsigned char)(crc >> 16));
      sb(full,crc_rel + 2,(unsigned char)(crc >> 8));
      sb(full,crc_rel + 3,(unsigned char)(crc >> 0));
    }
    u32 h[5];
    for(int i = 0;i < 5;i++) h[i] = base_hash[i];
    for(int k = 0;k < n_tail;k++)
      sha1_chunk(&full[16 * k],h);
    if((h[4] & mask) == 0u)
    {
      *out_lo = (u32)(counter & 0xFFFFFFFFu);
      *out_hi = (u32)(counter >> 32);
      return 1;
    }
  }
  return 0;
}


// ---- host side: prepare the job and write the .a1job description (and the solved file) ----
#ifdef A1_WASM_HOST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"

int main(int argc,char **argv)
{
  options_t o;
  job_t job;

  if(parse_options(argc,argv,&o) != 0)
    return 1;
  if(prepare_job(&job,o.input) != 0)
    return 1;

  // build the job description array (same layout the wasm module reads)
  int n_words = J_TAIL + 16 * job.n_tail;
  u32 *jd = (u32 *)calloc((size_t)n_words,sizeof(u32));
  jd[0] = (u32)job.n_tail;
  jd[1] = o.mask;
  jd[2] = (u32)(job.nonce_offset - job.tail_start);
  jd[3] = (u32)job.nonce_len;
  jd[4] = (u32)((job.nonce_kind == NONCE_LSB) ? 1 : 0);
  jd[5] = (u32)job.has_crc;
  jd[6] = (u32)(job.has_crc ? job.crc_offset - job.tail_start : 0);
  jd[7] = job.crc_base;
  for(int i = 0;i < 5;i++) jd[J_HASH + i] = job.base_hash[i];
  for(int i = 0;i < 256;i++) jd[J_TABLE + i] = png_crc_table[i];
  load_tail(&job,(u32 *)&jd[J_TAIL]);

  // write <output>.a1job
  char jobfile[1024];
  snprintf(jobfile,sizeof(jobfile),"%s.a1job",o.output);
  FILE *fp = fopen(jobfile,"wb");
  if(fp == NULL || fwrite(jd,sizeof(u32),(size_t)n_words,fp) != (size_t)n_words || fclose(fp) != 0)
  {
    fprintf(stderr,"a1_wasm_host: unable to write %s\n",jobfile);
    return 1;
  }
  printf("job description written to %s (%d words)\n",jobfile,n_words);

  // if a start counter is given via -s (the counter found by the WASM search), write the modified file
  if(o.start != 0ul)
  {
    u32 lo,hi;
    if(wasm_search(jd,o.start,1ul,&lo,&hi)) // test exactly that one counter
    {
      result_t r;
      r.attempts = 1ul; r.solutions = 1ul; r.seconds = 0.0; r.counter = o.start;
      load_tail(&job,r.tail);
      set_nonce(&job,r.tail,o.start);
      fix_crc(&job,r.tail);
      char hex[41];
      store_tail(&job,r.tail);
      sha1_hex(&job,hex);
      if(write_job_file(&job,o.output) == 0)
        printf("SHA1 ............. %s\nwritten to ....... %s\n",hex,o.output);
    }
    else
      fprintf(stderr,"a1_wasm_host: counter %lu is not a solution\n",o.start);
  }
  free(jd);
  free(job.msg);
  return 0;
}
#endif

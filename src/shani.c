//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// search for a file modification whose SHA1 hash ends with (at least) 32 zero bits
// version 8 (optional): using the SHA1 instructions available on Intel/AMD processors (SHA-NI)
//
// the SHA-NI extension computes a whole 64-byte SHA1 block with a handful of dedicated instructions
// (sha1rnds4, sha1nexte, sha1msg1, sha1msg2); this is one message at a time (no lanes), but each block is cheap
//
// the SHA-NI block code is the well-known public-domain implementation (J. Walton); it is verified here
// against the sha1sum program, exactly like the other versions
//
// usage: same as a1_cpu
//   ./a1_shani [-t seconds] [-z zero_bits] [-s start] input_file output_file
//

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"

#if !defined(__SHA__)
# error "this processor / compiler does not provide the SHA1 instructions (compile with -march=native on a CPU that has sha_ni)"
#endif
#include <immintrin.h>

// process the tail blocks with SHA-NI, starting from base_hash; returns the last hash word (h[4])
static inline u32_t shani_tail_h4(const u32_t *base_hash,const u08_t *buf,int n_tail)
{
  const __m128i MASK = _mm_set_epi64x(0x0001020304050607ULL,0x08090a0b0c0d0e0fULL);
  __m128i ABCD,E0,E1,ABCD_SAVE,E0_SAVE;
  __m128i MSG0,MSG1,MSG2,MSG3;

  ABCD = _mm_loadu_si128((const __m128i *)base_hash);
  E0 = _mm_set_epi32((int)base_hash[4],0,0,0);
  ABCD = _mm_shuffle_epi32(ABCD,0x1B);

  for(int k = 0;k < n_tail;k++)
  {
    const u08_t *data = &buf[64 * k];
    ABCD_SAVE = ABCD;
    E0_SAVE = E0;

    MSG0 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(data +  0)),MASK);
    E0 = _mm_add_epi32(E0,MSG0);  E1 = ABCD;  ABCD = _mm_sha1rnds4_epu32(ABCD,E0,0);

    MSG1 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(data + 16)),MASK);
    E1 = _mm_sha1nexte_epu32(E1,MSG1);  E0 = ABCD;  ABCD = _mm_sha1rnds4_epu32(ABCD,E1,0);
    MSG0 = _mm_sha1msg1_epu32(MSG0,MSG1);

    MSG2 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(data + 32)),MASK);
    E0 = _mm_sha1nexte_epu32(E0,MSG2);  E1 = ABCD;  ABCD = _mm_sha1rnds4_epu32(ABCD,E0,0);
    MSG1 = _mm_sha1msg1_epu32(MSG1,MSG2);  MSG0 = _mm_xor_si128(MSG0,MSG2);

    MSG3 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(data + 48)),MASK);
    E1 = _mm_sha1nexte_epu32(E1,MSG3);  E0 = ABCD;  MSG0 = _mm_sha1msg2_epu32(MSG0,MSG3);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,0);  MSG2 = _mm_sha1msg1_epu32(MSG2,MSG3);  MSG1 = _mm_xor_si128(MSG1,MSG3);

    E0 = _mm_sha1nexte_epu32(E0,MSG0);  E1 = ABCD;  MSG1 = _mm_sha1msg2_epu32(MSG1,MSG0);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,0);  MSG3 = _mm_sha1msg1_epu32(MSG3,MSG0);  MSG2 = _mm_xor_si128(MSG2,MSG0);

    E1 = _mm_sha1nexte_epu32(E1,MSG1);  E0 = ABCD;  MSG2 = _mm_sha1msg2_epu32(MSG2,MSG1);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,1);  MSG0 = _mm_sha1msg1_epu32(MSG0,MSG1);  MSG3 = _mm_xor_si128(MSG3,MSG1);

    E0 = _mm_sha1nexte_epu32(E0,MSG2);  E1 = ABCD;  MSG3 = _mm_sha1msg2_epu32(MSG3,MSG2);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,1);  MSG1 = _mm_sha1msg1_epu32(MSG1,MSG2);  MSG0 = _mm_xor_si128(MSG0,MSG2);

    E1 = _mm_sha1nexte_epu32(E1,MSG3);  E0 = ABCD;  MSG0 = _mm_sha1msg2_epu32(MSG0,MSG3);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,1);  MSG2 = _mm_sha1msg1_epu32(MSG2,MSG3);  MSG1 = _mm_xor_si128(MSG1,MSG3);

    E0 = _mm_sha1nexte_epu32(E0,MSG0);  E1 = ABCD;  MSG1 = _mm_sha1msg2_epu32(MSG1,MSG0);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,1);  MSG3 = _mm_sha1msg1_epu32(MSG3,MSG0);  MSG2 = _mm_xor_si128(MSG2,MSG0);

    E1 = _mm_sha1nexte_epu32(E1,MSG1);  E0 = ABCD;  MSG2 = _mm_sha1msg2_epu32(MSG2,MSG1);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,1);  MSG0 = _mm_sha1msg1_epu32(MSG0,MSG1);  MSG3 = _mm_xor_si128(MSG3,MSG1);

    E0 = _mm_sha1nexte_epu32(E0,MSG2);  E1 = ABCD;  MSG3 = _mm_sha1msg2_epu32(MSG3,MSG2);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,2);  MSG1 = _mm_sha1msg1_epu32(MSG1,MSG2);  MSG0 = _mm_xor_si128(MSG0,MSG2);

    E1 = _mm_sha1nexte_epu32(E1,MSG3);  E0 = ABCD;  MSG0 = _mm_sha1msg2_epu32(MSG0,MSG3);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,2);  MSG2 = _mm_sha1msg1_epu32(MSG2,MSG3);  MSG1 = _mm_xor_si128(MSG1,MSG3);

    E0 = _mm_sha1nexte_epu32(E0,MSG0);  E1 = ABCD;  MSG1 = _mm_sha1msg2_epu32(MSG1,MSG0);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,2);  MSG3 = _mm_sha1msg1_epu32(MSG3,MSG0);  MSG2 = _mm_xor_si128(MSG2,MSG0);

    E1 = _mm_sha1nexte_epu32(E1,MSG1);  E0 = ABCD;  MSG2 = _mm_sha1msg2_epu32(MSG2,MSG1);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,2);  MSG0 = _mm_sha1msg1_epu32(MSG0,MSG1);  MSG3 = _mm_xor_si128(MSG3,MSG1);

    E0 = _mm_sha1nexte_epu32(E0,MSG2);  E1 = ABCD;  MSG3 = _mm_sha1msg2_epu32(MSG3,MSG2);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,2);  MSG1 = _mm_sha1msg1_epu32(MSG1,MSG2);  MSG0 = _mm_xor_si128(MSG0,MSG2);

    E1 = _mm_sha1nexte_epu32(E1,MSG3);  E0 = ABCD;  MSG0 = _mm_sha1msg2_epu32(MSG0,MSG3);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,3);  MSG2 = _mm_sha1msg1_epu32(MSG2,MSG3);  MSG1 = _mm_xor_si128(MSG1,MSG3);

    E0 = _mm_sha1nexte_epu32(E0,MSG0);  E1 = ABCD;  MSG1 = _mm_sha1msg2_epu32(MSG1,MSG0);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,3);  MSG3 = _mm_sha1msg1_epu32(MSG3,MSG0);  MSG2 = _mm_xor_si128(MSG2,MSG0);

    E1 = _mm_sha1nexte_epu32(E1,MSG1);  E0 = ABCD;  MSG2 = _mm_sha1msg2_epu32(MSG2,MSG1);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E1,3);  MSG3 = _mm_xor_si128(MSG3,MSG1);

    E0 = _mm_sha1nexte_epu32(E0,MSG2);  E1 = ABCD;  MSG3 = _mm_sha1msg2_epu32(MSG3,MSG2);
    ABCD = _mm_sha1rnds4_epu32(ABCD,E0,3);

    E1 = _mm_sha1nexte_epu32(E1,MSG3);  E0 = ABCD;  ABCD = _mm_sha1rnds4_epu32(ABCD,E1,3);

    E0 = _mm_sha1nexte_epu32(E0,E0_SAVE);
    ABCD = _mm_add_epi32(ABCD,ABCD_SAVE);
  }
  // h[4] (state[4]) is the top lane of E0
  return (u32_t)_mm_extract_epi32(E0,3);
}

#define TIME_CHECK_MASK 0xFFFFul

// raw-byte nonce helpers (SHA-NI works on the raw file bytes, in natural order)
static void raw_set_crc(const job_t *job,u08_t *buf,int rel,int crc_rel)
{
  u32_t crc = job->crc_base;
  for(int i = 0;i < job->nonce_len;i++)
    crc = png_crc_table[(crc ^ (u32_t)buf[rel + i]) & 0xFFu] ^ (crc >> 8);
  crc ^= 0xFFFFFFFFu;
  buf[crc_rel + 0] = (u08_t)(crc >> 24);
  buf[crc_rel + 1] = (u08_t)(crc >> 16);
  buf[crc_rel + 2] = (u08_t)(crc >> 8);
  buf[crc_rel + 3] = (u08_t)(crc >> 0);
}

static void search_shani(const job_t *job,const options_t *o,result_t *r)
{
  int buf_len = 64 * job->n_tail;
  u08_t buf[64 * MAX_TAIL_CHUNKS];
  int rel = job->nonce_offset - job->tail_start;
  int crc_rel = job->crc_offset - job->tail_start;
  int last = rel + job->nonce_len - 1;
  int digit[NONCE_CHARS];
  u64_t counter = o->start;
  double t0 = now_seconds();

  memcpy((void *)buf,(const void *)&job->msg[job->tail_start],(size_t)buf_len);
  // initialize the nonce for the starting counter
  if(job->nonce_kind == NONCE_CHARSET)
  {
    u64_t c = o->start;
    for(int i = job->nonce_len - 1;i >= 0;i--){ digit[i] = (int)(c & 63ul); buf[rel + i] = (u08_t)nonce_charset[digit[i]]; c >>= 6; }
    if(job->has_crc) raw_set_crc(job,buf,rel,crc_rel);
  }
  else
    for(int i = 0;i < job->nonce_len;i++)
    {
      int idx = rel + job->nonce_len - 1 - i;
      u08_t bit = (i < 64) ? (u08_t)((o->start >> i) & 1ul) : 0;
      buf[idx] = (u08_t)((buf[idx] & 0xFE) | bit);
    }

  r->attempts = 0; r->solutions = 0;
  for(;;)
  {
    u32_t h4 = shani_tail_h4(job->base_hash,buf,job->n_tail);
    r->attempts++;
    if((h4 & o->mask) == 0u)
    {
      if(r->solutions++ == 0ul)
        r->counter = counter;
      if(!o->benchmark)
        break;
    }
    counter++;
    if(job->nonce_kind == NONCE_CHARSET)
    { // base 64 odometer on raw bytes
      int i = job->nonce_len - 1;
      while(i >= 0 && ++digit[i] >= 64){ digit[i] = 0; buf[rel + i] = (u08_t)nonce_charset[0]; i--; }
      if(i >= 0) buf[rel + i] = (u08_t)nonce_charset[digit[i]];
      if(job->has_crc) raw_set_crc(job,buf,rel,crc_rel);
      (void)last;
    }
    else
    { // binary counter in the least significant bits
      u64_t diff = (counter - 1) ^ counter;
      while(diff != 0ul){ int b = __builtin_ctzl(diff); diff &= diff - 1ul; if(b < job->nonce_len) buf[rel + job->nonce_len - 1 - b] ^= 1u; }
    }
    if((r->attempts & TIME_CHECK_MASK) == 0ul && now_seconds() - t0 >= o->max_seconds)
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
  printf("implementation ... sha-ni (hardware SHA1 instructions, 1 core)\n");
  print_job(&job);
  print_search_start(&o);
  search_shani(&job,&o,&r);
  // rebuild the winning tail with the common helpers (so the output file is produced the same way)
  if(r.solutions > 0ul)
  {
    load_tail(&job,r.tail);
    set_nonce(&job,r.tail,r.counter);
    fix_crc(&job,r.tail);
  }
  int status = report_and_write(&job,&r,&o);
  free(job.msg);
  return status;
}

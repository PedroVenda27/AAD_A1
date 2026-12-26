//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// CUDA search kernel: each thread tests one or more candidate files and reports, using atomic operations,
// the counter values whose SHA1 hash ends with the required number of zero bits
//
// to minimize the (slow) host <-> device data transfers (see the note in aad_sha1_cuda_test.c):
//   - the job description (parameters, base hash, CRC table, tail template) is uploaded ONCE
//   - each thread generates its own nonce on the device, so no per-attempt chunk data is transferred
//   - only a small storage area (with the solutions found) is copied back after each kernel launch
//
// the "in" array (uploaded once) is organized as follows (all 32-bit words):
//   in[0] = n_tail      (number of 64-byte chunks recomputed per attempt, 1 .. MAX_TAIL_CHUNKS)
//   in[1] = mask        (the last hash word, h[4], must satisfy (h[4] & mask) == 0)
//   in[2] = nonce_rel   (byte offset of the nonce inside the tail)
//   in[3] = nonce_len   (number of nonce bytes)
//   in[4] = nonce_kind  (0 = base 64 charset, 1 = least significant bits)
//   in[5] = has_crc     (1 = recompute the PNG tEXt chunk CRC for each attempt)
//   in[6] = crc_rel     (byte offset of the 4 CRC bytes inside the tail)
//   in[7] = iters       (number of attempts performed by each thread per launch)
//   in[8] = crc_base    (PNG CRC state of the chunk bytes before the nonce, finalized with 0xFFFFFFFF)
//   in[9] = reserved
//   in[HASH_OFF  .. +4]    = base_hash[5]    (SHA1 state before the tail chunks)
//   in[TABLE_OFF .. +255]  = crc_table[256]  (PNG CRC table, used only when has_crc != 0)
//   in[TEMPL_OFF ...]      = tail template   (16 * n_tail words, nonce bytes will be overwritten)
//
// the "st" (storage) array:
//   st[0]        = index of the next free word (initialized to ST_FIRST by the host)
//   st[1], st[2] = base counter (low and high 32 bits) for this launch
//   st[ST_FIRST ...] = solutions, 2 words each (counter low, counter high)
//

#include "aad_sha1.h"

typedef unsigned int       u32_t;
typedef unsigned long long u64_t;

#define MAX_TAIL_CHUNKS 4   // must match a1_common.h

#define HASH_OFF    10u
#define TABLE_OFF   15u
#define TEMPL_OFF   271u
#define ST_FIRST    8u
#define ST_SIZE     1024u

//
// the base 64 alphabet (must match nonce_charset[] in a1_common.h); baked into the cubin at module load
//

__device__ const char d_charset[65] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";

//
// access individual bytes of the data stored in 32-bit words (little endian device, SHA1 is big endian)
//

__device__ static inline unsigned char dev_get_byte(const u32_t *w,int idx)
{
  return ((const unsigned char *)w)[idx ^ 3];
}

__device__ static inline void dev_set_byte(u32_t *w,int idx,unsigned char v)
{
  ((unsigned char *)w)[idx ^ 3] = v;
}


extern "C" __global__ __launch_bounds__(RECOMENDED_CUDA_BLOCK_SIZE,1)
void a1_search_kernel(u32_t *in,u32_t *st)
{
  const int n_tail     = (int)in[0];
  const u32_t mask     = in[1];
  const int nonce_rel  = (int)in[2];
  const int nonce_len  = (int)in[3];
  const int nonce_kind = (int)in[4];
  const int has_crc    = (int)in[5];
  const int crc_rel    = (int)in[6];
  const u32_t iters    = in[7];
  const u32_t crc_base = in[8];
  const u32_t *base_hash = &in[HASH_OFF];
  const u32_t *crc_table = &in[TABLE_OFF];
  const u32_t *templ     = &in[TEMPL_OFF];

  u32_t tid       = (u32_t)threadIdx.x + (u32_t)blockDim.x * (u32_t)blockIdx.x;
  u32_t n_threads = (u32_t)blockDim.x * (u32_t)gridDim.x;
  u64_t base      = ((u64_t)st[2] << 32) | (u64_t)st[1];

  u32_t full[16 * MAX_TAIL_CHUNKS]; // this thread's private copy of the tail chunks

  for(u32_t it = 0u;it < iters;it++)
  {
    u64_t counter = base + (u64_t)tid + (u64_t)it * (u64_t)n_threads;
    // load the tail template
    for(int i = 0;i < 16 * n_tail;i++)
      full[i] = templ[i];
    // write the nonce for this counter value
    if(nonce_kind == 0)
    { // base 64, least significant digit at the end
      u64_t c = counter;
      for(int i = nonce_len - 1;i >= 0;i--)
      {
        dev_set_byte(full,nonce_rel + i,(unsigned char)d_charset[(int)(c & 63ull)]);
        c >>= 6;
      }
    }
    else
    { // least significant bits of the last bytes
      for(int i = 0;i < nonce_len;i++)
      {
        int idx = nonce_rel + nonce_len - 1 - i;
        unsigned char bit = (i < 64) ? (unsigned char)((counter >> i) & 1ull) : 0;
        dev_set_byte(full,idx,(unsigned char)((dev_get_byte(full,idx) & 0xFE) | bit));
      }
    }
    if(has_crc)
    { // recompute the CRC of the tEXt chunk (starting from the cached pre-nonce state)
      u32_t crc = crc_base;
      for(int i = 0;i < nonce_len;i++)
        crc = crc_table[(crc ^ (u32_t)dev_get_byte(full,nonce_rel + i)) & 0xFFu] ^ (crc >> 8);
      crc ^= 0xFFFFFFFFu;
      dev_set_byte(full,crc_rel + 0,(unsigned char)(crc >> 24));
      dev_set_byte(full,crc_rel + 1,(unsigned char)(crc >> 16));
      dev_set_byte(full,crc_rel + 2,(unsigned char)(crc >> 8));
      dev_set_byte(full,crc_rel + 3,(unsigned char)(crc >> 0));
    }
    // SHA1 of the tail chunks, starting from the precomputed state
    u32_t h[5];
    h[0] = base_hash[0];
    h[1] = base_hash[1];
    h[2] = base_hash[2];
    h[3] = base_hash[3];
    h[4] = base_hash[4];
    for(int k = 0;k < n_tail;k++)
    {
      u32_t *cw = &full[16 * k];
#     define T                u32_t
#     define C(c)             (c)
#     define ROTATE(x,n)      (((x) << (n)) | ((x) >> (32 - (n))))
#     define CHUNK_DATA(idx)  cw[idx]
#     define HASH(idx)        h[idx]
      SHA1_UPDATE();
#     undef T
#     undef C
#     undef ROTATE
#     undef CHUNK_DATA
#     undef HASH
    }
    // report a solution
    if((h[4] & mask) == 0u)
    {
      u32_t idx = atomicAdd(&st[0],2u);
      if(idx + 1u < ST_SIZE)
      {
        st[idx + 0] = (u32_t)(counter & 0xFFFFFFFFull);
        st[idx + 1] = (u32_t)(counter >> 32);
      }
    }
  }
}

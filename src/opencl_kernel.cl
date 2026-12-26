//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// OpenCL search kernel (mirrors the CUDA kernel): each work-item tests several candidates and reports,
// with atomic operations, the counter values whose SHA1 hash ends with the required number of zero bits
//
// the "in" array (all 32-bit words), with RAW tail bytes (not the big-endian words used by the CUDA version):
//   in[0]=n_tail in[1]=mask in[2]=nonce_rel in[3]=nonce_len in[4]=nonce_kind in[5]=has_crc
//   in[6]=crc_rel in[7]=iters in[8]=crc_base
//   in[HASH_OFF..+4]=base_hash   in[TABLE_OFF..+255]=crc_table   in[TEMPL_OFF..]=raw tail bytes (16*n_tail words)
//
// the "st" array: st[0]=next free index (init ST_FIRST), st[1],st[2]=base counter (lo,hi), solutions follow (2 words each)
//

#define HASH_OFF   10u
#define TABLE_OFF  15u
#define TEMPL_OFF  271u
#define ST_FIRST   8u
#define ST_SIZE    1024u
#define MAX_TAILB  256   // 64 * MAX_TAIL_CHUNKS

__constant char charset[64] =
  { '0','1','2','3','4','5','6','7','8','9',
    'A','B','C','D','E','F','G','H','I','J','K','L','M','N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
    'a','b','c','d','e','f','g','h','i','j','k','l','m','n','o','p','q','r','s','t','u','v','w','x','y','z',
    '-','_' };

__kernel void a1_search_kernel(__global const uint *in,__global volatile uint *st)
{
  int n_tail      = (int)in[0];
  uint mask       = in[1];
  int nonce_rel   = (int)in[2];
  int nonce_len   = (int)in[3];
  int nonce_kind  = (int)in[4];
  int has_crc     = (int)in[5];
  int crc_rel     = (int)in[6];
  uint iters      = in[7];
  uint crc_base   = in[8];
  __global const uint *base_hash = in + HASH_OFF;
  __global const uint *crc_table = in + TABLE_OFF;
  __global const uint *templ     = in + TEMPL_OFF;

  uint gid = (uint)get_global_id(0);
  uint nthreads = (uint)get_global_size(0);
  ulong base = ((ulong)st[2] << 32) | (ulong)st[1];

  uchar full[MAX_TAILB];
  int nbytes = 64 * n_tail;

  for(uint it = 0u;it < iters;it++)
  {
    ulong counter = base + (ulong)gid + (ulong)it * (ulong)nthreads;
    // load the raw tail bytes
    for(int i = 0;i < nbytes;i++)
      full[i] = (uchar)(templ[i >> 2] >> ((i & 3) * 8));
    // write the nonce
    if(nonce_kind == 0)
    {
      ulong c = counter;
      for(int i = nonce_len - 1;i >= 0;i--){ full[nonce_rel + i] = (uchar)charset[(int)(c & 63UL)]; c >>= 6; }
    }
    else
      for(int i = 0;i < nonce_len;i++)
      {
        int idx = nonce_rel + nonce_len - 1 - i;
        uchar bit = (i < 64) ? (uchar)((counter >> i) & 1UL) : 0;
        full[idx] = (uchar)((full[idx] & 0xFE) | bit);
      }
    if(has_crc)
    {
      uint crc = crc_base;
      for(int i = 0;i < nonce_len;i++)
        crc = crc_table[(crc ^ (uint)full[nonce_rel + i]) & 0xFFu] ^ (crc >> 8);
      crc ^= 0xFFFFFFFFu;
      full[crc_rel + 0] = (uchar)(crc >> 24);
      full[crc_rel + 1] = (uchar)(crc >> 16);
      full[crc_rel + 2] = (uchar)(crc >> 8);
      full[crc_rel + 3] = (uchar)(crc >> 0);
    }
    // SHA1 of the tail chunks, starting from the precomputed state
    uint h0 = base_hash[0],h1 = base_hash[1],h2 = base_hash[2],h3 = base_hash[3],h4 = base_hash[4];
    for(int k = 0;k < n_tail;k++)
    {
      uint w[16];
      for(int j = 0;j < 16;j++)
      {
        int o = 64 * k + 4 * j;
        w[j] = ((uint)full[o] << 24) | ((uint)full[o+1] << 16) | ((uint)full[o+2] << 8) | (uint)full[o+3];
      }
      uint a = h0,b = h1,c = h2,d = h3,e = h4;
      for(int t = 0;t < 80;t++)
      {
        if(t >= 16)
          w[t & 15] = rotate(w[(t-3)&15] ^ w[(t-8)&15] ^ w[(t-14)&15] ^ w[(t-16)&15],(uint)1);
        uint f,kc;
        if(t < 20)      { f = (b & c) | (~b & d);            kc = 0x5A827999u; }
        else if(t < 40) { f = b ^ c ^ d;                     kc = 0x6ED9EBA1u; }
        else if(t < 60) { f = (b & c) | (b & d) | (c & d);   kc = 0x8F1BBCDCu; }
        else            { f = b ^ c ^ d;                     kc = 0xCA62C1D6u; }
        uint tmp = rotate(a,(uint)5) + f + e + w[t & 15] + kc;
        e = d; d = c; c = rotate(b,(uint)30); b = a; a = tmp;
      }
      h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }
    if((h4 & mask) == 0u)
    {
      uint idx = atomic_add(&st[0],2u);
      if(idx + 1u < ST_SIZE)
      {
        st[idx + 0] = (uint)(counter & 0xFFFFFFFFUL);
        st[idx + 1] = (uint)(counter >> 32);
      }
    }
  }
}

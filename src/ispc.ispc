//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// ISPC (Intel SPMD Program Compiler) search kernel: runs on the CPU, one candidate per SIMD lane
// (the compiler maps the "program instances" to AVX/AVX2/AVX512 lanes automatically)
//
// the "in" array (all 32-bit words), with RAW tail bytes:
//   jd[0]=n_tail jd[1]=mask jd[2]=nonce_rel jd[3]=nonce_len jd[4]=nonce_kind jd[5]=has_crc
//   jd[6]=crc_rel jd[7]=iters(unused here) jd[8]=crc_base
//   jd[HASH_OFF..+4]=base_hash  jd[TABLE_OFF..+255]=crc_table  jd[TEMPL_OFF..]=raw tail bytes
//

#define HASH_OFF   10
#define TABLE_OFF  15
#define TEMPL_OFF  271
#define MAX_TAILB  256

// base 64 alphabet as ASCII codes (ISPC has no character literals): 0-9, A-Z, a-z, '-', '_'
static const uniform int8 charset[64] = {
  48,49,50,51,52,53,54,55,56,57,
  65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,
  97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,
  45,95 };

static inline uint32 rotl(uint32 x,uniform int n) { return (x << n) | (x >> (32 - n)); }

// search counters [base, base+count); returns 1 and sets result[0] to the smallest winning counter, else 0
export uniform int ispc_search(uniform uint32 jd[],uniform uint64 base,uniform uint64 count,uniform uint64 result[])
{
  uniform int n_tail     = (uniform int)jd[0];
  uniform uint32 mask    = jd[1];
  uniform int nonce_rel  = (uniform int)jd[2];
  uniform int nonce_len  = (uniform int)jd[3];
  uniform int nonce_kind = (uniform int)jd[4];
  uniform int has_crc    = (uniform int)jd[5];
  uniform int crc_rel    = (uniform int)jd[6];
  uniform uint32 crc_base = jd[8];
  uniform int nbytes = 64 * n_tail;

  uniform uint64 found = 0xFFFFFFFFFFFFFFFF;

  for(uniform uint64 n = 0;n < count;n += programCount)
  {
    uint64 counter = base + n + programIndex;
    bool active = (n + programIndex) < count;

    uint8 raw[MAX_TAILB];
    for(uniform int i = 0;i < nbytes;i++)
      raw[i] = (uint8)(jd[TEMPL_OFF + (i >> 2)] >> ((i & 3) * 8));

    if(nonce_kind == 0)
    {
      uint64 c = counter;
      for(uniform int i = nonce_len - 1;i >= 0;i--){ raw[nonce_rel + i] = (uint8)charset[(int)(c & 63)]; c >>= 6; }
    }
    else
      for(uniform int i = 0;i < nonce_len;i++)
      {
        uniform int idx = nonce_rel + nonce_len - 1 - i;
        uint8 bit = (uint8)((counter >> i) & 1);
        raw[idx] = (uint8)((raw[idx] & 0xFE) | bit);
      }

    if(has_crc)
    {
      uint32 crc = crc_base;
      for(uniform int i = 0;i < nonce_len;i++)
        crc = jd[TABLE_OFF + (int)((crc ^ (uint32)raw[nonce_rel + i]) & 0xFF)] ^ (crc >> 8);
      crc ^= 0xFFFFFFFF;
      raw[crc_rel + 0] = (uint8)(crc >> 24);
      raw[crc_rel + 1] = (uint8)(crc >> 16);
      raw[crc_rel + 2] = (uint8)(crc >> 8);
      raw[crc_rel + 3] = (uint8)(crc >> 0);
    }

    uint32 h0 = jd[HASH_OFF+0],h1 = jd[HASH_OFF+1],h2 = jd[HASH_OFF+2],h3 = jd[HASH_OFF+3],h4 = jd[HASH_OFF+4];
    for(uniform int k = 0;k < n_tail;k++)
    {
      uint32 w[16];
      for(uniform int j = 0;j < 16;j++)
      {
        uniform int o = 64 * k + 4 * j;
        w[j] = ((uint32)raw[o] << 24) | ((uint32)raw[o+1] << 16) | ((uint32)raw[o+2] << 8) | (uint32)raw[o+3];
      }
      uint32 a = h0,b = h1,c = h2,d = h3,e = h4;
      for(uniform int t = 0;t < 80;t++)
      {
        if(t >= 16)
          w[t & 15] = rotl(w[(t-3)&15] ^ w[(t-8)&15] ^ w[(t-14)&15] ^ w[(t-16)&15],1);
        uint32 f,kc;
        if(t < 20)      { f = (b & c) | (~b & d);          kc = 0x5A827999; }
        else if(t < 40) { f = b ^ c ^ d;                   kc = 0x6ED9EBA1; }
        else if(t < 60) { f = (b & c) | (b & d) | (c & d); kc = 0x8F1BBCDC; }
        else            { f = b ^ c ^ d;                   kc = 0xCA62C1D6; }
        uint32 tmp = rotl(a,5) + f + e + w[t & 15] + kc;
        e = d; d = c; c = rotl(b,30); b = a; a = tmp;
      }
      h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }

    bool hit = active && ((h4 & mask) == 0);
    if(any(hit))
    {
      uint64 c = hit ? counter : 0xFFFFFFFFFFFFFFFF;
      found = reduce_min(c);
      break;
    }
  }
  result[0] = found;
  return (found != 0xFFFFFFFFFFFFFFFF) ? 1 : 0;
}

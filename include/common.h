//
// Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1
//
// common code: preparation of the files (PDF, PNG, PPM, and GIF) so that the search for a SHA1 hash
// ending with (at least) 32 zero bits only needs to recompute the last few 64-byte chunks of the file
//
// this file is shared by all implementations (cpu, avx, cuda, ...); only the search loop changes
//
// how each file type is modified:
//   PDF --- a comment "%<filler><nonce>\n" is inserted just before the last "startxref"
//   PNG --- a "tEXt" chunk with keyword "Comment" and text "<filler><nonce>" is inserted just before the IEND chunk
//           (its CRC is recomputed for every attempt)
//   GIF --- a comment extension block (0x21 0xFE ...) with "<filler><nonce>" is inserted just before the trailer (0x3B)
//   PPM --- the least significant bits of the RGB components of the last pixels are used as a binary counter
//
// the <filler> (0 to 63 '.' characters) is chosen so that the number of chunks that must be recomputed
// for each attempt (the "tail" chunks) is as small as possible (usually only one)
//
// the <nonce> has NONCE_CHARS characters taken from a 64 character alphabet (6 bits each, 72 bits in total)
//

#ifndef A1_COMMON
#define A1_COMMON

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "aad_data_types.h"
#include "aad_sha1_cpu.h"
#include "aad_png_crc.h"


//
// configuration
//

#define MAX_TAIL_CHUNKS  4   // maximum number of 64-byte chunks recomputed per attempt
#define NONCE_CHARS     12   // number of characters of the nonce (text based file types)
#define MAX_LSB_BYTES   64   // maximum number of bytes used in the PPM case (one bit per byte)
#define MAX_VARYING_WORDS (MAX_LSB_BYTES / 4 + 4) // maximum number of tail words that can differ between lanes

static const char nonce_charset[64 + 1] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";

enum { FT_PDF = 0,FT_PNG,FT_PPM,FT_GIF };
static const char *file_type_name[4] = { "PDF","PNG","PPM","GIF" };

enum { NONCE_CHARSET = 0,NONCE_LSB };


//
// everything needed to perform the search
//

typedef struct
{
  int type;              // FT_PDF, ...
  u08_t *msg;            // the (modified) file contents followed by the SHA1 trailer (padding and length)
  int file_size;         // size of the modified file
  int msg_size;          // size of msg (a multiple of 64)
  int tail_start;        // byte offset of the first chunk that changes (a multiple of 64)
  int n_tail;            // number of chunks that have to be recomputed for each attempt
  u32_t base_hash[5];    // SHA1 state after processing msg[0 .. tail_start-1] (computed only once!)
  int nonce_kind;        // NONCE_CHARSET or NONCE_LSB
  int nonce_offset;      // offset (in msg) of the first byte of the nonce
  int nonce_len;         // number of bytes of the nonce
  int filler;            // number of filler bytes used to align the nonce
  int has_crc;           // PNG only: the chunk CRC must be updated for each attempt
  int crc_offset;        // PNG only: offset (in msg) of the 4-byte (big endian) CRC
  u32_t crc_base;        // PNG only: CRC state (not finalized) of the chunk bytes before the nonce
}
job_t;


//
// access to the bytes of the data stored in 32-bit words (little endian processor, SHA1 is big endian)
//

static inline u08_t word_get_byte(const u32_t *w,int idx) { return ((const u08_t *)w)[idx ^ 3]; }
static inline void  word_set_byte(u32_t *w,int idx,u08_t v) { ((u08_t *)w)[idx ^ 3] = v; }


//
// read an entire file to memory
//

static u08_t *read_whole_file(const char *file_name,int *size)
{
  FILE *fp = fopen(file_name,"rb");
  if(fp == NULL)
  {
    fprintf(stderr,"read_whole_file: unable to open %s\n",file_name);
    return NULL;
  }
  fseek(fp,0L,SEEK_END);
  long n = ftell(fp);
  fseek(fp,0L,SEEK_SET);
  if(n <= 0 || n > (1L << 30))
  {
    fclose(fp);
    fprintf(stderr,"read_whole_file: bad file size of %s\n",file_name);
    return NULL;
  }
  u08_t *data = (u08_t *)malloc((size_t)n);
  if(data == NULL || fread((void *)data,(size_t)1,(size_t)n,fp) != (size_t)n)
  {
    fclose(fp);
    free(data);
    fprintf(stderr,"read_whole_file: unable to read %s\n",file_name);
    return NULL;
  }
  fclose(fp);
  *size = (int)n;
  return data;
}


//
// SHA1 layout helpers
//

static int sha1_msg_size(int file_size)
{ // the SHA1 trailer has at least 9 bytes (0x80 + 64-bit length)
  return (file_size + 9 + 63) / 64 * 64;
}

static int tail_chunks(int nonce_offset,int file_size)
{ // number of chunks from the one holding the first nonce byte up to the end of the message
  return (sha1_msg_size(file_size) - nonce_offset / 64 * 64) / 64;
}

static int choose_filler(int nonce_offset_f0,int file_size_f0)
{ // smallest filler length that minimizes the number of tail chunks (inserting f bytes moves both values by f)
  int best_f = 0,best_t = 1 << 30;
  for(int f = 0;f < 64;f++)
  {
    int t = tail_chunks(nonce_offset_f0 + f,file_size_f0 + f);
    if(t < best_t)
    {
      best_t = t;
      best_f = f;
    }
  }
  return best_f;
}

static int make_message(job_t *job,const u08_t *file,int file_size)
{ // copy the file contents and append the SHA1 trailer
  job->file_size = file_size;
  job->msg_size = sha1_msg_size(file_size);
  job->msg = (u08_t *)calloc((size_t)job->msg_size,(size_t)1);
  if(job->msg == NULL)
  {
    fprintf(stderr,"make_message: out of memory\n");
    return -1;
  }
  memcpy((void *)job->msg,(const void *)file,(size_t)file_size);
  job->msg[file_size] = 0x80;
  u64_t n_bits = 8ul * (u64_t)file_size;
  for(int i = 0;i < 8;i++)
    job->msg[job->msg_size - 1 - i] = (u08_t)(n_bits >> (8 * i));
  return 0;
}

static void put_be32(u08_t *p,u32_t v)
{
  p[0] = (u08_t)(v >> 24);
  p[1] = (u08_t)(v >> 16);
  p[2] = (u08_t)(v >> 8);
  p[3] = (u08_t)(v >> 0);
}

static u32_t get_be32(const u08_t *p)
{
  return ((u32_t)p[0] << 24) | ((u32_t)p[1] << 16) | ((u32_t)p[2] << 8) | (u32_t)p[3];
}


//
// PDF: insert "%<filler><nonce>\n" just before the last "startxref" (the xref offsets remain valid)
//

static int prepare_pdf(job_t *job,const u08_t *in,int in_size)
{
  int p = -1;
  for(int i = in_size - 9;i >= 0;i--)
    if(memcmp((const void *)&in[i],"startxref",(size_t)9) == 0 && (i == 0 || in[i - 1] == '\n' || in[i - 1] == '\r'))
    {
      p = i;
      break;
    }
  if(p < 0)
  {
    fprintf(stderr,"prepare_pdf: startxref not found\n");
    return -1;
  }
  int f = choose_filler(p + 1,in_size + 2 + NONCE_CHARS);
  int out_size = in_size + 2 + f + NONCE_CHARS;
  u08_t *out = (u08_t *)malloc((size_t)out_size);
  if(out == NULL)
    return -1;
  int k = 0;
  memcpy((void *)out,(const void *)in,(size_t)p);
  k = p;
  out[k++] = '%';
  for(int i = 0;i < f;i++)
    out[k++] = '.';
  job->nonce_offset = k;
  for(int i = 0;i < NONCE_CHARS;i++)
    out[k++] = (u08_t)nonce_charset[0];
  out[k++] = '\n';
  memcpy((void *)&out[k],(const void *)&in[p],(size_t)(in_size - p));
  job->nonce_kind = NONCE_CHARSET;
  job->nonce_len = NONCE_CHARS;
  job->filler = f;
  job->has_crc = 0;
  int r = make_message(job,out,out_size);
  free(out);
  return r;
}


//
// PNG: insert a tEXt chunk ("Comment\0<filler><nonce>") just before the IEND chunk
//

static int prepare_png(job_t *job,const u08_t *in,int in_size)
{
  static const u08_t png_signature[8] = { 137,80,78,71,13,10,26,10 };
  static const char keyword[8] = { 'C','o','m','m','e','n','t',0 };

  if(in_size < 8 || memcmp((const void *)in,(const void *)png_signature,(size_t)8) != 0)
  {
    fprintf(stderr,"prepare_png: not a PNG file\n");
    return -1;
  }
  int p = -1;
  for(int idx = 8;idx + 12 <= in_size;)
  {
    int length = (int)get_be32(&in[idx]);
    if(memcmp((const void *)&in[idx + 4],"IEND",(size_t)4) == 0)
    {
      p = idx;
      break;
    }
    if(length < 0 || length > in_size)
      break;
    idx += 12 + length;
  }
  if(p < 0)
  {
    fprintf(stderr,"prepare_png: IEND chunk not found\n");
    return -1;
  }
  // new chunk: length (4) + "tEXt" (4) + keyword (8) + filler (f) + nonce + crc (4)
  int f = choose_filler(p + 16,in_size + 20 + NONCE_CHARS);
  int data_len = 8 + f + NONCE_CHARS;
  int out_size = in_size + 12 + data_len;
  u08_t *out = (u08_t *)malloc((size_t)out_size);
  if(out == NULL)
    return -1;
  memcpy((void *)out,(const void *)in,(size_t)p);
  int k = p;
  put_be32(&out[k],(u32_t)data_len);
  k += 4;
  memcpy((void *)&out[k],"tEXt",(size_t)4);
  k += 4;
  memcpy((void *)&out[k],(const void *)keyword,(size_t)8);
  k += 8;
  for(int i = 0;i < f;i++)
    out[k++] = '.';
  job->nonce_offset = k;
  for(int i = 0;i < NONCE_CHARS;i++)
    out[k++] = (u08_t)nonce_charset[0];
  job->crc_offset = k;
  job->crc_base = update_png_crc(0xFFFFFFFFu,(const char *)&out[p + 4],4 + 8 + f);
  put_be32(&out[k],compute_png_crc((const char *)&out[p + 4],4 + data_len));
  k += 4;
  memcpy((void *)&out[k],(const void *)&in[p],(size_t)(in_size - p));
  job->nonce_kind = NONCE_CHARSET;
  job->nonce_len = NONCE_CHARS;
  job->filler = f;
  job->has_crc = 1;
  int r = make_message(job,out,out_size);
  free(out);
  return r;
}


//
// GIF (extra file type): insert a comment extension (0x21 0xFE <n> <filler><nonce> 0x00) just before the trailer (0x3B)
//

static int prepare_gif(job_t *job,const u08_t *in,int in_size)
{
  if(in_size < 14 || memcmp((const void *)in,"GIF8",(size_t)4) != 0 || in[in_size - 1] != 0x3B)
  {
    fprintf(stderr,"prepare_gif: not a GIF file (or no trailer at its end)\n");
    return -1;
  }
  int p = in_size - 1;
  int f = choose_filler(p + 3,in_size + 4 + NONCE_CHARS);
  int out_size = in_size + 4 + f + NONCE_CHARS;
  u08_t *out = (u08_t *)malloc((size_t)out_size);
  if(out == NULL)
    return -1;
  memcpy((void *)out,(const void *)in,(size_t)p);
  out[4] = '9'; // comment extensions require GIF89a
  int k = p;
  out[k++] = 0x21;
  out[k++] = 0xFE;
  out[k++] = (u08_t)(f + NONCE_CHARS);
  for(int i = 0;i < f;i++)
    out[k++] = '.';
  job->nonce_offset = k;
  for(int i = 0;i < NONCE_CHARS;i++)
    out[k++] = (u08_t)nonce_charset[0];
  out[k++] = 0x00; // block terminator
  out[k++] = 0x3B; // trailer
  job->nonce_kind = NONCE_CHARSET;
  job->nonce_len = NONCE_CHARS;
  job->filler = f;
  job->has_crc = 0;
  int r = make_message(job,out,out_size);
  free(out);
  return r;
}


//
// PPM (P6): use the least significant bits of the last RGB bytes as a binary counter
//

static int skip_ppm_space(const u08_t *in,int in_size,int i)
{
  for(;;)
  {
    while(i < in_size && (in[i] == ' ' || in[i] == '\t' || in[i] == '\n' || in[i] == '\r'))
      i++;
    if(i < in_size && in[i] == '#')
    {
      while(i < in_size && in[i] != '\n')
        i++;
      continue;
    }
    return i;
  }
}

static int read_ppm_int(const u08_t *in,int in_size,int *i)
{
  int v = 0;
  *i = skip_ppm_space(in,in_size,*i);
  if(*i >= in_size || in[*i] < '0' || in[*i] > '9')
    return -1;
  while(*i < in_size && in[*i] >= '0' && in[*i] <= '9' && v < 100000)
    v = 10 * v + (int)(in[(*i)++] - '0');
  return v;
}

static int prepare_ppm(job_t *job,const u08_t *in,int in_size)
{
  int i = 2;
  if(in_size < 8 || in[0] != 'P' || in[1] != '6')
  {
    fprintf(stderr,"prepare_ppm: not a P6 PPM file\n");
    return -1;
  }
  int width = read_ppm_int(in,in_size,&i);
  int height = read_ppm_int(in,in_size,&i);
  int maxval = read_ppm_int(in,in_size,&i);
  if(width < 1 || height < 1 || maxval < 1 || maxval > 255 || i >= in_size)
  {
    fprintf(stderr,"prepare_ppm: bad header\n");
    return -1;
  }
  int header_size = i + 1; // exactly one white space character after maxval
  if(header_size + 3 * width * height != in_size)
  {
    fprintf(stderr,"prepare_ppm: file size does not match the image size\n");
    return -1;
  }
  // use the bytes of the last chunk holding file data, if there are enough of them, otherwise use the last 48 bytes
  int last_data_chunk = (in_size - 1) / 64;
  int avail = in_size - 64 * last_data_chunk;
  int len = (avail >= 40) ? avail : 48;
  if(len > MAX_LSB_BYTES)
    len = MAX_LSB_BYTES;
  if(in_size - len < header_size)
  {
    fprintf(stderr,"prepare_ppm: image too small\n");
    return -1;
  }
  job->nonce_kind = NONCE_LSB;
  job->nonce_offset = in_size - len;
  job->nonce_len = len;
  job->filler = 0;
  job->has_crc = 0;
  return make_message(job,in,in_size);
}


//
// complete the job setup: find the tail chunks and precompute the SHA1 state of all chunks before them
//

static void load_chunk(const u08_t *bytes,u32_t *w)
{
  for(int j = 0;j < 64;j++)
    word_set_byte(w,j,bytes[j]);
}

static void sha1_of_message(const u08_t *msg,int msg_size,u32_t *hash)
{ // complete SHA1 computation (used to verify the results independently of the search code)
  u32_t w[16];
  hash[0] = initial_H0;
  hash[1] = initial_H1;
  hash[2] = initial_H2;
  hash[3] = initial_H3;
  hash[4] = initial_H4;
  for(int off = 0;off < msg_size;off += 64)
  {
    load_chunk(&msg[off],w);
    sha1_update(w,hash);
  }
}

static int finish_job(job_t *job)
{
  u32_t w[16];
  job->tail_start = job->nonce_offset / 64 * 64;
  job->n_tail = (job->msg_size - job->tail_start) / 64;
  if(job->n_tail > MAX_TAIL_CHUNKS)
  {
    fprintf(stderr,"finish_job: too many tail chunks (%d)\n",job->n_tail);
    return -1;
  }
  job->base_hash[0] = initial_H0;
  job->base_hash[1] = initial_H1;
  job->base_hash[2] = initial_H2;
  job->base_hash[3] = initial_H3;
  job->base_hash[4] = initial_H4;
  for(int off = 0;off < job->tail_start;off += 64)
  {
    load_chunk(&job->msg[off],w);
    sha1_update(w,job->base_hash);
  }
  return 0;
}

__attribute__((unused))
static int prepare_job(job_t *job,const char *file_name)
{
  int in_size,r;
  u08_t *in = read_whole_file(file_name,&in_size);
  if(in == NULL)
    return -1;
  memset((void *)job,0,sizeof(job_t));
  if(in_size >= 4 && memcmp((const void *)in,"%PDF",(size_t)4) == 0)
  {
    job->type = FT_PDF;
    r = prepare_pdf(job,in,in_size);
  }
  else if(in_size >= 8 && in[0] == 137 && in[1] == 'P' && in[2] == 'N' && in[3] == 'G')
  {
    job->type = FT_PNG;
    r = prepare_png(job,in,in_size);
  }
  else if(in_size >= 2 && in[0] == 'P' && in[1] == '6')
  {
    job->type = FT_PPM;
    r = prepare_ppm(job,in,in_size);
  }
  else if(in_size >= 4 && memcmp((const void *)in,"GIF8",(size_t)4) == 0)
  {
    job->type = FT_GIF;
    r = prepare_gif(job,in,in_size);
  }
  else
  {
    fprintf(stderr,"prepare_job: unknown file type (%s)\n",file_name);
    r = -1;
  }
  free(in);
  if(r == 0)
    r = finish_job(job);
  return r;
}

__attribute__((unused))
static void print_job(const job_t *job)
{
  printf("file type ........ %s\n",file_type_name[job->type]);
  printf("modified size .... %d bytes (%d chunks of 64 bytes with the SHA1 trailer)\n",job->file_size,job->msg_size / 64);
  printf("nonce ............ %d %s at offset %d (filler of %d bytes)\n",job->nonce_len,(job->nonce_kind == NONCE_LSB) ? "LSBs" : "characters",job->nonce_offset,job->filler);
  printf("chunks/attempt ... %d (the first %d chunks are processed only once)\n",job->n_tail,job->tail_start / 64);
}


//
// copy the tail chunks to/from a 32-bit word buffer
//

static void load_tail(const job_t *job,u32_t *tail)
{
  for(int j = 0;j < 64 * job->n_tail;j++)
    word_set_byte(tail,j,job->msg[job->tail_start + j]);
}

static void store_tail(job_t *job,const u32_t *tail)
{
  for(int j = 0;j < 64 * job->n_tail;j++)
    job->msg[job->tail_start + j] = word_get_byte(tail,j);
}


//
// initialize the nonce bytes of a tail buffer from a counter value
//

static void set_nonce(const job_t *job,u32_t *tail,u64_t counter)
{
  int rel = job->nonce_offset - job->tail_start;
  if(job->nonce_kind == NONCE_LSB)
  {
    for(int i = 0;i < job->nonce_len;i++)
    { // bit i of the counter goes to the i-th byte counting from the end
      int idx = rel + job->nonce_len - 1 - i;
      u08_t bit = (i < 64) ? (u08_t)((counter >> i) & 1ul) : 0;
      word_set_byte(tail,idx,(u08_t)((word_get_byte(tail,idx) & 0xFE) | bit));
    }
  }
  else
  {
    for(int i = job->nonce_len - 1;i >= 0;i--)
    { // base 64, least significant digit at the end
      word_set_byte(tail,rel + i,(u08_t)nonce_charset[counter & 63ul]);
      counter >>= 6;
    }
  }
}

__attribute__((unused))
static void fix_crc(const job_t *job,u32_t *tail)
{ // PNG: recompute the CRC of the tEXt chunk (full recomputation of the nonce part)
  if(!job->has_crc)
    return;
  int rel = job->nonce_offset - job->tail_start;
  u32_t crc = job->crc_base;
  for(int i = 0;i < job->nonce_len;i++)
    crc = png_crc_table[(crc ^ (u32_t)word_get_byte(tail,rel + i)) & 0xFFu] ^ (crc >> 8);
  crc ^= 0xFFFFFFFFu;
  int c = job->crc_offset - job->tail_start;
  for(int i = 0;i < 4;i++)
    word_set_byte(tail,c + i,(u08_t)(crc >> (24 - 8 * i)));
}


//
// write the modified file and print its SHA1 (computed from scratch)
//

static int write_job_file(const job_t *job,const char *file_name)
{
  FILE *fp = fopen(file_name,"wb");
  if(fp == NULL || fwrite((const void *)job->msg,(size_t)1,(size_t)job->file_size,fp) != (size_t)job->file_size || fclose(fp) != 0)
  {
    fprintf(stderr,"write_job_file: unable to write %s\n",file_name);
    return -1;
  }
  return 0;
}

static void sha1_hex(const job_t *job,char *hex)
{
  u32_t h[5];
  sha1_of_message(job->msg,job->msg_size,h);
  for(int i = 0;i < 5;i++)
    sprintf(&hex[8 * i],"%08x",h[i]);
}


//
// lanes: independent search states (one per SIMD lane, thread, ...)
//
// each lane has its own copy of the tail chunks and its own counter; lane_advance() adds step to the
// counter and updates only the bytes that change (and the PNG CRC, when needed)
//

typedef struct
{
  u32_t tail[16 * MAX_TAIL_CHUNKS]; // the tail chunks of this lane (32-bit words, ready for SHA1)
  int digit[NONCE_CHARS];           // base 64 digits of the counter (text based nonces)
  u64_t counter;                    // current counter value
  u32_t crc_prefix;                 // PNG only: CRC state up to (but not including) the last nonce character
}
lane_t;

static void lane_update_crc_prefix(const job_t *job,lane_t *lane)
{
  int rel = job->nonce_offset - job->tail_start;
  u32_t crc = job->crc_base;
  for(int i = 0;i < job->nonce_len - 1;i++)
    crc = png_crc_table[(crc ^ (u32_t)word_get_byte(lane->tail,rel + i)) & 0xFFu] ^ (crc >> 8);
  lane->crc_prefix = crc;
}

static void lane_write_crc(const job_t *job,lane_t *lane)
{ // only one table lookup: the CRC state before the last character is cached
  int last = job->nonce_offset - job->tail_start + job->nonce_len - 1;
  int c = job->crc_offset - job->tail_start;
  u32_t crc = png_crc_table[(lane->crc_prefix ^ (u32_t)word_get_byte(lane->tail,last)) & 0xFFu] ^ (lane->crc_prefix >> 8);
  crc ^= 0xFFFFFFFFu;
  word_set_byte(lane->tail,c + 0,(u08_t)(crc >> 24));
  word_set_byte(lane->tail,c + 1,(u08_t)(crc >> 16));
  word_set_byte(lane->tail,c + 2,(u08_t)(crc >> 8));
  word_set_byte(lane->tail,c + 3,(u08_t)(crc >> 0));
}

__attribute__((unused))
static void lane_init(const job_t *job,lane_t *lane,u64_t counter)
{
  load_tail(job,lane->tail);
  set_nonce(job,lane->tail,counter);
  lane->counter = counter;
  for(int i = job->nonce_len - 1,s = 0;i >= 0 && job->nonce_kind == NONCE_CHARSET;i--,s += 6)
    lane->digit[i] = (s < 64) ? (int)((counter >> s) & 63ul) : 0;
  if(job->has_crc)
  {
    lane_update_crc_prefix(job,lane);
    lane_write_crc(job,lane);
  }
}

__attribute__((unused))
static void lane_advance(const job_t *job,lane_t *lane,u64_t step)
{
  int rel = job->nonce_offset - job->tail_start;
  if(job->nonce_kind == NONCE_LSB)
  { // flip only the bits that change
    int rel_end = rel + job->nonce_len - 1;
    u64_t diff = lane->counter ^ (lane->counter + step);
    while(diff != 0ul)
    {
      int b = __builtin_ctzl(diff);
      diff &= diff - 1ul;
      if(b < job->nonce_len)
        ((u08_t *)lane->tail)[(rel_end - b) ^ 3] ^= 1u;
    }
  }
  else
  { // base 64 addition, starting at the last character
    u64_t carry = step;
    int prefix_changed = 0;
    for(int i = job->nonce_len - 1;i >= 0 && carry != 0ul;i--)
    {
      u64_t v = (u64_t)lane->digit[i] + carry;
      lane->digit[i] = (int)(v & 63ul);
      carry = v >> 6;
      word_set_byte(lane->tail,rel + i,(u08_t)nonce_charset[lane->digit[i]]);
      if(i < job->nonce_len - 1)
        prefix_changed = 1;
    }
    if(job->has_crc)
    {
      if(prefix_changed)
        lane_update_crc_prefix(job,lane);
      lane_write_crc(job,lane);
    }
  }
  lane->counter += step;
}

__attribute__((unused))
static int varying_words(const job_t *job,int *words)
{ // indices of the tail words that can differ between lanes (nonce and CRC bytes)
  int n = 0;
  int rel = job->nonce_offset - job->tail_start;
  for(int w = rel / 4;w <= (rel + job->nonce_len - 1) / 4;w++)
    words[n++] = w;
  if(job->has_crc)
  {
    int c = job->crc_offset - job->tail_start;
    for(int w = c / 4;w <= (c + 3) / 4;w++)
      if(w != words[n - 1])
        words[n++] = w;
  }
  return n;
}


//
// command line options, timing, and the final report (common to all programs)
//

typedef struct
{
  double max_seconds;  // benchmark time (or a huge value)
  int benchmark;       // 1 if -t was given
  int zero_bits;       // number of zero bits required
  u32_t mask;          // mask applied to the last word of the hash
  u64_t start;         // initial counter value
  const char *input;   // input file name
  const char *output;  // output file name
}
options_t;

typedef struct
{
  u64_t attempts;                   // number of files tested
  u64_t solutions;                  // number of solutions found
  double seconds;                   // elapsed time
  u64_t counter;                    // counter of the first solution
  u32_t tail[16 * MAX_TAIL_CHUNKS]; // tail chunks of the first solution
}
result_t;

__attribute__((unused))
static double now_seconds(void)
{
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC,&t);
  return (double)t.tv_sec + 1.0e-9 * (double)t.tv_nsec;
}

__attribute__((unused))
static int parse_options(int argc,char **argv,options_t *o)
{
  int opt;
  o->max_seconds = 1.0e30;
  o->zero_bits = 32;
  o->start = 0ul;
  while((opt = getopt(argc,argv,"t:z:s:")) != -1)
    switch(opt)
    {
      case 't': o->max_seconds = atof(optarg); break;
      case 'z': o->zero_bits = atoi(optarg); break;
      case 's': o->start = strtoul(optarg,NULL,0); break;
      default: o->zero_bits = -1; break;
    }
  if(argc - optind != 2 || o->zero_bits < 1 || o->zero_bits > 32 || o->max_seconds <= 0.0)
  {
    fprintf(stderr,"usage: %s [-t seconds] [-z zero_bits] [-s start] input_file output_file\n",argv[0]);
    return -1;
  }
  o->benchmark = (o->max_seconds < 1.0e29);
  o->mask = (o->zero_bits == 32) ? 0xFFFFFFFFu : (1u << o->zero_bits) - 1u;
  o->input = argv[optind];
  o->output = argv[optind + 1];
  return 0;
}

__attribute__((unused))
static void print_search_start(const options_t *o)
{
  printf("searching for %d zero bits%s ...\n",o->zero_bits,o->benchmark ? " (benchmark mode)" : "");
  fflush(stdout);
}

__attribute__((unused))
static int report_and_write(job_t *job,const result_t *r,const options_t *o)
{ // returns the program exit status
  double aps = (double)r->attempts / r->seconds;
  printf("attempts ......... %lu in %.3f s\n",r->attempts,r->seconds);
  printf("attempts/s ....... %.0f (%.3e per minute)\n",aps,60.0 * aps);
  printf("chunk updates/s .. %.0f (%.3e per minute)\n",aps * job->n_tail,60.0 * aps * job->n_tail);
  printf("solutions ........ %lu\n",r->solutions);
  if(r->solutions == 0u)
  {
    printf("no solution found, output file not written\n");
    return 2;
  }
  store_tail(job,r->tail);
  char hex[41];
  sha1_hex(job,hex);
  printf("counter .......... %lu\n",r->counter);
  printf("SHA1 ............. %s\n",hex);
  if(write_job_file(job,o->output) != 0)
    return 1;
  printf("written to ....... %s\n",o->output);
  return 0;
}

#endif

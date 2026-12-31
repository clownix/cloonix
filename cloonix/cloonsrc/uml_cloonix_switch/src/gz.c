/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The gzip format, RFC 1952, and what it holds, RFC 1951. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gz.h"

#define IN_SZ (1 << 18)
#define OUT_SZ (1 << 18)
#define WINDOW 32768
/* one match, and what is written past it by eights */
#define SLACK (258 + 16)

#define LIT_BITS 11
#define DIST_BITS 9
#define LIT_SZ 4096
#define DIST_SZ 1024

/* A code: its value << 16 | what it is | its extra bits << 8 | its length */
#define IS_LIT 0x8000
#define IS_END 0x4000
#define IS_SUB 0x2000
#define IS_BAD 0x1000
#define EXTRA(e) (((e) >> 8) & 15)
#define LEN(e) ((e) & 255)

enum { gz_member, gz_block, gz_stored, gz_codes, gz_trailer, gz_plain, gz_end };

struct t_gz
{
  int fd, state, last, eof;
  char *said;
  uint64_t bits;
  /* bits held; bytes of zero given after the end of the file */
  int nb, over;
  uint32_t left, crc;
  uint64_t size;
  int in_pos, in_len;
  int out_rd, out_wr, out_crc;
  /* of this member, how far back a match can go */
  int hist;
  uint32_t lit[LIT_SZ], dist[DIST_SZ];
  uint8_t in[IN_SZ + 8], out[WINDOW + OUT_SZ + SLACK];
};

static uint32_t g_crc[8][256];

static void crc_init(void)
{
  uint32_t i, j, c;
  for (i = 0; i < 256; i++)
    {
    for (c = i, j = 0; j < 8; j++)
      c = (c & 1) ? (c >> 1) ^ 0xEDB88320 : c >> 1;
    g_crc[0][i] = c;
    }
  for (i = 0; i < 256; i++)
    for (j = 1; j < 8; j++)
      g_crc[j][i] = (g_crc[j-1][i] >> 8) ^ g_crc[0][g_crc[j-1][i] & 255];
}

static uint32_t crc_of(uint32_t crc, uint8_t *p, int len)
{
  uint64_t v;
  crc = ~crc;
  for (; len >= 8; len -= 8, p += 8)
    {
    memcpy(&v, p, 8);
    v ^= crc;
    crc = g_crc[7][v & 255] ^ g_crc[6][(v >> 8) & 255] ^
          g_crc[5][(v >> 16) & 255] ^ g_crc[4][(v >> 24) & 255] ^
          g_crc[3][(v >> 32) & 255] ^ g_crc[2][(v >> 40) & 255] ^
          g_crc[1][(v >> 48) & 255] ^ g_crc[0][v >> 56];
    }
  while (len--)
    crc = (crc >> 8) ^ g_crc[0][(crc ^ *p++) & 255];
  return ~crc;
}

static int damaged(t_gz *g, char *said)
{
  if (!g->said)
    g->said = said;
  return -1;
}

/* More of the file, after what is not used yet. */
static void in_more(t_gz *g)
{
  int len;
  memmove(g->in, g->in + g->in_pos, g->in_len - g->in_pos);
  g->in_len -= g->in_pos;
  g->in_pos = 0;
  while ((!g->eof) && (g->in_len < IN_SZ))
    {
    len = read(g->fd, g->in + g->in_len, IN_SZ - g->in_len);
    if (len > 0)
      g->in_len += len;
    else if ((len == 0) || (errno != EINTR))
      {
      g->eof = 1;
      if (len)
        damaged(g, strerror(errno));
      }
    }
}

/* 56 bits at least, zeros after the end of the file. */
static inline void refill(t_gz *g)
{
  uint64_t v;
  if (g->in_len - g->in_pos < 8)
    {
    if (!g->eof)
      in_more(g);
    if (g->in_len - g->in_pos < 8)
      {
      while (g->nb < 56)
        {
        if (g->in_pos < g->in_len)
          g->bits |= (uint64_t) g->in[g->in_pos++] << g->nb;
        else
          g->over += 1;
        g->nb += 8;
        }
      return;
      }
    }
  memcpy(&v, g->in + g->in_pos, 8);
  g->bits |= v << g->nb;
  g->in_pos += (63 - g->nb) >> 3;
  g->nb |= 56;
}

static inline uint32_t take(t_gz *g, int n)
{
  uint32_t v = g->bits & ((1ull << n) - 1);
  g->bits >>= n;
  g->nb -= n;
  return v;
}

/* used past the end of the file */
static int is_short(t_gz *g)
{
  return g->over && (g->nb < 8 * g->over);
}

/* The codes of n symbols from their lengths; val[i] what symbol i means. */
static int codes_make(uint32_t *tab, int size, int root, uint8_t *lens,
                      uint32_t *val, int n)
{
  int count[16] = {0}, at[16], sorted[320];
  int i, j, len, max = 0, left = 1, code = 0, rev, used, sub = 0, sub_bits = 0;
  int prefix = -1, room;
  uint32_t e;
  for (i = 0; i < n; i++)
    count[lens[i]] += 1;
  for (at[1] = 0, len = 1; len < 16; len++)
    {
    left = 2 * left - count[len];
    if (left < 0)
      return -1;
    if (count[len])
      max = len;
    if (len < 15)
      at[len + 1] = at[len] + count[len];
    }
  /* a code not complete: only one alone, or none */
  if (left && (max > 1))
    return -1;
  for (i = 0; i < n; i++)
    if (lens[i])
      sorted[at[lens[i]]++] = i;
  for (i = 0; i < (1 << root); i++)
    tab[i] = IS_BAD | 1;
  used = 1 << root;
  for (i = 0; i < n - count[0]; i++, code++)
    {
    len = lens[sorted[i]];
    if (i)
      code <<= len - lens[sorted[i - 1]];
    for (rev = 0, j = 0; j < len; j++)
      rev |= ((code >> j) & 1) << (len - 1 - j);
    e = val[sorted[i]] | len;
    if (len <= root)
      for (j = rev; j < (1 << root); j += 1 << len)
        tab[j] = e;
    else
      {
      if ((rev & ((1 << root) - 1)) != prefix)
        {
        prefix = rev & ((1 << root) - 1);
        sub_bits = len - root;
        for (room = 1 << sub_bits; sub_bits + root < max; sub_bits++)
          {
          room -= count[sub_bits + root];
          if (room <= 0)
            break;
          room <<= 1;
          }
        sub = used;
        used += 1 << sub_bits;
        if (used > size)
          return -1;
        tab[prefix] = ((uint32_t) sub << 16) | IS_SUB | (sub_bits << 8);
        }
      for (j = rev >> root; j < (1 << sub_bits); j += 1 << (len - root))
        tab[sub + j] = e;
      }
    count[len] -= 1;
    }
  return 0;
}

static int lit_make(t_gz *g, uint8_t *lens, int n)
{
  uint32_t val[288];
  int i, k, base = 3;
  for (i = 0; i < 256; i++)
    val[i] = ((uint32_t) i << 16) | IS_LIT;
  val[256] = IS_END;
  for (i = 257; i < 285; i++)
    {
    k = (i < 265) ? 0 : (i - 261) / 4;
    val[i] = ((uint32_t) base << 16) | (k << 8);
    base += 1 << k;
    }
  val[285] = 258u << 16;
  val[286] = val[287] = IS_BAD;
  return codes_make(g->lit, LIT_SZ, LIT_BITS, lens, val, n);
}

static int dist_make(t_gz *g, uint8_t *lens, int n)
{
  uint32_t val[32];
  int i, k, base = 1;
  for (i = 0; i < 30; i++)
    {
    k = (i < 4) ? 0 : (i - 2) / 2;
    val[i] = ((uint32_t) base << 16) | (k << 8);
    base += 1 << k;
    }
  val[30] = val[31] = IS_BAD;
  return codes_make(g->dist, DIST_SZ, DIST_BITS, lens, val, n);
}

static int fixed_codes(t_gz *g)
{
  uint8_t lens[288];
  int i;
  for (i = 0; i < 288; i++)
    lens[i] = (i < 144) ? 8 : (i < 256) ? 9 : (i < 280) ? 7 : 8;
  if (lit_make(g, lens, 288))
    return -1;
  memset(lens, 5, 32);
  return dist_make(g, lens, 32);
}

static int own_codes(t_gz *g)
{
  static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4,
                                    12, 3, 13, 2, 14, 1, 15};
  uint8_t lens[320] = {0}, was;
  uint32_t val[19], e;
  int nlit, ndist, ncode, i, n, again;
  refill(g);
  nlit = take(g, 5) + 257;
  ndist = take(g, 5) + 1;
  ncode = take(g, 4) + 4;
  if ((nlit > 286) || (ndist > 30))
    return -1;
  for (i = 0; i < ncode; i++)
    {
    refill(g);
    lens[order[i]] = take(g, 3);
    }
  for (i = 0; i < 19; i++)
    val[i] = (uint32_t) i << 16;
  /* g->dist is free until the end */
  if (codes_make(g->dist, DIST_SZ, 7, lens, val, 19))
    return -1;
  memset(lens, 0, sizeof(lens));
  for (n = 0; n < nlit + ndist; )
    {
    refill(g);
    e = g->dist[g->bits & 127];
    if ((e & IS_BAD) || is_short(g))
      return -1;
    take(g, LEN(e));
    e >>= 16;
    if (e < 16)
      {
      lens[n++] = e;
      continue;
      }
    was = 0;
    if (e == 16)
      {
      if (n == 0)
        return -1;
      was = lens[n - 1];
      again = 3 + take(g, 2);
      }
    else
      again = (e == 17) ? 3 + take(g, 3) : 11 + take(g, 7);
    if (n + again > nlit + ndist)
      return -1;
    memset(lens + n, was, again);
    n += again;
    }
  if ((!lens[256]) || lit_make(g, lens, nlit))
    return -1;
  return dist_make(g, lens + nlit, ndist);
}

/* The codes of a block, until its end or no more room. */
static int codes_run(t_gz *g)
{
  uint32_t e;
  uint8_t *to, *from;
  int len, dist, i;
  while (g->out_wr < WINDOW + OUT_SZ)
    {
    refill(g);
    e = g->lit[g->bits & ((1 << LIT_BITS) - 1)];
    if (e & IS_SUB)
      e = g->lit[(e >> 16) + ((g->bits >> LIT_BITS) & ((1 << EXTRA(e)) - 1))];
    /* three of 15 bits at most in the 56 */
    for (i = 0; (e & IS_LIT) && (i < 2); i++)
      {
      take(g, LEN(e));
      g->out[g->out_wr++] = e >> 16;
      e = g->lit[g->bits & ((1 << LIT_BITS) - 1)];
      if (e & IS_SUB)
        e = g->lit[(e >> 16) +
                   ((g->bits >> LIT_BITS) & ((1 << EXTRA(e)) - 1))];
      }
    take(g, LEN(e));
    if (g->over && is_short(g))
      return damaged(g, "it ends too early");
    if (e & IS_LIT)
      {
      g->out[g->out_wr++] = e >> 16;
      continue;
      }
    if (e & IS_END)
      {
      g->state = g->last ? gz_trailer : gz_block;
      return 0;
      }
    if (e & IS_BAD)
      return damaged(g, "damaged, a code that is none");
    len = (e >> 16) + take(g, EXTRA(e));
    refill(g);
    e = g->dist[g->bits & ((1 << DIST_BITS) - 1)];
    if (e & IS_SUB)
      e = g->dist[(e >> 16) + ((g->bits >> DIST_BITS) & ((1 << EXTRA(e)) - 1))];
    if (e & IS_BAD)
      return damaged(g, "damaged, a distance that is none");
    take(g, LEN(e));
    dist = (e >> 16) + take(g, EXTRA(e));
    if (dist > g->out_wr - g->hist)
      return damaged(g, "damaged, a distance before its start");
    to = g->out + g->out_wr;
    from = to - dist;
    g->out_wr += len;
    if (dist >= 8)
      for (; len > 0; len -= 8, to += 8, from += 8)
        memcpy(to, from, 8);
    else
      while (len--)
        *to++ = *from++;
    }
  return 0;
}

static int byte_of(t_gz *g)
{
  int v;
  refill(g);
  v = take(g, 8);
  return is_short(g) ? -1 : v;
}

static uint32_t word_of(t_gz *g)
{
  uint32_t v;
  refill(g);
  v = take(g, 16);
  return v | (take(g, 16) << 16);
}

static int member_start(t_gz *g, int first)
{
  int flags, i, n, c;
  while (g->in_len - g->in_pos < 2 && !g->eof)
    in_more(g);
  if (first && ((g->in_len < 2) || (g->in[0] != 0x1f) || (g->in[1] != 0x8b)))
    {
    g->state = gz_plain;
    return 0;
    }
  g->state = gz_end;
  /* zeros, or anything else, after the last member */
  if ((byte_of(g) != 0x1f) || (byte_of(g) != 0x8b) || (byte_of(g) != 8))
    return first ? damaged(g, "a gzip of an unknown kind") : 0;
  flags = byte_of(g);
  for (i = 0; i < 6; i++)
    byte_of(g);
  if (flags & 4)
    for (n = byte_of(g), n |= byte_of(g) << 8; (n > 0) && !is_short(g); n--)
      byte_of(g);
  for (i = 8; i <= 16; i <<= 1)
    if (flags & i)
      while (((c = byte_of(g)) != 0) && (c != -1));
  for (i = 0; (flags & 2) && (i < 2); i++)
    byte_of(g);
  if (is_short(g))
    return damaged(g, "it ends too early");
  g->state = gz_block;
  g->last = 0;
  g->crc = 0;
  g->size = 0;
  g->hist = g->out_crc = g->out_wr;
  return 0;
}

static int block_start(t_gz *g)
{
  int kind;
  refill(g);
  g->last = take(g, 1);
  kind = take(g, 2);
  if (kind == 0)
    {
    take(g, g->nb & 7);
    refill(g);
    g->left = take(g, 16);
    if ((g->left ^ 0xffff) != take(g, 16))
      return damaged(g, "damaged, a block of a wrong length");
    g->state = gz_stored;
    }
  else if ((kind == 3) || ((kind == 1) ? fixed_codes(g) : own_codes(g)))
    return damaged(g, "damaged, the codes of a block");
  else
    g->state = gz_codes;
  return is_short(g) ? damaged(g, "it ends too early") : 0;
}

static int stored_run(t_gz *g)
{
  int len;
  while (g->left && (g->nb >= 8) && (g->out_wr < WINDOW + OUT_SZ))
    {
    g->out[g->out_wr++] = take(g, 8);
    g->left -= 1;
    }
  if (is_short(g))
    return damaged(g, "it ends too early");
  if (g->nb == 0)
    g->bits = 0;
  while (g->left && (g->out_wr < WINDOW + OUT_SZ))
    {
    if ((g->in_pos == g->in_len) && !g->eof)
      in_more(g);
    len = g->in_len - g->in_pos;
    if (len == 0)
      return damaged(g, "it ends too early");
    if (len > (int) g->left)
      len = g->left;
    if (len > WINDOW + OUT_SZ - g->out_wr)
      len = WINDOW + OUT_SZ - g->out_wr;
    memcpy(g->out + g->out_wr, g->in + g->in_pos, len);
    g->in_pos += len;
    g->out_wr += len;
    g->left -= len;
    }
  if (!g->left)
    g->state = g->last ? gz_trailer : gz_block;
  return 0;
}

static void sum_up(t_gz *g)
{
  g->crc = crc_of(g->crc, g->out + g->out_crc, g->out_wr - g->out_crc);
  g->size += g->out_wr - g->out_crc;
  g->out_crc = g->out_wr;
}

static int trailer(t_gz *g)
{
  uint32_t crc, size;
  sum_up(g);
  take(g, g->nb & 7);
  crc = word_of(g);
  size = word_of(g);
  if (is_short(g))
    return damaged(g, "it ends too early");
  if ((crc != g->crc) || (size != (uint32_t) g->size))
    return damaged(g, "damaged, its sum is wrong");
  return member_start(g, 0);
}

/* The window stays, the rest was read. */
static int more(t_gz *g)
{
  int move = g->out_wr - WINDOW, result = 0;
  if (move > 0)
    {
    memmove(g->out, g->out + move, WINDOW);
    g->out_wr = g->out_rd = g->out_crc = WINDOW;
    g->hist = (g->hist > move) ? g->hist - move : 0;
    }
  while ((!result) && (g->out_wr < WINDOW + OUT_SZ) && (g->state != gz_end))
    {
    if (g->state == gz_block)
      result = block_start(g);
    else if (g->state == gz_stored)
      result = stored_run(g);
    else if (g->state == gz_codes)
      result = codes_run(g);
    else
      result = trailer(g);
    }
  if (!result)
    sum_up(g);
  return result;
}

t_gz *gz_open(char *path)
{
  t_gz *g = (t_gz *) calloc(1, sizeof(t_gz));
  if (!g)
    return NULL;
  g->fd = open(path, O_RDONLY | O_CLOEXEC);
  if (g->fd < 0)
    {
    free(g);
    return NULL;
    }
  if (!g_crc[0][1])
    crc_init();
  member_start(g, 1);
  return g;
}

int gz_read(t_gz *g, void *buf, int len)
{
  int n;
  if (g->said)
    return -1;
  if (g->state == gz_plain)
    {
    if (g->in_pos == g->in_len)
      in_more(g);
    n = g->in_len - g->in_pos;
    n = (n < len) ? n : len;
    memcpy(buf, g->in + g->in_pos, n);
    g->in_pos += n;
    return g->said ? -1 : n;
    }
  if ((g->out_rd == g->out_wr) && more(g))
    return -1;
  n = g->out_wr - g->out_rd;
  n = (n < len) ? n : len;
  memcpy(buf, g->out + g->out_rd, n);
  g->out_rd += n;
  return n;
}

char *gz_said(t_gz *g)
{
  return g->said ? g->said : "nothing wrong";
}

void gz_close(t_gz *g)
{
  close(g->fd);
  free(g);
}

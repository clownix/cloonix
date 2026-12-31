/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What a compressed cluster of a qcow2 holds, the deflate of RFC 1951. */
#include <string.h>
#include <endian.h>
#include "kvm.h"

#define FAST 11
#define LONGEST 15

typedef struct t_bits {
  const uint8_t *p, *end;
  uint64_t hold;
  int nb;
} t_bits;

typedef struct t_code {
  uint16_t fast[1 << FAST];            /* the length << 9 | the symbol */
  uint16_t count[LONGEST + 1];
  uint16_t sym[288];
} t_code;

/* 56 bits at least but at the end; those of hold over nb come again */
static void fill(t_bits *b)
{
  uint64_t v;
  if (b->end - b->p >= 8)
    {
    memcpy(&v, b->p, 8);
    b->hold |= le64toh(v) << b->nb;
    b->p += (63 - b->nb) >> 3;
    b->nb |= 56;
    return;
    }
  while ((b->nb <= 56) && (b->p < b->end))
    {
    b->hold |= (uint64_t) *(b->p++) << b->nb;
    b->nb += 8;
    }
}

/* n bits, 16 at most; -1 past the end */
static int take(t_bits *b, int n)
{
  int v;
  if (b->nb < n)
    fill(b);
  if (b->nb < n)
    return -1;
  v = b->hold & ((1U << n) - 1);
  b->hold >>= n;
  b->nb -= n;
  return v;
}

/* the code whose lengths are len, -1 when there are too many of them */
static int code_make(t_code *c, const uint8_t *len, int nb)
{
  uint16_t at[LONGEST + 2];
  int i, k, l, code = 0, left = 1;
  memset(c, 0, sizeof(*c));
  for (i = 0; i < nb; i++)
    c->count[len[i]]++;
  c->count[0] = 0;
  at[1] = 0;
  for (l = 1; l <= LONGEST; l++)
    {
    left = (left << 1) - c->count[l];
    if (left < 0)
      return -1;
    at[l + 1] = at[l] + c->count[l];
    }
  for (i = 0; i < nb; i++)
    if (len[i])
      c->sym[at[len[i]]++] = i;
  /* the short ones by their bits, which come the last first */
  for (l = 1, k = 0; l <= FAST; l++, code <<= 1)
    for (i = 0; i < c->count[l]; i++, code++, k++)
      {
      int j, rev = 0;
      for (j = 0; j < l; j++)
        rev |= ((code >> j) & 1) << (l - 1 - j);
      for (; rev < (1 << FAST); rev += 1 << l)
        c->fast[rev] = (l << 9) | c->sym[k];
      }
  return 0;
}

static int symbol(t_bits *b, t_code *c)
{
  int l, code = 0, first = 0, index = 0, e;
  if (b->nb < LONGEST)
    fill(b);
  e = c->fast[b->hold & ((1 << FAST) - 1)];
  l = e >> 9;
  if (l && (l <= b->nb))
    {
    b->hold >>= l;
    b->nb -= l;
    return e & 511;
    }
  for (l = 1; (l <= LONGEST) && (l <= b->nb); l++)
    {
    code |= (b->hold >> (l - 1)) & 1;
    if (code - c->count[l] < first)
      {
      b->hold >>= l;
      b->nb -= l;
      return c->sym[index + code - first];
      }
    index += c->count[l];
    first = (first + c->count[l]) << 1;
    code <<= 1;
    }
  return -1;
}

/* the two codes at the head of a block, -1 when they are not */
static int codes_read(t_bits *b, t_code *lit, t_code *dist)
{
  static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4,
                                     12, 3, 13, 2, 14, 1, 15 };
  uint8_t len[320];
  int nl = take(b, 5), nd = take(b, 5), nc = take(b, 4), i, s, n, was;
  if (nc < 0)
    return -1;
  nl += 257;
  nd += 1;
  memset(len, 0, sizeof(len));
  for (i = 0; i < nc + 4; i++)
    {
    s = take(b, 3);
    if (s < 0)
      return -1;
    len[order[i]] = s;
    }
  if ((nl > 286) || code_make(lit, len, 19))
    return -1;
  for (i = 0; i < nl + nd; )
    {
    s = symbol(b, lit);
    if (s < 0)
      return -1;
    if (s < 16)
      {
      len[i++] = s;
      continue;
      }
    was = 0;
    if (s == 16)
      {
      if (!i)
        return -1;
      was = len[i - 1];
      }
    n = (s == 16) ? take(b, 2) : (s == 17) ? take(b, 3) : take(b, 7);
    n += (s == 18) ? 11 : 3;
    if ((n < 3) || (i + n > nl + nd))
      return -1;
    while (n--)
      len[i++] = was;
    }
  return code_make(dist, len + nl, nd) || code_make(lit, len, nl);
}

static void codes_fixed(t_code *lit, t_code *dist)
{
  uint8_t len[288];
  memset(len, 8, 144);
  memset(len + 144, 9, 112);
  memset(len + 256, 7, 24);
  memset(len + 280, 8, 8);
  code_make(lit, len, 288);
  memset(len, 5, 30);
  code_make(dist, len, 30);
}

int inflated(const uint8_t *in, uint32_t in_len, uint8_t *out, uint32_t len)
{
  static const uint16_t base_l[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17,
    19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
  static const uint8_t more_l[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2,
    2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
  static const uint16_t base_d[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49,
    65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
    8193, 12289, 16385, 24577 };
  t_bits b = { in, in + in_len, 0, 0 };
  t_code lit, dist;
  uint32_t at = 0, n, back, i;
  int s, x, last = 0;
  while ((!last) && (at < len))
    {
    last = take(&b, 1);
    s = take(&b, 2);
    if (s < 0)
      return -1;
    if (s == 0)
      {
      /* as it is, from the next byte: its length, and that length inverted */
      take(&b, b.nb & 7);
      n = take(&b, 16);
      s = take(&b, 16);
      if ((s < 0) || (n != ((uint32_t) s ^ 0xFFFF)))
        return -1;
      for (; n && (at < len); n--)
        {
        s = take(&b, 8);
        if (s < 0)
          return -1;
        out[at++] = s;
        }
      continue;
      }
    if (s == 1)
      codes_fixed(&lit, &dist);
    else if ((s == 3) || codes_read(&b, &lit, &dist))
      return -1;
    while (at < len)
      {
      s = symbol(&b, &lit);
      if ((s < 0) || (s > 285))
        return -1;
      if (s < 256)
        {
        out[at++] = s;
        continue;
        }
      if (s == 256)
        break;
      x = take(&b, more_l[s - 257]);
      n = base_l[s - 257] + x;
      s = symbol(&b, &dist);
      if ((x < 0) || (s < 0) || (s > 29))
        return -1;
      x = take(&b, (s < 2) ? 0 : (s >> 1) - 1);
      back = base_d[s] + x;
      if ((x < 0) || (back > at))
        return -1;
      /* by words when there is room over its end */
      if ((back >= 8) && (at + n + 8 <= len))
        {
        for (i = 0; i < n; i += 8)
          memcpy(out + at + i, out + at + i - back, 8);
        at += n;
        n = 0;
        }
      for (; n && (at < len); n--, at++)
        out[at] = out[at - back];
      }
    }
  return (at == len) ? 0 : -1;
}

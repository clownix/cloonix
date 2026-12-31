/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "net_bytes.h"

/* two words of 64 bits, sse2 on a pc */
typedef uint64_t t_pair __attribute__((vector_size(16)));

uint64_t sum_add(uint64_t s, const void *data, int len)
{
  const t_pair low = { 0xffffffff, 0xffffffff };
  const uint8_t *p = (const uint8_t *) data;
  t_pair x, y, a = { 0, 0 };
  uint32_t d;
  uint16_t w;
  for (; len >= 32; len -= 32, p += 32)
    {
    memcpy(&x, p, 16);
    memcpy(&y, p + 16, 16);
    a += (x & low) + (y & low) + (x >> 32) + (y >> 32);
    }
  s += a[0] + a[1];
  for (; len >= 4; len -= 4, p += 4)
    {
    memcpy(&d, p, 4);
    s += d;
    }
  if (len >= 2)
    {
    memcpy(&w, p, 2);
    s += w;
    p += 2;
    len -= 2;
    }
  if (len)
    {
    w = 0;
    memcpy(&w, p, 1);
    s += w;
    }
  return s;
}

uint16_t sum_fold(uint64_t s)
{
  while (s >> 16)
    s = (s & 0xffff) + (s >> 16);
  return (uint16_t) s;
}

uint16_t sum_end(uint64_t s, const void *p, int len)
{
  return (uint16_t) ~sum_fold(sum_add(s, p, len));
}

void sum_fix(uint8_t *p, uint16_t old, uint16_t is)
{
  put16(p, (uint16_t) ~sum_fold((uint64_t) (uint16_t) ~get16(p) +
                                (uint16_t) ~old + is));
}

void tcp_set16(uint8_t *th, int at, uint16_t v)
{
  uint16_t old = get16(th + at);
  put16(th + at, v);
  /* an odd place in the header sums its bytes the other way */
  if (at & 1)
    sum_fix(th + 16, __builtin_bswap16(old), __builtin_bswap16(v));
  else
    sum_fix(th + 16, old, v);
}

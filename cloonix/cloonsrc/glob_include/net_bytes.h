/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef NET_BYTES_H
#define NET_BYTES_H
#include <stdint.h>
#include <string.h>
/* The fields of the network, the high byte first. */
static inline uint16_t get16(const uint8_t *p)
{
  return (uint16_t) ((p[0] << 8) | p[1]);
}

static inline uint32_t get32(const uint8_t *p)
{
  return ((uint32_t) get16(p) << 16) | get16(p + 2);
}

static inline void put16(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t) (v >> 8);
  p[1] = (uint8_t) v;
}

static inline void put32(uint8_t *p, uint32_t v)
{
  put16(p, v >> 16);
  put16(p + 2, v);
}

/* The sums of the rfc 1071, in the order of the memory: s and the words of p,
   not folded, len even but for the last piece of a sum. */
uint64_t sum_add(uint64_t s, const void *p, int len);
uint16_t sum_fold(uint64_t s);
/* the checksum of len bytes, s what is summed before */
uint16_t sum_end(uint64_t s, const void *p, int len);
static inline void sum_put(uint8_t *p, uint16_t v)
{
  memcpy(p, &v, 2);
}

/* rfc 1624: the checksum at p once a word it covers goes from old to is, both
   as get16 reads them */
void sum_fix(uint8_t *p, uint16_t old, uint16_t is);
/* the word at a place of the tcp header th, odd or not, and its checksum */
void tcp_set16(uint8_t *th, int at, uint16_t v);
#endif

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "circle.h"

#define CIRCLE_MASK CIRCLE_MAX
#define HELD_MAX 4096

/* of a direction, in no line of the cache of the other one */
typedef struct t_ring
{
  uint32_t head, tail;
  int nb_held;
  t_pkt *held[HELD_MAX], *ring[CIRCLE_MASK + 1];
} __attribute__((aligned(64))) t_ring;
static t_ring g_ring[2];

void circle_put(int id, t_pkt *pkt)
{
  t_ring *r = &(g_ring[id]);
  if (r->head - r->tail >= CIRCLE_MAX)
    KOUT("ERROR a put on side %d with no room", id);
  r->ring[r->head & CIRCLE_MASK] = pkt;
  r->head += 1;
}

t_pkt *circle_peek(int id)
{
  t_ring *r = &(g_ring[id]);
  return (r->head == r->tail) ? NULL : r->ring[r->tail & CIRCLE_MASK];
}

t_pkt *circle_get(int id)
{
  t_pkt *pkt = circle_peek(id);
  if (pkt)
    g_ring[id].tail += 1;
  return pkt;
}

int circle_hold(int id)
{
  t_ring *r = &(g_ring[id]);
  t_pkt *pkt;
  int i;
  if ((r->nb_held >= HELD_MAX) || !(pkt = circle_get(id)))
    return -1;
  for (i = r->nb_held; (i > 0) && (r->held[i - 1]->usec > pkt->usec); i--)
    r->held[i] = r->held[i - 1];
  r->held[i] = pkt;
  r->nb_held += 1;
  return 0;
}

t_pkt *circle_held_peek(int id)
{
  t_ring *r = &(g_ring[id]);
  return r->nb_held ? r->held[0] : NULL;
}

t_pkt *circle_held_get(int id)
{
  t_ring *r = &(g_ring[id]);
  t_pkt *pkt = circle_held_peek(id);
  if (pkt)
    {
    r->nb_held -= 1;
    memmove(r->held, r->held + 1, r->nb_held * sizeof(t_pkt *));
    }
  return pkt;
}

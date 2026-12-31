/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
#include <linux/virtio_net.h>
/* The frames of an a2b waiting for their due time, each direction its own:
   a ring in the order they came, and those reorder=1 holds aside, sorted by
   their due time. Of the thread of the direction only. nb: the frames of a
   large segment, 1 for a frame. lane: the queue it came by. h: as a tap
   gives it, right before it. */
typedef struct t_pkt
{
  uint64_t usec;
  int len, nb, lane;
  struct virtio_net_hdr h;
  uint8_t pkt[];
} t_pkt;

/* what a direction holds at most, frames */
#define CIRCLE_MAX 65535
void circle_put(int id, t_pkt *pkt);
/* the oldest of the ring, left in it, NULL for none */
t_pkt *circle_peek(int id);
t_pkt *circle_get(int id);
/* the oldest of the ring held aside, -1 none or as many held as may be */
int circle_hold(int id);
t_pkt *circle_held_peek(int id);
t_pkt *circle_held_get(int id);

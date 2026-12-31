/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Some threads a direction (ways.h), a queue of each tap for each, a flow
   always in the same: each reads the tap of its side, writes the other. The
   loop of the process says what they count. A direction with nothing set hands
   the large segments on as they are, its threads side by side; with
   settings one of them reads all its queues: a segment is cut, each frame has
   its fate, and those that leave together are joined. With a delay and
   nothing that tells its frames apart, a segment waits whole. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <malloc.h>
#include <pthread.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "ways.h"
#include "flow_stat.h"
#include "rxtx.h"
#include "circle.h"
#include "sched.h"
#include "replace.h"

char *get_item_name(void);

#define SAID_BEATS 100
/* the memory of what waited, kept for what comes: given back at once, its
   pages are cleared again for each large segment. More than 10 Gbit/s puts
   in a delay of 10 ms */
#define KEPT_BYTES (16 * 1024 * 1024)
/* the frames of a turn, one after the other */
#define ROOM (TAP_BURST * 2048)
static t_tap g_tap[2][LANES_MAX];
static int g_lanes;

static uint64_t get_usec(void)
{
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts))
    KOUT("ERROR a2b %s: clock_gettime: %s", get_item_name(), strerror(errno));
  return ((uint64_t) ts.tv_sec * 1000000) + (ts.tv_nsec / 1000);
}

/* what leaves in a turn: the frames stay until the join is written */
typedef struct t_out
{
  t_join join;
  int nb;
  t_pkt *held[TAP_BURST];
  uint8_t room[TAP_FIRST + ROOM + TAP_BIG_MAX];
  uint8_t cut[JUMBO_FRAME_MAX];
} t_out;
static t_out g_out[2][LANES_MAX];

/* A direction: its settings and what waits in it are of the thread that has
   its lock; the time it was last looked at, the way out of the turn, the queue
   read. owner: the lane that reads them all while something is set, the others
   wait for left, -1 for none. */
typedef struct t_dir
{
  pthread_mutex_t lock;
  pthread_cond_t left;
  uint64_t prev;
  t_out *out;
  int lane, owner;
} __attribute__((aligned(64))) t_dir;
static t_dir g_dir[2] = {
  { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, .owner = -1 },
  { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, .owner = -1 } };

static void out_flush(t_out *out)
{
  int i;
  tap_join_flush(&(out->join));
  for (i = 0; i < out->nb; i++)
    free(out->held[i]);
  out->nb = 0;
}

/* By the queue it came by, whatever the thread: a tap gives back a flow by the
   queue it was last written by, and a flow that changes of queue has its
   frames read by two threads, in no order. */
static void frame_out(int id, t_pkt *pkt)
{
  t_out *out = g_dir[id].out;
  t_tap *tap = &(g_tap[!id][pkt->lane]);
  if (out->join.tap != tap)
    {
    out_flush(out);
    out->join.tap = tap;
    }
  if (pkt->h.gso_type)
    {
    out_flush(out);
    tap_tx_big(out->join.tap, &(pkt->h), pkt->pkt, pkt->len);
    free(pkt);
    return;
    }
  tap_join_tx(&(out->join), &(pkt->h), pkt->pkt, pkt->len);
  out->held[out->nb++] = pkt;
  if (out->nb == TAP_BURST)
    out_flush(out);
}

static void frame_in(int id, struct virtio_net_hdr *h, int len, uint8_t *buf,
                     uint64_t usec)
{
  t_pkt *pkt;
  int nb = h->gso_type ? len / (h->gso_size + 1) + 1 : 1;
  if (!sched_can_enqueue(id, (uint64_t) len, nb, usec))
    return;
  pkt = (t_pkt *) malloc(sizeof(t_pkt) + len);
  if (!pkt)
    KOUT("ERROR a2b %s: out of memory", get_item_name());
  pkt->len = len;
  pkt->nb = nb;
  pkt->lane = g_dir[id].lane;
  pkt->h = *h;
  pkt->usec = sched_release_usec(id, usec);
  memcpy(pkt->pkt, buf, len);
  replace_packet(id, pkt);
  circle_put(id, pkt);
  sched_inc_queue_stored(id, pkt);
  sched_mngt(id, usec, 0, frame_out);
}

/* a large segment on a direction with settings, frame by frame */
static void segment_in(int id, t_tap *tap, struct virtio_net_hdr *h, int len,
                       uint8_t *buf, uint64_t usec)
{
  uint8_t *f = g_dir[id].out->cut;
  t_cut cut;
  int n;
  if (tap_cut_start(&cut, h, buf, len, JUMBO_FRAME_MAX))
    {
    tap_failed(tap, EMSGSIZE);
    return;
    }
  if (!replace_on(id))
    tap_cut_left(&cut);
  while ((n = tap_cut_next(&cut, f)))
    frame_in(id, &(cut.h), n, f, usec);
}

/* nothing set: as it came; buf stays until the end of the turn */
static void straight(t_out *out, struct virtio_net_hdr *h, int len,
                     uint8_t *buf)
{
  if (h->gso_type)
    {
    out_flush(out);
    tap_tx_big(out->join.tap, h, buf, len);
    }
  else
    tap_join_tx(&(out->join), h, buf, len);
}

/* what a queue holds, a turn of it at most */
static void queue_read(int id, int lane, t_out *out, int clean, uint64_t usec)
{
  t_tap *tap = &(g_tap[id][lane]);
  struct virtio_net_hdr h;
  uint8_t *buf;
  int i, len, used;
  for (i = 0, used = 0; (i < TAP_BURST) && (used < ROOM); i++)
    {
    buf = out->room + TAP_FIRST + used;
    len = tap_rx_big(tap, &h, buf, JUMBO_FRAME_MAX);
    if (len == 0)
      break;
    if (clean)
      {
      straight(out, &h, len, buf);
      used += h.gso_type ? 0 : TAP_NEXT(len);
      }
    else if (h.gso_type && ((!sched_whole(id)) || replace_on(id)))
      segment_in(id, tap, &h, len, buf, usec);
    else
      {
      if (replace_on(id))
        tap_csum_finish(&h, buf, len);
      frame_in(id, &h, len, buf, usec);
      }
    }
}

/* the frames due leave; the time of it */
static uint64_t look(int id)
{
  uint64_t usec = get_usec();
  sched_mngt(id, usec, usec - g_dir[id].prev, frame_out);
  g_dir[id].prev = usec;
  return usec;
}

/* A turn of a thread. With nothing set the lock is left at once, what waited
   written before, and it reads its queue; else the first that comes owns the
   direction and reads each queue where poll saw something: one order, and no
   thread waits for another. A setting changes between two turns only
   (ways_lock). */
enum { turn_alone = 0, turn_owner, turn_looks, turn_other };
static int turn(int id, int lane, struct pollfd *pfd)
{
  t_out *out = &(g_out[id][lane]);
  t_dir *dir = &(g_dir[id]);
  uint64_t usec;
  int clean, next;
  flow_step(step_lock);
  pthread_mutex_lock(&(dir->lock));
  flow_step(step_work);
  if ((dir->owner >= 0) && (dir->owner != lane))
    {
    pthread_mutex_unlock(&(dir->lock));
    return turn_other;
    }
  dir->out = out;
  usec = look(id);
  clean = sched_clean(id) && !replace_on(id);
  if (clean)
    {
    out_flush(out);
    if (dir->owner == lane)
      pthread_cond_broadcast(&(dir->left));
    dir->owner = -1;
    pthread_mutex_unlock(&(dir->lock));
    out->join.tap = &(g_tap[!id][lane]);
    queue_read(id, lane, out, 1, usec);
    out_flush(out);
    return turn_alone;
    }
  dir->owner = lane;
  for (dir->lane = 0; dir->lane < g_lanes; dir->lane++)
    if (pfd[dir->lane].revents)
      {
      queue_read(id, dir->lane, out, 0, usec);
      usec = look(id);
      }
  out_flush(out);
  next = sched_ticks(id) ? turn_looks : turn_owner;
  pthread_mutex_unlock(&(dir->lock));
  return next;
}

static void wait_left(t_dir *dir)
{
  pthread_mutex_lock(&(dir->lock));
  while (dir->owner >= 0)
    pthread_cond_wait(&(dir->left), &(dir->lock));
  pthread_mutex_unlock(&(dir->lock));
}

static void *direction(void *arg)
{
  int way = (int) (intptr_t) arg, id = way & 1, lane = way >> 1;
  int i, state = turn_alone;
  t_tap *tap = &(g_tap[id][lane]);
  struct pollfd pfd[LANES_MAX];
  for (i = 0; i < g_lanes; i++)
    pfd[i] = (struct pollfd) { .fd = g_tap[id][i].fd, .events = POLLIN };
  flow_thread(id ? "B2A" : "A2B", lane);
  while (!__atomic_load_n(&(tap->gone), __ATOMIC_ACQUIRE))
    {
    flow_turn();
    if (state == turn_other)
      wait_left(&(g_dir[id]));
    if ((state == turn_owner) || (state == turn_looks))
      poll(pfd, g_lanes, (state == turn_looks) ? 1 : 1000);
    else
      poll(&(pfd[lane]), 1, lane ? -1 : 1000);
    ways_enter(way);
    state = turn(id, lane, pfd);
    ways_leave(way);
    }
  return NULL;
}

static void timeout_said(void *data)
{
  (void) data;
  sched_beat();
  replace_beat();
  clownix_timeout_every(SAID_BEATS, timeout_said, NULL);
}

/* the taps opened, root still there */
void rxtx_tap_open(char *netns, char *tap0, char *tap1)
{
  char who[2 * MAX_NAME_LEN];
  snprintf(who, sizeof(who), "a2b %s", get_item_name());
  g_lanes = ways_lanes();
  tap_open_ways(g_tap[0], g_lanes, netns, tap0, who, TAP_QLEN);
  tap_open_ways(g_tap[1], g_lanes, netns, tap1, who, TAP_QLEN);
}

void rxtx_start(void)
{
  static t_way way[WAYS_NB_MAX];
  int i;
  for (i = 0; i < 2 * g_lanes; i++)
    way[i] = direction;
  g_dir[0].prev = g_dir[1].prev = get_usec();
  mallopt(M_TRIM_THRESHOLD, KEPT_BYTES);
  ways_start(2 * g_lanes, way, "a2b", get_item_name());
  tap_beat_start();
  clownix_timeout_every(SAID_BEATS, timeout_said, NULL);
}

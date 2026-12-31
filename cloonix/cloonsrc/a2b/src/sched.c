/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>

#include "io_clownix.h"
#include "circle.h"
#include "sched.h"
#include "profile.h"

char *get_item_name(void);

#define MAX_ETH_LEN 1518
#define TOTAL_LOSS_VALUE 10000
#define SILENT_MAX_STORED_PKT 30000
#define GE_MAX_STEPS 64

enum { cnt_loss = 0, cnt_queue, cnt_room, cnt_silent, cnt_held, cnt_max };
/* all of a direction, in no line of the cache of the other one */
typedef struct t_side
{
  /* as cnf set them; usec, bytes, bytes/s, tokens in millibytes */
  uint64_t cnf_loss, cnf_delay, cnf_qsize, cnf_bsize, cnf_brate, cnf_silent,
           cnf_jitter, cnf_burst, cnf_frame, cnf_dama;
  int cnf_reorder;
  /* the values in force follow cnf, no profile over them */
  int fresh;
  /* in force: cnf, or the profile where it sets a value */
  uint64_t loss, delay, qsize, bsize, brate;
  int shaped, ge_bad;
  /* part: what a turn too short leaves under a millibyte */
  uint64_t tocken, part;
  uint64_t pkt_stored, byt_stored, byt_most;
  uint64_t ge_next, frame_idx, dama_grant, dama_end, draw;
  /* the frames that wait, looked at by each turn */
  uint64_t waits, looks;
  /* what a thread counts, sched_beat says */
  unsigned long cnt[cnt_max];
} __attribute__((aligned(64))) t_side;
static t_side g_side[2];

static void count(int kind, int id, int nb)
{
  __atomic_add_fetch(&(g_side[id].cnt[kind]), nb, __ATOMIC_RELAXED);
}

/* its own draw: that of the libc has a lock, for both directions */
static uint64_t rand64(int id)
{
  uint64_t x = g_side[id].draw ? g_side[id].draw : 88172645463325252ULL + id;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  g_side[id].draw = x;
  return x;
}

static uint64_t qsize_of(uint64_t brate)
{
  if (brate > 1000000)
    return brate / 4;
  if (brate > 100000)
    return brate / 2;
  return brate;
}

static uint64_t bsize_of(uint64_t brate)
{
  return (brate * 125) + 2000000;
}

static void refresh(int id, uint64_t now)
{
  t_side *s = &(g_side[id]);
  int64_t delay, rate, loss;
  uint64_t frame_bsize;
  int on = profile_on(id);
  if ((!on) && s->fresh)
    return;
  s->fresh = !on;
  profile_now(id, now, &delay, &rate, &loss);
  s->delay = (delay >= 0) ? (uint64_t) delay : s->cnf_delay;
  s->loss = (loss >= 0) ? (uint64_t) loss : s->cnf_loss;
  /* a rate of 0 is a link that carries nothing: no token left either */
  if (rate >= 0)
    {
    s->brate = (uint64_t) rate;
    s->shaped = 1;
    s->qsize = qsize_of((uint64_t) profile_rate_max(id));
    s->bsize = rate ? bsize_of((uint64_t) rate) : 0;
    }
  else
    {
    s->brate = s->cnf_brate;
    s->shaped = (s->cnf_brate != 0);
    s->qsize = s->cnf_qsize;
    s->bsize = s->cnf_bsize;
    }
  /* room and tokens for a whole frame, or it would never leave */
  if (s->qsize < 2 * MAX_ETH_LEN)
    s->qsize = 2 * MAX_ETH_LEN;
  if (s->brate && (s->bsize < MAX_ETH_LEN * 1000))
    s->bsize = MAX_ETH_LEN * 1000;
  /* a frame carries what the rate gives over its length */
  frame_bsize = ((s->brate * s->cnf_frame) / 1000) + 2000000;
  if (s->cnf_frame && s->brate && (s->bsize < frame_bsize))
    s->bsize = frame_bsize;
}

/* bursts: time lost and time clear alternate, burst and its complement
   drawn around their means so loss stays the share of time lost */
static int random_loss(int id, uint64_t now)
{
  t_side *s = &(g_side[id]);
  uint64_t mean[2], burst = s->cnf_burst;
  int steps = 0;
  if (s->loss == 0)
    return 0;
  if (s->loss >= TOTAL_LOSS_VALUE)
    return 1;
  if (!burst)
    return (rand64(id) % TOTAL_LOSS_VALUE < s->loss);
  mean[1] = burst;
  mean[0] = (burst * (TOTAL_LOSS_VALUE - s->loss)) / s->loss;
  if ((!s->ge_next) || (now > s->ge_next + 4 * (mean[0] + mean[1])))
    {
    s->ge_bad = (rand64(id) % TOTAL_LOSS_VALUE < s->loss);
    s->ge_next = now + 1 + rand64(id) % (2 * mean[s->ge_bad] + 1);
    }
  while ((now >= s->ge_next) && (steps++ < GE_MAX_STEPS))
    {
    s->ge_bad = !s->ge_bad;
    s->ge_next += 1 + rand64(id) % (2 * mean[s->ge_bad] + 1);
    }
  return s->ge_bad;
}

static int silent_now(int id, uint64_t current_usec)
{
  t_side *s = &(g_side[id]);
  int result = 0;
  if (s->cnf_silent)
    result = (int) ((current_usec / s->cnf_silent) & 1);
  return result;
}

/* due time of a packet arriving now: the grant of its request when the
   direction is idle, its jitter, its delay; FIFO dequeue keeps order but
   under reorder=1 */
uint64_t sched_release_usec(int id, uint64_t arrival)
{
  t_side *s = &(g_side[id]);
  uint64_t start = arrival, jitter = 0;
  if (s->cnf_dama)
    {
    if (arrival >= s->dama_end)
      s->dama_grant = arrival + s->cnf_dama;
    if (s->dama_grant > start)
      start = s->dama_grant;
    s->dama_end = start + s->cnf_dama;
    }
  if (s->cnf_jitter)
    jitter = rand64(id) % (s->cnf_jitter + 1);
  return start + jitter + s->delay;
}

/* a segment that waited whole before the rate was set may be over the bucket:
   it leaves with a full one */
static int tocken_take(int id, uint64_t len)
{
  t_side *s = &(g_side[id]);
  uint64_t cost = len * 1000;
  if (!s->shaped)
    return 1;
  if (s->bsize && (cost > s->bsize))
    cost = s->bsize;
  if (s->tocken < cost)
    return 0;
  s->tocken -= cost;
  return 1;
}

void sched_stat(char *buf, int len)
{
  int id, n = 0;
#define V(x) \
  (unsigned long long) __atomic_load_n(&(g_side[id].x), __ATOMIC_RELAXED)
#define S(d) d "_waits %llu " d "_looks %llu " d "_lost %llu " \
             d "_queue_full %llu " d "_queue_most %llu "
  for (id = 0; id < 2; id++)
    n += snprintf(buf + n, len - n, id ? S("B2A") : S("A2B"), V(waits),
                  V(looks), V(cnt[cnt_loss]), V(cnt[cnt_queue]),
                  V(byt_most));
}

void sched_inc_queue_stored(int id, t_pkt *pkt)
{
  t_side *s = &(g_side[id]);
  s->pkt_stored += pkt->nb;
  s->byt_stored += pkt->len;
  if (s->byt_stored > s->byt_most)
    __atomic_store_n(&(s->byt_most), s->byt_stored, __ATOMIC_RELAXED);
}

/* rate and delay as in a profile, the other ms ten minutes */
static int val_max(char *type)
{
  if (!strcmp(type, "loss"))
    return TOTAL_LOSS_VALUE;
  if (!strcmp(type, "reorder"))
    return 1;
  if (!strcmp(type, "rate"))
    return 10000000;
  if (!strcmp(type, "delay"))
    return 60000;
  if ((!strcmp(type, "qsize")) || (!strcmp(type, "bsize")))
    return 0x7FFFFFFF;
  return 600000;
}

/* 0 when applied: the ok of the cnf goes back only then, why it is not
   in why otherwise */
int sched_cnf(int dir, char *type, int val, char *why, int len)
{
  t_side *s = &(g_side[dir]);
  uint64_t v = (uint64_t) val;
  int max = val_max(type);
  why[0] = 0;
  if ((dir != 0) && (dir != 1))
    snprintf(why, len, "direction %d for %s=%d, 0 or 1 expected", dir, type,
             val);
  else if ((val < 0) || (val > max))
    snprintf(why, len, "%s %s=%d, 0 to %d expected", dir ? "B2A" : "A2B",
             type, val, max);
  else if (!strcmp(type, "loss"))
    s->cnf_loss = v;
  else if (!strcmp(type, "delay"))
    s->cnf_delay = v * 1000;
  else if (!strcmp(type, "qsize"))
    s->cnf_qsize = v * 1000;
  else if (!strcmp(type, "bsize"))
    s->cnf_bsize = v * 1000000;
  else if (!strcmp(type, "silentms"))
    s->cnf_silent = v * 1000;
  else if (!strcmp(type, "jitter"))
    s->cnf_jitter = v * 1000;
  else if (!strcmp(type, "burstms"))
    {
    s->cnf_burst = v * 1000;
    s->ge_next = 0;
    }
  else if (!strcmp(type, "framems"))
    s->cnf_frame = v * 1000;
  else if (!strcmp(type, "reorder"))
    s->cnf_reorder = val;
  else if (!strcmp(type, "damams"))
    {
    s->cnf_dama = v * 1000;
    s->dama_grant = s->dama_end = 0;
    }
  else if (!strcmp(type, "rate"))
    {
    s->cnf_brate = v * 1000;
    s->cnf_qsize = qsize_of(s->cnf_brate);
    s->cnf_bsize = bsize_of(s->cnf_brate);
    }
  else
    snprintf(why, len, "%s=%d is not a setting of an a2b", type, val);
  if (why[0])
    {
    KERR("WARNING a2b %s: %s, refused", get_item_name(), why);
    return -1;
    }
  s->fresh = 0;
  KTRC("CNF SCHED %d: %s=%d", dir, type, val);
  return 0;
}

static void leaves(int id, t_pkt *pkt, t_sched_out out)
{
  t_side *s = &(g_side[id]);
  s->pkt_stored -= pkt->nb;
  s->byt_stored -= pkt->len;
  out(id, pkt);
}

void sched_mngt(int id, uint64_t current_usec, uint64_t delta,
                t_sched_out out)
{
  t_side *s = &(g_side[id]);
  t_pkt *pkt;
  refresh(id, current_usec);
  if (s->shaped)
    {
    s->part += s->brate * delta;
    s->tocken += s->part / 1000;
    s->part %= 1000;
    if (s->tocken > s->bsize)
      s->tocken = s->bsize;
    }
  if (silent_now(id, current_usec))
    return;
  /* frames: what is due leaves at the start of the next one */
  if (s->cnf_frame)
    {
    if (current_usec / s->cnf_frame == s->frame_idx)
      return;
    s->frame_idx = current_usec / s->cnf_frame;
    }
  /* reorder=1: a frame due leaves before those not due ahead of it, held
     aside; what is held leaves at its time even once reorder is 0 */
  while ((pkt = circle_held_peek(id)) && (current_usec >= pkt->usec) &&
         tocken_take(id, pkt->len))
    leaves(id, circle_held_get(id), out);
  while ((pkt = circle_peek(id)))
    {
    if (current_usec >= pkt->usec)
      {
      if (!tocken_take(id, pkt->len))
        break;
      leaves(id, circle_get(id), out);
      }
    else if (!s->cnf_reorder)
      break;
    else if (circle_hold(id))
      {
      count(cnt_held, id, 1);
      break;
      }
    }
}

/* what crossed a bound, a line per kind and direction when say_due */
static void drop_warn(int id, int kind)
{
  static unsigned long told[cnt_max][2];
  static t_say say[cnt_max][2];
  static char *what[cnt_max] = { "", "", "its queue is at its bound",
                                 "a silent period holds the most it may", "" };
  unsigned long nb = __atomic_load_n(&(g_side[id].cnt[kind]),
                                     __ATOMIC_RELAXED);
  if ((nb == told[kind][id]) || (!say_due(&(say[kind][id]))))
    return;
  told[kind][id] = nb;
  if (kind == cnt_held)
    KERR("WARNING a2b %s dir %d: 4096 frames held for reordering, the "
         "others in their order", get_item_name(), id);
  else
    KERR("WARNING a2b %s dir %d: %s, %lu dropped so far",
         get_item_name(), id, what[kind], nb);
}

/* in the loop, each second */
void sched_beat(void)
{
  static unsigned long loss[2], queue[2];
  unsigned long l, q;
  int id, kind;
  for (id = 0; id < 2; id++)
    {
    for (kind = cnt_room; kind < cnt_max; kind++)
      drop_warn(id, kind);
    l = __atomic_load_n(&(g_side[id].cnt[cnt_loss]), __ATOMIC_RELAXED);
    q = __atomic_load_n(&(g_side[id].cnt[cnt_queue]), __ATOMIC_RELAXED);
    if ((l != loss[id]) || (q != queue[id]))
      KTRC("dir %d: %lu frames lost by loss=, %lu dropped at its queue so "
           "far", id, l, q);
    loss[id] = l;
    queue[id] = q;
    }
}

/* frames wait, or frames of framems= pass: looked at each ms */
int sched_ticks(int id)
{
  t_side *s = &(g_side[id]);
  __atomic_store_n(&(s->waits), s->waits + s->pkt_stored, __ATOMIC_RELAXED);
  __atomic_store_n(&(s->looks), s->looks + 1, __ATOMIC_RELAXED);
  return (s->pkt_stored || s->cnf_frame);
}

/* nothing set, nothing waits: a frame leaves as it comes */
int sched_clean(int id)
{
  t_side *s = &(g_side[id]);
  return !(s->shaped || s->loss || s->delay || s->cnf_silent ||
           s->cnf_jitter || s->cnf_frame || s->cnf_dama || s->cnf_reorder ||
           s->pkt_stored);
}

int sched_whole(int id)
{
  t_side *s = &(g_side[id]);
  return !(s->shaped || s->loss || s->cnf_jitter || s->cnf_reorder);
}

int sched_can_enqueue(int id, uint64_t len, int nb, uint64_t now)
{
  t_side *s = &(g_side[id]);
  int result = 0;
  refresh(id, now);
  /* the room and the tokens of a jumbo frame too, once one is seen */
  if (s->qsize < 2 * len)
    s->qsize = 2 * len;
  if (s->brate && (s->bsize < len * 1000))
    s->bsize = len * 1000;
  if (random_loss(id, now))
    count(cnt_loss, id, nb);
  else if (s->pkt_stored + nb > CIRCLE_MAX)
    count(cnt_room, id, nb);
  else if (!s->shaped)
    {
    if ((s->cnf_silent == 0) || (s->pkt_stored < SILENT_MAX_STORED_PKT))
      result = 1;
    else
      count(cnt_silent, id, nb);
    }
  /* a shaped link drops at its queue as a router does; what its delay holds
     at its rate is on the way, not in the queue */
  else if (s->byt_stored + len <=
           s->qsize + (s->brate * s->delay) / 1000000)
    result = 1;
  else
    count(cnt_queue, id, nb);
  return result;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* An a2b with no tap nor thread: its turns played one after the other in a
   random order, on a clock of its own, its settings changed at random while
   frames wait. Of each frame, numbered, alone or in a large segment: in its
   order, once, whole, no sooner than its delay and no later than a turn after
   the last due before it; what did not come out was counted as dropped; a
   rate not passed, a queue under its bound, nothing left at the end. Built by
   check_io.sh: delay_check [runs] [seed] */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/uio.h>
#include <poll.h>
#include <pthread.h>

static uint64_t g_us;
static int fake_clock(int c, struct timespec *ts)
{
  (void) c;
  ts->tv_sec = (time_t) (g_us / 1000000);
  ts->tv_nsec = (long) (g_us % 1000000) * 1000;
  return 0;
}
static ssize_t fake_read(int fd, void *buf, size_t len);
static ssize_t fake_write(int fd, const void *buf, size_t len);
static ssize_t fake_writev(int fd, const struct iovec *iov, int nb);
#define clock_gettime(c, t) fake_clock(c, t)
#define read(f, b, l) fake_read(f, b, l)
#define write(f, b, l) fake_write(f, b, l)
#define writev(f, v, n) fake_writev(f, v, n)
#include "tap_big.c"
#undef read
#undef write
#undef writev
#include "circle.c"
#include "sched.c"
#include "profile.c"
#include "replace.c"
#include "rxtx.c"
#undef clock_gettime

__thread t_flow_stat g_flow_me;
void flow_step_timed(int step) { (void) step; }
void flow_thread(const char *kind, int nb) { (void) kind; (void) nb; }
void flow_turn(void) { }
char *get_item_name(void) { return "checked"; }
int say_due(t_say *s) { (void) s; return 0; }
int ways_lanes(void) { return LANES_MAX; }
void ways_start(int nb, t_way *way, const char *kind, const char *name)
{ (void) nb; (void) way; (void) kind; (void) name; }
void ways_enter(int id) { (void) id; }
void ways_leave(int id) { (void) id; }
void tap_beat_start(void) { }
void tap_open_vnet(t_tap *t, int ways, char *netns, char *name,
                   const char *who, int mtu, int qlen)
{ (void) t; (void) ways; (void) netns; (void) name; (void) who; (void) mtu;
  (void) qlen; }

static unsigned long g_refused;
void tap_failed(t_tap *t, int err)
{
  (void) t;
  (void) err;
  g_refused += 1;
}

#define LANES 3
#define NUM_MAX (1 << 20)
#define HEAD 42
/* a turn of 1 ms, and what this check moves its clock by at once */
#define LATE_US 1400
enum { fr_none = 0, fr_waits, fr_out };
typedef struct t_num
{
  uint64_t in, due, last;
  int len, lane, state;
} t_num;
static t_num *g_num[2];
static uint32_t g_nb[2], g_read_nb[2], g_came[2], g_seen[2][LANES];
static uint64_t g_due_last[2], g_bytes_out[2];
/* what the settings allow to say: judged only while they stay the same */
static int g_disorder[2], g_late_ok[2];
static uint64_t g_rate_since[2], g_rate_bytes[2];
static int g_run, g_seed, g_large;
/* segments that wait whole: their frames are counted to 4 more or less */
static unsigned long g_whole[2];

#define BAD(...) do { printf("delay_check run %d seed %d at %llu us: ", g_run, \
  g_seed, (unsigned long long) g_us); printf(__VA_ARGS__); printf("\n"); \
  exit(1); } while (0)

static int rnd(int n)
{
  static uint64_t x;
  if (n < 0)
    x = (uint64_t) -n * 0x9E3779B97F4A7C15ULL;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  return (n > 0) ? (int) ((x >> 11) % (uint64_t) n) : 0;
}

/* what waits before a tap: segments as a guest leaves them */
typedef struct t_seg
{
  struct t_seg *next;
  int len;
  uint8_t b[];
} t_seg;
static t_seg *g_in[2][LANES], *g_in_last[2][LANES];

static uint8_t pattern(uint32_t num, int i)
{
  return (uint8_t) (num * 7 + i * 13);
}

/* one frame, or nb of them in a large one: each its number in its data */
static void frame_new(int id, int lane)
{
  int size = 18 + (rnd(4) ? rnd(1430) : rnd(60)), nb = 1, i, j, tcp = rnd(2);
  int hl = tcp ? 54 : HEAD, len;
  struct virtio_net_hdr h;
  uint8_t *f, *d;
  t_seg *s;
  if (g_large && !rnd(3))
    nb = 1 + rnd(40);
  if (!rnd(200))
    size = 8000;
  while (nb * size > 60000)
    nb--;
  len = hl + nb * size;
  s = (t_seg *) malloc(sizeof(t_seg) + TAP_VHDR + len);
  s->next = NULL;
  s->len = TAP_VHDR + len;
  f = s->b + TAP_VHDR;
  memset(f, 0, hl);
  f[0] = 2;
  f[6] = 2;
  f[12] = 8;
  f[14] = 0x45;
  put16(f + 16, len - 14);
  f[20] = 0x40;
  f[22] = 64;
  f[23] = tcp ? 6 : 17;
  f[26] = f[30] = 10;
  f[29] = (uint8_t) (1 + id);
  f[33] = (uint8_t) (1 + lane);
  sum_put(f + 24, sum_end(0, f + 14, 20));
  put16(f + 34, 1000 + lane);
  put16(f + 36, 2000);
  if (tcp)
    {
    put32(f + 38, g_nb[id] * 1000);
    f[46] = 0x50;
    f[47] = 0x10;
    }
  else
    put16(f + 38, 8 + nb * size);
  for (i = 0, d = f + hl; i < nb; i++, d += size)
    {
    if (g_nb[id] == NUM_MAX)
      BAD("more frames than this check numbers");
    put32(d, g_nb[id]);
    put16(d + 4, size);
    d[6] = (uint8_t) lane;
    for (j = 7; j < size; j++)
      d[j] = pattern(g_nb[id], j);
    g_num[id][g_nb[id]] = (t_num) { .len = hl + size, .lane = lane };
    g_nb[id] += 1;
    }
  memset(&h, 0, sizeof(h));
  h.flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
  h.csum_start = 34;
  h.csum_offset = tcp ? 16 : 6;
  sum_put(f + 34 + h.csum_offset, sum_fold(sum_pseudo(f + 14, f[23],
          len - 34)));
  if (nb > 1)
    {
    h.gso_type = tcp ? VIRTIO_NET_HDR_GSO_TCPV4 : GSO_UDP_L4;
    h.gso_size = (uint16_t) size;
    h.hdr_len = (uint16_t) hl;
    }
  else if (rnd(2))
    tap_csum_finish(&h, f, len);
  memcpy(s->b, &h, TAP_VHDR);
  if (g_in[id][lane])
    g_in_last[id][lane]->next = s;
  else
    g_in[id][lane] = s;
  g_in_last[id][lane] = s;
}

/* the taps: fd is 100 * side + lane */
static ssize_t fake_read(int fd, void *buf, size_t len)
{
  int id = fd / 100, lane = fd % 100, n, i, size;
  t_seg *s = g_in[id][lane];
  struct virtio_net_hdr h;
  uint8_t *d;
  uint64_t due;
  t_num *m;
  if (!s)
    {
    errno = EAGAIN;
    return -1;
    }
  n = s->len;
  if ((size_t) n > len)
    BAD("a read of %d bytes, %d wait", (int) len, n);
  memcpy(buf, s->b, n);
  memcpy(&h, s->b, TAP_VHDR);
  d = s->b + TAP_VHDR + ((s->b[TAP_VHDR + 23] == 6) ? 54 : HEAD);
  size = get16(d + 4);
  for (i = 0; d + i < s->b + n; i += size)
    {
    m = &(g_num[id][get32(d + i)]);
    m->in = g_us;
    due = g_us + g_side[id].cnf_delay;
    m->due = due;
    due += g_side[id].cnf_jitter;
    if (g_side[id].cnf_dama)
      due += g_side[id].cnf_dama + 1000000;
    if (due > g_due_last[id])
      g_due_last[id] = due;
    m->last = g_due_last[id];
    m->state = fr_waits;
    g_read_nb[id] += 1;
    }
  g_whole[id] += h.gso_type && sched_whole(id) && !replace_on(id);
  g_in[id][lane] = s->next;
  free(s);
  return n;
}

static void frame_seen(int id, int lane, uint8_t *f, int len)
{
  int hl = (f[23] == 6) ? 54 : HEAD, j;
  uint8_t *d = f + hl;
  uint32_t num = get32(d);
  t_num *m;
  if ((len < hl + 18) || (num >= g_nb[id]))
    BAD("side %d: a frame of %d bytes, number %u", id, len, num);
  m = &(g_num[id][num]);
  if (m->state != fr_waits)
    BAD("side %d: frame %u out %s", id, num, m->state ? "twice" :
        "before it came in");
  m->state = fr_out;
  if ((m->len != len) || (m->lane != lane) || (d[6] != lane))
    BAD("side %d: frame %u of %d bytes on queue %d, was %d on %d", id, num,
        len, lane, m->len, m->lane);
  for (j = 7; j < len - hl; j++)
    if (d[j] != pattern(num, j))
      BAD("side %d: frame %u changed at %d", id, num, j);
  if ((sum_fold(sum_add(0, f + 14, 20)) != 0xffff) ||
      (sum_fold(sum_add(sum_pseudo(f + 14, f[23], len - 34), f + 34,
                len - 34)) != 0xffff))
    BAD("side %d: frame %u with a wrong checksum", id, num);
  if (g_us < m->due)
    BAD("side %d: frame %u out after %llu us, due after %llu", id, num,
        (unsigned long long) (g_us - m->in),
        (unsigned long long) (m->due - m->in));
  if ((!g_late_ok[id]) && (g_us > m->last + LATE_US))
    BAD("side %d: frame %u out %llu us late", id, num,
        (unsigned long long) (g_us - m->last));
  if (num + 1 > g_seen[id][lane])
    g_seen[id][lane] = num + 1;
  else if (!g_disorder[id])
    BAD("side %d queue %d: frame %u behind %u", id, lane, num,
        g_seen[id][lane] - 1);
  g_came[id] += 1;
  g_bytes_out[id] += len;
}

static ssize_t fake_write(int fd, const void *buf, size_t len)
{
  static uint8_t f[TAP_BIG_MAX], one[JUMBO_FRAME_MAX];
  int id = !(fd / 100), lane = fd % 100, n = (int) len - TAP_VHDR;
  struct virtio_net_hdr h;
  t_cut cut;
  memcpy(&h, buf, TAP_VHDR);
  memcpy(f, (const uint8_t *) buf + TAP_VHDR, n);
  if (!h.gso_type)
    {
    tap_csum_finish(&h, f, n);
    frame_seen(id, lane, f, n);
    return (ssize_t) len;
    }
  if (tap_cut_start(&cut, &h, f, n, JUMBO_FRAME_MAX))
    BAD("side %d: a segment of %d bytes that cannot be cut", id, n);
  while ((n = tap_cut_next(&cut, one)))
    frame_seen(id, lane, one, n);
  return (ssize_t) len;
}

static ssize_t fake_writev(int fd, const struct iovec *iov, int nb)
{
  static uint8_t b[TAP_VHDR + TAP_BIG_MAX];
  int i, len = 0;
  for (i = 0; i < nb; i++)
    {
    memcpy(b + len, iov[i].iov_base, iov[i].iov_len);
    len += (int) iov[i].iov_len;
    }
  return fake_write(fd, b, len);
}

static unsigned long lost_nb(int id)
{
  unsigned long *nb = g_side[id].cnt;
  return nb[cnt_loss] + nb[cnt_queue] + nb[cnt_room] + nb[cnt_silent];
}

/* every frame read is out, waits, or was counted */
static void balance(int id)
{
  unsigned long all = g_came[id] + g_side[id].pkt_stored + lost_nb(id);
  if ((all > g_read_nb[id] + 4 * g_whole[id]) ||
      (all + 4 * g_whole[id] < g_read_nb[id]))
    BAD("side %d: %u read, %u out, %llu wait, %lu dropped", id, g_read_nb[id],
        g_came[id], (unsigned long long) g_side[id].pkt_stored, lost_nb(id));
  if (g_refused)
    BAD("side %d: %lu segments refused", id, g_refused);
}

static void rate_from_here(int id)
{
  g_rate_since[id] = g_us;
  g_rate_bytes[id] = g_bytes_out[id];
}

/* the bucket, what came since, a jumbo frame */
static void rate_look(int id)
{
  double most = g_side[id].bsize / 1000.0 + JUMBO_FRAME_MAX + 65536 +
                (double) g_side[id].brate * (g_us - g_rate_since[id] + 1000) / 1e6;
  double got = (double) (g_bytes_out[id] - g_rate_bytes[id]);
  if (g_side[id].shaped && (got > most))
    BAD("side %d: %.0f bytes in %llu us, %.0f at most at %llu bytes/s", id,
        got, (unsigned long long) (g_us - g_rate_since[id]), most,
        (unsigned long long) g_side[id].brate);
  if (g_side[id].shaped && (g_side[id].byt_stored > g_side[id].qsize + 2 * 65536 +
      (g_side[id].brate * 700000) / 1000000 + 60000000))
    BAD("side %d: %llu bytes wait", id, (unsigned long long) g_side[id].byt_stored);
}

static void set(int id, char *what, int val)
{
  char why[200];
  if (sched_cnf(id, what, val, why, sizeof(why)))
    BAD("%s=%d refused: %s", what, val, why);
  rate_from_here(id);
}

/* a setting changed, frames waiting or not */
static void change(int id)
{
  static const int delays[] = { 0, 0, 1, 5, 20, 300 };
  static const int rates[] = { 0, 0, 200, 5000, 100000 };
  switch (rnd(9))
    {
    case 0: case 1: case 2: set(id, "delay", delays[rnd(6)]); break;
    case 3: set(id, "jitter", rnd(2) ? 0 : rnd(30)); break;
    case 4: set(id, "loss", rnd(2) ? 0 : rnd(3000)); break;
    case 5: set(id, "rate", rates[rnd(5)]); break;
    case 6: set(id, "qsize", 3 + rnd(300)); break;
    case 7: set(id, "silentms", rnd(3) ? 0 : 1 + rnd(20)); break;
    case 8:
      if (rnd(2))
        set(id, "reorder", rnd(2));
      else if (rnd(2))
        set(id, "damams", rnd(2) ? 0 : rnd(200));
      else
        set(id, "framems", rnd(2) ? 0 : rnd(20));
      break;
    }
  /* once it was so, frames that wait keep the trace of it */
  g_disorder[id] |= g_side[id].cnf_reorder;
  g_late_ok[id] |= (g_side[id].cnf_brate || g_side[id].cnf_silent || g_side[id].cnf_frame);
}

/* a thread of the a2b: what direction() of rxtx.c does of a turn */
static int g_state[2][LANES];
static void thread_turn(int id, int lane)
{
  struct pollfd pfd[LANES_MAX];
  int i, *state = &(g_state[id][lane]), some = 0;
  if ((*state == turn_other) && (g_dir[id].owner >= 0))
    return;
  if (*state == turn_other)
    *state = turn_alone;
  memset(pfd, 0, sizeof(pfd));
  for (i = 0; i < LANES; i++)
    if ((i == lane) || (*state != turn_alone))
      {
      pfd[i].revents = g_in[id][i] ? POLLIN : 0;
      some |= pfd[i].revents;
      }
  if ((!some) && (*state != turn_looks))
    return;
  *state = turn(id, lane, pfd);
}

static void all_turns(void)
{
  int i, k = rnd(2 * LANES);
  for (i = 0; i < 2 * LANES; i++, k = (k + 1) % (2 * LANES))
    thread_turn(k & 1, k >> 1);
}

static void one_run(void)
{
  static const uint64_t start[] = { 1, 4290000000ULL, 1ULL << 41 };
  int id, lane, i, steps = 200 + rnd(1500), load = 1 + rnd(12), often = rnd(60);
  memset(g_state, 0, sizeof(g_state));
  g_us = start[rnd(3)];
  g_large = rnd(2);
  for (id = 0; id < 2; id++)
    {
    memset(g_seen[id], 0, sizeof(g_seen[id]));
    g_nb[id] = g_read_nb[id] = g_came[id] = 0;
    g_whole[id] = 0;
    g_due_last[id] = 0;
    g_disorder[id] = g_late_ok[id] = 0;
    memset(g_side[id].cnt, 0, sizeof(g_side[id].cnt));
    g_dir[id].prev = g_us;
    rate_from_here(id);
    }
  for (i = 0; i < steps; i++)
    {
    g_us += rnd(50) ? rnd(300) : rnd(1000);
    if (rnd(4))
      for (id = rnd(load); id > 0; id--)
        frame_new(rnd(2), rnd(LANES));
    if (often && !rnd(often))
      change(rnd(2));
    all_turns();
    for (id = 0; id < 2; id++)
      {
      balance(id);
      rate_look(id);
      }
    }
  /* everything taken off: what waits leaves, then all is straight */
  for (id = 0; id < 2; id++)
    {
    static char *all[] = { "rate", "silentms", "framems", "reorder", "loss",
                           "delay", "jitter", "damams", "qsize" };
    for (i = 0; i < 9; i++)
      set(id, all[i], 0);
    }
  for (i = 0; i < 5000; i++)
    {
    g_us += 1000;
    all_turns();
    if (!(g_side[0].pkt_stored || g_side[1].pkt_stored))
      break;
    }
  for (id = 0; id < 2; id++)
    {
    balance(id);
    if (g_side[id].pkt_stored || g_side[id].byt_stored || circle_peek(id) ||
        circle_held_peek(id))
      BAD("side %d: %llu frames of %llu bytes still wait", id,
          (unsigned long long) g_side[id].pkt_stored,
          (unsigned long long) g_side[id].byt_stored);
    for (lane = 0; lane < LANES; lane++)
      frame_new(id, lane);
    }
  all_turns();
  all_turns();
  for (id = 0; id < 2; id++)
    for (lane = 0; lane < LANES; lane++)
      if (g_in[id][lane] || (g_dir[id].owner != -1))
        BAD("side %d queue %d: not read at rest, owner %d", id, lane,
            g_dir[id].owner);
  for (id = 0; id < 2; id++)
    {
    balance(id);
    if (g_read_nb[id] != g_nb[id])
      BAD("side %d: %u frames, %u read", id, g_nb[id], g_read_nb[id]);
    }
}

int main(int argc, char *argv[])
{
  int runs = (argc > 1) ? atoi(argv[1]) : 300, id, lane;
  unsigned long nb = 0, out = 0, lost = 0;
  g_seed = (argc > 2) ? atoi(argv[2]) : 1 + (int) (time(NULL) % 1000000);
  rnd(-g_seed);
  g_side[0].draw = g_seed;
  g_side[1].draw = g_seed + 1;
  g_lanes = LANES;
  for (id = 0; id < 2; id++)
    {
    g_num[id] = (t_num *) calloc(NUM_MAX, sizeof(t_num));
    for (lane = 0; lane < LANES; lane++)
      {
      g_tap[id][lane].fd = 100 * id + lane;
      g_tap[id][lane].uso = 1;
      }
    }
  for (g_run = 0; g_run < runs; g_run++)
    {
    one_run();
    for (id = 0; id < 2; id++)
      {
      nb += g_nb[id];
      out += g_came[id];
      lost += lost_nb(id);
      }
    }
  printf("delay_check: %d runs, seed %d: %lu frames, %lu out in their order, "
         "%lu dropped and counted\n", runs, g_seed, nb, out, lost);
  return 0;
}

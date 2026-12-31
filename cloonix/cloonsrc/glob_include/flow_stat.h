/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef FLOW_STAT_H
#define FLOW_STAT_H
#include <stdint.h>
/* The test points of the threads that carry frames: each counts for itself,
   the loop writes them in a file of the net, read by debug/flowprof.py. The
   time of the steps is taken on a turn in FLOW_TIMED only. */
#define FLOW_TIMED 64
enum { step_wait = 0, step_read, step_work, step_lock, step_write, step_nb };
typedef struct t_flow_stat
{
  /* empty: a turn with no read. in and out: the frames of the reads and of
     the writes. big: read whole, cut: those cut in frames. full: a read or a
     write refused, or its queue full */
  uint64_t turns, empty, sleeps, preempted, reads, in, bytes, big, cut,
           writes, out, full, step_ns[step_nb];
  uint64_t seen, at;
  int timed, step, clock;
  char name[16];
  struct t_flow_stat *next;
} t_flow_stat;
extern __thread t_flow_stat g_flow_me;

#define FLOW_ADD(what, nb) \
  __atomic_store_n(&(g_flow_me.what), g_flow_me.what + (nb), __ATOMIC_RELAXED)

void flow_step_timed(int step);
/* what the thread does from here on */
static inline void flow_step(int step)
{
  if (g_flow_me.timed)
    flow_step_timed(step);
}
/* the thread named, counted in the file; then at the head of each turn */
void flow_thread(const char *kind, int nb);
void flow_turn(void);
/* in the loop: the file <item>.stats, each second when frames passed, and
   <item>.points beside; more: a line of the program itself, written in buf,
   NULL for none */
void flow_stat_start(char *path, void (*more)(char *buf, int len));
#endif

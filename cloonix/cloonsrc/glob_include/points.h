/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef POINTS_H
#define POINTS_H
#include <stdio.h>
#include <stdint.h>
#include <time.h>
/* The test points of a program: what it did by name, how many times, the
   time it took, the longest, for debug/points.py. Of the loop alone, no lock.
   The loop notes its timers, its channels and the messages it serves. */

/* a file of counters, each second when sum() moved */
typedef struct t_stat_file
{
  void (*lines)(FILE *f);
  uint64_t (*sum)(void);
  uint64_t seen;
  int fd;
} t_stat_file;
void stat_file_start(t_stat_file *s, const char *path);
/* the cpu, the memory, the reads and the writes of the process, a line */
void stat_process(FILE *f, const char *who);

static inline uint64_t point_now(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
/* kind "timer", "chan", "msg", "cli"...; name copied, cut at 40 */
void point_note(const char *kind, const char *name, uint64_t us);
void points_start(const char *path);

/* where the time of a turn goes, of one in 64: part_turn() at its head,
   part() where one begins, it gives the one it leaves, NULL at the end;
   "tick64:<name>", without the parts inside it. No file for them alone */
extern int g_part_on;
void part_turn(void);
const char *part_timed(const char *name);
static inline const char *part(const char *name)
{
  return g_part_on ? part_timed(name) : NULL;
}
#endif

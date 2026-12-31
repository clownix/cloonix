/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/resource.h>

#include "io_clownix.h"
#include "flow_stat.h"
#include "points.h"

__thread t_flow_stat g_flow_me;
static t_flow_stat *g_all;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static void (*g_more)(char *buf, int len);

static const struct { const char *name; int at; } g_what[] = {
#define W(x) { #x, offsetof(t_flow_stat, x) }
  W(turns), W(empty), W(sleeps), W(preempted), W(reads), W(in), W(bytes),
  W(big), W(cut), W(writes), W(out), W(full),
#define S(x) { #x "_ns", offsetof(t_flow_stat, step_ns[step_##x]) }
  S(wait), S(read), S(work), S(lock), S(write) };

static uint64_t ns_of(clockid_t clock)
{
  struct timespec ts = { 0, 0 };
  clock_gettime(clock, &ts);
  return (uint64_t) ts.tv_sec * 1000000000 + ts.tv_nsec;
}

void flow_step_timed(int step)
{
  uint64_t now = ns_of(CLOCK_MONOTONIC);
  FLOW_ADD(step_ns[g_flow_me.step], now - g_flow_me.at);
  g_flow_me.at = now;
  g_flow_me.step = step;
}

void flow_thread(const char *kind, int nb)
{
  clockid_t c;
  if (nb < 0)
    snprintf(g_flow_me.name, sizeof(g_flow_me.name), "%s", kind);
  else
    snprintf(g_flow_me.name, sizeof(g_flow_me.name), "%s%d", kind, nb);
  if (getpid() != gettid())
    pthread_setname_np(pthread_self(), g_flow_me.name);
  if (!pthread_getcpuclockid(pthread_self(), &c))
    g_flow_me.clock = (int) c;
  pthread_mutex_lock(&g_lock);
  g_flow_me.next = g_all;
  __atomic_store_n(&g_all, &g_flow_me, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
}

void flow_turn(void)
{
  struct rusage ru;
  if (g_flow_me.reads == g_flow_me.seen)
    FLOW_ADD(empty, 1);
  g_flow_me.seen = g_flow_me.reads;
  flow_step(step_wait);
  FLOW_ADD(turns, 1);
  g_flow_me.timed = !(g_flow_me.turns % FLOW_TIMED);
  if (!g_flow_me.timed)
    return;
  g_flow_me.step = step_wait;
  g_flow_me.at = ns_of(CLOCK_MONOTONIC);
  if (!getrusage(RUSAGE_THREAD, &ru))
    {
    FLOW_ADD(sleeps, ru.ru_nvcsw - g_flow_me.sleeps);
    FLOW_ADD(preempted, ru.ru_nivcsw - g_flow_me.preempted);
    }
}

static void stat_lines(FILE *f)
{
  char more[1000];
  t_flow_stat *t;
  int i;
  for (t = __atomic_load_n(&g_all, __ATOMIC_ACQUIRE); t; t = t->next)
    {
    fprintf(f, "%s cpu_ms %llu", t->name,
            (unsigned long long) ns_of((clockid_t) t->clock) / 1000000);
    for (i = 0; i < (int) (sizeof(g_what) / sizeof(g_what[0])); i++)
      fprintf(f, " %s %llu", g_what[i].name, (unsigned long long)
              __atomic_load_n((uint64_t *) ((char *) t + g_what[i].at),
                              __ATOMIC_RELAXED));
    fprintf(f, "\n");
    }
  if (g_more)
    {
    g_more(more, sizeof(more));
    fprintf(f, "all %s\n", more);
    }
}

static uint64_t stat_sum(void)
{
  uint64_t now = 1;
  t_flow_stat *t;
  for (t = __atomic_load_n(&g_all, __ATOMIC_ACQUIRE); t; t = t->next)
    now += __atomic_load_n(&(t->in), __ATOMIC_RELAXED) +
           __atomic_load_n(&(t->out), __ATOMIC_RELAXED);
  return now;
}

void flow_stat_start(char *path, void (*more)(char *buf, int len))
{
  static t_stat_file file = { stat_lines, stat_sum, 0, -1 };
  char points[MAX_PATH_LEN];
  g_more = more;
  ctrl_link_add_path(path);
  stat_file_start(&file, path);
  snprintf(points, sizeof(points), "%.*s.points",
           (int) (strrchr(path, '.') - path), path);
  ctrl_link_add_path(points);
  points_start(points);
}

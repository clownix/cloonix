/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What a machine counts of itself, vm<id>_stats beside its socket of orders:
   words and numbers, written each second when one has changed. The queues of
   an eth are those of the vhost of the kernel: nothing of them is seen here. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <time.h>
#include "kvm.h"

#define TXT_MAX 65536

static int g_fd = -1;
static uint64_t g_step[STEPS];
static char g_txt[TXT_MAX];
static int g_len;

uint64_t now_us(void)
{
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t) t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* a step of the start, the first time it is reached */
void stats_step(int step)
{
  if (!g_step[step])
    g_step[step] = now_us();
}

static void add(const char *fmt, ...)
{
  va_list ap;
  int n;
  va_start(ap, fmt);
  n = vsnprintf(g_txt + g_len, TXT_MAX - g_len, fmt, ap);
  va_end(ap);
  if (n < TXT_MAX - g_len)
    g_len += n;
}

/* a line: whose counters, then a word and its number for each */
void stats_line(const char *who, int nb)
{
  add("%s%s%d", g_len ? "\n" : "", who, nb);
}

void stats_put(const char *what, uint64_t v)
{
  add(" %s %llu", what, (unsigned long long) v);
}

void stats_open(const char *order)
{
  char path[PATH_MAX];
  int n = strrchr(order, '_') ? strrchr(order, '_') - order : 0;
  g_fd = fd_kept("stats");
  snprintf(path, sizeof(path), "%.*s_stats", n, order);
  if ((g_fd < 0) && n)
    g_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (g_fd >= 0)
    fd_keep("stats", g_fd);
  else if (n)
    KERR("WARNING %s: %s", path, strerror(errno));
}

/* a machine that is no more has no counters */
void stats_end(void)
{
  if ((g_fd >= 0) && ftruncate(g_fd, 0))
    g_fd = -1;
}

/* in the loop, at each of its turns */
void stats_beat(void)
{
  static const char *step[STEPS] = STEP_NAMES;
  static uint64_t next, sum;
  uint64_t now = now_us(), s = 0;
  int i;
  if ((g_fd < 0) || (now < next))
    return;
  next = now + 1000000;
  g_len = 0;
  add("kvm %s %d\nboot", g_name, g_cpus);
  for (i = 1; i < STEPS; i++)
    if (g_step[i])
      stats_put(step[i], (g_step[i] - g_step[step_start]) / 1000);
  cpu_stats();
  virtio_stats();
  ports_stats();
  for (i = 0; i < g_len; i++)
    s = s * 31 + g_txt[i];
  if (s == sum)
    return;
  sum = s;
  add("\nall at_ms %llu\n", (unsigned long long) now / 1000);
  if ((pwrite(g_fd, g_txt, g_len, 0) != g_len) || ftruncate(g_fd, g_len))
    KERR("WARNING its counters are not written: %s", strerror(errno));
}

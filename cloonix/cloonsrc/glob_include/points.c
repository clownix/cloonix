/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/resource.h>

#include "io_clownix.h"
#include "points.h"

#define POINT_NAME 40
/* a power of 2; full, the names that come after are one, "others" */
#define POINT_MAX 512

typedef struct t_point
{
  const char *kind;
  char name[POINT_NAME];
  uint64_t nb, us, max_us;
} t_point;
static t_point g_point[POINT_MAX];
static int g_used;
static uint64_t g_noted;

static void stat_write(t_stat_file *s)
{
  static t_say say;
  char *txt = NULL;
  size_t len = 0;
  FILE *f = open_memstream(&txt, &len);
  if (!f)
    KOUT("ERROR no memory for the test points");
  s->lines(f);
  fclose(f);
  if (((pwrite(s->fd, txt, len, 0) != (ssize_t) len) ||
       ftruncate(s->fd, len)) && say_due(&say))
    KERR("WARNING the test points not written: %s", strerror(errno));
  free(txt);
}

static void stat_beat(void *data)
{
  t_stat_file *s = (t_stat_file *) data;
  uint64_t now = s->sum();
  if (now != s->seen)
    stat_write(s);
  s->seen = now;
  clownix_timeout_every(clownix_second_beats(), stat_beat, data);
}

/* a name of the directory of a user, where root follows no link */
void stat_file_start(t_stat_file *s, const char *path)
{
  unlink(path);
  s->fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
  if (s->fd < 0)
    KERR("WARNING the test points %s not opened: %s", path, strerror(errno));
  else
    clownix_timeout_every(clownix_second_beats(), stat_beat, s);
}

void stat_process(FILE *f, const char *who)
{
  unsigned long long in = 0, out = 0, nb_in = 0, nb_out = 0, rss = 0;
  struct rusage ru;
  FILE *p = fopen("/proc/self/io", "r");
  if (p && (fscanf(p, "rchar: %llu wchar: %llu syscr: %llu syscw: %llu",
                   &in, &out, &nb_in, &nb_out) != 4))
    in = out = nb_in = nb_out = 0;
  if (p)
    fclose(p);
  p = fopen("/proc/self/statm", "r");
  if (p && (fscanf(p, "%*u %llu", &rss) != 1))
    rss = 0;
  if (p)
    fclose(p);
  memset(&ru, 0, sizeof(ru));
  getrusage(RUSAGE_SELF, &ru);
  fprintf(f, "%s cpu_ms %llu reads %llu bytes %llu writes %llu out %llu "
          "sleeps %ld preempted %ld rss_kb %llu\n", who, (unsigned long long)
          (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000 +
          (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000,
          nb_in, in, nb_out, out, ru.ru_nvcsw, ru.ru_nivcsw,
          rss * (sysconf(_SC_PAGESIZE) / 1024));
}

void point_note(const char *kind, const char *name, uint64_t us)
{
  uint32_t h = (uint32_t) kind[0];
  const char *c;
  t_point *p;
  for (c = name; *c && (c - name < POINT_NAME - 1); c++)
    h = h * 31 + (uint32_t) *c;
  for (p = &(g_point[h % POINT_MAX]); p->kind;
       p = (p == &(g_point[POINT_MAX - 1])) ? g_point : p + 1)
    if ((!strcmp(p->kind, kind)) &&
        (!strncmp(p->name, name, POINT_NAME - 1)))
      break;
  if (!p->kind)
    {
    if ((g_used >= POINT_MAX / 2) && strcmp(name, "others"))
      {
      point_note(kind, "others", us);
      return;
      }
    if (g_used == POINT_MAX - 1)
      return;
    g_used += 1;
    p->kind = kind;
    snprintf(p->name, POINT_NAME, "%s", name);
    }
  p->nb += 1;
  p->us += us;
  if (us > p->max_us)
    p->max_us = us;
  /* the timers turn at rest too */
  if (kind[0] != 't')
    g_noted += 1;
}

#define PART_MAX 16
int g_part_on;
static struct { const char *name; uint64_t ns; int seen; } g_part[PART_MAX];

void part_turn(void)
{
  static unsigned int turns;
  g_part_on = !(turns++ % 64);
}

/* what is under a us is kept for the next turn */
const char *part_timed(const char *name)
{
  static const char *cur;
  static uint64_t at;
  const char *was = cur;
  struct timespec ts;
  uint64_t now;
  int i;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  now = (uint64_t) ts.tv_sec * 1000000000 + ts.tv_nsec;
  for (i = 0; was && (i < PART_MAX - 1) && g_part[i].name &&
              strcmp(g_part[i].name, was); i++);
  if (was)
    {
    g_part[i].name = was;
    g_part[i].ns += now - at;
    g_part[i].seen = 1;
    }
  cur = name;
  at = now;
  if (name)
    return was;
  g_part_on = 0;
  for (i = 0; i < PART_MAX; i++)
    if (g_part[i].seen)
      {
      point_note("tick64", g_part[i].name, g_part[i].ns / 1000);
      g_part[i].ns %= 1000;
      g_part[i].seen = 0;
      }
  return was;
}

static uint64_t point_sum(void)
{
  return g_noted;
}

/* a space in a name would cut its line */
static void point_lines(FILE *f)
{
  char *c, name[POINT_NAME];
  int i;
  stat_process(f, "process");
  for (i = 0; i < POINT_MAX; i++)
    if (g_point[i].kind)
      {
      memcpy(name, g_point[i].name, POINT_NAME);
      for (c = name; *c; c++)
        if ((*c <= ' ') || (*c > '~'))
          *c = '_';
      fprintf(f, "%s:%s nb %llu us %llu max_us %llu\n", g_point[i].kind, name,
              (unsigned long long) g_point[i].nb,
              (unsigned long long) g_point[i].us,
              (unsigned long long) g_point[i].max_us);
      }
}

void points_start(const char *path)
{
  static t_stat_file file = { point_lines, point_sum, 0, -1 };
  stat_file_start(&file, path);
}

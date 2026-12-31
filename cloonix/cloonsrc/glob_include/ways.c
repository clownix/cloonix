/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>

#include "io_clownix.h"
#include "ways.h"

#define SAY_LINES 32
#define SAY_LEN 400

/* each in its line of the cache */
static struct { pthread_mutex_t lock __attribute__((aligned(64))); }
       g_way[WAYS_NB_MAX];
static t_way *g_run;
static int g_nb;
/* the loop waits for the locks: a thread under a flood leaves them */
static int g_wanted;

static pthread_mutex_t g_say_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_say[SAY_LINES][SAY_LEN];
static int g_say_nb, g_say_more;

int ways_lanes(void)
{
  int nb = (int) sysconf(_SC_NPROCESSORS_ONLN);
  return (nb < 1) ? 1 : ((nb > LANES_MAX) ? LANES_MAX : nb);
}

/* its counters (flow_stat.h) are read as long as the process lives */
static void *way_run(void *id)
{
  g_run[(intptr_t) id](id);
  for (;;)
    pause();
  return NULL;
}

void ways_start(int nb, t_way *way, const char *kind, const char *name)
{
  sigset_t all, old;
  pthread_t th;
  int id, err;
  if (nb > WAYS_NB_MAX)
    KOUT("ERROR %s %s: %d threads, %d at most", kind, name, nb, WAYS_NB_MAX);
  g_run = way;
  for (g_nb = 0; g_nb < nb; g_nb++)
    pthread_mutex_init(&(g_way[g_nb].lock), NULL);
  sigfillset(&all);
  pthread_sigmask(SIG_BLOCK, &all, &old);
  for (id = 0; id < nb; id++)
    {
    err = pthread_create(&th, NULL, way_run, (void *) (intptr_t) id);
    if (!err)
      err = pthread_detach(th);
    if (err)
      KOUT("ERROR %s %s: no thread %d: %s", kind, name, id, strerror(err));
    }
  pthread_sigmask(SIG_SETMASK, &old, NULL);
}

void ways_enter(int id)
{
  while (__atomic_load_n(&g_wanted, __ATOMIC_ACQUIRE))
    usleep(100);
  pthread_mutex_lock(&(g_way[id].lock));
}

void ways_leave(int id)
{
  pthread_mutex_unlock(&(g_way[id].lock));
}

void ways_lock(void)
{
  int i;
  __atomic_store_n(&g_wanted, 1, __ATOMIC_RELEASE);
  for (i = 0; i < g_nb; i++)
    pthread_mutex_lock(&(g_way[i].lock));
  __atomic_store_n(&g_wanted, 0, __ATOMIC_RELEASE);
}

void ways_unlock(void)
{
  int i;
  for (i = 0; i < g_nb; i++)
    pthread_mutex_unlock(&(g_way[i].lock));
}

void thread_say(const char *fmt, ...)
{
  va_list ap;
  pthread_mutex_lock(&g_say_lock);
  if (g_say_nb < SAY_LINES)
    {
    va_start(ap, fmt);
    vsnprintf(g_say[g_say_nb++], SAY_LEN, fmt, ap);
    va_end(ap);
    }
  else
    g_say_more += 1;
  pthread_mutex_unlock(&g_say_lock);
}

void thread_say_flush(const char *kind, const char *name)
{
  static char say[SAY_LINES][SAY_LEN];
  int i, nb, more;
  pthread_mutex_lock(&g_say_lock);
  nb = g_say_nb;
  more = g_say_more;
  memcpy(say, g_say, nb * SAY_LEN);
  g_say_nb = 0;
  g_say_more = 0;
  pthread_mutex_unlock(&g_say_lock);
  for (i = 0; i < nb; i++)
    KERR("WARNING %s %s: %s", kind, name, say[i]);
  if (more)
    KERR("WARNING %s %s: %d more line(s) not said", kind, name, more);
}

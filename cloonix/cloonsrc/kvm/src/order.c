/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The orders of the server, lines on a unix socket: "<id> <order> ...",
   answered "<id> ok" or "<id> ko <why>" once done; what happens to the
   machine is told by "event <what>". */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <sys/socket.h>
#include "kvm.h"

#define LINE_LEN (PATH_MAX + 64)
#define CONN_MAX 8

typedef struct t_conn { int fd, len; unsigned born; char line[LINE_LEN]; }
        t_conn;
typedef struct t_save { int conn; unsigned born; char id[32], path[PATH_MAX]; }
        t_save;

static t_conn g_conn[CONN_MAX] = { [0 ... CONN_MAX - 1] = { .fd = -1 } };
static int g_listen;
static unsigned g_born;
static pthread_mutex_t g_say = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_saving = PTHREAD_MUTEX_INITIALIZER;
static t_image *g_root;

/* to a connection, if it is still the one of born; 0: whoever it is */
static void say(int conn, unsigned born, const char *fmt, ...)
{
  char txt[LINE_LEN];
  va_list ap;
  int n;
  va_start(ap, fmt);
  n = vsnprintf(txt, sizeof(txt) - 1, fmt, ap);
  va_end(ap);
  if (n > (int) sizeof(txt) - 2)
    n = sizeof(txt) - 2;
  txt[n++] = '\n';
  pthread_mutex_lock(&g_say);
  if ((g_conn[conn].fd >= 0) && ((!born) || (g_conn[conn].born == born)) &&
      (send(g_conn[conn].fd, txt, n, MSG_NOSIGNAL | MSG_DONTWAIT) != n))
    KERR("WARNING an answer was not taken: %.100s", txt);
  pthread_mutex_unlock(&g_say);
}

void order_event(const char *what)
{
  int i;
  for (i = 0; i < CONN_MAX; i++)
    say(i, 0, "event %s", what);
}

/* held by who ends the machine: a save comes to its end first */
void order_save_wait(void)
{
  pthread_mutex_lock(&g_saving);
}

static void *save(void *arg)
{
  t_save *s = (t_save *) arg;
  char why[PATH_MAX + 200];
  pthread_mutex_lock(&g_saving);
  if (image_save(g_root, s->path, why, sizeof(why)))
    say(s->conn, s->born, "%s ko %s", s->id, why);
  else
    say(s->conn, s->born, "%s ok", s->id);
  pthread_mutex_unlock(&g_saving);
  free(s);
  return NULL;
}

static void order(int conn, char *line)
{
  char id[32], what[32], state[32];
  t_save *s;
  int num, at = 0;
  if (sscanf(line, "%31s %31s %n", id, what, &at) < 2)
    {
    KERR("WARNING an order that is none: %.100s", line);
    return;
    }
  if ((!strcmp(what, "link")) && (sscanf(line + at, "%d %31s", &num, state) == 2)
      && ((!strcmp(state, "up")) || (!strcmp(state, "down"))))
    {
    if (net_link(num, !strcmp(state, "up")))
      say(conn, 0, "%s ko eth%d: %s", id, num, strerror(errno));
    else
      say(conn, 0, "%s ok", id);
    }
  else if ((!strcmp(what, "save")) && line[at])
    {
    s = calloc(1, sizeof(t_save));
    if (!s)
      KOUT("ERROR no memory");
    s->conn = conn;
    s->born = g_conn[conn].born;
    snprintf(s->id, sizeof(s->id), "%s", id);
    snprintf(s->path, sizeof(s->path), "%s", line + at);
    thread_go("save", save, s);
    }
  else if (!strcmp(what, "reset"))
    {
    say(conn, 0, "%s ok", id);
    pthread_mutex_lock(&g_dev);
    machine_reset();
    }
  else if (!strcmp(what, "hello"))
    say(conn, 0, "%s ok", id);
  else
    say(conn, 0, "%s ko no such order: %.100s", id, what);
}

static void heard(void *arg)
{
  t_conn *c = (t_conn *) arg;
  char *end;
  int n = recv(c->fd, c->line + c->len, LINE_LEN - 1 - c->len, MSG_DONTWAIT);
  if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    return;
  if ((n <= 0) || (c->len + n == LINE_LEN - 1))
    {
    if (n > 0)
      KERR("WARNING an order too long");
    pthread_mutex_lock(&g_say);
    loop_del(c->fd);
    close(c->fd);
    c->fd = -1;
    pthread_mutex_unlock(&g_say);
    return;
    }
  c->len += n;
  c->line[c->len] = 0;
  while ((end = strchr(c->line, '\n')))
    {
    *end++ = 0;
    order(c - g_conn, c->line);
    c->len -= end - c->line;
    memmove(c->line, end, c->len + 1);
    }
}

static void called(void *arg)
{
  int i, fd = accept4(g_listen, NULL, NULL, SOCK_CLOEXEC);
  (void) arg;
  if (fd < 0)
    return;
  for (i = 0; (i < CONN_MAX) && (g_conn[i].fd >= 0); i++)
    ;
  if (i == CONN_MAX)
    {
    KERR("WARNING more than %d who give orders", CONN_MAX);
    close(fd);
    return;
    }
  g_conn[i].len = 0;
  g_conn[i].born = ++g_born;
  g_conn[i].fd = fd;
  loop_add(fd, heard, &g_conn[i]);
}

/* those who listened before a reset listen still */
void order_init(char *path, t_image *root)
{
  char key[16];
  int i;
  g_root = root;
  g_listen = listen_at(path, "order");
  for (i = 0; i < CONN_MAX; i++)
    {
    snprintf(key, sizeof(key), "order%d", i);
    g_conn[i].fd = fd_kept(key);
    if (g_conn[i].fd >= 0)
      {
      g_conn[i].born = ++g_born;
      loop_add(g_conn[i].fd, heard, &g_conn[i]);
      }
    }
  loop_add(g_listen, called, NULL);
}

void order_keep(void)
{
  char key[16];
  int i;
  /* none closed until the exec */
  pthread_mutex_lock(&g_say);
  for (i = 0; i < CONN_MAX; i++)
    if (g_conn[i].fd >= 0)
      {
      snprintf(key, sizeof(key), "order%d", i);
      fd_keep(key, g_conn[i].fd);
      }
}

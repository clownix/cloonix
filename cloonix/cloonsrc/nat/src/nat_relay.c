/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The relay: the data of each tcp moved between its two sockets, the one of
   the nat and the one of the host, by splice through a pipe, never copied
   here. An end of data is passed as an end, a reset as a reset. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include "io_clownix.h"
#include "ways.h"
#include "flow_stat.h"
#include "nat_sock.h"
#include "nat.h"

/* what a direction moves before the others have their turn */
#define TURN_BYTES (1024 * 1024)
#define PIPE_BYTES (256 * 1024)
#define PIPES_KEPT 64
#define EVENTS 256

/* one direction: what it holds in its pipe, taken only while it holds any */
typedef struct t_dir
{
  int from, to;
  int pipe[2];
  int held, eof, shut, urgent;
} t_dir;

typedef struct t_pair
{
  t_dir d[2];
  uint32_t id;
  int dead, again;
  struct t_pair *next, *next_again;
} t_pair;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
/* given by the engine, given back to it: under the lock */
static t_pair *g_new, *g_done;
static int g_ep, g_new_ev, g_done_ev;
static t_pair *g_again;
static int g_pipe[PIPES_KEPT][2], g_pipes;

void sock_reset(int fd)
{
  struct linger l = { .l_onoff = 1, .l_linger = 0 };
  setsockopt(fd, SOL_SOCKET, SO_LINGER, &l, sizeof(l));
  close(fd);
}

static int pipe_take(t_dir *d)
{
  static t_say say;
  if (g_pipes)
    {
    g_pipes -= 1;
    memcpy(d->pipe, g_pipe[g_pipes], sizeof(d->pipe));
    return 0;
    }
  if (pipe2(d->pipe, O_NONBLOCK | O_CLOEXEC))
    {
    if (say_due(&say))
      thread_say("no pipe for a tcp, reset: %s", strerror(errno));
    d->pipe[0] = -1;
    return -1;
    }
  /* past the pages of its user the kernel gives less, enough to go on */
  fcntl(d->pipe[0], F_SETPIPE_SZ, PIPE_BYTES);
  return 0;
}

static void pipe_give(t_dir *d)
{
  if ((d->held == 0) && (g_pipes < PIPES_KEPT))
    {
    memcpy(g_pipe[g_pipes], d->pipe, sizeof(d->pipe));
    g_pipes += 1;
    }
  else
    {
    close(d->pipe[0]);
    close(d->pipe[1]);
    }
  d->pipe[0] = -1;
}

/* A splice stops for ever at the mark of an urgent byte: it is taken by hand
   and goes as the others. */
static ssize_t urgent_take(t_dir *d)
{
  int at = 0;
  char c;
  if ((!ioctl(d->from, SIOCATMARK, &at)) && at &&
      (recv(d->from, &c, 1, MSG_DONTWAIT) == 1))
    return write(d->pipe[1], &c, 1);
  errno = EAGAIN;
  return -1;
}

/* 1 with more to move, 0 to wait, -1 a socket in error */
static int dir_move(t_dir *d, uint64_t *moved, uint64_t *full)
{
  int turn = 0;
  ssize_t n;
  while (!d->shut)
    {
    if ((!d->held) && (!d->eof))
      {
      if (turn >= TURN_BYTES)
        return 1;
      if ((d->pipe[0] < 0) && pipe_take(d))
        return -1;
      n = splice(d->from, NULL, d->pipe[1], NULL, TURN_BYTES,
                 SPLICE_F_MOVE | SPLICE_F_NONBLOCK);
      if ((n < 0) && (errno == EAGAIN) && d->urgent)
        n = urgent_take(d);
      if (n > 0)
        {
        d->held = (int) n;
        turn += (int) n;
        FLOW_ADD(reads, 1);
        FLOW_ADD(bytes, n);
        }
      else
        {
        pipe_give(d);
        if (n == 0)
          d->eof = 1;
        else if (errno == EAGAIN)
          return 0;
        else if (errno != EINTR)
          return -1;
        }
      }
    if (d->held)
      {
      n = splice(d->pipe[0], NULL, d->to, NULL, d->held,
                 SPLICE_F_MOVE | SPLICE_F_NONBLOCK);
      if (n > 0)
        {
        d->held -= (int) n;
        __atomic_store_n(moved, *moved + (uint64_t) n, __ATOMIC_RELAXED);
        FLOW_ADD(writes, 1);
        }
      else if ((n < 0) && (errno == EAGAIN))
        {
        __atomic_store_n(full, *full + 1, __ATOMIC_RELAXED);
        FLOW_ADD(full, 1);
        return 0;
        }
      else if ((n == 0) || (errno != EINTR))
        return -1;
      }
    else if (d->eof)
      {
      if (d->pipe[0] >= 0)
        pipe_give(d);
      d->shut = 1;
      /* the other end gone meanwhile: its error is its own direction's */
      shutdown(d->to, SHUT_WR);
      }
    }
  return 0;
}

static void pair_end(t_pair *p, int broken)
{
  t_pair **at;
  int i;
  if (p->again)
    {
    for (at = &g_again; *at != p; at = &((*at)->next_again));
    *at = p->next_again;
    }
  for (i = 0; i < 2; i++)
    {
    if (p->d[i].pipe[0] >= 0)
      pipe_give(&(p->d[i]));
    if (broken)
      sock_reset(p->d[i].from);
    else
      close(p->d[i].from);
    }
  p->dead = 1;
}

/* a socket whose end was read has no read left to tell its reset */
static int end_broken(t_dir *d)
{
  int err = 0;
  socklen_t len = sizeof(err);
  return d->eof && !getsockopt(d->from, SOL_SOCKET, SO_ERROR, &err, &len) &&
         err;
}

static void pair_move(t_pair *p, uint32_t events)
{
  int a, b;
  if (events & EPOLLPRI)
    p->d[0].urgent = p->d[1].urgent = 1;
  a = dir_move(&(p->d[0]), &(g_st.to_host), &(g_st.host_full));
  b = (a < 0) ? -1 : dir_move(&(p->d[1]), &(g_st.to_guest),
                              &(g_st.guest_full));
  if ((a < 0) || (b < 0) ||
      ((events & EPOLLERR) && (end_broken(&(p->d[0])) ||
                               end_broken(&(p->d[1])))))
    pair_end(p, 1);
  else if (p->d[0].shut && p->d[1].shut)
    pair_end(p, 0);
  else if ((a || b) && !p->again)
    {
    p->again = 1;
    p->next_again = g_again;
    g_again = p;
    }
}

static void pairs_new(t_pair **dead)
{
  struct epoll_event e = { .events = EPOLLIN | EPOLLOUT | EPOLLRDHUP |
                                     EPOLLPRI | EPOLLET };
  uint64_t v;
  t_pair *p, *next;
  if (read(g_new_ev, &v, 8) != 8)
    return;
  pthread_mutex_lock(&g_lock);
  p = g_new;
  g_new = NULL;
  pthread_mutex_unlock(&g_lock);
  for (; p; p = next)
    {
    next = p->next;
    p->next = NULL;
    e.data.ptr = p;
    if (epoll_ctl(g_ep, EPOLL_CTL_ADD, p->d[0].from, &e) ||
        epoll_ctl(g_ep, EPOLL_CTL_ADD, p->d[1].from, &e))
      {
      thread_say("a tcp cannot be watched: %s", strerror(errno));
      pair_end(p, 1);
      p->next = *dead;
      *dead = p;
      }
    }
}

/* p moved, put in dead when it ends */
static void pair_turn(t_pair *p, uint32_t events, t_pair **dead)
{
  pair_move(p, events);
  if (p->dead)
    {
    p->next = *dead;
    *dead = p;
    }
}

static void *relay_loop(void *data)
{
  static struct epoll_event ev[EVENTS];
  uint64_t one = 1;
  t_pair *p, *next, *dead;
  int i, n;
  (void) data;
  flow_thread("nat-relay", -1);
  for (;;)
    {
    flow_turn();
    n = epoll_wait(g_ep, ev, EVENTS, g_again ? 0 : -1);
    flow_step(step_work);
    dead = NULL;
    for (i = 0; i < n; i++)
      {
      p = (t_pair *) ev[i].data.ptr;
      if (!p)
        pairs_new(&dead);
      else if (!p->dead)
        pair_turn(p, ev[i].events, &dead);
      }
    next = g_again;
    g_again = NULL;
    while ((p = next))
      {
      next = p->next_again;
      p->again = 0;
      pair_turn(p, 0, &dead);
      }
    if (dead)
      {
      pthread_mutex_lock(&g_lock);
      for (p = dead; p->next; p = p->next);
      p->next = g_done;
      g_done = dead;
      pthread_mutex_unlock(&g_lock);
      if (write(g_done_ev, &one, 8) != 8)
        thread_say("the end of a tcp not told: %s", strerror(errno));
      }
    }
  return NULL;
}

void relay_add(int in, int out, uint32_t id)
{
  uint64_t one = 1;
  t_pair *p = (t_pair *) calloc(1, sizeof(t_pair));
  if (!p)
    KOUT("ERROR out of memory");
  p->id = id;
  p->d[0].from = p->d[1].to = in;
  p->d[0].to = p->d[1].from = out;
  p->d[0].pipe[0] = p->d[1].pipe[0] = -1;
  pthread_mutex_lock(&g_lock);
  p->next = g_new;
  g_new = p;
  pthread_mutex_unlock(&g_lock);
  if (write(g_new_ev, &one, 8) != 8)
    thread_say("a tcp not given to the relay: %s", strerror(errno));
}

void relay_ended(void)
{
  uint64_t v;
  t_pair *p, *next;
  if (read(g_done_ev, &v, 8) != 8)
    return;
  pthread_mutex_lock(&g_lock);
  p = g_done;
  g_done = NULL;
  pthread_mutex_unlock(&g_lock);
  for (; p; p = next)
    {
    next = p->next;
    tcp_relay_ended(p->id);
    free(p);
    }
}

int relay_ended_fd(void)
{
  return g_done_ev;
}

void relay_start(void)
{
  struct epoll_event e = { .events = EPOLLIN };
  pthread_t t;
  g_ep = epoll_create1(EPOLL_CLOEXEC);
  g_new_ev = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  g_done_ev = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if ((g_ep < 0) || (g_new_ev < 0) || (g_done_ev < 0) ||
      epoll_ctl(g_ep, EPOLL_CTL_ADD, g_new_ev, &e) ||
      pthread_create(&t, NULL, relay_loop, NULL))
    KOUT("ERROR the relay cannot start: %s", strerror(errno));
}

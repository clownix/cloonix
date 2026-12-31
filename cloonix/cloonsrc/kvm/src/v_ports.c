/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The serial ports of the agents, each a unix socket here; and the source of
   randomness. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <sys/uio.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <linux/virtio_console.h>
#include <linux/virtio_ring.h>
#include "kvm.h"

#define PORT_QSIZE 128
#define NAME_LEN 64
#define TELL_MAX 64
/* An interrupt of a guest is the dearest thing here: under a flow toward its
   agent, FLOW_LEN since the last one, one per HOLD_US at most. That a write
   of its agent is over, nobody waits for it but when the queue is full: told
   DONE_US later at the latest. Both at once when half of a queue waits. */
#define FLOW_LEN 8192
#define HOLD_US 300
#define DONE_US 5000
#define HOLD_NB (PORT_QSIZE / 2)
/* the chains one read may fill: 128 kB */
#define FILL_MAX 32

/* A port of number i, from 1: the 0 is for a console. Its queues are 2i+2
   and 2i+3, those of the control 2 and 3. */
typedef struct t_port {
  char name[NAME_LEN];
  int listen, fd;                      /* fd: who is connected, -1 nobody */
  int open;                            /* by a program of the guest */
  int known;                           /* its driver has it */
  uint32_t came;                       /* since the last interrupt */
  uint64_t told_us;                    /* when it was */
  int flow;
  /* a chain on its way to a socket that is full */
  t_seg seg[SEGS_MAX];
  int head, nb, at_seg, full;
  uint32_t at;
  /* counted: the pieces each way, its socket full, no buffer of the guest */
  uint64_t reads, sends, fulls, no_room;
} t_port;

static t_vdev g_dev_ports;
static t_port g_port[PORTS_MAX + 1];
static int g_nb;
static struct { struct virtio_console_control c; char name[NAME_LEN]; int len; }
       g_tell[TELL_MAX];
static unsigned g_tell_in, g_tell_out;
static int g_timer;                    /* of the interrupts held */
static uint64_t g_timer_us;            /* 0: not set */

static void hold(t_vq *q, uint64_t due)
{
  struct itimerspec t;
  if (!q->due)
    q->due = due;
  if (g_timer_us && (g_timer_us <= q->due))
    return;
  g_timer_us = q->due;
  memset(&t, 0, sizeof(t));
  t.it_value.tv_sec = q->due / 1000000;
  t.it_value.tv_nsec = (q->due % 1000000) * 1000;
  if (timerfd_settime(g_timer, TFD_TIMER_ABSTIME, &t, NULL))
    KERR("WARNING agent ports: timer: %s", strerror(errno));
}

/* The interrupt of the chains given of q, its lock held: now, or held until
   due when that is later. 1 when it is told. */
static int irq_or_hold(t_vq *q, uint64_t now, uint64_t due)
{
  uint16_t nb = q->on ? q->u->idx - q->told : 0;
  if (!nb)
    return 0;
  if ((nb < HOLD_NB) && (due > now))
    {
    hold(q, due);
    return 0;
    }
  q->due = 0;
  vq_irq(&g_dev_ports, q);
  return 1;
}

/* toward the agent of the guest */
static void irq_in(t_port *p, t_vq *q)
{
  uint64_t now = now_us();
  if (irq_or_hold(q, now, p->flow ? p->told_us + HOLD_US : 0))
    {
    p->flow = (p->came >= FLOW_LEN);
    p->came = 0;
    p->told_us = now;
    }
}

static void port_read(void *arg);
static void port_write(t_port *p);

/* What waits to be told to the driver, as it gives buffers. */
static void tell_go(void)
{
  t_vq *q = &g_dev_ports.q[2];
  t_seg s[SEGS_MAX];
  int head, nb, len;
  pthread_mutex_lock(&q->lock);
  while ((g_tell_in != g_tell_out) && ((head = vq_take(q, s, &nb)) >= 0))
    {
    len = g_tell[g_tell_out % TELL_MAX].len;
    if ((uint32_t) len > s[0].len)
      len = s[0].len;
    memcpy(s[0].at, &g_tell[g_tell_out % TELL_MAX].c, len);
    vq_give(q, head, len);
    g_tell_out++;
    }
  vq_irq(&g_dev_ports, q);
  vq_waits(q);
  pthread_mutex_unlock(&q->lock);
}

static void tell(int id, int event, int value)
{
  int i = g_tell_in % TELL_MAX;
  if (g_tell_in - g_tell_out == TELL_MAX)
    {
    KERR("WARNING the driver of the agent ports does not listen");
    return;
    }
  g_tell[i].c.id = id;
  g_tell[i].c.event = event;
  g_tell[i].c.value = value;
  g_tell[i].len = sizeof(struct virtio_console_control);
  if (event == VIRTIO_CONSOLE_PORT_NAME)
    {
    strcpy(g_tell[i].name, g_port[id].name);
    g_tell[i].len += strlen(g_port[id].name) + 1;
    }
  g_tell_in++;
  tell_go();
}

static int chain_rest(t_port *p)
{
  return p->head >= 0;
}

/* the socket of a port is closed on the side of the host */
static void port_gone(t_port *p)
{
  if (p->fd < 0)
    return;
  loop_del(p->fd);
  close(p->fd);
  p->fd = -1;
  p->full = 0;
  if (p->known)
    tell(p - g_port, VIRTIO_CONSOLE_PORT_OPEN, 0);
  port_write(p);
  loop_add(p->listen, port_read, p);
}

static void port_write(t_port *p)
{
  t_vq *q = &g_dev_ports.q[2 * (p - g_port) + 3];
  int gone = 0;
  ssize_t n;
  if (p->full)
    return;
  pthread_mutex_lock(&q->lock);
  do
    {
    while (chain_rest(p) || ((p->head = vq_take(q, p->seg, &p->nb)) >= 0))
      {
      while (p->at_seg < p->nb)
        {
        t_seg *s = &p->seg[p->at_seg];
        /* written when nobody listens: lost */
        if ((p->fd < 0) || gone || s->in || (p->at == s->len))
          {
          p->at_seg++;
          p->at = 0;
          continue;
          }
        n = send(p->fd, s->at + p->at, s->len - p->at,
                 MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n > 0)
          {
          p->at += n;
          p->sends++;
          q->n.from_guest += n;
          }
        else if ((n < 0) && (errno == EAGAIN))
          {
          p->full = 1;
          p->fulls++;
          loop_out(p->fd, 1);
          goto end;
          }
        else if ((n < 0) && (errno != EINTR))
          gone = 1;
        }
      vq_give(q, p->head, 0);
      p->head = -1;
      p->at_seg = 0;
      p->at = 0;
      }
    } while (vq_waits(q));
end:
  irq_or_hold(q, 0, now_us() + DONE_US);
  pthread_mutex_unlock(&q->lock);
  if (gone)
    port_gone(p);
}

/* What waits in the socket, in the buffers the guest gives, those not used
   given back. The bytes read, 0 at its end, -1 and errno; ENOBUFS when the
   guest gives none. */
static ssize_t port_fill(t_port *p, t_vq *q)
{
  static t_seg s[SEGS_MAX];
  static struct iovec v[SEGS_MAX + FILL_MAX];
  int head[FILL_MAX], nb, i, k, nv = 0;
  uint64_t room[FILL_MAX];
  uint16_t first = q->last;
  ssize_t n;
  uint64_t rest, len;
  for (k = 0; (k < FILL_MAX) && (nv < FILL_MAX); k++)
    {
    head[k] = vq_take(q, s, &nb);
    if (head[k] < 0)
      break;
    for (i = room[k] = 0; i < nb; i++)
      if (s[i].in)
        {
        v[nv].iov_base = s[i].at;
        v[nv++].iov_len = s[i].len;
        room[k] += s[i].len;
        }
    }
  if (!nv)
    {
    /* chains with no room are of no use */
    for (i = 0; i < k; i++)
      vq_give(q, head[i], 0);
    errno = ENOBUFS;
    return -1;
    }
  n = readv(p->fd, v, (nv > SEGS_MAX) ? SEGS_MAX : nv);
  rest = (n > 0) ? n : 0;
  for (i = 0; (i < k) && rest; i++)
    {
    len = (rest < room[i]) ? rest : room[i];
    vq_give(q, head[i], len);
    rest -= len;
    }
  if (q->on)
    q->last = first + i;
  return n;
}

/* the other side has closed: only what it left can still come */
static int ended(int fd)
{
  struct pollfd f = { fd, POLLRDHUP, 0 };
  return poll(&f, 1, 0) > 0;
}

/* a call, what the host sends, or room again in its socket */
static void port_event(t_port *p)
{
  t_vq *q = &g_dev_ports.q[2 * (p - g_port) + 2];
  uint8_t c;
  ssize_t n = 1;
  if (p->fd < 0)
    {
    p->fd = accept4(p->listen, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (p->fd < 0)
      return;
    loop_del(p->listen);
    loop_add(p->fd, port_read, p);
    if (p->known)
      tell(p - g_port, VIRTIO_CONSOLE_PORT_OPEN, 1);
    return;
    }
  if (p->full)
    {
    p->full = 0;
    loop_out(p->fd, 0);
    port_write(p);
    if (p->fd < 0)
      return;
    }
  pthread_mutex_lock(&q->lock);
  while (p->open && (n > 0))
    {
    n = port_fill(p, q);
    if (n > 0)
      {
      p->came += n;
      p->reads++;
      }
    else if ((n < 0) && (errno == ENOBUFS))
      {
      /* no room in the guest: looked at again when it gives some */
      n = 1;
      if (!vq_waits(q))
        {
        p->no_room++;
        loop_in(p->fd, -1);
        break;
        }
      }
    }
  if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    n = 1;
  if (!p->open)
    {
    /* nobody reads in the guest: what comes waits in the socket until its
       end, then it is for nobody */
    n = recv(p->fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
    if (n > 0)
      {
      if (ended(p->fd))
        n = 0;
      else
        loop_in(p->fd, 0);
      }
    else if (n < 0)
      n = (errno == EAGAIN) || (errno == EINTR);
    }
  irq_in(p, q);
  pthread_mutex_unlock(&q->lock);
  if (n <= 0)
    port_gone(p);
}

static void port_read(void *arg)
{
  pthread_mutex_lock(&g_dev);
  port_event((t_port *) arg);
  pthread_mutex_unlock(&g_dev);
}

/* what the driver says of the ports */
static void heard(struct virtio_console_control *c)
{
  t_port *p;
  int i;
  if (c->event == VIRTIO_CONSOLE_DEVICE_READY)
    {
    for (i = 1; c->value && (i <= g_nb); i++)
      tell(i, VIRTIO_CONSOLE_PORT_ADD, 1);
    return;
    }
  if ((c->id < 1) || (c->id > (uint32_t) g_nb))
    return;
  p = &g_port[c->id];
  if ((c->event == VIRTIO_CONSOLE_PORT_READY) && c->value)
    {
    p->known = 1;
    tell(c->id, VIRTIO_CONSOLE_PORT_NAME, 1);
    if (p->fd >= 0)
      tell(c->id, VIRTIO_CONSOLE_PORT_OPEN, 1);
    }
  else if (c->event == VIRTIO_CONSOLE_PORT_OPEN)
    {
    p->open = c->value;
    if (c->id == 1)
      stats_step(step_agent);
    if (p->open && (p->fd >= 0))
      {
      loop_in(p->fd, 1);
      port_event(p);
      }
    }
}

/* the doorbell of a queue */
static void rung(void *arg)
{
  int i = (int) (intptr_t) arg, nb, head;
  t_vq *q = &g_dev_ports.q[i];
  struct virtio_console_control c;
  t_seg s[SEGS_MAX];
  t_port *p;
  vq_rung(q);
  pthread_mutex_lock(&g_dev);
  if (i == 2)
    tell_go();
  else if (i == 3)
    {
    do
      {
      for (;;)
        {
        pthread_mutex_lock(&q->lock);
        head = vq_take(q, s, &nb);
        memset(&c, 0, sizeof(c));
        if (head >= 0)
          {
          if (s[0].len >= sizeof(c))
            memcpy(&c, s[0].at, sizeof(c));
          vq_give(q, head, 0);
          vq_irq(&g_dev_ports, q);
          }
        pthread_mutex_unlock(&q->lock);
        if (head < 0)
          break;
        heard(&c);
        }
      } while (vq_waits(q));
    }
  else if (i > 3)
    {
    p = &g_port[(i - 2) / 2];
    if (i & 1)
      port_write(p);
    else if (p->fd >= 0)
      {
      loop_in(p->fd, 1);
      port_event(p);
      }
    }
  pthread_mutex_unlock(&g_dev);
}

/* the interrupts held that are due, and those due soon with them */
static void timer_rung(void *arg)
{
  uint64_t v, now = now_us();
  t_vq *q;
  int i, out;
  (void) arg;
  if ((read(g_timer, &v, 8) != 8) && (errno != EAGAIN))
    KERR("WARNING agent ports: timer: %s", strerror(errno));
  pthread_mutex_lock(&g_dev);
  g_timer_us = 0;
  for (i = 4; i < g_dev_ports.nq; i++)
    {
    q = &g_dev_ports.q[i];
    out = i & 1;
    pthread_mutex_lock(&q->lock);
    if (q->due && (q->due <= now + (out ? DONE_US / 2 : 0)))
      {
      q->due = 0;
      if (out)
        irq_or_hold(q, 0, 0);
      else
        irq_in(&g_port[(i - 2) / 2], q);
      }
    else if (q->due)
      hold(q, q->due);
    pthread_mutex_unlock(&q->lock);
    }
  pthread_mutex_unlock(&g_dev);
}

static void ports_stop(t_vdev *dev)
{
  int i;
  (void) dev;
  g_tell_in = g_tell_out = 0;
  for (i = 1; i <= g_nb; i++)
    {
    g_port[i].known = 0;
    g_port[i].open = 0;
    g_port[i].head = -1;
    g_port[i].at_seg = 0;
    g_port[i].at = 0;
    g_port[i].flow = 0;
    g_port[i].came = 0;
    }
}

int listen_at(char *path, const char *key)
{
  struct sockaddr_un a;
  int fd = fd_kept(key);
  if (fd >= 0)
    {
    fd_keep(key, fd);
    return fd;
    }
  memset(&a, 0, sizeof(a));
  a.sun_family = AF_UNIX;
  if (strlen(path) >= sizeof(a.sun_path))
    KOUT("ERROR a socket path too long: %s", path);
  strcpy(a.sun_path, path);
  unlink(path);
  fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if ((fd < 0) || bind(fd, (struct sockaddr *) &a, sizeof(a)) ||
      chmod(path, 0700) || listen(fd, 4))
    KOUT("ERROR socket %s: %s", path, strerror(errno));
  fd_keep(key, fd);
  return fd;
}

void port_add(char *name, char *path)
{
  t_port *p = &g_port[g_nb + 1];
  char key[NAME_LEN + 8];
  if (g_nb == PORTS_MAX)
    KOUT("ERROR more than %d agent ports", PORTS_MAX);
  g_nb++;
  snprintf(p->name, NAME_LEN, "%s", name);
  snprintf(key, sizeof(key), "p_%s", name);
  p->listen = listen_at(path, key);
  snprintf(key, sizeof(key), "c_%s", name);
  p->fd = fd_kept(key);
  p->head = -1;
}

/* who is connected stays so over a reset */
void ports_keep(void)
{
  char key[NAME_LEN + 8];
  int i;
  for (i = 1; i <= g_nb; i++)
    if (g_port[i].fd >= 0)
      {
      snprintf(key, sizeof(key), "c_%s", g_port[i].name);
      fd_keep(key, g_port[i].fd);
      }
}

void ports_init(void)
{
  struct virtio_console_config *c;
  int i;
  if (!g_nb)
    return;
  g_dev_ports.name = "ports";
  g_dev_ports.type = 3;
  g_dev_ports.nq = 2 * (g_nb + 2);
  g_dev_ports.qsize = PORT_QSIZE;
  g_dev_ports.offers = 1ULL << VIRTIO_CONSOLE_F_MULTIPORT;
  c = (struct virtio_console_config *) g_dev_ports.cfg;
  c->max_nr_ports = g_nb + 1;
  g_dev_ports.cfg_len = sizeof(*c);
  g_dev_ports.stop = ports_stop;
  virtio_add(&g_dev_ports, 0x078000, NEXT_SLOT);
  g_timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
  if (g_timer < 0)
    KOUT("ERROR timerfd: %s", strerror(errno));
  loop_add(g_timer, timer_rung, NULL);
  for (i = 0; i < g_dev_ports.nq; i++)
    loop_add(g_dev_ports.q[i].kick, rung, (void *) (intptr_t) i);
  for (i = 1; i <= g_nb; i++)
    loop_add((g_port[i].fd < 0) ? g_port[i].listen : g_port[i].fd, port_read,
             &g_port[i]);
}

void ports_stats(void)
{
  int i;
  for (i = 1; i <= g_nb; i++)
    {
    stats_line("port", i);
    stats_put("reads", g_port[i].reads);
    stats_put("sends", g_port[i].sends);
    stats_put("full", g_port[i].fulls);
    stats_put("no_room", g_port[i].no_room);
    }
}

/* the randomness of the host */
static t_vdev g_rng;

static uint32_t random_given(t_vdev *dev, t_seg *s, int nb)
{
  uint32_t len = 0;
  ssize_t n;
  int i;
  (void) dev;
  for (i = 0; i < nb; i++)
    if (s[i].in)
      {
      n = getrandom(s[i].at, (s[i].len > 256) ? 256 : s[i].len, 0);
      if (n > 0)
        len += n;
      if (n < (ssize_t) s[i].len)
        break;
      }
  return len;
}

static void rng_rung(void *arg)
{
  (void) arg;
  vq_serve(&g_rng, &g_rng.q[0], random_given);
}

void rng_add(void)
{
  g_rng.name = "rng";
  g_rng.type = 4;
  g_rng.nq = 1;
  g_rng.qsize = 16;
  virtio_add(&g_rng, 0x00FF00, NEXT_SLOT);
  loop_add(g_rng.q[0].kick, rng_rung, NULL);
}

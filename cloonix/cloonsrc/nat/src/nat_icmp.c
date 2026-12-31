/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The pings: those of the gateway answered here, the others sent by a ping
   socket of the host for each, which gives it its identifier. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/socket.h>

#include "io_clownix.h"
#include "ways.h"
#include "nat_sock.h"
#include "nat.h"

#define PINGS_MAX 1024
#define IDLE_SECS 30
#define DATA_MAX 65000

typedef struct t_ping
{
  struct t_ping *next;
  /* the ports: the identifier, 0 */
  t_key k;
  uint8_t mac[6];
  int fd;
  time_t seen;
  t_ev ev;
} t_ping;

static t_ping *g_ping;
static int g_nb;

/* an echo reply, its id, sequence and data at ic + 4 */
static void reply(const t_key *k, const uint8_t *mac, const uint8_t *data,
                  int len)
{
  static const struct virtio_net_hdr none;
  static uint8_t f[ETH_LEN + 40 + 4 + DATA_MAX];
  struct virtio_net_hdr h = none;
  int v4 = addr_v4(&(k->g));
  uint8_t *ic = pkt_head(f, k, mac, v4 ? IPPROTO_ICMP : IPPROTO_ICMPV6,
                         4 + len);
  ic[0] = v4 ? 0 : 129;
  ic[1] = 0;
  put16(ic + 2, 0);
  memcpy(ic + 4, data, len);
  sum_put(ic + 2, sum_end(v4 ? 0 : pkt_pseudo(k, IPPROTO_ICMPV6, 4 + len), ic,
          4 + len));
  to_guest(&h, f, (int) (ic - f) + 4 + len);
}

static void ping_cb(void *arg, uint32_t events)
{
  static uint8_t buf[4 + DATA_MAX];
  t_ping *p = (t_ping *) arg;
  int n, v4 = addr_v4(&(p->k.g));
  (void) events;
  while ((n = (int) recv(p->fd, buf, sizeof(buf), MSG_DONTWAIT)) > 0)
    {
    if ((n < 8) || (buf[0] != (v4 ? 0 : 129)) ||
        (n > NAT_MTU - (v4 ? 20 : 40)))
      continue;
    memcpy(buf + 4, &(p->k.gport), 2);
    reply(&(p->k), p->mac, buf + 4, n - 4);
    }
}

static t_ping *ping_new(const t_key *k)
{
  static t_say say;
  struct sockaddr_storage sa;
  t_ping *p;
  int len, fd;
  if (g_nb >= PINGS_MAX)
    {
    if (say_due(&say))
      thread_say("%d pings at one time, no more is taken", g_nb);
    return NULL;
    }
  fd = host_sock(addr_v4(&(k->p)) ? nat_sock_ping4 : nat_sock_ping6);
  if (fd < 0)
    return NULL;
  len = peer_of(k, &sa);
  if (connect(fd, (struct sockaddr *) &sa, len))
    {
    close(fd);
    return NULL;
    }
  p = (t_ping *) calloc(1, sizeof(t_ping));
  if (!p)
    KOUT("ERROR out of memory");
  p->k = *k;
  p->fd = fd;
  p->ev.cb = ping_cb;
  p->ev.arg = p;
  p->next = g_ping;
  g_ping = p;
  g_nb += 1;
  ev_add(fd, &(p->ev), EPOLLIN);
  return p;
}

void icmp_from_guest(t_pkt *pkt)
{
  uint8_t *ic = pkt->f + pkt->l4;
  int len = pkt->end - pkt->l4;
  static t_say say;
  t_ping *p;
  t_key k = pkt->k;
  if ((len < 8) || (len > DATA_MAX) || (ic[0] != (pkt->v4 ? 8 : 128)))
    return;
  if (addr_same(&(k.p), pkt->v4 ? &g_gw4 : &g_gw6))
    {
    reply(&k, pkt->f + 6, ic + 4, len - 4);
    return;
    }
  memcpy(&(k.gport), ic + 4, 2);
  for (p = g_ping; p && memcmp(&(p->k), &k, sizeof(k)); p = p->next);
  if (!p)
    p = ping_new(&k);
  if (!p)
    return;
  p->seen = g_now;
  memcpy(p->mac, pkt->f + 6, 6);
  /* no route, or the error of the one before: nothing comes back, as on a
     wire */
  if ((send(p->fd, ic, len, MSG_DONTWAIT | MSG_NOSIGNAL) < 0) &&
      (errno != EAGAIN) && (errno != ENETUNREACH) && (errno != EHOSTUNREACH) &&
      (errno != ECONNREFUSED) && (errno != EMSGSIZE) && say_due(&say))
    thread_say("ping %s: %s", addr_txt(&(k.p)), strerror(errno));
}

void icmp_tick(void)
{
  t_ping *p, **at = &g_ping;
  while ((p = *at))
    {
    if (g_now - p->seen <= IDLE_SECS)
      {
      at = &(p->next);
      continue;
      }
    *at = p->next;
    ev_del(p->fd);
    close(p->fd);
    g_nb -= 1;
    ev_free(p);
    }
}

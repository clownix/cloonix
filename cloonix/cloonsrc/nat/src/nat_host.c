/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The sockets of the host, opened by proxymous, which runs there: a few of
   each kind are kept ahead. The published ports come the same way, and what
   the guests are told of the host. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "ways.h"
#include "nat_sock.h"
#include "nat.h"

/* asked again below the half */
static const int g_ahead[nat_sock_kinds] = { 64, 16, 32, 8, 4, 4 };
#define INFO_SECS 10
#define MAX_PUBS 256

typedef struct t_pub
{
  int fd, port;
  uint32_t id;
  t_udps *udp;
  t_ev ev;
} t_pub;

t_nat_info g_info;
static int g_fd = -1, g_linked;
static t_ev g_ev;
static int g_pool[nat_sock_kinds][NAT_SOCK_MAX], g_nb[nat_sock_kinds];
static int g_asked[nat_sock_kinds], g_told[nat_sock_kinds];
static t_pub g_pub[MAX_PUBS];
/* the nameservers the host had, by their place: its network changes, a guest
   keeps the address the dhcp gave it */
#define DNS_WAS (8 * NAT_DNS_MAX)
static uint32_t g_was[DNS_WAS];

static int dns_place(const uint32_t *in, int nb, uint32_t ip)
{
  while (nb-- && (in[nb] != ip));
  return nb;
}

static void dns_keep(void)
{
  static int at;
  if (dns_place(g_was, DNS_WAS, g_info.dns4[0]) >= 0)
    return;
  memcpy(g_was + at, g_info.dns4, sizeof(g_info.dns4));
  at = (at + NAT_DNS_MAX) % DNS_WAS;
}

uint32_t host_dns(uint32_t ip)
{
  int i = dns_place(g_was, DNS_WAS, ip);
  if ((i < 0) || (!g_info.nb4) ||
      (dns_place(g_info.dns4, g_info.nb4, ip) >= 0))
    return ip;
  return g_info.dns4[(i % NAT_DNS_MAX) % g_info.nb4];
}

static void ask(int kind, int nb)
{
  t_nat_sock m = { .kind = kind, .nb = nb };
  if (g_fd < 0)
    return;
  if (send(g_fd, &m, sizeof(m), MSG_NOSIGNAL) == sizeof(m))
    {
    if (kind < nat_sock_kinds)
      g_asked[kind] = 1;
    }
  else if (errno != EAGAIN)
    thread_say("nothing can be asked of proxymous: %s", strerror(errno));
}

static void fill(int kind)
{
  if ((!g_asked[kind]) && (g_nb[kind] <= g_ahead[kind] / 2))
    ask(kind, g_ahead[kind] - g_nb[kind]);
}

/* a socket of that kind, -1 for none yet: tcp_socks and the next datagram
   have it when it comes */
int host_sock(int kind)
{
  int fd = -1;
  if (g_nb[kind])
    fd = g_pool[kind][--g_nb[kind]];
  fill(kind);
  return fd;
}

static void pub_cb(void *arg, uint32_t events)
{
  t_pub *p = (t_pub *) arg;
  (void) events;
  tcp_published(p->fd, p->port);
}

static void pub_add(t_nat_sock *m, int fd)
{
  t_pub *p;
  for (p = g_pub; (p < g_pub + MAX_PUBS) && p->id; p++);
  if (p == g_pub + MAX_PUBS)
    {
    thread_say("published port %d: past %d ports", m->host, MAX_PUBS);
    close(fd);
    return;
    }
  p->fd = fd;
  p->id = m->id;
  p->port = m->guest;
  p->udp = NULL;
  if (m->udp)
    p->udp = udp_published(fd, m->guest);
  else
    {
    p->ev.cb = pub_cb;
    p->ev.arg = p;
    ev_add(fd, &(p->ev), EPOLLIN);
    }
}

static void pub_del(uint32_t id)
{
  t_pub *p;
  for (p = g_pub; p < g_pub + MAX_PUBS; p++)
    if (p->id == id)
      {
      if (p->udp)
        udp_unpublished(p->udp);
      else
        {
        ev_del(p->fd);
        close(p->fd);
        }
      memset(p, 0, sizeof(t_pub));
      }
}

int host_published(void)
{
  int i;
  for (i = 0; (i < MAX_PUBS) && !g_pub[i].id; i++);
  return (i < MAX_PUBS);
}

/* a message, the sockets that came with it */
static void given(t_nat_sock *m, int *fds, int nb)
{
  static const char *name[nat_sock_kinds] = { "tcp", "tcp of ipv6", "udp",
                                              "udp of ipv6", "ping",
                                              "ping of ipv6" };
  int i;
  if (m->kind < nat_sock_kinds)
    {
    g_asked[m->kind] = 0;
    for (i = 0; i < nb; i++)
      {
      if (g_nb[m->kind] < NAT_SOCK_MAX)
        g_pool[m->kind][g_nb[m->kind]++] = fds[i];
      else
        close(fds[i]);
      }
    if (m->err && !g_told[m->kind])
      {
      g_told[m->kind] = 1;
      /* a host without ipv6 is no fault */
      if (m->err != EAFNOSUPPORT)
        thread_say("the host opens no %s socket: %s%s", name[m->kind],
                   strerror(m->err), (m->kind >= nat_sock_ping4) ?
                   ", the guests ping the nat only "
                   "(net.ipv4.ping_group_range)" : "");
      }
    if (nb && (m->kind <= nat_sock_tcp6))
      tcp_socks(nb);
    }
  else if ((m->kind == nat_sock_pub_add) && (nb == 1))
    pub_add(m, fds[0]);
  else if (m->kind == nat_sock_pub_del)
    pub_del(m->id);
  else if (m->kind == nat_sock_info)
    {
    if (memcmp(&g_info, &(m->info), sizeof(g_info)))
      {
      dns_keep();
      g_info = m->info;
      g_info.search[NAT_SEARCH_MAX - 1] = 0;
      g_info.nb4 = (g_info.nb4 > NAT_DNS_MAX) ? 0 : g_info.nb4;
      g_info.nb6 = (g_info.nb6 > NAT_DNS_MAX) ? 0 : g_info.nb6;
      lan_info();
      }
    }
  else
    thread_say("a message of proxymous it does not know: %d, %d sockets",
               m->kind, nb);
}

static void host_cb(void *arg, uint32_t events)
{
  char ctl[CMSG_SPACE(NAT_SOCK_MAX * sizeof(int))]
       __attribute__((aligned(sizeof(struct cmsghdr))));
  t_nat_sock m;
  struct iovec iov = { &m, sizeof(m) };
  struct msghdr mh;
  struct cmsghdr *c;
  int fds[NAT_SOCK_MAX], nb;
  ssize_t n;
  (void) arg;
  (void) events;
  for (;;)
    {
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = ctl;
    mh.msg_controllen = sizeof(ctl);
    n = recvmsg(g_fd, &mh, MSG_CMSG_CLOEXEC | MSG_DONTWAIT);
    if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
      return;
    /* proxymous gone: the link of the main thread with it ends the nat */
    if (n != sizeof(m))
      {
      ev_del(g_fd);
      close(g_fd);
      g_fd = -1;
      return;
      }
    nb = 0;
    for (c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c))
      if ((c->cmsg_level == SOL_SOCKET) && (c->cmsg_type == SCM_RIGHTS))
        {
        nb = (int) ((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
        memcpy(fds, CMSG_DATA(c), nb * sizeof(int));
        }
    given(&m, fds, nb);
    }
}

void host_tick(void)
{
  int i;
  if (g_fd < 0)
    return;
  if ((g_now % INFO_SECS) == 0)
    ask(nat_sock_info, 0);
  for (i = 0; i < nat_sock_kinds; i++)
    if (!g_told[i])
      fill(i);
}

int host_linked(void)
{
  return __atomic_load_n(&g_linked, __ATOMIC_ACQUIRE);
}

/* its length was checked at the start of the nat; proxymous may listen there
   a moment after: 0 to try again */
int host_connect(char *sock_path)
{
  struct sockaddr_un a = { .sun_family = AF_UNIX };
  int i, fd;
  if (g_linked)
    return 1;
  fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  strncpy(a.sun_path, sock_path, sizeof(a.sun_path) - 1);
  if ((fd < 0) || connect(fd, (struct sockaddr *) &a, sizeof(a)))
    {
    if (fd >= 0)
      close(fd);
    return 0;
    }
  g_fd = fd;
  g_ev.cb = host_cb;
  ev_add(g_fd, &g_ev, EPOLLIN);
  for (i = 0; i < nat_sock_kinds; i++)
    fill(i);
  __atomic_store_n(&g_linked, 1, __ATOMIC_RELEASE);
  return 1;
}

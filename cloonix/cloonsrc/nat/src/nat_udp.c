/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The udp of the lan: a socket of the host for each port of each machine,
   its peers told apart by their address. The datagrams of one size in a row
   leave and come as one large one, which the kernel cuts and joins. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <netinet/udp.h>
#include <linux/errqueue.h>

#include "io_clownix.h"
#include "ways.h"
#include "flow_stat.h"
#include "nat_sock.h"
#include "nat.h"

#ifndef UDP_SEGMENT
#define UDP_SEGMENT 103
#endif
#ifndef UDP_GRO
#define UDP_GRO 104
#endif
#define GSO_UDP_L4 5

#define BUCKETS 16384
#define FLOWS_MAX 16384
#define IDLE_SECS 180
/* at least, when its room is wanted */
#define IDLE_SHORT_SECS 10
#define RUN_MAX 64
#define RUN_BYTES 65000
#define READS 32
#define HEAD_ROOM 128
#define SOCK_BYTES (4 * 1024 * 1024)

/* a socket of the host */
typedef struct t_udps
{
  struct t_udps *next;
  /* its machine and port, the peer all zero, but for a nameserver that has
     moved: a socket of its own, connected; of a published port, any */
  t_key k;
  int fd, v4, port, flows, alone;
  t_ev ev;
} t_udps;

/* a machine and one of its peers */
typedef struct t_udpf
{
  struct t_udpf *next;
  t_key k;
  t_udps *s;
  struct sockaddr_storage to;
  socklen_t to_len;
  uint8_t mac[6];
  time_t seen;
} t_udpf;

static t_udpf *g_flow[BUCKETS];
static t_udps *g_sock[BUCKETS];
static int g_nb;

/* the run on its way to the host */
static t_udpf *g_run;
static struct iovec g_iov[RUN_MAX];
static int g_run_nb, g_run_bytes, g_run_size;

static t_udpf *flow_find(const t_key *k)
{
  t_udpf *fl = g_flow[key_hash(k) % BUCKETS];
  while (fl && memcmp(&(fl->k), k, sizeof(*k)))
    fl = fl->next;
  return fl;
}

/* one flow less on a socket, which goes with the last */
static void sock_less(t_udps *s)
{
  t_udps **at = &(g_sock[key_hash(&(s->k)) % BUCKETS]);
  s->flows -= 1;
  if (s->flows || s->port)
    return;
  while (*at && (*at != s))
    at = &((*at)->next);
  if (*at)
    *at = s->next;
  ev_del(s->fd);
  /* an event of this turn may still name it */
  s->ev.cb = NULL;
  close(s->fd);
  ev_free(s);
}

static void flow_free(t_udpf *fl)
{
  t_udpf **at = &(g_flow[key_hash(&(fl->k)) % BUCKETS]);
  while (*at != fl)
    at = &((*at)->next);
  *at = fl->next;
  g_nb -= 1;
  ST_ADD(udp_open, -1);
  sock_less(fl->s);
  ev_free(fl);
}

/* the flows of nb buckets from at on, that said nothing for that long */
static void idle_free(uint32_t at, uint32_t nb, int secs)
{
  t_udpf *fl, *next;
  for (; nb; nb--, at++)
    for (fl = g_flow[at]; fl; fl = next)
      {
      next = fl->next;
      if (g_now - fl->seen > secs)
        flow_free(fl);
      }
}

static t_udpf *flow_new(const t_key *k, t_udps *s,
                        const struct sockaddr_storage *to, socklen_t len)
{
  static t_say say;
  static time_t last;
  uint32_t h = key_hash(k) % BUCKETS;
  t_udpf *fl;
  s->flows += 1;
  if ((g_nb >= FLOWS_MAX) && (last != g_now))
    {
    last = g_now;
    idle_free(0, BUCKETS, IDLE_SHORT_SECS);
    }
  if (g_nb >= FLOWS_MAX)
    {
    if (say_due(&say))
      thread_say("%d flows of udp at one time, no more is taken", g_nb);
    sock_less(s);
    return NULL;
    }
  fl = (t_udpf *) calloc(1, sizeof(t_udpf));
  if (!fl)
    KOUT("ERROR out of memory");
  fl->k = *k;
  fl->s = s;
  fl->to = *to;
  fl->to_len = len;
  fl->seen = g_now;
  fl->next = g_flow[h];
  g_flow[h] = fl;
  g_nb += 1;
  ST_ADD(udp_open, 1);
  ST_ADD(udp_all, 1);
  return fl;
}

/* the peer of a socket of a machine as this machine calls it */
static void peer_name(const struct sockaddr_storage *sa, t_key *k)
{
  const struct sockaddr_in *a4 = (const struct sockaddr_in *) sa;
  const struct sockaddr_in6 *a6 = (const struct sockaddr_in6 *) sa;
  if (sa->ss_family == AF_INET)
    {
    k->pport = a4->sin_port;
    if (a4->sin_addr.s_addr == htonl(INADDR_LOOPBACK))
      k->p = g_gw4;
    else
      addr_set4(&(k->p), a4->sin_addr.s_addr);
    }
  else
    {
    k->pport = a6->sin6_port;
    if (IN6_IS_ADDR_LOOPBACK(&(a6->sin6_addr)))
      k->p = g_gw6;
    else
      memcpy(k->p.a, &(a6->sin6_addr), 16);
    }
}

/* of whom a datagram, or an error, of a socket of a machine is */
static t_udpf *peer_flow(t_udps *s, const struct sockaddr_storage *sa)
{
  t_key k = s->k;
  if (!k.pport)
    peer_name(sa, &k);
  return flow_find(&k);
}

/* a peer of a published port, its flow made at its first datagram */
static t_udpf *pub_flow(t_udps *s, const struct sockaddr_storage *sa,
                        socklen_t len)
{
  t_udpf *fl;
  t_key k;
  int i;
  k.g = lan_served();
  k.gport = htons((uint16_t) s->port);
  peer_seen(sa, &(k.p), &(k.pport));
  for (i = 0; i < 100; i++)
    {
    fl = flow_find(&k);
    if (!fl)
      {
      fl = flow_new(&k, s, sa, len);
      if (fl)
        lan_mac(&(k.g), fl->mac);
      return fl;
      }
    if ((fl->s == s) && !memcmp(&(fl->to), sa, len))
      return fl;
    /* two peers the machine cannot tell apart: another port for one */
    k.pport = htons((uint16_t) (ntohs(k.pport) * 31 + 7919));
    }
  return NULL;
}

/* n bytes for a machine, one datagram, or many of size, in nb pieces from
   iov[2] on, the two before are for the headers */
static void udp_tx(t_udpf *fl, struct iovec *iov, int nb, int n, int size)
{
  int v4 = addr_v4(&(fl->k.g)), l4 = ETH_LEN + (v4 ? 20 : 40);
  uint8_t f[ETH_LEN + 40 + 8], *u;
  struct virtio_net_hdr h;
  memset(&h, 0, sizeof(h));
  u = pkt_head(f, &(fl->k), fl->mac, IPPROTO_UDP, 8 + n);
  memcpy(u, &(fl->k.pport), 2);
  memcpy(u + 2, &(fl->k.gport), 2);
  put16(u + 4, 8 + n);
  sum_put(u + 6, sum_fold(pkt_pseudo(&(fl->k), IPPROTO_UDP, 8 + n)));
  h.flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
  h.csum_start = (uint16_t) l4;
  h.csum_offset = 6;
  if (size && (n > size))
    {
    h.gso_type = GSO_UDP_L4;
    h.gso_size = (uint16_t) size;
    h.hdr_len = (uint16_t) (l4 + 8);
    }
  iov[0].iov_base = &h;
  iov[0].iov_len = sizeof(h);
  iov[1].iov_base = f;
  iov[1].iov_len = l4 + 8;
  to_guest_iov(iov, 2 + nb, (int) sizeof(h) + l4 + 8 + n);
}

/* a datagram over the mtu, in fragments, its checksum made whole */
static void frag_tx(t_udpf *fl, uint8_t *data, int n)
{
  static const struct virtio_net_hdr none;
  static uint32_t id;
  int v4 = addr_v4(&(fl->k.g)), all = 8 + n, at, len, ext = v4 ? 0 : 8;
  int max = (NAT_MTU - (v4 ? 20 : 40) - ext) & ~7, more;
  uint8_t f[ETH_LEN + NAT_MTU], *u = data - 8, *o, *ip = f + ETH_LEN;
  struct virtio_net_hdr h;
  uint16_t s;
  memcpy(u, &(fl->k.pport), 2);
  memcpy(u + 2, &(fl->k.gport), 2);
  put16(u + 4, all);
  put16(u + 6, 0);
  s = sum_end(pkt_pseudo(&(fl->k), IPPROTO_UDP, all), u, all);
  sum_put(u + 6, s ? s : 0xffff);
  id += 1;
  for (at = 0; at < all; at += len)
    {
    len = (all - at > max) ? max : all - at;
    more = (at + len < all);
    o = pkt_head(f, &(fl->k), fl->mac, v4 ? IPPROTO_UDP : 44, ext + len);
    if (v4)
      {
      put16(ip + 4, id);
      put16(ip + 6, (more ? 0x2000 : 0) | (at / 8));
      put16(ip + 10, 0);
      sum_put(ip + 10, sum_end(0, ip, 20));
      }
    else
      {
      o[0] = IPPROTO_UDP;
      o[1] = 0;
      put16(o + 2, at | more);
      put32(o + 4, id);
      }
    memcpy(o + ext, u + at, len);
    h = none;
    to_guest(&h, f, (int) (o - f) + ext + len);
    }
}

/* the run on its way to a machine: datagrams of one size, the last one
   shorter or not */
static t_udpf *g_in;
static struct iovec g_in_iov[2 + RUN_MAX];
static int g_in_nb, g_in_bytes, g_in_size;

static void in_flush(void)
{
  if (g_in)
    udp_tx(g_in, g_in_iov, g_in_nb, g_in_bytes, g_in_size);
  g_in = NULL;
  g_in_nb = 0;
  g_in_bytes = 0;
}

static void in_add(t_udpf *fl, uint8_t *data, int n)
{
  if ((fl != g_in) || (!g_uso) || (g_in_nb == RUN_MAX) || (n > g_in_size) ||
      (n == 0) || (g_in_bytes + n > RUN_BYTES))
    {
    in_flush();
    g_in = fl;
    g_in_size = n;
    }
  g_in_iov[2 + g_in_nb].iov_base = data;
  g_in_iov[2 + g_in_nb].iov_len = n;
  g_in_nb += 1;
  g_in_bytes += n;
  if ((n < g_in_size) || (n == 0))
    in_flush();
}

/* what came of the host for a machine: n bytes, datagrams of size or one */
static void udp_out(t_udpf *fl, uint8_t *data, int n, int size)
{
  int i, len;
  if (fl->mac[0] & 1)
    lan_mac(&(fl->k.g), fl->mac);
  if (n > NAT_MTU - 8 - (addr_v4(&(fl->k.g)) ? 20 : 40))
    {
    if (!size)
      {
      in_flush();
      frag_tx(fl, data, n);
      return;
      }
    if (size > NAT_MTU - 8 - (addr_v4(&(fl->k.g)) ? 20 : 40))
      {
      in_flush();
      for (i = 0; i < n; i += len)
        {
        len = (n - i > size) ? size : n - i;
        frag_tx(fl, data + i, len);
        }
      return;
      }
    }
  if (!size)
    size = n;
  i = 0;
  do
    {
    len = (n - i > size) ? size : n - i;
    in_add(fl, data + i, len);
    i += len;
    }
  while (i < n);
}

/* an error of the host for what a machine sent: the icmp it made */
static void sock_errors(t_udps *s)
{
  char ctl[256] __attribute__((aligned(8)));
  uint8_t data[512];
  struct sockaddr_storage sa;
  struct iovec iov = { data, sizeof(data) };
  struct msghdr mh;
  struct cmsghdr *c;
  struct sock_extended_err *e;
  t_udpf *fl;
  int i, n;
  for (i = 0; i < READS; i++)
    {
    memset(&mh, 0, sizeof(mh));
    memset(&sa, 0, sizeof(sa));
    mh.msg_name = &sa;
    mh.msg_namelen = sizeof(sa);
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = ctl;
    mh.msg_controllen = sizeof(ctl);
    n = (int) recvmsg(s->fd, &mh, MSG_ERRQUEUE | MSG_DONTWAIT);
    if (n < 0)
      {
      if (errno != EAGAIN)
        thread_say("the errors of an udp not read: %s", strerror(errno));
      return;
      }
    e = NULL;
    for (c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c))
      if (((c->cmsg_level == IPPROTO_IP) && (c->cmsg_type == IP_RECVERR)) ||
          ((c->cmsg_level == IPPROTO_IPV6) &&
           (c->cmsg_type == IPV6_RECVERR)))
        e = (struct sock_extended_err *) CMSG_DATA(c);
    if ((!e) || (s->port))
      continue;
    fl = peer_flow(s, &sa);
    if (!fl)
      continue;
    if ((e->ee_origin == SO_EE_ORIGIN_ICMP) ||
        (e->ee_origin == SO_EE_ORIGIN_ICMP6))
      pkt_icmp_error(&(fl->k), IPPROTO_UDP, data, n, e->ee_type, e->ee_code,
                     e->ee_info);
    else if (e->ee_errno == EMSGSIZE)
      pkt_icmp_error(&(fl->k), IPPROTO_UDP, data, n, s->v4 ? 3 : 2,
                     s->v4 ? 4 : 0, e->ee_info);
    else if ((e->ee_errno == ENETUNREACH) || (e->ee_errno == EHOSTUNREACH))
      pkt_icmp_error(&(fl->k), IPPROTO_UDP, data, n, s->v4 ? 3 : 1, 0, 0);
    }
}

static void sock_cb(void *arg, uint32_t events)
{
  /* a page each is touched as long as nothing larger comes */
  static uint8_t buf[READS][HEAD_ROOM + 65536];
  static char ctl[READS][CMSG_SPACE(sizeof(int))]
              __attribute__((aligned(8)));
  static struct sockaddr_storage sa[READS];
  static struct iovec iov[READS];
  static struct mmsghdr m[READS];
  t_udps *s = (t_udps *) arg;
  struct cmsghdr *c;
  t_udpf *fl;
  int i, n, nb, nb_dg, size;
  if (events & EPOLLERR)
    sock_errors(s);
  memset(sa, 0, sizeof(sa));
  for (i = 0; i < READS; i++)
    {
    iov[i].iov_base = buf[i] + HEAD_ROOM;
    iov[i].iov_len = 65536;
    memset(&(m[i]), 0, sizeof(m[i]));
    m[i].msg_hdr.msg_name = &(sa[i]);
    m[i].msg_hdr.msg_namelen = sizeof(sa[i]);
    m[i].msg_hdr.msg_iov = &(iov[i]);
    m[i].msg_hdr.msg_iovlen = 1;
    m[i].msg_hdr.msg_control = ctl[i];
    m[i].msg_hdr.msg_controllen = sizeof(ctl[i]);
    }
  flow_step(step_read);
  nb = recvmmsg(s->fd, m, READS, MSG_DONTWAIT, NULL);
  flow_step(step_work);
  if (nb > 0)
    {
    ST_ADD(udp_reads, 1);
    FLOW_ADD(reads, 1);
    }
  for (i = 0; i < nb; i++)
    {
    n = (int) m[i].msg_len;
    size = 0;
    for (c = CMSG_FIRSTHDR(&(m[i].msg_hdr)); c;
         c = CMSG_NXTHDR(&(m[i].msg_hdr), c))
      if ((c->cmsg_level == SOL_UDP) && (c->cmsg_type == UDP_GRO))
        memcpy(&size, CMSG_DATA(c), sizeof(size));
    if (s->port)
      fl = pub_flow(s, &(sa[i]), m[i].msg_hdr.msg_namelen);
    /* a peer the machine never wrote to is not let in */
    else
      fl = peer_flow(s, &(sa[i]));
    if (!fl)
      continue;
    fl->seen = g_now;
    nb_dg = size ? (n + size - 1) / size : 1;
    ST_ADD(udp_tx, nb_dg);
    FLOW_ADD(in, nb_dg);
    FLOW_ADD(bytes, n);
    udp_out(fl, buf[i] + HEAD_ROOM, n, size);
    }
  in_flush();
}

static void sock_set(t_udps *s)
{
  int one = 1, bytes = SOCK_BYTES;
  setsockopt(s->fd, SOL_SOCKET, SO_RCVBUF, &bytes, sizeof(bytes));
  setsockopt(s->fd, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes));
  setsockopt(s->fd, SOL_UDP, UDP_GRO, &one, sizeof(one));
  if (s->v4)
    setsockopt(s->fd, IPPROTO_IP, IP_RECVERR, &one, sizeof(one));
  else
    setsockopt(s->fd, IPPROTO_IPV6, IPV6_RECVERR, &one, sizeof(one));
  s->ev.cb = sock_cb;
  s->ev.arg = s;
  ev_add(s->fd, &(s->ev), EPOLLIN);
}

/* the socket of a port of a machine: on the same port of the host when it
   is free */
static t_udps *sock_of(const t_key *k, const struct sockaddr_storage *to,
                       socklen_t len)
{
  struct sockaddr_storage sa;
  struct sockaddr_in *a4 = (struct sockaddr_in *) &sa;
  struct sockaddr_in6 *a6 = (struct sockaddr_in6 *) &sa;
  t_key me = *k;
  uint32_t h;
  t_udps *s;
  int fd, v4 = addr_v4(&(k->p)), moved;
  uint32_t ip = addr_get4(&(k->p));
  moved = v4 && (k->pport == htons(53)) && (host_dns(ip) != ip);
  if (!moved)
    {
    memset(&(me.p), 0, sizeof(me.p));
    me.pport = 0;
    }
  h = key_hash(&me) % BUCKETS;
  for (s = g_sock[h]; s; s = s->next)
    if (!memcmp(&(s->k), &me, sizeof(me)))
      return s;
  fd = host_sock(v4 ? nat_sock_udp4 : nat_sock_udp6);
  if (fd < 0)
    return NULL;
  s = (t_udps *) calloc(1, sizeof(t_udps));
  if (!s)
    KOUT("ERROR out of memory");
  s->fd = fd;
  s->v4 = v4;
  s->k = me;
  s->next = g_sock[h];
  g_sock[h] = s;
  memset(&sa, 0, sizeof(sa));
  if (v4)
    {
    a4->sin_family = AF_INET;
    a4->sin_port = k->gport;
    }
  else
    {
    a6->sin6_family = AF_INET6;
    a6->sin6_port = k->gport;
    }
  /* taken by another, or below 1024: the kernel gives one at the send */
  if (bind(fd, (struct sockaddr *) &sa, v4 ? sizeof(*a4) : sizeof(*a6)) &&
      (errno != EADDRINUSE) && (errno != EACCES))
    thread_say("udp port %d of the host: %s", ntohs(k->gport),
               strerror(errno));
  if (moved && connect(fd, (const struct sockaddr *) to, len))
    thread_say("no way to the nameserver of the host: %s", strerror(errno));
  sock_set(s);
  return s;
}

/* nb datagrams of size, the last one shorter or not, in one */
static int run_send(t_udpf *fl, struct iovec *iov, int nb, int size)
{
  char ctl[CMSG_SPACE(sizeof(uint16_t))] __attribute__((aligned(8)));
  struct msghdr mh;
  struct cmsghdr *c;
  uint16_t seg = (uint16_t) size;
  int err;
  memset(&mh, 0, sizeof(mh));
  mh.msg_name = &(fl->to);
  mh.msg_namelen = fl->to_len;
  mh.msg_iov = iov;
  mh.msg_iovlen = nb;
  if (size)
    {
    mh.msg_control = ctl;
    mh.msg_controllen = sizeof(ctl);
    c = CMSG_FIRSTHDR(&mh);
    c->cmsg_level = SOL_UDP;
    c->cmsg_type = UDP_SEGMENT;
    c->cmsg_len = CMSG_LEN(sizeof(seg));
    memcpy(CMSG_DATA(c), &seg, sizeof(seg));
    }
  ST_ADD(udp_sends, 1);
  if (sendmsg(fl->s->fd, &mh, MSG_DONTWAIT | MSG_NOSIGNAL) >= 0)
    return 0;
  /* the error of a former one is told by this call: its icmp is on its way */
  if (((errno == ECONNREFUSED) || (errno == EHOSTUNREACH) ||
       (errno == ENETUNREACH)) &&
      (sendmsg(fl->s->fd, &mh, MSG_DONTWAIT | MSG_NOSIGNAL) >= 0))
    return 0;
  err = errno;
  /* no route from the host, that no error of its socket tells */
  if (err == ENETUNREACH)
    pkt_icmp_error(&(fl->k), IPPROTO_UDP, (uint8_t *) iov->iov_base,
                   (int) iov->iov_len, fl->s->v4 ? 3 : 1, 0, 0);
  return err;
}

/* 1 for a path that cannot cut: one by one from there */
static int cut_refused(t_udpf *fl, struct iovec *iov, int nb, int size)
{
  int err = fl->s->alone ? 0 : run_send(fl, iov, nb, size);
  if (err && (err != EAGAIN) && (err != ENOBUFS) && (err != ENETUNREACH))
    fl->s->alone = 1;
  return fl->s->alone;
}

void udp_flush(void)
{
  int i;
  if (!g_run)
    return;
  if ((g_run_nb == 1) || cut_refused(g_run, g_iov, g_run_nb, g_run_size))
    for (i = 0; i < g_run_nb; i++)
      run_send(g_run, g_iov + i, 1, 0);
  g_run = NULL;
  g_run_nb = 0;
  g_run_bytes = 0;
}

/* a large datagram the machine left to cut */
static void big_send(t_udpf *fl, uint8_t *data, int n, int size)
{
  struct iovec iov = { data, n };
  int i;
  udp_flush();
  if (!cut_refused(fl, &iov, 1, size))
    return;
  for (i = 0; i < n; i += size)
    {
    iov.iov_base = data + i;
    iov.iov_len = (n - i > size) ? size : n - i;
    run_send(fl, &iov, 1, 0);
    }
}

void udp_from_guest(t_pkt *p)
{
  uint8_t *u = p->f + p->l4;
  int n = p->end - p->l4;
  struct sockaddr_storage to;
  socklen_t len;
  t_udps *s;
  t_udpf *fl;
  if (n < 8)
    return;
  if (p->h->gso_type == VIRTIO_NET_HDR_GSO_NONE)
    {
    if ((get16(u + 4) < 8) || (get16(u + 4) > n))
      return;
    n = get16(u + 4);
    }
  n -= 8;
  fl = (g_run && !memcmp(&(g_run->k), &(p->k), sizeof(t_key))) ? g_run :
       flow_find(&(p->k));
  if (!fl)
    {
    if (!p->k.pport)
      return;
    len = (socklen_t) peer_of(&(p->k), &to);
    s = sock_of(&(p->k), &to, len);
    if (!s)
      return;
    fl = flow_new(&(p->k), s, &to, len);
    if (!fl)
      return;
    }
  fl->seen = g_now;
  memcpy(fl->mac, p->f + 6, 6);
  if (p->h->gso_type != VIRTIO_NET_HDR_GSO_NONE)
    {
    if (p->h->gso_size)
      {
      ST_ADD(udp_rx, (n + p->h->gso_size - 1) / p->h->gso_size);
      big_send(fl, u + 8, n, p->h->gso_size);
      }
    return;
    }
  ST_ADD(udp_rx, 1);
  if ((fl != g_run) || (g_run_nb == RUN_MAX) || (n > g_run_size) ||
      (n == 0) || (g_run_bytes + n > RUN_BYTES))
    {
    udp_flush();
    g_run = fl;
    g_run_size = n;
    }
  g_iov[g_run_nb].iov_base = u + 8;
  g_iov[g_run_nb].iov_len = n;
  g_run_nb += 1;
  g_run_bytes += n;
  /* only the last of a run is shorter */
  if ((n < g_run_size) || (n == 0))
    udp_flush();
}

t_udps *udp_published(int fd, int port)
{
  struct sockaddr_storage sa;
  socklen_t len = sizeof(sa);
  t_udps *s = (t_udps *) calloc(1, sizeof(t_udps));
  if (!s)
    KOUT("ERROR out of memory");
  s->fd = fd;
  s->port = port;
  s->v4 = getsockname(fd, (struct sockaddr *) &sa, &len) ||
          (sa.ss_family == AF_INET);
  sock_set(s);
  return s;
}

void udp_unpublished(t_udps *s)
{
  t_udpf *fl, *next;
  int i;
  /* freed with it below, not by its last flow */
  for (i = 0; s->flows && (i < BUCKETS); i++)
    for (fl = g_flow[i]; fl; fl = next)
      {
      next = fl->next;
      if (fl->s == s)
        flow_free(fl);
      }
  ev_del(s->fd);
  close(s->fd);
  ev_free(s);
}

void udp_tick(void)
{
  static uint32_t at;
  idle_free(at, BUCKETS / 8, IDLE_SECS);
  at = (at + BUCKETS / 8) % BUCKETS;
}

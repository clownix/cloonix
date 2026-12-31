/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The tcp of the lan. The kernel's own answers it, on the inner tap: here the
   headers only are changed, both ways. Each tcp has an address of 10.64.0.0/12
   there, its number, so any peer and any port come to one listener. The SYN of
   a machine is held until its peer on the host is reached: refused there, it
   is refused to the machine. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <netinet/tcp.h>

#include "io_clownix.h"
#include "cloonix_conf_info.h"
#include "pthexec.h"
#include "ways.h"
#include "nat_sock.h"
#include "nat.h"

#define BUCKETS 65536
#define IDS (1 << 18)
#define FLOWS_MAX 32768
#define ID_NET 0x0A400000
#define INNER_PORT 1
#define SYN_KEPT (ETH_LEN + 60 + 60)
/* a tcp closed is kept that long for its last packets, one not open yet
   is given up */
#define CLOSED_SECS 130
/* at least, when its room is wanted */
#define CLOSED_SHORT_SECS 2
#define OPENING_SECS 75
#define SYN_TRIES 4
#define KEEP_IDLE_SECS 1800
#define ACCEPTS 64
#define FIN 0x01
#define SYN 0x02
#define RST 0x04
#define ACK 0x10

enum { st_socket = 1, st_connect, st_opening, st_open, st_closed };

typedef struct t_flow
{
  struct t_flow *next, *wait;
  t_key k;
  uint32_t id;
  int state;
  uint8_t mac[6];
  /* the ports of the inner tcp: of the machine, of the socket */
  uint16_t in_gport, in_port;
  int in_fd, out_fd;
  time_t seen;
  t_ev ev;
  int syn_len;
  /* as a tap writes them, one behind the other */
  struct virtio_net_hdr syn_h;
  uint8_t syn[SYN_KEPT];
} t_flow;

static t_flow *g_bucket[BUCKETS], *g_id[IDS];
/* the back threads copy a flow under it, the engine holds it to give a
   number, to take it back and to change a mac */
static pthread_mutex_t g_id_lock = PTHREAD_MUTEX_INITIALIZER;
/* those without a socket of the host yet, the first come first */
static t_flow *g_wait, **g_wait_end = &g_wait;
static uint32_t g_next_id;
static int g_listen, g_nb;
static t_ev g_listen_ev;

static void id_set(uint32_t id, t_flow *fl)
{
  pthread_mutex_lock(&g_id_lock);
  g_id[id] = fl;
  pthread_mutex_unlock(&g_id_lock);
}

/* read by both ends at each frame, written each second */
static void flow_seen(t_flow *fl)
{
  time_t t = __atomic_load_n(&g_now, __ATOMIC_RELAXED);
  if (__atomic_load_n(&(fl->seen), __ATOMIC_RELAXED) != t)
    __atomic_store_n(&(fl->seen), t, __ATOMIC_RELAXED);
}

static void mac_set(t_flow *fl, const uint8_t *mac)
{
  if (!memcmp(fl->mac, mac, 6))
    return;
  pthread_mutex_lock(&g_id_lock);
  memcpy(fl->mac, mac, 6);
  pthread_mutex_unlock(&g_id_lock);
}

static t_flow *flow_find(const t_key *k)
{
  t_flow *fl = g_bucket[key_hash(k) % BUCKETS];
  while (fl && memcmp(&(fl->k), k, sizeof(*k)))
    fl = fl->next;
  return fl;
}

/* out of its bucket: its number stays, for the last packets of its socket */
static void flow_unhash(t_flow *fl)
{
  t_flow **at = &(g_bucket[key_hash(&(fl->k)) % BUCKETS]);
  while (*at && (*at != fl))
    at = &((*at)->next);
  if (*at)
    *at = fl->next;
  fl->next = NULL;
}

static void flow_free(t_flow *fl)
{
  t_flow **at;
  flow_unhash(fl);
  for (at = &g_wait; *at && (*at != fl); at = &((*at)->wait));
  if (*at)
    {
    *at = fl->wait;
    if (!*at)
      g_wait_end = at;
    }
  id_set(fl->id, NULL);
  g_nb -= 1;
  ev_free(fl);
}

/* the room of the tcp closed, wanted by others: once a second at most */
static void closed_free(void)
{
  static time_t last;
  t_flow *fl;
  uint32_t i;
  if (last == g_now)
    return;
  last = g_now;
  for (i = 0; i < IDS; i++)
    {
    fl = g_id[i];
    if (fl && (fl->state == st_closed) &&
        (g_now - __atomic_load_n(&(fl->seen), __ATOMIC_RELAXED) >
         CLOSED_SHORT_SECS))
      flow_free(fl);
    }
}

static t_flow *flow_new(const t_key *k)
{
  static t_say say;
  uint32_t h = key_hash(k) % BUCKETS;
  t_flow *fl;
  if (g_nb >= FLOWS_MAX)
    closed_free();
  if (g_nb >= FLOWS_MAX)
    {
    if (say_due(&say))
      thread_say("%d tcp at one time, no more is taken", g_nb);
    return NULL;
    }
  fl = (t_flow *) calloc(1, sizeof(t_flow));
  if (!fl)
    KOUT("ERROR out of memory");
  do
    g_next_id = (g_next_id + 1) % IDS;
  while ((!g_next_id) || g_id[g_next_id]);
  fl->k = *k;
  fl->id = g_next_id;
  fl->in_fd = fl->out_fd = -1;
  fl->seen = g_now;
  fl->next = g_bucket[h];
  g_bucket[h] = fl;
  id_set(fl->id, fl);
  g_nb += 1;
  ST_ADD(tcp_all, 1);
  return fl;
}

static void flow_close(t_flow *fl)
{
  if (fl->out_fd >= 0)
    sock_reset(fl->out_fd);
  if (fl->in_fd >= 0)
    sock_reset(fl->in_fd);
  fl->in_fd = fl->out_fd = -1;
  fl->state = st_closed;
  fl->seen = g_now;
}

static uint32_t id_addr(uint32_t id)
{
  return htonl(ID_NET | id);
}

/* a reset for a machine, ack when it sent none itself */
static void send_reset(const t_key *k, const uint8_t *mac, uint32_t seq,
                       uint32_t ack, int flags)
{
  static const struct virtio_net_hdr none;
  struct virtio_net_hdr h = none;
  uint8_t f[ETH_LEN + 40 + 20];
  uint8_t *th = pkt_head(f, k, mac, IPPROTO_TCP, 20);
  memset(th, 0, 20);
  memcpy(th, &(k->pport), 2);
  memcpy(th + 2, &(k->gport), 2);
  put32(th + 4, seq);
  put32(th + 8, ack);
  th[12] = 0x50;
  th[13] = (uint8_t) flags;
  sum_put(th + 16, sum_end(pkt_pseudo(k, IPPROTO_TCP, 20), th, 20));
  to_guest(&h, f, (int) (th - f) + 20);
}

/* the answer to a segment of a tcp the nat has not */
static void refuse(const t_key *k, const uint8_t *mac, const uint8_t *th,
                   int bytes)
{
  int flags = th[13];
  if (flags & RST)
    return;
  bytes -= (th[12] >> 4) * 4;
  bytes += ((flags & SYN) ? 1 : 0) + ((flags & FIN) ? 1 : 0);
  if (flags & ACK)
    send_reset(k, mac, get32(th + 8), 0, RST);
  else
    send_reset(k, mac, 0, get32(th + 4) + bytes, RST | ACK);
}

/* the checksum of a header at th whose addresses and ports change */
static void sum_change(uint8_t *th, uint64_t was, uint64_t is)
{
  uint16_t c;
  memcpy(&c, th + 16, 2);
  is += (uint16_t) ~c;
  sum_put(th + 16, (uint16_t) ~sum_fold(is + (uint16_t) ~sum_fold(was)));
}

/* a frame of a machine to the inner tcp, its l4 where it was read */
static void inner_tx(t_flow *fl, t_pkt *p)
{
  uint8_t *th = p->f + p->l4, *ip = th - 20, *f = ip - ETH_LEN;
  int bytes = p->end - p->l4, partial, tos;
  struct virtio_net_hdr *h = p->h;
  uint32_t addr[2] = { id_addr(fl->id), htonl(0x0A500001) };
  uint64_t was, is;
  uint16_t ports[2] = { fl->in_gport, fl->in_port };
  tos = p->v4 ? p->f[p->l3 + 1] : (get16(p->f + p->l3) >> 4) & 0xff;
  partial = (h->gso_type != VIRTIO_NET_HDR_GSO_NONE) ||
            (h->flags & (VIRTIO_NET_HDR_F_NEEDS_CSUM |
                         VIRTIO_NET_HDR_F_DATA_VALID));
  is = sum_add(0, addr, 8);
  if (partial)
    {
    is += (uint32_t) htons(IPPROTO_TCP) + htons((uint16_t) bytes);
    sum_put(th + 16, sum_fold(is));
    h->flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
    h->csum_start = ETH_LEN + 20;
    h->csum_offset = 16;
    if (h->gso_type != VIRTIO_NET_HDR_GSO_NONE)
      {
      h->gso_type = VIRTIO_NET_HDR_GSO_TCPV4 |
                    (h->gso_type & VIRTIO_NET_HDR_GSO_ECN);
      h->hdr_len = (uint16_t) (ETH_LEN + 20 + (th[12] >> 4) * 4);
      }
    }
  else
    {
    was = sum_add(sum_add(0, p->k.g.a + (p->v4 ? 12 : 0), p->v4 ? 4 : 16),
                  p->k.p.a + (p->v4 ? 12 : 0), p->v4 ? 4 : 16);
    sum_change(th, sum_add(was, th, 4), sum_add(is, ports, 4));
    }
  memcpy(th, ports, 4);
  memset(ip, 0, 20);
  ip[0] = 0x45;
  ip[1] = (uint8_t) tos;
  put16(ip + 2, 20 + bytes);
  ip[6] = 0x40;
  ip[8] = 64;
  ip[9] = IPPROTO_TCP;
  memcpy(ip + 12, addr, 8);
  sum_put(ip + 10, sum_end(0, ip, 20));
  to_inner(h, f, ETH_LEN + 20 + bytes, fl->id);
}

/* a SYN of ipv6: its data is 20 bytes shorter than the inner tcp thinks */
static void mss_less(uint8_t *th, int hl, int partial)
{
  int i = 20, n;
  while (i + 1 < hl)
    {
    if (th[i] == 0)
      return;
    n = (th[i] == 1) ? 1 : th[i + 1];
    if ((n == 0) || (i + n > hl))
      return;
    if ((th[i] == 2) && (n == 4))
      {
      if (partial)
        put16(th + i + 2, NAT_MTU - 60);
      else
        tcp_set16(th, i + 2, NAT_MTU - 60);
      return;
      }
    i += n;
    }
}

/* a packet of the inner tcp, its ethernet header at f, for its machine */
void tcp_from_inner(struct virtio_net_hdr *h, uint8_t *f, int len)
{
  uint8_t *ip = f + ETH_LEN, *th = ip + 20, *out;
  uint32_t dst;
  uint64_t was, is;
  uint16_t ports[2];
  int bytes, hl, v4, tos, partial = h->flags & VIRTIO_NET_HDR_F_NEEDS_CSUM;
  uint8_t mac[6];
  t_flow *fl;
  t_key k;
  if ((len < ETH_LEN + 40) || (get16(f + 12) != 0x0800) || (ip[0] != 0x45) ||
      (ip[9] != IPPROTO_TCP))
    return;
  memcpy(&dst, ip + 16, 4);
  bytes = get16(ip + 2) - 20;
  if ((bytes < 20) || (ETH_LEN + 20 + bytes > len))
    return;
  hl = (th[12] >> 4) * 4;
  if ((hl < 20) || (hl > bytes))
    return;
  pthread_mutex_lock(&g_id_lock);
  fl = g_id[ntohl(dst) & (IDS - 1)];
  if (fl)
    {
    k = fl->k;
    memcpy(mac, fl->mac, 6);
    flow_seen(fl);
    }
  pthread_mutex_unlock(&g_id_lock);
  if (!fl)
    return;
  /* to a published port: a machine not known yet, or another in its place */
  if ((th[13] & (SYN | ACK)) == SYN)
    {
    lan_mac(&(k.g), mac);
    lan_ask(&(k.g));
    }
  v4 = addr_v4(&(k.g));
  tos = ip[1];
  if ((!v4) && (th[13] & SYN))
    mss_less(th, hl, partial);
  ports[0] = k.pport;
  ports[1] = k.gport;
  if (partial)
    sum_put(th + 16, sum_fold(pkt_pseudo(&k, IPPROTO_TCP, bytes)));
  else
    {
    was = sum_add(sum_add(0, ip + 12, 8), th, 4);
    is = sum_add(sum_add(0, k.g.a + (v4 ? 12 : 0), v4 ? 4 : 16),
                 k.p.a + (v4 ? 12 : 0), v4 ? 4 : 16);
    sum_change(th, was, sum_add(is, ports, 4));
    }
  memcpy(th, ports, 4);
  out = th - (v4 ? 20 : 40) - ETH_LEN;
  pkt_head(out, &k, mac, IPPROTO_TCP, bytes);
  if (tos && v4)
    {
    out[ETH_LEN + 1] = (uint8_t) tos;
    put16(out + ETH_LEN + 10, 0);
    sum_put(out + ETH_LEN + 10, sum_end(0, out + ETH_LEN, 20));
    }
  else if (tos)
    put16(out + ETH_LEN, 0x6000 | (tos << 4));
  if (partial)
    h->csum_start = (uint16_t) (th - out);
  if (h->gso_type != VIRTIO_NET_HDR_GSO_NONE)
    {
    h->gso_type = (v4 ? VIRTIO_NET_HDR_GSO_TCPV4 : VIRTIO_NET_HDR_GSO_TCPV6) |
                  (h->gso_type & VIRTIO_NET_HDR_GSO_ECN);
    h->hdr_len = (uint16_t) (th - out + hl);
    }
  to_guest(h, out, (int) (th - out) + bytes);
}

/* its held SYN to the inner tcp */
static void syn_go(t_flow *fl)
{
  t_pkt p = { .h = &(fl->syn_h), .f = fl->syn, .len = fl->syn_len };
  if (pkt_parse(&p))
    return;
  fl->state = st_opening;
  fl->seen = g_now;
  inner_tx(fl, &p);
  /* it is not kept until the end of the turn */
  to_inner_flush();
}

static void out_failed(t_flow *fl, int err)
{
  t_pkt p = { .h = &(fl->syn_h), .f = fl->syn, .len = fl->syn_len };
  static t_say say;
  ST_ADD(tcp_refused, 1);
  if ((err != ECONNREFUSED) && (err != ENETUNREACH) && (err != EHOSTUNREACH) &&
      (err != ETIMEDOUT) && (err != ECONNRESET) && say_due(&say))
    thread_say("tcp to %s port %d: %s", addr_txt(&(fl->k.p)),
               ntohs(fl->k.pport), strerror(err));
  if (!pkt_parse(&p))
    refuse(&(fl->k), fl->mac, fl->syn + p.l4, p.end - p.l4);
  flow_close(fl);
  /* its next SYN is a new try */
  flow_free(fl);
}

/* the peer on the host answered, or not */
static void out_cb(void *arg, uint32_t events)
{
  t_flow *fl = (t_flow *) arg;
  int err = 0;
  socklen_t len = sizeof(err);
  (void) events;
  if (fl->state != st_connect)
    return;
  ev_del(fl->out_fd);
  if (getsockopt(fl->out_fd, SOL_SOCKET, SO_ERROR, &err, &len))
    err = errno;
  if (err)
    out_failed(fl, err);
  else
    syn_go(fl);
}

/* what the machine calls the gateway is the loopback of the host, and a
   nameserver the host had the one it has */
int peer_of(const t_key *k, struct sockaddr_storage *sa)
{
  struct sockaddr_in *a4 = (struct sockaddr_in *) sa;
  struct sockaddr_in6 *a6 = (struct sockaddr_in6 *) sa;
  uint32_t ip = addr_get4(&(k->p));
  memset(sa, 0, sizeof(*sa));
  if (addr_v4(&(k->p)))
    {
    if (k->pport == htons(53))
      ip = host_dns(ip);
    a4->sin_family = AF_INET;
    a4->sin_port = k->pport;
    a4->sin_addr.s_addr = (ip == addr_get4(&g_gw4)) ?
                          htonl(INADDR_LOOPBACK) : ip;
    return sizeof(*a4);
    }
  a6->sin6_family = AF_INET6;
  a6->sin6_port = k->pport;
  if (addr_same(&(k->p), &g_gw6))
    a6->sin6_addr = in6addr_loopback;
  else
    memcpy(&(a6->sin6_addr), k->p.a, 16);
  return sizeof(*a6);
}

/* The ports of the nets of this machine with the password of the install, that
   a guest knows as well: with it, it would be the user of the net. */
static uint16_t g_shut[2 * MAX_CLOONIX_SERVERS];
static int g_shut_nb;

static void shut_init(void)
{
  t_cloonix_conf_info *net;
  char shipped[MAX_NAME_LEN + 8];
  int rank;
  cloonix_conf_info_init(pthexec_cloonix_cfg());
  for (rank = 0; (net = cloonix_cnf_info_at(rank)); rank++)
    {
    snprintf(shipped, sizeof(shipped), "%sclown", net->name);
    if (strcmp(net->passwd, shipped))
      continue;
    g_shut[g_shut_nb++] = htons(net->port);
    if (net->web_port)
      g_shut[g_shut_nb++] = htons(net->web_port);
    }
}

/* one of them, at an address of this machine: a socket can be bound to it */
static int is_shut(const t_key *k, int fd, struct sockaddr_storage *sa, int len)
{
  static t_say say;
  int i = 0;
  while ((i < g_shut_nb) && (g_shut[i] != k->pport))
    i++;
  if (i == g_shut_nb)
    return 0;
  ((struct sockaddr_in *) sa)->sin_port = 0;
  i = bind(fd, (struct sockaddr *) sa, len);
  ((struct sockaddr_in *) sa)->sin_port = k->pport;
  if (i)
    return 0;
  if (say_due(&say))
    thread_say("%s refused at port %d of the host, a net with the password "
               "of the install", addr_txt(&(k->g)), ntohs(k->pport));
  return 1;
}

static void set_opts(int fd)
{
  int one = 1, idle = KEEP_IDLE_SECS;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
  setsockopt(fd, SOL_SOCKET, SO_OOBINLINE, &one, sizeof(one));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
}

static void out_connect(t_flow *fl)
{
  struct sockaddr_storage sa;
  int len = peer_of(&(fl->k), &sa);
  fl->out_fd = host_sock(addr_v4(&(fl->k.p)) ? nat_sock_tcp4 : nat_sock_tcp6);
  if (fl->out_fd < 0)
    {
    if (fl->state != st_socket)
      ST_ADD(sock_waits, 1);
    fl->state = st_socket;
    fl->wait = NULL;
    *g_wait_end = fl;
    g_wait_end = &(fl->wait);
    return;
    }
  fl->state = st_connect;
  set_opts(fl->out_fd);
  if (is_shut(&(fl->k), fl->out_fd, &sa, len))
    out_failed(fl, ECONNREFUSED);
  else if ((!connect(fl->out_fd, (struct sockaddr *) &sa, len)) ||
      (errno == EINPROGRESS))
    {
    fl->ev.cb = out_cb;
    fl->ev.arg = fl;
    ev_add(fl->out_fd, &(fl->ev), EPOLLOUT);
    }
  else
    out_failed(fl, errno);
}

/* nb sockets came: for those that waited for one */
void tcp_socks(int nb)
{
  t_flow *fl;
  while (nb-- && (fl = g_wait))
    {
    g_wait = fl->wait;
    if (!g_wait)
      g_wait_end = &g_wait;
    out_connect(fl);
    }
}

void tcp_from_guest(t_pkt *p)
{
  uint8_t *th = p->f + p->l4, *mac = p->f + 6;
  int bytes = p->end - p->l4;
  t_flow *fl;
  if ((bytes < 20) || ((th[12] >> 4) * 4 > bytes) || ((th[12] >> 4) < 5))
    return;
  fl = flow_find(&(p->k));
  if (((th[13] & (SYN | ACK | RST)) == SYN) &&
      ((!fl) || (fl->state == st_closed)))
    {
    /* the ports of a tcp that ended, taken again */
    if (fl)
      flow_unhash(fl);
    fl = (p->end <= SYN_KEPT) ? flow_new(&(p->k)) : NULL;
    if (!fl)
      return;
    memcpy(fl->mac, mac, 6);
    fl->in_gport = p->k.gport;
    fl->in_port = htons(INNER_PORT);
    memcpy(fl->syn, p->f, p->end);
    fl->syn_len = p->end;
    fl->syn_h = *(p->h);
    out_connect(fl);
    }
  else if (!fl)
    refuse(&(p->k), mac, th, bytes);
  else
    {
    flow_seen(fl);
    mac_set(fl, mac);
    if (fl->state >= st_opening)
      inner_tx(fl, p);
    else if (th[13] & RST)
      {
      flow_close(fl);
      flow_free(fl);
      }
    }
}

/* the inner tcp of a machine is there: both ends to the relay */
static void flow_open(t_flow *fl, int in_fd)
{
  set_opts(in_fd);
  fl->state = st_open;
  ST_ADD(tcp_open, 1);
  relay_add(in_fd, fl->out_fd, fl->id);
  fl->in_fd = fl->out_fd = -1;
}

static void listen_cb(void *arg, uint32_t events)
{
  static t_say say;
  struct sockaddr_in a;
  socklen_t len;
  t_flow *fl;
  int fd, i;
  (void) arg;
  (void) events;
  for (i = 0; i < ACCEPTS; i++)
    {
    len = sizeof(a);
    fd = accept4(g_listen, (struct sockaddr *) &a, &len,
                 SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0)
      {
      if ((errno != EAGAIN) && (errno != ECONNABORTED) && say_due(&say))
        thread_say("a tcp cannot be taken: %s", strerror(errno));
      return;
      }
    fl = g_id[ntohl(a.sin_addr.s_addr) & (IDS - 1)];
    if (fl && (fl->state == st_opening) && (fl->in_fd < 0))
      flow_open(fl, fd);
    else
      sock_reset(fd);
    }
}

/* the machine of a published port answered, or not */
static void in_cb(void *arg, uint32_t events)
{
  t_flow *fl = (t_flow *) arg;
  int err = 0, fd = fl->in_fd;
  socklen_t len = sizeof(err);
  (void) events;
  if (fl->state != st_opening)
    return;
  ev_del(fd);
  if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) || err)
    {
    ST_ADD(tcp_refused, 1);
    flow_close(fl);
    }
  else
    flow_open(fl, fd);
}

/* the address of a peer of the host as a machine sees it: the gateway for
   the host itself and for an ipv6 */
void peer_seen(const struct sockaddr_storage *sa, t_addr *a, uint16_t *port)
{
  const struct sockaddr_in *a4 = (const struct sockaddr_in *) sa;
  const struct sockaddr_in6 *a6 = (const struct sockaddr_in6 *) sa;
  *a = g_gw4;
  *port = a4->sin_port;
  if (sa->ss_family == AF_INET6)
    {
    *port = a6->sin6_port;
    if (IN6_IS_ADDR_V4MAPPED(&(a6->sin6_addr)) &&
        (a6->sin6_addr.s6_addr[12] != 127))
      memcpy(a->a, &(a6->sin6_addr), 16);
    }
  else if ((ntohl(a4->sin_addr.s_addr) >> 24) != 127)
    addr_set4(a, a4->sin_addr.s_addr);
}

static void pub_one(int out, const struct sockaddr_storage *sa, int port)
{
  struct sockaddr_in a = { .sin_family = AF_INET };
  socklen_t len = sizeof(a);
  int tries = SYN_TRIES, i;
  t_flow *fl;
  t_key k;
  k.g = lan_served();
  k.gport = htons((uint16_t) port);
  peer_seen(sa, &(k.p), &(k.pport));
  /* two peers the machine cannot tell apart: another port for one */
  for (i = 0; (i < 100) && (fl = flow_find(&k)) && (fl->state != st_closed);
       i++)
    k.pport = htons((uint16_t) (32768 + rand() % 28000));
  if (fl)
    flow_unhash(fl);
  fl = flow_new(&k);
  if (!fl)
    {
    sock_reset(out);
    return;
    }
  fl->state = st_opening;
  fl->out_fd = out;
  fl->in_gport = k.gport;
  lan_mac(&(k.g), fl->mac);
  set_opts(out);
  fl->in_fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  a.sin_addr.s_addr = id_addr(fl->id);
  a.sin_port = k.gport;
  if (fl->in_fd < 0)
    flow_close(fl);
  else
    {
    setsockopt(fl->in_fd, IPPROTO_TCP, TCP_SYNCNT, &tries, sizeof(tries));
    if (connect(fl->in_fd, (struct sockaddr *) &a, sizeof(a)) &&
        (errno != EINPROGRESS))
      {
      thread_say("tcp to %s port %d: %s", addr_txt(&(k.g)), port,
                 strerror(errno));
      flow_close(fl);
      return;
      }
    getsockname(fl->in_fd, (struct sockaddr *) &a, &len);
    fl->in_port = a.sin_port;
    fl->ev.cb = in_cb;
    fl->ev.arg = fl;
    ev_add(fl->in_fd, &(fl->ev), EPOLLOUT);
    }
}

void tcp_published(int fd, int port)
{
  static t_say say;
  struct sockaddr_storage sa;
  socklen_t len;
  int out, i;
  for (i = 0; i < ACCEPTS; i++)
    {
    len = sizeof(sa);
    out = accept4(fd, (struct sockaddr *) &sa, &len,
                  SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (out < 0)
      {
      /* EINVAL: it listens no more, its end follows */
      if ((errno != EAGAIN) && (errno != ECONNABORTED) &&
          (errno != EINVAL) && say_due(&say))
        thread_say("a tcp of a published port cannot be taken: %s",
                   strerror(errno));
      return;
      }
    pub_one(out, &sa, port);
    }
}

void tcp_relay_ended(uint32_t id)
{
  t_flow *fl = g_id[id];
  ST_ADD(tcp_open, -1);
  if (fl)
    {
    fl->state = st_closed;
    flow_seen(fl);
    }
}

void tcp_tick(void)
{
  static uint32_t at;
  uint32_t i;
  t_flow *fl;
  time_t idle;
  /* all of them seen in 8 seconds */
  for (i = 0; i < IDS / 8; i++, at = (at + 1) % IDS)
    {
    fl = g_id[at];
    if ((!fl) || (fl->state == st_open))
      continue;
    idle = g_now - __atomic_load_n(&(fl->seen), __ATOMIC_RELAXED);
    if ((fl->state == st_closed) && (idle > CLOSED_SECS))
      flow_free(fl);
    else if ((fl->state != st_closed) && (fl->state != st_connect) &&
             (idle > OPENING_SECS))
      flow_close(fl);
    }
}

void tcp_init(void)
{
  struct sockaddr_in a = { .sin_family = AF_INET,
                           .sin_port = htons(INNER_PORT) };
  g_listen = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if ((g_listen < 0) || bind(g_listen, (struct sockaddr *) &a, sizeof(a)) ||
      listen(g_listen, 4096))
    KOUT("ERROR no listener for the tcp of the nat: %s", strerror(errno));
  g_listen_ev.cb = listen_cb;
  ev_add(g_listen, &g_listen_ev, EPOLLIN);
  shut_init();
}

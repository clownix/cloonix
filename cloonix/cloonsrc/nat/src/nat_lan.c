/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What a nat is on its lan: the arp of 10.117.0.1, a dhcp that gives
   10.117.0.10 to the first machine, 10.117.0.11 to the next, and, when the
   host has ipv6, a router with the /64 of the host on-link, a dhcpv6. It
   answers for its own addresses only: the machines of the lan beside its
   guests are none of its business. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "nat_sock.h"
#include "nat.h"

#define NAT_ADDR "10.117.0.10"
#define NAT_MASK "255.255.255.0"
#define BUCKETS 1024
#define NEIGH_MAX 4096
#define DHCP_MIN 300
#define LEASES 100
#define WAITERS 8
#define DHCP_LEN 700
/* a guest forgets a router that says nothing for 65535 s */
#define ROUTER_SECS 1800
#define ALL_ONES 0xffffffff

t_addr g_gw4, g_gw6;
/* the first address of the dhcp */
static t_addr g_given4, g_spoke4;

typedef struct t_neigh
{
  struct t_neigh *next;
  t_addr a;
  uint8_t mac[6];
  uint64_t stamp;
} t_neigh;

/* the mac each address of the dhcp was given to */
static uint8_t g_lease[LEASES][6];
/* a new machine, while the one of the first address is asked if it is there
   still: its question */
typedef struct t_waiter
{
  time_t since;
  int l4;
  int end;
  uint8_t f[DHCP_LEN];
} t_waiter;
static t_waiter g_waiter[WAITERS];
static int g_nb_waiter;

/* read by the main thread too, for the ip of a machine */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static t_neigh *g_neigh[BUCKETS];
static int g_nb;
static uint64_t g_stamp;
static const uint8_t g_all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const struct virtio_net_hdr g_none;

static uint32_t hash_of(const t_addr *a)
{
  t_key k;
  memset(&k, 0, sizeof(k));
  k.g = *a;
  return key_hash(&k) % BUCKETS;
}

static t_neigh *neigh_find(const t_addr *a)
{
  t_neigh *n = g_neigh[hash_of(a)];
  while (n && !addr_same(&(n->a), a))
    n = n->next;
  return n;
}

static void neigh_clear(void)
{
  t_neigh *n;
  int i;
  for (i = 0; i < BUCKETS; i++)
    while ((n = g_neigh[i]))
      {
      g_neigh[i] = n->next;
      free(n);
      }
  g_nb = 0;
}

void lan_learn(const t_addr *a, const uint8_t *mac)
{
  static t_neigh last;
  t_neigh *n;
  uint32_t h;
  if (addr_same(&(last.a), a) && !memcmp(last.mac, mac, 6))
    return;
  if ((mac[0] & 1) || (addr_v4(a) && !addr_get4(a)))
    return;
  pthread_mutex_lock(&g_lock);
  n = neigh_find(a);
  if (!n)
    {
    /* past the bound all are learned again */
    if (g_nb >= NEIGH_MAX)
      neigh_clear();
    n = (t_neigh *) calloc(1, sizeof(t_neigh));
    if (!n)
      KOUT("ERROR out of memory");
    h = hash_of(a);
    n->a = *a;
    n->next = g_neigh[h];
    g_neigh[h] = n;
    g_nb += 1;
    }
  memcpy(n->mac, mac, 6);
  n->stamp = ++g_stamp;
  last = *n;
  pthread_mutex_unlock(&g_lock);
}

/* of the main thread: the last ipv4 this mac used, 0 for none */
uint32_t lan_ip_of_mac(const uint8_t *mac)
{
  uint64_t stamp = 0;
  uint32_t ip = 0;
  t_neigh *n;
  int i;
  pthread_mutex_lock(&g_lock);
  for (i = 0; i < BUCKETS; i++)
    for (n = g_neigh[i]; n; n = n->next)
      if (!memcmp(n->mac, mac, 6) && addr_v4(&(n->a)) && (n->stamp > stamp))
        {
        stamp = n->stamp;
        ip = addr_get4(&(n->a));
        }
  pthread_mutex_unlock(&g_lock);
  return ip;
}

static void arp_send(int op, const uint8_t *mac, uint32_t ip)
{
  struct virtio_net_hdr h = g_none;
  uint8_t f[60];
  memset(f, 0, sizeof(f));
  memcpy(f, (op == 1) ? g_all : mac, 6);
  memcpy(f + 6, g_mac, 6);
  put16(f + 12, 0x0806);
  put16(f + 14, 1);
  put16(f + 16, 0x0800);
  f[18] = 6;
  f[19] = 4;
  put16(f + 20, op);
  memcpy(f + 22, g_mac, 6);
  memcpy(f + 28, g_gw4.a + 12, 4);
  if (op == 2)
    memcpy(f + 32, mac, 6);
  memcpy(f + 38, &ip, 4);
  to_guest(&h, f, sizeof(f));
}

/* icmpv6 of the router, its body after 4 bytes written in b, for a machine */
static void icmp6_send(const uint8_t *mac, const uint8_t *to, int type,
                       const uint8_t *b, int len)
{
  struct virtio_net_hdr h = g_none;
  uint8_t f[ETH_LEN + 40 + 512], *ic;
  t_key k;
  memset(&k, 0, sizeof(k));
  memcpy(k.g.a, to, 16);
  k.p = g_gw6;
  ic = pkt_head(f, &k, mac, IPPROTO_ICMPV6, 4 + len);
  ic[0] = (uint8_t) type;
  ic[1] = 0;
  put16(ic + 2, 0);
  memcpy(ic + 4, b, len);
  sum_put(ic + 2, sum_end(pkt_pseudo(&k, IPPROTO_ICMPV6, 4 + len), ic,
          4 + len));
  to_guest(&h, f, ETH_LEN + 40 + 4 + len);
}

/* who has this address, once a second at most */
void lan_ask(const t_addr *a)
{
  static time_t asked;
  static const uint8_t node[13] = { 0xff, 2, 0,0,0,0,0,0,0,0,0, 1, 0xff };
  uint8_t to[16], b[28] = { 0 }, m[6] = { 0x33, 0x33, 0xff };
  time_t now = __atomic_load_n(&g_now, __ATOMIC_RELAXED);
  if (__atomic_exchange_n(&asked, now, __ATOMIC_RELAXED) == now)
    return;
  if (addr_v4(a))
    arp_send(1, g_all, addr_get4(a));
  else
    {
    memcpy(to, node, 13);
    memcpy(to + 13, a->a + 13, 3);
    memcpy(m + 3, a->a + 13, 3);
    memcpy(b + 4, a->a, 16);
    b[20] = 1;
    b[21] = 1;
    memcpy(b + 22, g_mac, 6);
    icmp6_send(m, to, 135, b, sizeof(b));
    }
}

void lan_mac(const t_addr *a, uint8_t *mac)
{
  t_neigh *n;
  pthread_mutex_lock(&g_lock);
  n = neigh_find(a);
  memcpy(mac, n ? n->mac : g_all, 6);
  pthread_mutex_unlock(&g_lock);
  if (!n)
    lan_ask(a);
}

/* put on a lan, a gratuitous arp: a machine there may have the address with
   the mac of the nat before. In ipv6 the address of the router holds its mac */
void lan_told(void)
{
  arp_send(1, g_all, addr_get4(&g_gw4));
}

/* a machine that sent something through the nat */
void lan_spoke(const t_addr *a)
{
  if (addr_v4(a))
    g_spoke4 = *a;
}

/* the machine of the published ports: the first address of the dhcp, or the
   last ipv4 that spoke when nobody has it */
t_addr lan_served(void)
{
  return neigh_find(&g_given4) ? g_given4 : g_spoke4;
}

static void waiters_end(int there);

/* the first connection to a published port finds its machine known */
void lan_tick(int published)
{
  t_addr a = lan_served();
  if (published && !neigh_find(&a))
    lan_ask(&a);
  if (g_nb_waiter && (g_now > g_waiter[0].since + 1))
    waiters_end(0);
  if ((g_now % ROUTER_SECS) == 0)
    lan_info();
}

/* the arp: 1 for a frame that ends here */
int lan_rx(uint8_t *f, int len)
{
  uint32_t ip;
  t_addr a;
  if (get16(f + 12) != 0x0806)
    return 0;
  if ((len < 42) || (get16(f + 16) != 0x0800))
    return 1;
  memcpy(&ip, f + 28, 4);
  addr_set4(&a, ip);
  if (ip != addr_get4(&g_gw4))
    lan_learn(&a, f + 22);
  if (g_nb_waiter && addr_same(&a, &g_given4))
    waiters_end(1);
  if ((get16(f + 20) == 1) && !memcmp(f + 38, g_gw4.a + 12, 4))
    arp_send(2, f + 22, ip);
  return 1;
}

/* the domains to search as labels, their length; dhcp and ndp alike */
static int search_put(uint8_t *out, int max)
{
  const char *s = g_info.search;
  int n = 0, l;
  while (*s)
    {
    while (*s == ' ')
      s++;
    if (!*s)
      break;
    while (*s && (*s != ' '))
      {
      l = (int) strcspn(s, ". ");
      if ((l == 0) || (l > 63) || (n + l + 2 > max))
        return 0;
      out[n++] = (uint8_t) l;
      memcpy(out + n, s, l);
      n += l;
      s += l + ((s[l] == '.') ? 1 : 0);
      }
    out[n++] = 0;
    }
  return n;
}

static uint8_t *opt4(uint8_t *o, int type, int len, const void *v)
{
  o[0] = (uint8_t) type;
  o[1] = (uint8_t) len;
  memcpy(o + 2, v, len);
  return o + 2 + len;
}

/* the frame of an udp answer to a machine, from port to port */
static void udp_send(const t_key *k, const uint8_t *mac, const uint8_t *data,
                     int len)
{
  struct virtio_net_hdr h = g_none;
  uint8_t f[ETH_LEN + 40 + 8 + 1024], *u;
  uint16_t s;
  u = pkt_head(f, k, mac, IPPROTO_UDP, 8 + len);
  memcpy(u, &(k->pport), 2);
  memcpy(u + 2, &(k->gport), 2);
  put16(u + 4, 8 + len);
  put16(u + 6, 0);
  memcpy(u + 8, data, len);
  s = sum_end(pkt_pseudo(k, IPPROTO_UDP, 8 + len), u, 8 + len);
  sum_put(u + 6, s ? s : 0xffff);
  to_guest(&h, f, (int) (u - f) + 8 + len);
}

/* the value of an option of dhcp, its length, 0 for none */
static int dhcp_opt(const uint8_t *o, int len, int type, const uint8_t **v)
{
  int i = 0;
  while ((i + 1 < len) && (o[i] != 255))
    {
    if (o[i] == 0)
      {
      i += 1;
      continue;
      }
    if (i + 2 + o[i + 1] > len)
      return 0;
    if (o[i] == type)
      {
      *v = o + i + 2;
      return o[i + 1];
      }
    i += 2 + o[i + 1];
    }
  return 0;
}

static uint32_t lease_ip(int i)
{
  return htonl(ntohl(inet_addr(NAT_ADDR)) + i);
}

/* free, and no machine of another mac speaks with it */
static int lease_free(int i, const uint8_t *mac)
{
  static const uint8_t none[6];
  t_neigh *n;
  t_addr a;
  addr_set4(&a, lease_ip(i));
  n = neigh_find(&a);
  return (!memcmp(g_lease[i], none, 6)) && (!n || !memcmp(n->mac, mac, 6));
}

/* all are given: that of the machine heard the longest ago */
static int lease_oldest(void)
{
  int i, old = 0;
  uint64_t stamp, best = 0;
  t_neigh *n;
  t_addr a;
  for (i = 0; i < LEASES; i++)
    {
    addr_set4(&a, lease_ip(i));
    n = neigh_find(&a);
    stamp = n ? n->stamp : 0;
    if ((i == 0) || (stamp < best))
      {
      best = stamp;
      old = i;
      }
    }
  KERR("WARNING nat: the %d addresses of its dhcp are given, 10.117.0.%d goes "
       "to another machine", LEASES, 10 + old);
  return old;
}

/* The address of a mac: that it has, that it wants when it is free, the
   first free one. When it is not the first of all, -1: the machine there is
   asked before, a new one takes the place of one that is gone. */
static int lease_of(const uint8_t *mac, uint32_t want, int asked)
{
  uint32_t w = ntohl(want) - ntohl(lease_ip(0));
  int i;
  for (i = 0; i < LEASES; i++)
    if (!memcmp(g_lease[i], mac, 6))
      return i;
  for (i = 0; (i < LEASES) && !lease_free(i, mac); i++);
  if ((w < LEASES) && lease_free(w, mac))
    i = (int) w;
  else if (i && (asked < 0))
    return -1;
  else if (i && !asked)
    i = 0;
  if (i == LEASES)
    i = lease_oldest();
  memcpy(g_lease[i], mac, 6);
  return i;
}

/* its machine has found another one with it, that said nothing yet: for
   nobody */
static void lease_declined(const uint8_t *mac, uint32_t ip)
{
  int i;
  for (i = 0; i < LEASES; i++)
    if (!memcmp(g_lease[i], mac, 6) && (ip == lease_ip(i)))
      memcpy(g_lease[i], g_all, 6);
}

static void waiter_add(t_pkt *p)
{
  t_waiter *w;
  int i, l4 = p->l4 + 8 + 28;
  for (i = 0; i < g_nb_waiter; i++)
    if (!memcmp(g_waiter[i].f + l4, p->f + l4, 6))
      return;
  if ((g_nb_waiter == WAITERS) || (p->end > DHCP_LEN))
    return;
  w = &(g_waiter[g_nb_waiter++]);
  w->since = g_now;
  w->l4 = p->l4;
  w->end = p->end;
  memcpy(w->f, p->f, p->end);
  arp_send(1, g_all, addr_get4(&g_given4));
}

/* discover, request, decline, inform: an address for each mac, for ever.
   asked: -1 from the lan, then what came of the question to the first
   address */
static void dhcp4(t_pkt *p, int asked)
{
  const uint8_t *q = p->f + p->l4 + 8, *v = NULL;
  int len = p->end - p->l4 - 8, type, n, no = 0;
  uint8_t r[1024], *o, dom[NAT_SEARCH_MAX];
  uint32_t addr = 0, want, mask = inet_addr(NAT_MASK);
  uint32_t ever = ALL_ONES;
  uint16_t mtu = htons(NAT_MTU);
  uint8_t mac[6];
  t_addr a;
  t_key k;
  if ((len < 240) || (q[0] != 1) || (q[1] != 1) || (q[2] != 6) ||
      (get32(q + 236) != 0x63825363))
    return;
  if (dhcp_opt(q + 240, len - 240, 53, &v) != 1)
    return;
  type = v[0];
  if ((type != 1) && (type != 3) && (type != 4) && (type != 8))
    return;
  /* asked of another server */
  if ((dhcp_opt(q + 240, len - 240, 54, &v) == 4) &&
      memcmp(v, g_gw4.a + 12, 4))
    return;
  memcpy(&want, q + 12, 4);
  if (dhcp_opt(q + 240, len - 240, 50, &v) == 4)
    memcpy(&want, v, 4);
  if (type == 4)
    {
    lease_declined(q + 28, want);
    return;
    }
  if (type != 8)
    {
    n = lease_of(q + 28, want, asked);
    if (n < 0)
      {
      waiter_add(p);
      return;
      }
    addr = lease_ip(n);
    /* it has kept that of another net */
    no = (type == 3) && want && (want != addr);
    }
  memset(r, 0, sizeof(r));
  memcpy(r, q, 240);
  r[0] = 2;
  r[3] = 0;
  memset(r + 16, 0, 12);
  memset(r + 44, 0, 192);
  if (!no)
    memcpy(r + 16, &addr, 4);
  memcpy(r + 20, g_gw4.a + 12, 4);
  o = r + 240;
  type = no ? 6 : (type == 1) ? 2 : 5;
  *o++ = 53;
  *o++ = 1;
  *o++ = (uint8_t) type;
  o = opt4(o, 54, 4, g_gw4.a + 12);
  if (no)
    goto end;
  o = opt4(o, 51, 4, &ever);
  o = opt4(o, 1, 4, &mask);
  o = opt4(o, 3, 4, g_gw4.a + 12);
  if (g_info.nb4)
    o = opt4(o, 6, 4 * g_info.nb4, g_info.dns4);
  o = opt4(o, 26, 2, &mtu);
  n = search_put(dom, 255);
  if (n)
    o = opt4(o, 119, n, dom);
end:
  *o++ = 255;
  n = (int) (o - r);
  k.p = g_gw4;
  k.pport = htons(67);
  k.gport = htons(68);
  /* asked to all when it cannot take its own address yet */
  if ((r[10] & 0x80) || no)
    {
    memcpy(mac, g_all, 6);
    addr_set4(&(k.g), ALL_ONES);
    }
  else
    {
    memcpy(mac, q + 28, 6);
    addr_set4(&(k.g), addr ? addr : want);
    }
  if ((type == 5) && addr)
    {
    addr_set4(&a, addr);
    lan_learn(&a, q + 28);
    }
  udp_send(&k, mac, r, (n < DHCP_MIN) ? DHCP_MIN : n);
}

/* those that waited: is the machine of the first address there */
static void waiters_end(int there)
{
  t_pkt p;
  int i, nb = g_nb_waiter;
  g_nb_waiter = 0;
  memset(&p, 0, sizeof(p));
  if (!there)
    memset(g_lease[0], 0, 6);
  for (i = 0; i < nb; i++)
    {
    p.f = g_waiter[i].f;
    p.l4 = g_waiter[i].l4;
    p.end = g_waiter[i].end;
    dhcp4(&p, there || i);
    }
}

static int has_v6(void)
{
  static const uint8_t none[16];
  return memcmp(g_info.addr6, none, 16) != 0;
}

static uint8_t *opt6(uint8_t *o, int type, int len, const void *v)
{
  put16(o, type);
  put16(o + 2, len);
  if (v)
    memcpy(o + 4, v, len);
  return o + 4 + len;
}

/* the address of the host for the first guest that asks, as its router
   advertises the /64 of it; the others have those they make themselves */
static void dhcp6(t_pkt *p)
{
  static uint8_t first[6];
  static int given;
  const uint8_t *q = p->f + p->l4 + 8, *cid = NULL, *ia = NULL;
  int len = p->end - p->l4 - 8, i, l, type, cid_len = 0, rapid = 0;
  uint8_t r[900], *o, id[10], body[40], dom[NAT_SEARCH_MAX];
  t_key k = p->k;
  if ((len < 4) || !has_v6())
    return;
  for (i = 4; i + 4 <= len; i += 4 + l)
    {
    l = get16(q + i + 2);
    if (i + 4 + l > len)
      return;
    if ((get16(q + i) == 1) && (l <= 130))
      {
      cid = q + i;
      cid_len = 4 + l;
      }
    else if ((get16(q + i) == 3) && (l >= 12))
      ia = q + i + 4;
    else if (get16(q + i) == 14)
      rapid = 1;
    }
  type = q[0];
  if ((type != 1) && (type != 3) && (type != 4) && (type != 5) &&
      (type != 6) && (type != 8) && (type != 9) && (type != 11))
    return;
  memcpy(r, q, 4);
  r[0] = ((type == 1) && !rapid) ? 2 : 7;
  o = r + 4;
  /* its identity: its mac */
  put16(id, 3);
  put16(id + 2, 1);
  memcpy(id + 4, g_mac, 6);
  o = opt6(o, 2, sizeof(id), id);
  if (cid)
    {
    memcpy(o, cid, cid_len);
    o += cid_len;
    }
  if ((type == 1) && rapid)
    o = opt6(o, 14, 0, NULL);
  if ((type == 4) || (type == 8) || (type == 9))
    o = opt6(o, 13, 2, "\0\0");
  else if (ia && (type != 11))
    {
    memcpy(body, ia, 4);
    put32(body + 4, ALL_ONES);
    put32(body + 8, ALL_ONES);
    if (!given++)
      memcpy(first, p->f + 6, 6);
    if (memcmp(first, p->f + 6, 6))
      {
      /* no address available */
      put16(body + 12, 13);
      put16(body + 14, 2);
      put16(body + 16, 2);
      o = opt6(o, 3, 18, body);
      goto dns;
      }
    put16(body + 12, 5);
    put16(body + 14, 24);
    memcpy(body + 16, g_info.addr6, 16);
    put32(body + 32, ALL_ONES);
    put32(body + 36, ALL_ONES);
    o = opt6(o, 3, sizeof(body), body);
    }
dns:
  if (g_info.nb6)
    o = opt6(o, 23, 16 * g_info.nb6, g_info.dns6);
  l = search_put(dom, sizeof(dom));
  if (l)
    o = opt6(o, 24, l, dom);
  k.p = g_gw6;
  k.pport = htons(547);
  udp_send(&k, p->f + 6, r, (int) (o - r));
}

/* 1 for the dhcp of both kinds */
int lan_dhcp(t_pkt *p)
{
  if (p->end - p->l4 < 8)
    return 1;
  if (p->v4 && (p->k.pport == htons(67)))
    dhcp4(p, -1);
  else if ((!p->v4) && (p->k.pport == htons(547)))
    dhcp6(p);
  else
    return 0;
  return 1;
}

/* the router: the /64 of the host on-link, its nameservers, its domains */
static void advertise(const uint8_t *mac, const uint8_t *to)
{
  uint8_t b[512], *o = b, dom[NAT_SEARCH_MAX];
  int n;
  memset(b, 0, sizeof(b));
  o[0] = 64;
  put16(o + 2, 0xffff);
  o += 12;
  o[0] = 3;
  o[1] = 4;
  o[2] = 64;
  o[3] = 0xc0;
  put32(o + 4, ALL_ONES);
  put32(o + 8, ALL_ONES);
  memcpy(o + 16, g_info.addr6, 8);
  o += 32;
  o[0] = 5;
  o[1] = 1;
  put32(o + 4, NAT_MTU);
  o += 8;
  if (g_info.nb6)
    {
    o[0] = 25;
    o[1] = (uint8_t) (1 + 2 * g_info.nb6);
    put32(o + 4, ALL_ONES);
    memcpy(o + 8, g_info.dns6, 16 * g_info.nb6);
    o += 8 * o[1];
    }
  n = search_put(dom, sizeof(dom));
  if (n)
    {
    o[0] = 31;
    o[1] = (uint8_t) (1 + (n + 7) / 8);
    put32(o + 4, ALL_ONES);
    memcpy(o + 8, dom, n);
    o += 8 * o[1];
    }
  o[0] = 1;
  o[1] = 1;
  memcpy(o + 2, g_mac, 6);
  o += 8;
  icmp6_send(mac, to, 134, b, (int) (o - b));
}

/* what the host has changed, or as before: told to a guest that uses ipv6 */
static int g_v6_guest;
void lan_info(void)
{
  static const uint8_t mac[6] = { 0x33, 0x33, 0, 0, 0, 1 };
  static const uint8_t to[16] = { 0xff, 2, 0,0,0,0,0,0,0,0,0,0,0,0,0, 1 };
  if (g_v6_guest && has_v6())
    advertise(mac, to);
}

/* ours: the address of the router, and any of the /64 it says on-link but
   those of the machines of the lan */
static int solicited(const t_addr *t)
{
  if (addr_same(t, &g_gw6))
    return 1;
  return has_v6() && !memcmp(t->a, g_info.addr6, 8) && !neigh_find(t);
}

/* neighbours, routers, groups: 1; an echo and the rest: 0 */
int lan_icmp6(t_pkt *p)
{
  static const uint8_t none[16];
  uint8_t *ic = p->f + p->l4, b[28];
  int len = p->end - p->l4, type = (len >= 4) ? ic[0] : 0;
  t_addr t;
  if ((type == 128) || (type == 129) || (type == 1) || (type == 2) ||
      (type == 3))
    return 0;
  if (memcmp(p->k.g.a, none, 16))
    lan_learn(&(p->k.g), p->f + 6);
  if ((type == 133) && has_v6())
    {
    g_v6_guest = 1;
    if (memcmp(p->k.g.a, none, 16))
      advertise(p->f + 6, p->k.g.a);
    else
      lan_info();
    }
  else if ((type == 135) && (len >= 24))
    {
    memcpy(t.a, ic + 8, 16);
    /* from no address: a machine tries the one it takes */
    if (!memcmp(p->k.g.a, none, 16))
      lan_learn(&t, p->f + 6);
    else if (solicited(&t))
      {
      memset(b, 0, sizeof(b));
      /* a router, asked; the last word for its address only: a machine of
         the lan not heard yet has it for its own */
      b[0] = addr_same(&t, &g_gw6) ? 0xe0 : 0xc0;
      memcpy(b + 4, t.a, 16);
      b[20] = 2;
      b[21] = 1;
      memcpy(b + 22, g_mac, 6);
      icmp6_send(p->f + 6, p->k.g.a, 136, b, sizeof(b));
      }
    }
  else if ((type == 136) && (len >= 24))
    {
    memcpy(t.a, ic + 8, 16);
    lan_learn(&t, p->f + 6);
    }
  return 1;
}

void lan_init(void)
{
  addr_set4(&g_gw4, inet_addr(NAT_GW));
  addr_set4(&g_given4, inet_addr(NAT_ADDR));
  g_spoke4 = g_given4;
  memset(&g_gw6, 0, sizeof(g_gw6));
  g_gw6.a[0] = 0xfe;
  g_gw6.a[1] = 0x80;
  memcpy(g_gw6.a + 8, g_mac, 3);
  g_gw6.a[8] ^= 2;
  g_gw6.a[11] = 0xff;
  g_gw6.a[12] = 0xfe;
  memcpy(g_gw6.a + 13, g_mac + 3, 3);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* IPv6 of a pdn of ipv6=on: the interface identifier of the attach, the
   /64 of each ue in a router advertisement over its bearer, TS 29.061
   11.2.1.3; the modem sharing it on its lan, RFC 7278; the pgw routing the
   prefixes of its ues, neighbour discovery on the pdn lan, RFC 4861. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "lte.h"

#define ND_RETRY_US 1000000ULL
#define ND_PEND_US 3000000ULL
#define ND_AGE_US 300000000ULL
#define ICMP6 58
#define RS 133
#define RA 134
#define NS 135
#define NA 136
#define ECHO_REQ 128
#define ECHO_REP 129
#define LIFE_LAN 86400
#define LIFE_RTR 1800

/* fe80::1: the pgw on the bearer, the modem on its lan */
static const uint8_t g_ll1[16] = { 0xfe, 0x80, 0, 0, 0, 0, 0, 0,
                                   0, 0, 0, 0, 0, 0, 0, 1 };
static const uint8_t g_nodes[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0,
                                     0, 0, 0, 0, 0, 0, 0, 1 };
static const uint8_t g_routers[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0,
                                       0, 0, 0, 0, 0, 0, 0, 2 };
static const uint8_t g_mac_nodes[6] = { 0x33, 0x33, 0, 0, 0, 1 };

/* one buffer, one key of warn_bound: the facts of the latest */
static char g_why6[192];

/* pdn k: fd17:0:<k-1>::1/64 on its lan, its ues in fd16:0:<k-1>::/48 */
void ip6_defaults(t_pdn *p, int k)
{
  memset(p->ip6, 0, 16);
  p->ip6[0] = 0xfd;
  p->ip6[1] = 0x17;
  p->ip6[5] = (uint8_t) (k - 1);
  p->ip6[15] = 1;
  memset(p->pool6, 0, 16);
  p->pool6[0] = 0xfd;
  p->pool6[1] = 0x16;
  p->pool6[5] = (uint8_t) (k - 1);
  memset(p->gw6, 0, 16);
  memset(p->nd, 0, sizeof(p->nd));
  p->pend6.max = LTE_PEND_MAX;
}

/* the interface identifier the mme gives ue u */
void ip6_iid(int u, uint8_t *iid)
{
  static const uint8_t b[8] = { 0x02, 0x4c, 0x54, 0x45, 0, 0, 0, 0 };
  memcpy(iid, b, 8);
  iid[6] = (uint8_t) (u >> 8);
  iid[7] = (uint8_t) u;
}

/* the /64 of ue u on pdn pn: fd16:0:<pn-1>:<u>::, u written in its
   decimal digits */
void ip6_prefix(int pn, int u, uint8_t *out)
{
  memset(out, 0, 16);
  memcpy(out, g_lte.pdn[pn].pool6, 6);
  out[7] = (uint8_t) (((u / 10) << 4) | (u % 10));
}

char *ip6_str(uint8_t *a, char *s, int len)
{
  if (!inet_ntop(AF_INET6, a, s, len))
    snprintf(s, len, "?");
  return s;
}

static int link_scope(uint8_t *a)
{
  return (a[0] == 0xff) || ((a[0] == 0xfe) && ((a[1] & 0xc0) == 0x80));
}

/* the checksum of the l4 of plen bytes, its pseudo header of RFC 8200 */
static uint16_t csum6(uint8_t *ip, int plen)
{
  uint32_t sum = (uint32_t) plen + ip[6];
  int i;
  for (i = 8; i < 40; i += 2)
    sum += (ip[i] << 8) | ip[i + 1];
  return ip_csum(ip + 40, plen, sum);
}

/* the header of the icmpv6 message of n bytes already after it */
static int icmp6_put(uint8_t *ip, const uint8_t *src, const uint8_t *dst,
                     int hl, int n)
{
  memset(ip, 0, 40);
  ip[0] = 0x60;
  put16(ip + 4, n);
  ip[6] = ICMP6;
  ip[7] = (uint8_t) hl;
  memcpy(ip + 8, src, 16);
  memcpy(ip + 24, dst, 16);
  put16(ip + 42, 0);
  put16(ip + 42, csum6(ip, n));
  return 40 + n;
}

/* a router advertisement of the /64 pfx, autonomous, off link, an slla
   option when mac */
static int ra_build(uint8_t *ip, uint8_t *pfx, const uint8_t *src,
                    const uint8_t *dst, uint8_t *mac, uint32_t life)
{
  uint8_t *m = ip + 40;
  int n = 16;
  memset(m, 0, 16 + 8 + 32);
  m[0] = RA;
  m[4] = 64;
  put16(m + 6, LIFE_RTR);
  if (mac)
    {
    m[n] = 1;
    m[n + 1] = 1;
    memcpy(m + n + 2, mac, 6);
    n += 8;
    }
  m[n] = 3;
  m[n + 1] = 4;
  m[n + 2] = 64;
  m[n + 3] = 0x40;
  put32(m + n + 4, life);
  put32(m + n + 8, life);
  memcpy(m + n + 16, pfx, 8);
  n += 32;
  return icmp6_put(ip, src, dst, 255, n);
}

/* a solicited neighbour advertisement of target, from a router */
static int na_build(uint8_t *ip, const uint8_t *target, uint8_t *mac,
                    uint8_t *dst)
{
  uint8_t *m = ip + 40;
  static const uint8_t any[16];
  memset(m, 0, 32);
  m[0] = NA;
  m[4] = memcmp(dst, any, 16) ? 0xe0 : 0xa0;
  memcpy(m + 8, target, 16);
  m[24] = 2;
  m[25] = 1;
  memcpy(m + 26, mac, 6);
  return icmp6_put(ip, target, memcmp(dst, any, 16) ? dst : g_nodes, 255,
                   32);
}

/* an echo request to me turned into its reply; -1 not one */
static int echo6(uint8_t *ip, int len, const uint8_t *me)
{
  uint8_t t[16];
  if ((ip[6] != ICMP6) || (len < 48) || (ip[40] != ECHO_REQ) ||
      memcmp(ip + 24, me, 16))
    return -1;
  memcpy(t, ip + 8, 16);
  memcpy(ip + 8, me, 16);
  memcpy(ip + 24, t, 16);
  ip[7] = 64;
  ip[40] = ECHO_REP;
  put16(ip + 42, 0);
  put16(ip + 42, csum6(ip, len - 40));
  return 0;
}

/* the ue of a /64, registered on a pdn of ipv6; 0 none */
static int ue_of_ip6(uint8_t *a)
{
  uint8_t pfx[16];
  int u;
  for (u = 1; u <= g_lte.nb_ue; u++)
    if ((g_lte.emm[u].state == emm_reg) && g_lte.emm[u].v6)
      {
      ip6_prefix(g_lte.emm[u].apn, u, pfx);
      if (!memcmp(a, pfx, 8))
        return u;
      }
  return 0;
}

/* the ue */

/* its pdn of ipv6: a router solicitation up its default bearer */
void ip6_ue_attached(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t ip[48], ll[16];
  memcpy(ll, g_ll1, 8);
  memcpy(ll + 8, ue->iid, 8);
  memset(ip + 40, 0, 8);
  ip[40] = RS;
  ue->ip6on = 1;
  ue_ip_up(u, ip, icmp6_put(ip, ll, g_routers, 255, 8));
}

/* the modem tells its lan the /64 of its ue, to all or to who asked */
static void modem_ra(int u, uint8_t *dst_mac)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t ip[40 + 56];
  int n = ra_build(ip, ue->pfx6, g_ll1, g_nodes, ue->mac, LIFE_LAN);
  eth_frame(side_of_ue(u), dst_mac ? dst_mac : (uint8_t *) g_mac_nodes,
            ue->mac, 0x86dd, ip, n, u);
}

/* a packet down: the router advertisement of the pgw taken, its /64
   shared on the lan; 1 when taken */
int ip6_modem_dl(int u, uint8_t *ip, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t *m = ip + 40;
  int pl, p;
  if ((len < 48) || (ip[6] != ICMP6) || (ip[40] != RA))
    return 0;
  pl = get16(ip + 4);
  if ((pl + 40 > len) || csum6(ip, pl) || memcmp(ip + 8, g_ll1, 16))
    {
    warn_bound("a router advertisement the ue cannot read, ignored", u);
    return 1;
    }
  for (p = 16; p + 8 <= pl; p += 8 * m[p + 1])
    {
    if (!m[p + 1])
      break;
    if ((m[p] == 3) && (m[p + 1] == 4) && (p + 32 <= pl) &&
        (m[p + 2] == 64))
      {
      memcpy(ue->pfx6, m + p + 16, 8);
      ue->ip6on = 2;
      modem_ra(u, NULL);
      return 1;
      }
    }
  warn_bound("a router advertisement of no /64, ignored", u);
  return 1;
}

/* an ipv6 packet of the lan of the ue from the station of mac src: the
   modem its router at fe80::1, answering the asker, the rest up when of a
   source of its /64 */
void ip6_modem_rx(int u, uint8_t *src, uint8_t *ip, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t *m = ip + 40, r[40 + 32];
  int pl = get16(ip + 4);
  if (((ip[0] >> 4) != 6) || (pl + 40 > len))
    {
    warn_bound("an ipv6 packet of the lan of a ue of a bad length, dropped",
               u);
    return;
    }
  len = pl + 40;
  if ((ip[6] == ICMP6) && (pl >= 8))
    {
    if (m[0] == RS)
      {
      modem_ra(u, src);
      return;
      }
    if (m[0] == NS)
      {
      if ((pl >= 24) && (!memcmp(m + 8, g_ll1, 16)))
        eth_frame(side_of_ue(u), src, ue->mac, 0x86dd, r,
                  na_build(r, g_ll1, ue->mac, ip + 8), u);
      return;
      }
    if (!echo6(ip, len, g_ll1))
      {
      eth_frame(side_of_ue(u), src, ue->mac, 0x86dd, ip, len, u);
      return;
      }
    }
  if (link_scope(ip + 24))
    return;
  if ((ue->emm != emm_reg) || (!ue->power) || ue->going_off)
    {
    ue->noconn += 1;
    return;
    }
  if (memcmp(ip + 8, ue->pfx6, 8))
    {
    ue->spoof += 1;
    warn_bound("an ipv6 packet of the lan of a ue of a source not of its "
               "/64, dropped", u);
    return;
    }
  modem_host(ue, src);
  ue_ip_up(u, ip, len);
}

/* the pgw */

static t_nd *nd_get(t_pdn *p, const uint8_t *a)
{
  int i;
  for (i = 0; i < LTE_ARP_MAX; i++)
    if (p->nd[i].t && (!memcmp(p->nd[i].ip6, a, 16)))
      return &(p->nd[i]);
  return NULL;
}

static t_nd *nd_new(t_pdn *p, const uint8_t *a)
{
  t_nd *n = &(p->nd[0]);
  int i;
  for (i = 0; i < LTE_ARP_MAX; i++)
    if (p->nd[i].t < n->t)
      n = &(p->nd[i]);
  memset(n, 0, sizeof(t_nd));
  memcpy(n->ip6, a, 16);
  n->t = g_lte.now;
  return n;
}

/* a neighbour solicitation of target to its solicited node group */
static void ns_send(int pn, const uint8_t *target)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  uint8_t ip[40 + 32], dst[16], mac[6];
  uint8_t *m = ip + 40;
  memcpy(dst, g_nodes, 16);
  dst[11] = 1;
  dst[12] = 0xff;
  memcpy(dst + 13, target + 13, 3);
  memcpy(mac, g_mac_nodes, 2);
  memcpy(mac + 2, dst + 12, 4);
  memset(m, 0, 32);
  m[0] = NS;
  memcpy(m + 8, target, 16);
  m[24] = 1;
  m[25] = 1;
  memcpy(m + 26, p->mac, 6);
  eth_frame(side_of_pdn(pn), mac, p->mac, 0x86dd, ip,
            icmp6_put(ip, p->ip6, dst, 255, 32), 100 + pn);
}

/* to a neighbour of the lan, a solicitation first if not known */
static void pdn_send6(int pn, const uint8_t *nh, uint8_t *ip, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_nd *n = nd_get(p, nh);
  uint8_t b[16 + LTE_SDU_MAX];
  t_pk *pk;
  if (n && n->ok)
    {
    p->tx_bytes += len;
    eth_frame(side_of_pdn(pn), n->mac, p->mac, 0x86dd, ip, len, 100 + pn);
    return;
    }
  if (len > LTE_SDU_MAX)
    return;
  memcpy(b, nh, 16);
  memcpy(b + 16, ip, len);
  pk = pk_new(b, len + 16);
  pk->t = g_lte.now;
  if (pq_put(&(p->pend6), pk))
    {
    free(pk);
    warn_bound("the ipv6 packets waiting for a neighbour advertisement are "
               "at their most, one is dropped", 100 + pn);
    lte_lost();
    return;
    }
  if (!n)
    {
    nd_new(p, nh);
    ns_send(pn, nh);
    }
}

static void nd_learn(int pn, const uint8_t *a, const uint8_t *mac)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_nd *n = nd_get(p, a);
  t_pq keep;
  t_pk *pk;
  if (!n)
    n = nd_new(p, a);
  memcpy(n->mac, mac, 6);
  n->ok = 1;
  n->t = g_lte.now;
  memset(&keep, 0, sizeof(keep));
  keep.max = LTE_PEND_MAX;
  while ((pk = pq_get(&(p->pend6))) != NULL)
    {
    if (!memcmp(pk->d, a, 16))
      {
      p->tx_bytes += pk->len - 16;
      eth_frame(side_of_pdn(pn), n->mac, p->mac, 0x86dd, pk->d + 16,
                pk->len - 16, 100 + pn);
      free(pk);
      }
    else if (pq_put(&keep, pk))
      free(pk);
    }
  p->pend6 = keep;
}

/* the next hop of a destination: on the lan, or its gw6; NULL none */
static const uint8_t *next_hop(t_pdn *p, uint8_t *dst)
{
  static const uint8_t any[16];
  if (!memcmp(dst, p->ip6, 8))
    return dst;
  return memcmp(p->gw6, any, 16) ? p->gw6 : NULL;
}

/* a packet of a ue to the lan of its pdn */
static void pdn_out6(int pn, uint8_t *ip, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  const uint8_t *nh = next_hop(p, ip + 24);
  char a[48];
  if (ip[7] <= 1)
    {
    p->drops += 1;
    return;
    }
  ip[7] -= 1;
  if (!nh)
    {
    snprintf(g_why6, sizeof(g_why6), "an ipv6 packet to an address off the "
             "lan of a pdn of no gw6, dropped: the last to %s",
             ip6_str(ip + 24, a, sizeof(a)));
    warn_bound(g_why6, 100 + pn);
    p->drops += 1;
    return;
    }
  pdn_send6(pn, nh, ip, len);
}

/* an ipv6 packet of a ue out of the s1-u */
void ip6_sgw_ul(int u, uint8_t *ip, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  t_pdn *p = &(g_lte.pdn[m->apn]);
  uint8_t pfx[16], ll[16], r[40 + 56];
  int pl, v;
  if ((len < 40) || (!m->v6) || ((pl = get16(ip + 4)) + 40 > len))
    {
    warn_bound("an uplink ipv6 packet of a bad length or of a ue of no "
               "ipv6, dropped", u);
    return;
    }
  len = pl + 40;
  ip6_prefix(m->apn, u, pfx);
  memcpy(ll, g_ll1, 8);
  ip6_iid(u, ll + 8);
  if (memcmp(ip + 8, pfx, 8) && memcmp(ip + 8, ll, 16))
    {
    warn_bound("an uplink ipv6 packet of a source not of its ue, dropped",
               u);
    return;
    }
  if ((ip[6] == ICMP6) && (pl >= 8) && (ip[40] == RS))
    {
    sgw_dl(u, r, ra_build(r, pfx, g_ll1, ip + 8, NULL, 0xffffffffu));
    return;
    }
  if (link_scope(ip + 24))
    {
    warn_bound("an uplink ipv6 packet of a link scope, dropped", u);
    return;
    }
  if (!echo6(ip, len, p->ip6))
    {
    sgw_dl(u, ip, len);
    return;
    }
  v = ue_of_ip6(ip + 24);
  if (v)
    {
    sgw_dl(v, ip, len);
    return;
    }
  pdn_out6(m->apn, ip, len);
}

/* a frame of ipv6 of the lan of a pdn: neighbour discovery, the echo of
   its address, the packets for the /64 of its ues */
void ip6_pdn_rx(int pn, uint8_t *d, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  uint8_t *ip = d + 14, *m = d + 54, r[40 + 32];
  static const uint8_t any[16];
  const uint8_t *nh;
  int pl, u;
  if ((len < 54) || ((ip[0] >> 4) != 6) ||
      ((pl = get16(ip + 4)) + 54 > len))
    {
    warn_bound("an ipv6 packet of the lan of a pdn of a bad length, "
               "dropped", 100 + pn);
    return;
    }
  if (memcmp(d, p->mac, 6) && (d[0] != 0x33))
    return;
  if ((ip[6] == ICMP6) && (pl >= 24) && ((m[0] == NS) || (m[0] == NA)))
    {
    if (csum6(ip, pl))
      {
      warn_bound("a neighbour discovery of a bad checksum, ignored",
                 100 + pn);
      return;
      }
    if (m[0] == NA)
      nd_learn(pn, m + 8, (pl >= 32) && (m[24] == 2) ? m + 26 : d + 6);
    else
      {
      if (memcmp(ip + 8, any, 16))
        nd_learn(pn, ip + 8, d + 6);
      if (!memcmp(m + 8, p->ip6, 16))
        eth_frame(side_of_pdn(pn), d + 6, p->mac, 0x86dd, r,
                  na_build(r, p->ip6, p->mac, ip + 8), 100 + pn);
      }
    return;
    }
  if (link_scope(ip + 24))
    return;
  p->rx_bytes += pl + 40;
  if (!echo6(ip, pl + 40, p->ip6))
    {
    if ((nh = next_hop(p, ip + 24)) != NULL)
      pdn_send6(pn, nh, ip, pl + 40);
    return;
    }
  u = ue_of_ip6(ip + 24);
  if ((!u) || (ip[7] <= 1))
    {
    p->drops += 1;
    return;
    }
  ip[7] -= 1;
  sgw_dl(u, ip, pl + 40);
}

/* every 100 ms: the solicitations again, waiting packets too old, the
   neighbours aged */
void ip6_pdn_tick(int pn)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_pq keep;
  t_pk *pk;
  t_nd *n;
  int i;
  memset(&keep, 0, sizeof(keep));
  keep.max = LTE_PEND_MAX;
  while ((pk = pq_get(&(p->pend6))) != NULL)
    {
    if (g_lte.now > pk->t + ND_PEND_US)
      {
      warn_bound("no neighbour advertisement of a next hop of a pdn lan, an "
                 "ipv6 packet is dropped", 100 + pn);
      p->drops += 1;
      lte_lost();
      free(pk);
      continue;
      }
    n = nd_get(p, pk->d);
    if ((!n) || ((!n->ok) && (g_lte.now > n->t + ND_RETRY_US)))
      {
      if (!n)
        n = nd_new(p, pk->d);
      n->t = g_lte.now;
      ns_send(pn, pk->d);
      }
    if (pq_put(&keep, pk))
      free(pk);
    }
  p->pend6 = keep;
  for (i = 0; i < LTE_ARP_MAX; i++)
    if (p->nd[i].t && (g_lte.now > p->nd[i].t + ND_AGE_US))
      memset(&(p->nd[i]), 0, sizeof(t_nd));
}

/* ipv6 off or its pdn changed: the neighbours and what waited forgotten */
void ip6_pdn_flush(t_pdn *p)
{
  memset(p->nd, 0, sizeof(p->nd));
  pq_flush(&(p->pend6));
}

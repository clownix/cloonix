/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The core and the lans: S1 and X2 delayed by s1_ms, GTP-U of TS 29.281;
   the gateway of each pdn routing the packets of its ues to its lan, arp,
   napt when nat=on; the modem of each ue on its lan, arp and dhcp, its
   packets waiting while the ue connects. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

#define ETH_MAX 1514
#define ARP_PEND_US 3000000ULL
#define ARP_AGE_US 300000000ULL
#define ARP_RETRY_US 1000000ULL
#define NAT_UDP_US 300000000ULL
#define NAT_TCP_US 7200000000ULL
#define NAT_PORT0 1024

static const uint8_t g_bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

static int name_hash(void)
{
  char *s = get_item_name();
  unsigned int h = 0;
  while (*s)
    h = h * 31 + (unsigned char) *s++;
  return (int) (h & 0xff);
}

void ue_mac_addr(t_ue *ue, int k)
{
  uint8_t m[6] = { 0x02, 0x4c, 0x54, 0x45, 0, 0 };
  m[4] = (uint8_t) name_hash();
  m[5] = (uint8_t) k;
  memcpy(ue->mac, m, 6);
}

/* pdn k: apn, its lan 172.17.<k-1>.1/24, its ues 172.16.<k-1>.0/24 */
void pdn_defaults(t_pdn *p, int k)
{
  static const char *apn[LTE_MAX_PDN + 1] = { "", "internet", "ims", "mms",
                                              "iot" };
  uint8_t m[6] = { 0x02, 0x4c, 0x54, 0x50, 0, 0 };
  memset(p, 0, sizeof(t_pdn));
  snprintf(p->apn, sizeof(p->apn), "%s", apn[k]);
  p->ip = (172u << 24) | (17u << 16) | ((uint32_t) (k - 1) << 8) | 1;
  p->plen = 24;
  p->dns = (8u << 24) | (8u << 16) | (8u << 8) | 8;
  p->pool = (172u << 24) | (16u << 16) | ((uint32_t) (k - 1) << 8);
  p->pool_len = 24;
  p->nat = 1;
  p->pend.max = LTE_PEND_MAX;
  p->nat_next = NAT_PORT0;
  ip6_defaults(p, k);
  m[4] = (uint8_t) name_hash();
  m[5] = (uint8_t) k;
  memcpy(p->mac, m, 6);
}

/* the address of ue u in the pool of pdn p: .2 for ue1 */
uint32_t pool_ip(int p, int u)
{
  return g_lte.pdn[p].pool + 1 + (uint32_t) u;
}

void s1_send(int kind, int enb, int peer, int ue, int v1, int v2,
             uint32_t teid, uint8_t *d, int len)
{
  t_s1 *m;
  if ((len < 0) || (len > 65535))
    KOUT("ERROR %s %s: an s1 message of %d bytes", get_item_kind(),
         get_item_name(), len);
  m = item_alloc(sizeof(t_s1) + len);
  m->kind = kind;
  m->enb = enb;
  m->peer = peer;
  m->ue = ue;
  m->v1 = v1;
  m->v2 = v2;
  m->teid = teid;
  m->len = len;
  if (len)
    memcpy(m->d, d, len);
  m->due = g_lte.now + (uint64_t) (g_lte.s1_ms * 1000.0);
  if (dq_put(&(g_lte.s1q), m, m->due))
    {
    warn_bound("the links of the core hold their most, a message is lost",
               0);
    lte_lost();
    free(m);
    }
}

/* TS 29.281 5.1: the gtp-u header of a g-pdu, no sequence number */
int lte_gtpu_hdr(uint8_t *b, int up, int qfi, uint32_t teid, int len)
{
  (void) up;
  (void) qfi;
  b[0] = 0x30;
  b[1] = 0xff;
  put16(b + 2, len);
  put32(b + 4, teid);
  return 8;
}

/* the flow of a packet of the user plane by its teid: 2 the second one */
static int qfi_of(t_s1 *m)
{
  t_emm *e = &(g_lte.emm[m->ue]);
  if ((m->ue < 1) || (m->ue > g_lte.nb_ue) || (!m->teid))
    return 1;
  return ((m->teid == e->teid_ul2) || (m->teid == e->teid_dl2)) ? 2 : 1;
}

/* a cell in a message captured: an en-gnb k is 0x80 | k */
static int cell_byte(int c)
{
  return cell_gnb(c) ? 0x80 | gnb_k(c) : c;
}

/* the capture of a message: gtp-u as it is, the others kind first */
static void s1_capture(t_s1 *m)
{
  uint8_t b[65535 + 24];
  int n;
  if (!sky_is_on())
    return;
  if (m->kind == s1_gtpu)
    {
    n = g_rat->gtpu_hdr(b, !m->v1, qfi_of(m), m->teid, m->len);
    memcpy(b + n, m->d, m->len);
    sky_rec(sk_gtpu, vd_ok, m->enb, 0, m->ue, 0, 0, 0, 0, 0, 0, m->v1, 0,
            m->teid, b, m->len + n);
    return;
    }
  b[0] = (uint8_t) m->kind;
  b[1] = (uint8_t) cell_byte(m->enb);
  b[2] = (uint8_t) cell_byte(m->peer);
  b[3] = (uint8_t) m->ue;
  put32(b + 4, (uint32_t) (((m->kind == s1_erab_mod) ||
                            (m->kind == s1_erab_mod_cfm)) ?
                           cell_byte(m->v1) : m->v1));
  put32(b + 8, (uint32_t) m->v2);
  put32(b + 12, m->teid);
  n = (m->len > 65535 - 16) ? 65535 - 16 : m->len;
  memcpy(b + 16, m->d, n);
  sky_rec(sk_s1, vd_ok, m->enb, 0, m->ue, 0, 0, 0, 0, 0, 0, m->kind, 0,
          (uint32_t) cell_byte(m->peer), b, n + 16);
}

/* each message at its cell under the rat of the cell, or at the core */
void s1_tick(void)
{
  t_s1 *m;
  while ((m = dq_due(&(g_lte.s1q), g_lte.now)) != NULL)
    {
    rat_item();
    s1_capture(m);
    switch (m->kind)
      {
      case s1_initial_ue:
        mme_connected(m->enb, m->ue, m->v2);
        g_rat->core_initial(m->enb, m->ue, m->d, m->len);
        break;
      case s1_ul_nas:
        g_rat->core_ul_nas(m->enb, m->ue, m->d, m->len);
        break;
      case s1_ctx_setup_resp:
      case s1_pdu_setup_resp:
        g_rat->core_ctx_setup_resp(m->enb, m->ue, m->teid, (uint32_t) m->v2);
        break;
      case s1_erab_setup_resp:
        mme_erab_setup_resp(m->enb, m->ue, m->teid);
        break;
      case s1_release_req:
        mme_release_req(m->enb, m->ue, m->v2);
        break;
      case s1_release_complete:
        break;
      case s1_path_switch:
        mme_path_switch(m->enb, m->ue, m->v1, m->teid, (uint32_t) m->v2);
        break;
      case s1_gtpu:
        if (m->v1)
          {
          rat_cell(m->enb);
          enb_gtpu_dl(m->enb, m->ue, m->teid, m->d, m->len);
          }
        else if ((m->teid != g_lte.emm[m->ue].teid_ul) &&
                 ((!m->teid) || (m->teid != g_lte.emm[m->ue].teid_ul2)))
          warn_bound("a gtp-u packet of a teid not known, dropped", m->ue);
        else
          sgw_ul(m->ue, m->d, m->len);
        break;
      case s1_dl_nas:
      case s1_ctx_setup:
      case s1_erab_setup:
      case s1_pdu_setup:
      case s1_release_cmd:
      case s1_paging:
      case s1_path_switch_ack:
        rat_cell(m->enb);
        enb_s1_rx(m);
        break;
      case x2_ho_req:
      case x2_ho_ack:
      case x2_sn_status:
      case x2_release:
      case x2_fwd:
        rat_cell(m->peer);
        enb_s1_rx(m);
        break;
      case x2_sgnb_add:
      case x2_sgnb_add_ack:
      case x2_sgnb_reconf:
      case x2_sgnb_release:
      case x2_sgnb_release_req:
      case s1_erab_mod:
      case s1_erab_mod_cfm:
        endc_s1_rx(m);
        break;
      default:
        KERR("ERROR %s %s: an s1 message of kind %d", get_item_kind(),
             get_item_name(),
             m->kind);
      }
    free(m);
    }
  rat_item();
}

static int ue_of_ip(uint32_t ip)
{
  int u;
  if (!ip)
    return 0;
  for (u = 1; u <= g_lte.nb_ue; u++)
    if ((g_lte.emm[u].ip == ip) && (g_lte.emm[u].state != emm_dereg))
      return u;
  return 0;
}

static void ip_csum_set(uint8_t *ip)
{
  int ihl = (ip[0] & 0x0f) * 4;
  ip[10] = ip[11] = 0;
  put16(ip + 10, ip_csum(ip, ihl, 0));
}

static void icmp_csum_set(uint8_t *ip, int len)
{
  int ihl = (ip[0] & 0x0f) * 4;
  put16(ip + ihl + 2, 0);
  put16(ip + ihl + 2, ip_csum(ip + ihl, len - ihl, 0));
}

static void csum_fix32(uint8_t *ck, uint32_t old, uint32_t new)
{
  sum_fix(ck, (uint16_t) (old >> 16), (uint16_t) (new >> 16));
  sum_fix(ck, (uint16_t) old, (uint16_t) new);
}

static t_nat *nat_out_find(t_pdn *p, int proto, uint32_t ip, int port)
{
  int i;
  for (i = 0; i < LTE_NAT_MAX; i++)
    if (p->nt[i].used && (p->nt[i].proto == proto) &&
        (p->nt[i].ue_ip == ip) && (p->nt[i].ue_port == port))
      return &(p->nt[i]);
  return NULL;
}

static t_nat *nat_in_find(t_pdn *p, int proto, int pub)
{
  int i;
  for (i = 0; i < LTE_NAT_MAX; i++)
    if (p->nt[i].used && (p->nt[i].proto == proto) && (p->nt[i].pub == pub))
      return &(p->nt[i]);
  return NULL;
}

static t_nat *nat_new(t_pdn *p, int pn, int proto, uint32_t ip, int port)
{
  int i, k, pub;
  for (i = 0; (i < LTE_NAT_MAX) && p->nt[i].used; i++);
  if (i == LTE_NAT_MAX)
    {
    warn_bound("the nat holds its most bindings, a packet is dropped",
               100 + pn);
    return NULL;
    }
  for (k = 0; k < 65536 - NAT_PORT0; k++)
    {
    pub = p->nat_next++;
    if (p->nat_next < NAT_PORT0)
      p->nat_next = NAT_PORT0;
    if (!nat_in_find(p, proto, pub))
      break;
    }
  p->nt[i].used = 1;
  p->nt[i].proto = proto;
  p->nt[i].ue_ip = ip;
  p->nt[i].ue_port = (uint16_t) port;
  p->nt[i].pub = (uint16_t) pub;
  return &(p->nt[i]);
}

/* the port field of a transport: tcp udp, the id of an icmp echo */
static uint8_t *port_at(uint8_t *ip, int len, int src, int *ck)
{
  int ihl = (ip[0] & 0x0f) * 4, proto = ip[9];
  *ck = -1;
  if ((proto == 6) && (len >= ihl + 20))
    {
    *ck = ihl + 16;
    return ip + ihl + (src ? 0 : 2);
    }
  if ((proto == 17) && (len >= ihl + 8))
    {
    *ck = (get16(ip + ihl + 6)) ? ihl + 6 : -1;
    return ip + ihl + (src ? 0 : 2);
    }
  if ((proto == 1) && (len >= ihl + 8) &&
      ((ip[ihl] == 8) || (ip[ihl] == 0)))
    {
    *ck = ihl + 2;
    return ip + ihl + 4;
    }
  return NULL;
}

static void frag_keep(t_pdn *p, uint32_t ip, int id, uint32_t ue)
{
  p->frag_ip[p->frag_next] = ip;
  p->frag_id[p->frag_next] = (uint16_t) id;
  p->frag_ue[p->frag_next] = ue;
  p->frag_next = (p->frag_next + 1) % LTE_FRAG_MAX;
}

static uint32_t frag_find(t_pdn *p, uint32_t ip, int id)
{
  int i;
  for (i = 0; i < LTE_FRAG_MAX; i++)
    if ((p->frag_ip[i] == ip) && (p->frag_id[i] == id))
      return p->frag_ue[i];
  return 0;
}

/* the packet, its address at field at and its port of a binding: another
   address, another port, the sums after them */
static void nat_set(uint8_t *ip, int at, uint32_t addr, uint8_t *pp, int port,
                    int ck)
{
  if ((ck >= 0) && (ip[9] != 1))
    csum_fix32(ip + ck, get32(ip + at), addr);
  if (ck >= 0)
    sum_fix(ip + ck, get16(pp), (uint16_t) port);
  put16(pp, port);
  put32(ip + at, addr);
  ip_csum_set(ip);
}

/* the packet quoted by an icmp error, NULL not one */
static uint8_t *icmp_error(uint8_t *ip, int len)
{
  int ihl = (ip[0] & 0x0f) * 4;
  if ((ip[9] == 1) && (len >= ihl + 28) &&
      ((ip[ihl] == 3) || (ip[ihl] == 11)))
    return ip + ihl + 8;
  return NULL;
}

/* an icmp error at field at, the packet in it at the other one */
static void nat_error(uint8_t *ip, int len, uint8_t *in, int at,
                      uint32_t addr, uint8_t *pp, int port)
{
  put32(in + 28 - at, addr);
  ip_csum_set(in);
  put16(pp, port);
  put32(ip + at, addr);
  icmp_csum_set(ip, len);
  ip_csum_set(ip);
}

/* a packet of a ue to the lan: its source the address of the pdn and a
   port of a binding; -1 dropped */
static int nat_out(int pn, uint8_t *ip, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  uint32_t src = get32(ip + 12);
  int fr = get16(ip + 6), ck, port, proto = ip[9];
  uint8_t *pp, *in;
  t_nat *b;
  if (fr & 0x1fff)
    {
    if (frag_find(p, src, get16(ip + 4)) != src)
      {
      warn_bound("a fragment of no first fragment through the nat, dropped",
                 100 + pn);
      return -1;
      }
    put32(ip + 12, p->ip);
    ip_csum_set(ip);
    return 0;
    }
  pp = port_at(ip, len, 1, &ck);
  if ((!pp) && ((in = icmp_error(ip, len)) != NULL))
    {
    pp = port_at(in, len - (int) (in - ip), 0, &ck);
    b = pp ? nat_out_find(p, in[9], src, get16(pp)) : NULL;
    if (!b)
      return -1;
    nat_error(ip, len, in, 12, p->ip, pp, b->pub);
    return 0;
    }
  if (!pp)
    {
    warn_bound("a packet of a protocol the nat does not map, dropped",
               100 + pn);
    return -1;
    }
  port = get16(pp);
  b = nat_out_find(p, proto, src, port);
  if ((!b) && (!(b = nat_new(p, pn, proto, src, port))))
    return -1;
  b->t = g_lte.now;
  nat_set(ip, 12, p->ip, pp, b->pub, ck);
  if (fr & 0x2000)
    frag_keep(p, src, get16(ip + 4), src);
  return 0;
}

/* a packet of the lan to the pdn: back to its ue, 0 no binding */
static int nat_in(int pn, uint8_t *ip, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  uint32_t ue, src = get32(ip + 12);
  int ihl = (ip[0] & 0x0f) * 4, fr = get16(ip + 6), ck, proto = ip[9];
  uint8_t *pp, *in;
  t_nat *b;
  if (fr & 0x1fff)
    {
    ue = frag_find(p, src, get16(ip + 4));
    if (!ue)
      return 0;
    put32(ip + 16, ue);
    ip_csum_set(ip);
    return ue_of_ip(ue);
    }
  pp = port_at(ip, len, 0, &ck);
  if ((!pp) && ((in = icmp_error(ip, len)) != NULL))
    {
    pp = port_at(in, len - (int) (in - ip), 1, &ck);
    b = pp ? nat_in_find(p, in[9], get16(pp)) : NULL;
    if (!b)
      return 0;
    nat_error(ip, len, in, 16, b->ue_ip, pp, b->ue_port);
    return ue_of_ip(b->ue_ip);
    }
  if ((!pp) || ((proto == 1) && (ip[ihl] != 0)))
    return 0;
  b = nat_in_find(p, proto, get16(pp));
  if (!b)
    return 0;
  b->t = g_lte.now;
  nat_set(ip, 16, b->ue_ip, pp, b->ue_port, ck);
  if (fr & 0x2000)
    frag_keep(p, src, get16(ip + 4), b->ue_ip);
  return ue_of_ip(b->ue_ip);
}

static int mac_none(uint8_t *m)
{
  return !(m[0] | m[1] | m[2] | m[3] | m[4] | m[5]);
}

static t_arp *arp_get(t_pdn *p, uint32_t ip)
{
  int i;
  for (i = 0; i < LTE_ARP_MAX; i++)
    if (p->arp[i].ip == ip)
      return &(p->arp[i]);
  return NULL;
}

static void arp_learn(int pn, uint32_t ip, uint8_t *mac)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_arp *a = arp_get(p, ip);
  int i, old = 0;
  if (!a)
    {
    for (i = 0; i < LTE_ARP_MAX; i++)
      {
      if (!p->arp[i].ip)
        break;
      if (p->arp[i].t < p->arp[old].t)
        old = i;
      }
    a = &(p->arp[(i < LTE_ARP_MAX) ? i : old]);
    }
  a->ip = ip;
  memcpy(a->mac, mac, 6);
  a->t = g_lte.now;
}

void eth_frame(int side, uint8_t *dst, uint8_t *src, int et, uint8_t *d,
               int len, int who)
{
  uint8_t f[ETH_MAX];
  if (len + 14 > ETH_MAX)
    {
    warn_bound("a packet past the mtu of its lan, dropped", who);
    return;
    }
  memcpy(f, dst, 6);
  memcpy(f + 6, src, 6);
  put16(f + 12, et);
  memcpy(f + 14, d, len);
  item_tx(side, f, len + 14);
}

/* an arp of mac at ip: a request to all, tha NULL, or its answer */
static void arp_frame(int side, uint8_t *mac, uint32_t ip, uint8_t *tha,
                      uint32_t tip, int who)
{
  uint8_t a[28];
  int n = 0;
  memset(a, 0, sizeof(a));
  PUT(a, n, B16(1), B16(0x0800), 6, 4, B16(tha ? 2 : 1));
  memcpy(a + 8, mac, 6);
  put32(a + 14, ip);
  if (tha)
    memcpy(a + 18, tha, 6);
  put32(a + 24, tip);
  eth_frame(side, tha ? tha : (uint8_t *) g_bcast, mac, 0x0806, a, 28, who);
}

static void arp_send(int pn, uint8_t *tha, uint32_t tip)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  arp_frame(side_of_pdn(pn), p->mac, p->ip, tha, tip, 100 + pn);
}

/* put on a lan, a gratuitous arp: a machine there may have the address with
   the mac of the gateway before */
void pdn_plugged(int side)
{
  arp_send(side + 1, NULL, g_lte.pdn[side + 1].ip);
}

/* an ip packet to its next hop of the lan, arp first if not known */
static void pdn_send(int pn, uint32_t nh, uint8_t *ip, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_arp *a = arp_get(p, nh);
  t_pk *pk;
  if (a && (!mac_none(a->mac)))
    {
    p->tx_bytes += len;
    eth_frame(side_of_pdn(pn), a->mac, p->mac, 0x0800, ip, len, 100 + pn);
    return;
    }
  pk = pk_new(ip, len);
  pk->t = ((uint64_t) nh << 32) | (uint32_t) (g_lte.now / 1000);
  if (pq_put(&(p->pend), pk))
    {
    free(pk);
    warn_bound("the packets waiting for an arp answer are at their most, "
               "one is dropped", 100 + pn);
    lte_lost();
    return;
    }
  if ((!a) || (g_lte.now > a->t + ARP_RETRY_US))
    {
    if (!a)
      {
      arp_learn(pn, nh, (uint8_t *) "\0\0\0\0\0\0");
      a = arp_get(p, nh);
      }
    a->t = g_lte.now;
    arp_send(pn, NULL, nh);
    }
}

static void pdn_flush(int pn, uint32_t ip)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_pq keep;
  t_pk *pk;
  memset(&keep, 0, sizeof(keep));
  keep.max = LTE_PEND_MAX;
  while ((pk = pq_get(&(p->pend))) != NULL)
    {
    if ((uint32_t) (pk->t >> 32) == ip)
      {
      pdn_send(pn, ip, pk->d, pk->len);
      free(pk);
      }
    else if (pq_put(&keep, pk))
      free(pk);
    }
  p->pend = keep;
}

/* why: one buffer for each what, one key of warn_bound, the facts of the
   latest packet dropped */
static void warn_packet(char *why, int size, const char *what, uint8_t *ip,
                        int len, int who)
{
  int ihl = (ip[0] & 0x0f) * 4;
  char port[16] = "";
  if (((ip[9] == 6) || (ip[9] == 17)) && (len >= ihl + 4))
    snprintf(port, sizeof(port), " port %d", (ip[ihl+2] << 8) | ip[ihl+3]);
  snprintf(why, size, "%s, dropped: the last from %d.%d.%d.%d to "
           "%d.%d.%d.%d, ip protocol %d%s", what, ip[12], ip[13], ip[14],
           ip[15], ip[16], ip[17], ip[18], ip[19], ip[9], port);
  warn_bound(why, who);
}

/* a packet of a ue for the lan of its pdn */
static void pdn_out(int pn, uint8_t *ip, int len)
{
  static char why[192];
  t_pdn *p = &(g_lte.pdn[pn]);
  uint32_t dst = get32(ip + 16), mask = 0xffffffffu << (32 - p->plen), nh;
  if (ip[8] <= 1)
    {
    p->drops += 1;
    return;
    }
  ip[8] -= 1;
  if (p->nat && nat_out(pn, ip, len))
    {
    p->drops += 1;
    return;
    }
  if (!p->nat)
    ip_csum_set(ip);
  nh = ((dst & mask) == (p->ip & mask)) ? dst : p->gw;
  if (!nh)
    {
    warn_packet(why, sizeof(why), "a packet to an address off the lan of a "
                "pdn of no gateway", ip, len, 100 + pn);
    p->drops += 1;
    return;
    }
  pdn_send(pn, nh, ip, len);
}

/* a ping to me turned into its answer; the address it goes to, 0 not one */
static uint32_t echo_reply(uint32_t me, uint8_t *ip, int len)
{
  int ihl = (ip[0] & 0x0f) * 4;
  uint32_t src = get32(ip + 12);
  if ((!src) || (get32(ip + 16) != me) || (ip[9] != 1) || (len < ihl + 8) ||
      (ip[ihl] != 8) || (get16(ip + 6) & 0x3fff))
    return 0;
  put32(ip + 16, src);
  put32(ip + 12, me);
  ip[8] = 64;
  ip[ihl] = 0;
  icmp_csum_set(ip, len);
  ip_csum_set(ip);
  return src;
}

/* an ip packet of a ue out of the s1-u: to another ue, or its pdn lan */
void sgw_ul(int u, uint8_t *ip, int len)
{
  static char why[192];
  t_emm *m = &(g_lte.emm[u]);
  int v, tl;
  if ((len >= 1) && ((ip[0] >> 4) == 6))
    {
    ip6_sgw_ul(u, ip, len);
    return;
    }
  if ((len < 20) || ((ip[0] >> 4) != 4) || ((ip[0] & 0x0f) < 5))
    {
    warn_bound("an uplink packet neither ipv4 nor ipv6, dropped", u);
    return;
    }
  tl = get16(ip + 2);
  if ((tl < (ip[0] & 0x0f) * 4) || (tl > len))
    {
    warn_bound("an uplink packet of a bad length, dropped", u);
    return;
    }
  if (get32(ip + 12) != m->ip)
    {
    warn_packet(why, sizeof(why), "an uplink packet of a source not the "
                "address of its ue", ip, len, u);
    return;
    }
  v = ue_of_ip(get32(ip + 16));
  if (v && (g_lte.emm[v].state == emm_reg))
    sgw_dl(v, ip, tl);
  else if (echo_reply(g_lte.pdn[m->apn].ip, ip, tl))
    sgw_dl(u, ip, tl);
  else
    pdn_out(m->apn, ip, tl);
}

/* the tunnel of a packet down: the dedicated bearer when its tft takes
   it, the default one otherwise */
static uint32_t teid_dl_of(t_emm *m, uint8_t *ip, int len)
{
  if ((m->ded == 2) && m->teid_dl2 && tft_match(&(m->tft), ip, len))
    return m->teid_dl2;
  return m->teid_dl;
}

/* a packet down to the cell of its bearer: the default one through the
   gnb of the secondary node when en-dc moved it there */
static void sgw_down(t_emm *m, int u, uint8_t *ip, int len)
{
  uint32_t teid = teid_dl_of(m, ip, len);
  if (m->scg && (teid == m->teid_dl))
    s1_send(s1_gtpu, m->scg, 0, u, 1, 0, m->teid_scg, ip, len);
  else
    s1_send(s1_gtpu, m->dl_enb, 0, u, 1, 0, teid, ip, len);
}

/* an ip packet for a ue: its cell, or waiting for its paging; a ue whose
   service request came waits for its bearer, not paged again */
void sgw_dl(int u, uint8_t *ip, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  t_pk *pk;
  if (m->state != emm_reg)
    {
    g_lte.pdn[m->apn ? m->apn : 1].drops += 1;
    return;
    }
  if (m->s1 && m->teid_dl)
    {
    sgw_down(m, u, ip, len);
    return;
    }
  pk = pk_new(ip, len);
  if (pq_put(&(m->pagq), pk))
    {
    free(pk);
    warn_bound("the paging buffer of a ue is full, a packet is dropped", u);
    lte_lost();
    }
  if ((!m->paging) && (!m->s1))
    {
    m->paging = 1;
    m->page_t = g_lte.now;
    }
}

void sgw_flush_paging(int u)
{
  t_emm *m = &(g_lte.emm[u]);
  t_pk *pk;
  m->paging = 0;
  while ((pk = pq_get(&(m->pagq))) != NULL)
    {
    sgw_down(m, u, pk->d, pk->len);
    free(pk);
    }
}

/* the s1-u at the cell: down the drb of its teid, or to the target of a
   handover; at a gnb that of the leg, its activity that of the ue at its
   enb, as an SgNB Activity Notification would tell */
void enb_gtpu_dl(int c, int u, uint32_t teid, uint8_t *ip, int len)
{
  t_ctx *x = g_lte.enb[c].ctx[ue_at(c, u)], *y;
  if (x && cell_gnb(c) && x->ho_peer &&
      ((y = g_lte.enb[x->ho_peer].ctx[u]) != NULL))
    y->act_t = g_lte.now;
  int l = (x && x->qci2 && teid && (teid == x->teid_dl2)) ? LTE_DRB2 : LTE_DRB;
  if (x && (x->state == cx_ho_out))
    {
    s1_send(x2_fwd, c, x->ho_peer, u, l == LTE_DRB2, 0, 0, ip, len);
    return;
    }
  if ((!x) || (!x->rb[l].on) || (x->state == cx_gone))
    {
    warn_bound("a packet for a ue of no bearer at its cell, dropped", u);
    lte_lost();
    return;
    }
  if (!rb_send(&(x->rb[l]), l, ip, len, g_lte.now))
    g_lte.enb[c].rate_dl_b += len;
  if (x->state == cx_inactive)
    enb_ran_page(c, u);
}

static void pdn_ip(int pn, uint8_t *ip, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  int ihl, tl, u = 0;
  uint32_t dst, asker;
  if ((len < 20) || ((ip[0] >> 4) != 4) || ((ip[0] & 0x0f) < 5))
    return;
  ihl = (ip[0] & 0x0f) * 4;
  tl = get16(ip + 2);
  if ((tl < ihl) || (tl > len) || ip_csum(ip, ihl, 0))
    {
    warn_bound("a packet of the lan of a bad header, dropped", 100 + pn);
    return;
    }
  dst = get32(ip + 16);
  p->rx_bytes += tl;
  if ((asker = echo_reply(p->ip, ip, tl)) != 0)
    {
    pdn_send(pn, asker, ip, tl);
    return;
    }
  if ((dst == p->ip) && p->nat)
    u = nat_in(pn, ip, tl);
  else if ((dst != p->ip) && (!p->nat))
    u = ue_of_ip(dst);
  if ((!u) || (ip[8] <= 1))
    {
    p->drops += 1;
    return;
    }
  ip[8] -= 1;
  ip_csum_set(ip);
  sgw_dl(u, ip, tl);
}

/* a frame of the lan of a pdn */
void pdn_rx(int pn, uint8_t *d, int len)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  uint32_t sip, tip;
  int et;
  if (len < 14)
    return;
  et = get16(d + 12);
  if ((et == 0x0806) && (len >= 42) && (get16(d + 14) == 1) &&
      (get16(d + 16) == 0x0800))
    {
    sip = get32(d + 28);
    tip = get32(d + 38);
    if (sip && (((sip ^ p->ip) >> (32 - p->plen)) == 0) &&
        (!mac_none(d + 22)))
      {
      arp_learn(pn, sip, d + 22);
      pdn_flush(pn, sip);
      }
    if ((get16(d + 20) == 1) && (tip == p->ip))
      arp_send(pn, d + 22, sip);
    return;
    }
  if ((et == 0x0800) && (!memcmp(d, p->mac, 6)))
    pdn_ip(pn, d + 14, len - 14);
  else if ((et == 0x86dd) && p->v6)
    ip6_pdn_rx(pn, d, len);
}

/* every 100 ms: arp to retry and to age, waiting packets too old, the
   bindings of the nat out of use */
void pdn_tick(int pn)
{
  t_pdn *p = &(g_lte.pdn[pn]);
  t_pq keep;
  t_pk *pk;
  t_arp *a;
  uint32_t ip;
  int i;
  memset(&keep, 0, sizeof(keep));
  keep.max = LTE_PEND_MAX;
  while ((pk = pq_get(&(p->pend))) != NULL)
    {
    ip = (uint32_t) (pk->t >> 32);
    if ((uint32_t) (g_lte.now / 1000) - (uint32_t) pk->t > ARP_PEND_US / 1000)
      {
      warn_bound("no arp answer of a next hop of a pdn lan, a packet is "
                 "dropped", 100 + pn);
      p->drops += 1;
      lte_lost();
      free(pk);
      continue;
      }
    a = arp_get(p, ip);
    if (a && (g_lte.now > a->t + ARP_RETRY_US))
      {
      a->t = g_lte.now;
      arp_send(pn, NULL, ip);
      }
    if (pq_put(&keep, pk))
      free(pk);
    }
  p->pend = keep;
  for (i = 0; i < LTE_ARP_MAX; i++)
    if (p->arp[i].ip && (g_lte.now > p->arp[i].t + ARP_AGE_US))
      memset(&(p->arp[i]), 0, sizeof(t_arp));
  for (i = 0; i < LTE_NAT_MAX; i++)
    if (p->nt[i].used &&
        (g_lte.now > p->nt[i].t +
         ((p->nt[i].proto == 6) ? NAT_TCP_US : NAT_UDP_US)))
      p->nt[i].used = 0;
  ip6_pdn_tick(pn);
}

/* the modem of a ue */

static uint32_t modem_gw(uint32_t ip)
{
  return (ip & 0xffffff00u) | (((ip & 0xff) == 1) ? 254 : 1);
}

static void modem_dhcp(int u, uint8_t *ip, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t r[300 + 28], *b, *o, type = 0;
  uint32_t req = 0, gw;
  int ihl = (ip[0] & 0x0f) * 4, i, n, k;
  b = ip + ihl + 8;
  n = len - ihl - 8;
  if ((n < 240) || (b[0] != 1) || (get32(b + 236) != 0x63825363))
    return;
  for (i = 240; (i + 1 < n) && (b[i] != 255); )
    {
    if (b[i] == 0)
      {
      i++;
      continue;
      }
    if (i + 2 + b[i + 1] > n)
      break;
    if ((b[i] == 53) && (b[i + 1] == 1))
      type = b[i + 2];
    if ((b[i] == 50) && (b[i + 1] == 4))
      req = get32(b + i + 2);
    i += 2 + b[i + 1];
    }
  if ((type != 1) && (type != 3))
    return;
  if (!ue->ip)
    {
    ue->noconn += 1;
    return;
    }
  gw = modem_gw(ue->ip);
  memset(r, 0, sizeof(r));
  o = r + 28;
  o[0] = 2;
  o[1] = 1;
  o[2] = 6;
  memcpy(o + 4, b + 4, 4);
  memcpy(o + 10, b + 10, 2);
  put32(o + 16, ue->ip);
  put32(o + 20, gw);
  memcpy(o + 28, b + 28, 16);
  put32(o + 236, 0x63825363);
  k = 240;
  PUT(o, k, 53, 1);
  if (type == 1)
    o[k++] = 2;
  else
    o[k++] = (req && (req != ue->ip) && (get32(b + 12) != ue->ip)) ? 6 : 5;
  PUT(o, k, 54, 4, B32(gw));
  if (o[242] != 6)
    {
    PUT(o, k, 51, 4, B32(3600), 1, 4, B32(0xffffff00u), 3, 4, B32(gw), 6, 4,
        B32(g_lte.pdn[ue->apn].dns));
    }
  o[k++] = 255;
  while (k < 300)
    o[k++] = 0;
  r[0] = 0x45;
  put16(r + 2, 28 + k);
  r[8] = 64;
  r[9] = 17;
  put32(r + 12, gw);
  put32(r + 16, 0xffffffffu);
  ip_csum_set(r);
  put16(r + 20, 67);
  put16(r + 22, 68);
  put16(r + 24, 8 + k);
  eth_frame(side_of_ue(u), (uint8_t *) g_bcast, ue->mac, 0x0800, r, 28 + k,
            u);
}

/* the station of the address of the ue: the downlink goes to it */
void modem_host(t_ue *ue, uint8_t *mac)
{
  memcpy(ue->peer_mac, mac, 6);
  ue->peer_known = 1;
}

static void modem_arp(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint32_t sip, tip;
  if ((len < 42) || (get16(d + 14) != 1) || (get16(d + 16) != 0x0800))
    return;
  sip = get32(d + 28);
  tip = get32(d + 38);
  if (sip && (sip == ue->ip))
    modem_host(ue, d + 6);
  if ((get16(d + 20) != 1) || (!tip) || (tip == sip) ||
      (ue->ip && (tip == ue->ip)))
    return;
  arp_frame(side_of_ue(u), ue->mac, tip, d + 22, sip, u);
}

/* the drb of a packet up: the dedicated one when its tft takes it */
static int ue_drb_of(t_ue *ue, uint8_t *ip, int len)
{
  if (ue->rb[LTE_DRB2].on && tft_match(&(ue->tft), ip, len))
    return LTE_DRB2;
  return LTE_DRB;
}

static void ue_drb_send(t_ue *ue, uint8_t *ip, int len)
{
  int l = ue_drb_of(ue, ip, len);
  if ((!rb_send(&(ue->rb[l]), l, ip, len, g_lte.now)) && (l == LTE_DRB2))
    ue->b_tx += 1;
}

/* an ip packet of the ue up its drb, or waiting while it connects */
void ue_ip_up(int u, uint8_t *ip, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_pk *pk;
  ue->tx_pk += 1;
  ue->tx_bytes += len;
  if (ue_scg_up(u) && (!ue->ulq.nb) && (ue_drb_of(ue, ip, len) == LTE_DRB))
    {
    ue_scg_ip(u, ip, len);
    return;
    }
  if ((ue->rrc == rrc_conn) && ue->rb[LTE_DRB].on && (!ue->ulq.nb) &&
      (ue->ra == ra_none))
    {
    ue_drb_send(ue, ip, len);
    return;
    }
  pk = pk_new(ip, len);
  if (pq_put(&(ue->ulq), pk))
    {
    free(pk);
    warn_bound("the packets of a ue waiting for its connection are at "
               "their most, one is dropped", u);
    lte_lost();
    }
}

/* a frame of the lan of a ue */
void modem_rx(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t *ip;
  int et, ihl, tl;
  if (len < 14)
    return;
  et = get16(d + 12);
  if (et == 0x0806)
    {
    modem_arp(u, d, len);
    return;
    }
  if (et == 0x86dd)
    {
    if ((ue->ip6on == 2) && (len >= 54))
      ip6_modem_rx(u, d + 6, d + 14, len - 14);
    else
      ue->v6 += 1;
    return;
    }
  if ((et != 0x0800) || ((memcmp(d, ue->mac, 6)) && memcmp(d, g_bcast, 6)))
    return;
  ip = d + 14;
  if ((len < 34) || ((ip[0] >> 4) != 4) || ((ip[0] & 0x0f) < 5))
    return;
  ihl = (ip[0] & 0x0f) * 4;
  tl = get16(ip + 2);
  if ((tl < ihl) || (tl > len - 14))
    {
    warn_bound("a packet of the lan of a ue of a bad length, dropped", u);
    return;
    }
  if ((ip[9] == 17) && (tl >= ihl + 8) && (get16(ip + ihl + 2) == 67))
    {
    modem_dhcp(u, ip, tl);
    return;
    }
  if (ue->ip && echo_reply(modem_gw(ue->ip), ip, tl))
    {
    eth_frame(side_of_ue(u), d + 6, ue->mac, 0x0800, ip, tl, u);
    return;
    }
  if ((!ue->ip) || (ue->emm != emm_reg) || (!ue->power) || ue->going_off)
    {
    ue->noconn += 1;
    return;
    }
  if (get32(ip + 12) != ue->ip)
    {
    ue->spoof += 1;
    warn_bound("a packet of the lan of a ue of a source not its address, "
               "dropped", u);
    return;
    }
  modem_host(ue, d + 6);
  ue_ip_up(u, ip, tl);
}

/* an ip packet of the drb to the lan of the ue */
void modem_tx_ip(int u, uint8_t *ip, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  if ((len >= 1) && ((ip[0] >> 4) == 6) && ip6_modem_dl(u, ip, len))
    return;
  ue->rx_pk += 1;
  ue->rx_bytes += len;
  eth_frame(side_of_ue(u), ue->peer_known ? ue->peer_mac :
            (uint8_t *) g_bcast, ue->mac,
            ((len >= 1) && ((ip[0] >> 4) == 6)) ? 0x86dd : 0x0800, ip, len,
            u);
}

/* what waited for the connection, down the drb once it is there, the
   default one of a secondary cell group up its leg */
void modem_flush(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_pk *pk;
  if ((ue->rrc != rrc_conn) || (!ue->rb[LTE_DRB].on) || (ue->ra != ra_none))
    return;
  while ((ue->rb[LTE_DRB].rlc.sdu.nb < LTE_RLC_Q) &&
         ((!ue->rb[LTE_DRB2].on) ||
          (ue->rb[LTE_DRB2].rlc.sdu.nb < LTE_RLC_Q)) &&
         ((!ue_scg_up(u)) ||
          (g_lte.ue[ue->leg].rb[LTE_DRB].rlc.sdu.nb < LTE_RLC_Q)) &&
         ((pk = pq_get(&(ue->ulq))) != NULL))
    {
    if (ue_scg_up(u) && (ue_drb_of(ue, pk->d, pk->len) == LTE_DRB))
      ue_scg_ip(u, pk->d, pk->len);
    else
      ue_drb_send(ue, pk->d, pk->len);
    free(pk);
    }
}

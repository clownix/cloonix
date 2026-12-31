/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The headers of the frames of the lan: read, made, summed. */
#include <stdio.h>
#include <string.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "nat_sock.h"
#include "nat.h"

static const uint8_t g_v4[12] = { 0,0,0,0, 0,0,0,0, 0,0,0xff,0xff };

int addr_v4(const t_addr *a)
{
  return !memcmp(a->a, g_v4, 12);
}

void addr_set4(t_addr *a, uint32_t ip)
{
  memcpy(a->a, g_v4, 12);
  memcpy(a->a + 12, &ip, 4);
}

uint32_t addr_get4(const t_addr *a)
{
  uint32_t ip;
  memcpy(&ip, a->a + 12, 4);
  return ip;
}

int addr_same(const t_addr *a, const t_addr *b)
{
  return !memcmp(a, b, sizeof(t_addr));
}

const char *addr_txt(const t_addr *a)
{
  static __thread char txt[2][INET6_ADDRSTRLEN];
  static __thread int i;
  i = !i;
  if (addr_v4(a))
    inet_ntop(AF_INET, a->a + 12, txt[i], INET6_ADDRSTRLEN);
  else
    inet_ntop(AF_INET6, a->a, txt[i], INET6_ADDRSTRLEN);
  return txt[i];
}

uint32_t key_hash(const t_key *k)
{
  const uint8_t *p = (const uint8_t *) k;
  uint32_t h = 0, w;
  unsigned int i;
  for (i = 0; i < sizeof(t_key); i += 4)
    {
    memcpy(&w, p + i, 4);
    h = (h ^ w) * 0x9E3779B1;
    h ^= h >> 15;
    }
  return h;
}

/* 0 for an ip packet whole in its frame, its first extension headers of
   ipv6 passed; -1 for a fragment, which the nat does not take */
int pkt_parse(t_pkt *p)
{
  uint8_t *ip;
  int type, n;
  if (p->len < ETH_LEN + 20)
    return -1;
  p->l3 = ETH_LEN;
  ip = p->f + ETH_LEN;
  type = get16(p->f + 12);
  p->k.gport = p->k.pport = 0;
  if ((type == 0x0800) && ((ip[0] >> 4) == 4))
    {
    p->v4 = 1;
    p->l4 = ETH_LEN + (ip[0] & 15) * 4;
    p->end = ETH_LEN + get16(ip + 2);
    p->proto = ip[9];
    if ((p->l4 < ETH_LEN + 20) || (get16(ip + 6) & 0x3fff))
      return -1;
    memcpy(p->k.g.a, g_v4, 12);
    memcpy(p->k.g.a + 12, ip + 12, 4);
    memcpy(p->k.p.a, g_v4, 12);
    memcpy(p->k.p.a + 12, ip + 16, 4);
    }
  else if ((type == 0x86dd) && ((ip[0] >> 4) == 6) &&
           (p->len >= ETH_LEN + 40))
    {
    p->v4 = 0;
    p->l4 = ETH_LEN + 40;
    p->end = p->l4 + get16(ip + 4);
    p->proto = ip[6];
    memcpy(p->k.g.a, ip + 8, 16);
    memcpy(p->k.p.a, ip + 24, 16);
    for (n = 0; (n < 4) && ((p->proto == 0) || (p->proto == 43) ||
                            (p->proto == 60)); n++)
      {
      if (p->l4 + 8 > p->len)
        return -1;
      p->proto = p->f[p->l4];
      p->l4 += (p->f[p->l4 + 1] + 1) * 8;
      }
    }
  else
    return -1;
  if ((p->end > p->len) || (p->l4 > p->end))
    return -1;
  if (((p->proto == IPPROTO_TCP) || (p->proto == IPPROTO_UDP)) &&
      (p->l4 + 8 <= p->end))
    {
    memcpy(&(p->k.gport), p->f + p->l4, 2);
    memcpy(&(p->k.pport), p->f + p->l4 + 2, 2);
    }
  return 0;
}

uint8_t *pkt_head(uint8_t *f, const t_key *k, const uint8_t *mac, int proto,
                  int bytes)
{
  static __thread uint16_t id;
  uint8_t *ip = f + ETH_LEN;
  memcpy(f, mac, 6);
  memcpy(f + 6, g_mac, 6);
  if (addr_v4(&(k->g)))
    {
    put16(f + 12, 0x0800);
    memset(ip, 0, 20);
    ip[0] = 0x45;
    put16(ip + 2, 20 + bytes);
    put16(ip + 4, id++);
    ip[6] = 0x40;
    ip[8] = 64;
    ip[9] = (uint8_t) proto;
    memcpy(ip + 12, k->p.a + 12, 4);
    memcpy(ip + 16, k->g.a + 12, 4);
    sum_put(ip + 10, sum_end(0, ip, 20));
    return ip + 20;
    }
  put16(f + 12, 0x86dd);
  memset(ip, 0, 8);
  ip[0] = 0x60;
  put16(ip + 4, bytes);
  ip[6] = (uint8_t) proto;
  ip[7] = (proto == IPPROTO_ICMPV6) ? 255 : 64;
  memcpy(ip + 8, k->p.a, 16);
  memcpy(ip + 24, k->g.a, 16);
  return ip + 40;
}

uint64_t pkt_pseudo(const t_key *k, int proto, int bytes)
{
  int at = addr_v4(&(k->g)) ? 12 : 0;
  uint64_t s = htons((uint16_t) proto) + htons((uint16_t) bytes);
  s = sum_add(s, k->g.a + at, 16 - at);
  return sum_add(s, k->p.a + at, 16 - at);
}

void pkt_icmp_error(const t_key *k, int proto, const uint8_t *data, int len,
                    int type, int code, uint32_t info)
{
  static const struct virtio_net_hdr none;
  struct virtio_net_hdr h = none;
  uint8_t f[ETH_LEN + 40 + 8 + 40 + 8 + 512], mac[6], keep[ETH_LEN], *ic, *l4;
  int v4 = addr_v4(&(k->g)), hl = v4 ? 20 : 40, bytes;
  t_key from = *k, orig = { .g = k->p, .p = k->g };
  /* the start of what the guest sent, its header made again */
  if (len > (v4 ? 100 : 512))
    len = v4 ? 100 : 512;
  bytes = 8 + hl + 8 + len;
  /* said by the gateway, the peer itself for its closed port */
  if (!((type == (v4 ? 3 : 1)) && (code == (v4 ? 3 : 4))))
    from.p = v4 ? g_gw4 : g_gw6;
  lan_mac(&(k->g), mac);
  ic = pkt_head(f, &from, mac, v4 ? IPPROTO_ICMP : IPPROTO_ICMPV6, bytes);
  memset(ic, 0, 8);
  ic[0] = (uint8_t) type;
  ic[1] = (uint8_t) code;
  put32(ic + 4, info);
  /* pkt_head writes an ethernet header before its ip one: put back after */
  memcpy(keep, ic + 8 - ETH_LEN, ETH_LEN);
  l4 = pkt_head(ic + 8 - ETH_LEN, &orig, mac, proto, 8 + len);
  memcpy(ic + 8 - ETH_LEN, keep, ETH_LEN);
  memset(l4, 0, 8);
  if (proto == IPPROTO_UDP)
    {
    memcpy(l4, &(k->gport), 2);
    memcpy(l4 + 2, &(k->pport), 2);
    put16(l4 + 4, 8 + len);
    }
  else
    {
    l4[0] = v4 ? 8 : 128;
    memcpy(l4 + 4, &(k->gport), 2);
    memcpy(l4 + 6, &(k->pport), 2);
    }
  memcpy(l4 + 8, data, len);
  sum_put(ic + 2, sum_end(v4 ? 0 : pkt_pseudo(&from, IPPROTO_ICMPV6, bytes),
          ic, bytes));
  to_guest(&h, f, (int) (ic - f) + bytes);
}

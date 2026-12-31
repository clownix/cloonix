/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "net_bytes.h"
#include "circle.h"
#include "replace.h"

char *get_item_name(void);

#define ETH_LEN 14

typedef struct t_swap
{
  int on;
  uint8_t targ[4], with[4];
} t_swap;

/* of each direction: of its sources, of its destinations */
static t_swap g_swap[2][2];
static unsigned long g_short[2];

static void addr_fix(uint8_t *p, uint8_t *old, uint8_t *is)
{
  sum_fix(p, get16(old), get16(is));
  sum_fix(p, get16(old + 2), get16(is + 2));
}

/* the address, the checksum of the ip header, that of tcp or udp in the
   packet or fragment that holds it; -1 for a frame too short for its
   headers, left as it is */
static int packet_rx(int len, uint8_t *buf, int dest, uint8_t targ[4],
                     uint8_t with[4])
{
  uint8_t *ip = buf + ETH_LEN, *addr = ip + (dest ? 16 : 12), *l4;
  int hl, first, off = 0;
  if (len < ETH_LEN)
    return -1;
  if ((buf[12] != 0x08) || (buf[13] != 0x00))
    return 0;
  hl = (len > ETH_LEN) ? (ip[0] & 0x0f) * 4 : 0;
  if ((hl < 20) || (len < ETH_LEN + hl))
    return -1;
  if (memcmp(addr, targ, 4))
    return 0;
  l4 = ip + hl;
  first = !((ip[6] & 0x1f) || ip[7]);
  if (first && (ip[9] == IPPROTO_TCP))
    off = 16;
  else if (first && (ip[9] == IPPROTO_UDP))
    off = 6;
  if (off && (len < ETH_LEN + hl + off + 2))
    return -1;
  /* a udp checksum of 0 is none */
  if (off && ((off == 16) || l4[off] || l4[off + 1]))
    {
    addr_fix(l4 + off, addr, with);
    if ((off == 6) && (!l4[off]) && (!l4[off + 1]))
      l4[off] = l4[off + 1] = 0xff;
    }
  addr_fix(ip + 10, addr, with);
  memcpy(addr, with, 4);
  return 0;
}

/* -1 for what it does not know */
int replace_cnf(int dir, char *type, int on, uint8_t t[4], uint8_t s[4])
{
  int dst = !strcmp(type, "replace_ipdst");
  t_swap *swap;
  if (((dir != 0) && (dir != 1)) || ((!dst) && strcmp(type, "replace_ipsrc")))
    return -1;
  swap = &(g_swap[dir][dst]);
  swap->on = on;
  if (on)
    {
    memcpy(swap->targ, t, 4);
    memcpy(swap->with, s, 4);
    }
  return 0;
}

int replace_on(int dir)
{
  return (g_swap[dir][0].on || g_swap[dir][1].on);
}

/* of the thread of the direction: counted here, said by replace_beat */
void replace_packet(int dir, t_pkt *pkt)
{
  t_swap *swap = g_swap[dir];
  int i, short_one = 0;
  for (i = 1; i >= 0; i--)
    if (swap[i].on)
      short_one |= packet_rx(pkt->len, pkt->pkt, i, swap[i].targ,
                             swap[i].with);
  if (short_one)
    __atomic_add_fetch(&(g_short[dir]), 1, __ATOMIC_RELAXED);
}

void replace_beat(void)
{
  static unsigned long told[2];
  static t_say say[2];
  unsigned long nb;
  int dir;
  for (dir = 0; dir < 2; dir++)
    {
    nb = __atomic_load_n(&(g_short[dir]), __ATOMIC_RELAXED);
    if ((nb != told[dir]) && say_due(&(say[dir])))
      {
      told[dir] = nb;
      KERR("WARNING a2b %s dir %d: %lu frames too short for their headers, "
           "their addresses not replaced", get_item_name(), dir, nb);
      }
    }
}

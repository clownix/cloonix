/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* dump lans: the bridges as cloonix-lan reads them, the ports named as their
   items. */
#include <stdio.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "utils_cmd_line_maker.h"
#include "cnt.h"
#include "kvm.h"
#include "tap.h"
#include "phy.h"
#include "nat.h"
#include "c2c.h"
#include "a2b.h"
#include "lan_dump.h"

/* the item behind a port: "<name> <interface>", the port itself for none */
static void who_of(char *port, char *who, int len)
{
  t_cnt *cnt;
  t_ethv_cnx *eth;
  t_tap *tap;
  t_phy *phy;
  t_nat *nat;
  t_c2c *c2c;
  t_a2b *a2b;
  int i, nb;
  snprintf(who, len, "%s", port);
  for (cnt = cnt_get_first_cnt(&nb); cnt; cnt = cnt->next)
    for (i = 0; i < cnt->cnt.nb_tot_eth; i++)
      if (!strcmp(cnt->cnt.eth_table[i].vhost_ifname, port))
        snprintf(who, len, "%s eth%d", cnt->cnt.name, i);
  for (eth = get_first_head_ethv(); eth; eth = eth->next)
    if (!strcmp(eth->leg.vhost, port))
      snprintf(who, len, "%s eth%d", eth->name, eth->num);
  for (tap = tap_get_first(&nb); tap; tap = tap->next)
    if (!strcmp(tap->leg.vhost, port))
      snprintf(who, len, "%s", tap->name);
  for (phy = phy_get_first(&nb); phy; phy = phy->next)
    if (!strcmp(phy->leg.vhost, port))
      snprintf(who, len, "%s", phy->name);
  for (nat = nat_get_first(&nb); nat; nat = nat->next)
    if (!strcmp(nat->leg.vhost, port))
      snprintf(who, len, "%s", nat->name);
  for (c2c = c2c_get_first(&nb); c2c; c2c = c2c->next)
    if (!strcmp(c2c->vhost, port))
      snprintf(who, len, "%s", c2c->name);
  for (a2b = a2b_get_first(&nb); a2b; a2b = a2b->next)
    for (i = 0; i < a2b->nb_side; i++)
      if (!strcmp(a2b->side[i].leg.vhost, port))
        snprintf(who, len, "%s %s", a2b->name,
                 a2b_side_word(a2b->name, i));
}

char *lan_dump_line(char *txt)
{
  static char out[MAX_LIST_COMMANDS_LEN];
  char lan[MAX_NAME_LEN], port[MAX_NAME_LEN], state[MAX_NAME_LEN];
  char who[2 * MAX_NAME_LEN];
  unsigned long long sent, received;
  int nb, macs, n = 0;
  if (sscanf(txt, "lan %63s ports %d macs %d stp %63s", lan, &nb, &macs,
             state) == 4)
    {
    if (macs < 0)
      snprintf(out, sizeof(out), "%-12s %d ports, a cable, stp %s", lan, nb,
               state);
    else
      snprintf(out, sizeof(out), "%-12s %d ports, %d macs learnt, stp %s",
               lan, nb, macs, state);
    }
  else if (sscanf(txt, "port %63s %63s %63s %llu %llu %d%n", lan, port, state,
                  &sent, &received, &macs, &n) == 6)
    {
    who_of(port, who, sizeof(who));
    nb = snprintf(out, sizeof(out), "  %-18s %-19s sent %llu received %llu",
                  who, state, sent, received);
    if (macs >= 0)
      snprintf(out + nb, sizeof(out) - nb, " macs %d%s", macs, txt + n);
    }
  else
    snprintf(out, sizeof(out), "%s", txt);
  return out;
}

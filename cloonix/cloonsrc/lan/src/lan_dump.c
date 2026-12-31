/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What the kernel knows of the lans, their bridges: the main server gives the
   ports the names of their items. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <net/if.h>
#include <linux/if_bridge.h>

#include "io_clownix.h"
#include "nl_ask.h"
#include "lan_bridge.h"

#define MACS_SHOWN 6
#define MACS_LEN (MACS_SHOWN * 18 + 1)

typedef struct t_dev
{
  int idx, master, state, isolated, learns, is_bridge, stp, nb_mac;
  uint32_t learned;
  struct rtnl_link_stats64 st;
  char name[IFNAMSIZ];
  char lan[MAX_NAME_LEN];
  char macs[MACS_LEN];
  struct t_dev *next;
} t_dev;

static t_dev *g_devs;

static void deep_attr(int type, void *data, int len, void *d)
{
  t_dev *v = (t_dev *) d;
  if (type == IFLA_BR_STP_STATE)
    memcpy(&(v->stp), data, 4);
  else if (type == IFLA_BR_FDB_N_LEARNED)
    memcpy(&(v->learned), data, 4);
}

static void slave_attr(int type, void *data, int len, void *d)
{
  t_dev *v = (t_dev *) d;
  if (type == IFLA_BRPORT_STATE)
    v->state = *((uint8_t *) data);
  else if (type == IFLA_BRPORT_ISOLATED)
    v->isolated = *((uint8_t *) data);
  else if (type == IFLA_BRPORT_LEARNING)
    v->learns = *((uint8_t *) data);
}

static void info_attr(int type, void *data, int len, void *d)
{
  if ((type == IFLA_INFO_KIND) && (!strncmp((char *) data, "bridge", len)))
    ((t_dev *) d)->is_bridge = 1;
  else if ((type == IFLA_INFO_DATA) && ((t_dev *) d)->is_bridge)
    nl_attrs((struct rtattr *) data, len, deep_attr, d);
  else if (type == IFLA_INFO_SLAVE_DATA)
    nl_attrs((struct rtattr *) data, len, slave_attr, d);
}

static void dev_attr(int type, void *data, int len, void *d)
{
  t_dev *v = (t_dev *) d;
  if (type == IFLA_IFNAME)
    snprintf(v->name, IFNAMSIZ, "%s", (char *) data);
  else if (type == IFLA_IFALIAS)
    snprintf(v->lan, MAX_NAME_LEN, "%s", (char *) data);
  else if (type == IFLA_MASTER)
    memcpy(&(v->master), data, 4);
  else if (type == IFLA_STATS64)
    memcpy(&(v->st), data, (len < (int) sizeof(v->st)) ? len :
                           (int) sizeof(v->st));
  else if (type == IFLA_LINKINFO)
    nl_attrs((struct rtattr *) data, len, info_attr, d);
}

static void dev_each(struct nlmsghdr *h, void *d)
{
  t_dev *v = (t_dev *) calloc(1, sizeof(t_dev));
  if (!v)
    KOUT("ERROR out of memory");
  v->idx = ((struct ifinfomsg *) NLMSG_DATA(h))->ifi_index;
  nl_msg_attrs(h, dev_attr, v);
  v->next = g_devs;
  g_devs = v;
}

static void mac_attr(int type, void *data, int len, void *d)
{
  t_dev *v = (t_dev *) d;
  uint8_t *m = (uint8_t *) data;
  if ((type != NDA_LLADDR) || (len != 6))
    return;
  if (v->nb_mac < MACS_SHOWN)
    snprintf(v->macs + v->nb_mac * 18, 19, " %02x:%02x:%02x:%02x:%02x:%02x",
             m[0], m[1], m[2], m[3], m[4], m[5]);
  v->nb_mac += 1;
}

/* a mac learnt, not one of the ports themselves */
static void mac_each(struct nlmsghdr *h, void *d)
{
  struct ndmsg *nd = (struct ndmsg *) NLMSG_DATA(h);
  t_dev *v = g_devs;
  if (nd->ndm_state & (NUD_PERMANENT | NUD_NOARP))
    return;
  while (v && (v->idx != nd->ndm_ifindex))
    v = v->next;
  if (v)
    nl_msg_attrs(h, mac_attr, v);
}

static char *state_word(t_dev *v)
{
  static char *words[] = {"down", "listening", "learning", "forwarding",
                          "blocking"};
  if ((v->state < 0) || (v->state > BR_STATE_BLOCKING))
    return "?";
  return words[v->state];
}

/* a cable learns none: -1 macs */
static void lan_lines(t_dev *br, void (*out)(char *line))
{
  char txt[MAX_PATH_LEN];
  t_dev *v;
  int nb = 0, cable = 1;
  for (v = g_devs; v; v = v->next)
    if (v->master == br->idx)
      {
      nb += 1;
      cable &= !v->learns;
      }
  cable &= (nb == 2);
  snprintf(txt, sizeof(txt), "lan %s ports %d macs %d stp %s", br->lan, nb,
           cable ? -1 : (int) br->learned, br->stp ? "on" : "off");
  out(txt);
  for (v = g_devs; v; v = v->next)
    if (v->master == br->idx)
      {
      snprintf(txt, sizeof(txt), "port %s %s %s%s %llu %llu %d%s", br->lan,
               v->name, state_word(v), v->isolated ? ",isolated" : "",
               (unsigned long long) v->st.rx_packets,
               (unsigned long long) v->st.tx_packets,
               cable ? -1 : v->nb_mac, v->macs);
      out(txt);
      }
}

int lan_dump(char *lan, void (*out)(char *line))
{
  t_nl_ask q;
  t_dev *v;
  int err, nb = 0, s = nl_sock();
  nl_link(&q, RTM_GETLINK, NLM_F_DUMP, 0);
  err = (s < 0) ? errno : nl_go(s, &q, dev_each, NULL);
  if (!err)
    {
    nl_neigh(&q, RTM_GETNEIGH, NLM_F_DUMP, 0);
    err = nl_go(s, &q, mac_each, NULL);
    }
  if (s >= 0)
    close(s);
  if (err)
    KERR("ERROR the lans not read: %s%s", strerror(err), nl_said());
  for (v = g_devs; v && (!err); v = v->next)
    if ((v->is_bridge) && ((!lan[0]) || (!strcmp(lan, v->lan))))
      {
      lan_lines(v, out);
      nb += 1;
      }
  while (g_devs)
    {
    v = g_devs;
    g_devs = v->next;
    free(v);
    }
  return (err || (lan[0] && (!nb))) ? -1 : 0;
}

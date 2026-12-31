/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "nl_ask.h"
#include "host_link.h"

/* netlink and ioctl speak for the namespace their socket was made in */
static int g_host_nl;
static int g_host_sk;
static int g_host_ns;
static int g_net_nl;
static int g_net_ns;
static t_nl_ask g_ask;

/* a card of the host taken whole, as it was there */
typedef struct t_card
{
  char name[IFNAMSIZ];
  char vhost[IFNAMSIZ];
  uint8_t mac[6];
  int up;
  struct t_card *next;
} t_card;
static t_card *g_card;

static int own_ns(void)
{
  int fd = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    KOUT("ERROR /proc/self/ns/net: %s", strerror(errno));
  return fd;
}

static int own_nl(void)
{
  int s = nl_sock();
  if (s < 0)
    KOUT("ERROR no netlink socket: %s", strerror(errno));
  return s;
}

void host_link_open(void)
{
  g_host_ns = own_ns();
  g_host_nl = own_nl();
  g_host_sk = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (g_host_sk < 0)
    KOUT("ERROR no socket of the host: %s", strerror(errno));
}

void host_link_net(void)
{
  g_net_ns = own_ns();
  g_net_nl = own_nl();
}

static int mac_read(char *mac, uint8_t *m)
{
  return (sscanf(mac, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &m[0], &m[1], &m[2],
                 &m[3], &m[4], &m[5]) == 6);
}

static void add_mac(char *mac)
{
  uint8_t m[6];
  if (mac_read(mac, m))
    nl_add(&g_ask, IFLA_ADDRESS, m, 6);
  else
    KERR("ERROR %.40s is no mac", mac);
}

static void index_get(struct nlmsghdr *h, void *d)
{
  *((int *) d) = ((struct ifinfomsg *) NLMSG_DATA(h))->ifi_index;
}

/* the index of a link seen by that socket, 0 with errno */
static int index_of(int s, char *name)
{
  int err, idx = 0;
  nl_link(&g_ask, RTM_GETLINK, 0, 0);
  nl_str(&g_ask, IFLA_IFNAME, name);
  err = nl_go(s, &g_ask, index_get, &idx);
  errno = err;
  return err ? 0 : idx;
}

/* a change of a link by its name, begun */
static int change_begun(int s, char *name)
{
  int idx = index_of(s, name);
  if (idx)
    nl_link(&g_ask, RTM_NEWLINK, 0, idx);
  return idx;
}

static void up_or_down(int up)
{
  g_ask.u.link.ifi_flags = up ? IFF_UP : 0;
  g_ask.u.link.ifi_change = IFF_UP;
}

static int go(int s)
{
  int err = nl_go(s, &g_ask, NULL, NULL);
  errno = err;
  return err ? -1 : 0;
}

/* step: what was asked for, in the words of its KERR */
static int failed(char *what, char *name, char *step)
{
  KERR("ERROR %s %s refused by the kernel, %s: %s%s", what, name, step,
       strerror(errno), nl_said());
  return -1;
}

static int link_del(int s, char *name)
{
  nl_link(&g_ask, RTM_DELLINK, 0, 0);
  nl_str(&g_ask, IFLA_IFNAME, name);
  return go(s);
}

/* A veth, its other end made in the net. */
int host_tap_add(char *name, char *vhost, char *mac)
{
  uint8_t m[6];
  if (!mac_read(mac, m))
    KERR("ERROR %.40s is no mac", mac);
  nl_veth(&g_ask, name, m, 1, vhost, NULL, g_net_ns);
  if (go(g_host_nl))
    return failed("tap", name, "not made on the host");
  if (set_intf_flags_iff_up_down(vhost, 1))
    {
    KERR("ERROR tap %s: its end in the net not set up: %s", name,
         strerror(errno));
    link_del(g_host_nl, name);
    return -1;
    }
  intf_sctp_whole(g_host_sk, name);
  return 0;
}

/* by its end in the net: its name on the host may be another's by now */
int host_tap_del(char *name, char *vhost)
{
  if (link_del(g_net_nl, vhost))
    return failed("tap", name, "not deleted");
  return 0;
}

/* named and set up in the net, its mac the one of its item */
static int phy_enter(char *name, char *vhost, char *mac)
{
  if (!change_begun(g_net_nl, name))
    return -1;
  nl_str(&g_ask, IFLA_IFNAME, vhost);
  add_mac(mac);
  up_or_down(1);
  return go(g_net_nl);
}

/* from the net to the host, under its name there */
static int phy_leave(char *what, char *name)
{
  if (!change_begun(g_net_nl, what))
    return -1;
  up_or_down(0);
  if (go(g_net_nl))
    return -1;
  if (strcmp(what, name))
    {
    if (!change_begun(g_net_nl, what))
      return -1;
    nl_str(&g_ask, IFLA_IFNAME, name);
    if (go(g_net_nl))
      return -1;
    }
  if (!change_begun(g_net_nl, name))
    return -1;
  nl_u32(&g_ask, IFLA_NET_NS_FD, g_host_ns);
  return go(g_net_nl);
}

static void card_attr(int type, void *data, int len, void *d)
{
  if ((type == IFLA_ADDRESS) && (len == 6))
    memcpy(((t_card *) d)->mac, data, 6);
}

static void card_get(struct nlmsghdr *h, void *d)
{
  ((t_card *) d)->up = ((struct ifinfomsg *) NLMSG_DATA(h))->ifi_flags &
                       IFF_UP;
  nl_msg_attrs(h, card_attr, d);
}

/* to the host, with the mac it had, up when it was; its addresses are lost */
static int phy_back(char *what, t_card *c)
{
  if (phy_leave(what, c->name))
    return -1;
  if (change_begun(g_host_nl, c->name))
    {
    nl_add(&g_ask, IFLA_ADDRESS, c->mac, 6);
    up_or_down(c->up);
    if (!go(g_host_nl))
      return 0;
    }
  KERR("WARNING phy %s is back on the host, not as it was: %s%s", c->name,
       strerror(errno), nl_said());
  return 0;
}

int host_phy_add(char *name, char *vhost, char *mac)
{
  t_card *c = (t_card *) calloc(1, sizeof(t_card));
  int err;
  if (!c)
    KOUT("ERROR out of memory");
  snprintf(c->name, IFNAMSIZ, "%s", name);
  snprintf(c->vhost, IFNAMSIZ, "%s", vhost);
  nl_link(&g_ask, RTM_GETLINK, 0, 0);
  nl_str(&g_ask, IFLA_IFNAME, name);
  errno = nl_go(g_host_nl, &g_ask, card_get, c);
  if (errno || (!change_begun(g_host_nl, name)))
    err = failed("phy", name, "not found on the host");
  else
    {
    nl_u32(&g_ask, IFLA_NET_NS_FD, g_net_ns);
    if ((err = go(g_host_nl)))
      failed("phy", name, "cannot enter the net");
    else if ((err = phy_enter(name, vhost, mac)))
      {
      failed("phy", name, "not set up in the net, given back to the host");
      if (phy_back(name, c) && phy_back(vhost, c))
        failed("phy", name, "it stays in the net");
      }
    }
  if (err)
    {
    free(c);
    return -1;
    }
  c->next = g_card;
  g_card = c;
  return 0;
}

int host_phy_del(char *name, char *vhost)
{
  t_card *c, **at = &g_card;
  while (*at && strcmp((*at)->vhost, vhost))
    at = &((*at)->next);
  c = *at;
  errno = ENODEV;
  if ((!c) || phy_back(vhost, c))
    return failed("phy", name, "not given back, it stays in the net");
  *at = c->next;
  free(c);
  return 0;
}

void host_link_end(void)
{
  while (g_card)
    {
    KERR("WARNING phy %s was still in the net, given back to the host",
         g_card->name);
    if (phy_back(g_card->vhost, g_card))
      failed("phy", g_card->name, "not given back, gone with the net");
    g_card = g_card->next;
    }
}

int host_macvlan_add(char *name, char *vhost, char *mac)
{
  struct rtattr *info, *data;
  int idx = index_of(g_host_nl, name);
  if (!idx)
    return failed("phy", name, "not found on the host");
  nl_link(&g_ask, RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, 0);
  up_or_down(1);
  nl_str(&g_ask, IFLA_IFNAME, vhost);
  nl_u32(&g_ask, IFLA_LINK, idx);
  nl_u32(&g_ask, IFLA_NET_NS_FD, g_net_ns);
  add_mac(mac);
  info = nl_nest(&g_ask, IFLA_LINKINFO);
  nl_str(&g_ask, IFLA_INFO_KIND, "macvlan");
  data = nl_nest(&g_ask, IFLA_INFO_DATA);
  nl_u32(&g_ask, IFLA_MACVLAN_MODE, MACVLAN_MODE_BRIDGE);
  nl_nest_end(&g_ask, data);
  nl_nest_end(&g_ask, info);
  if (go(g_host_nl))
    return failed("phy", name, "its macvlan not made");
  nl_link(&g_ask, RTM_NEWLINK, 0, idx);
  up_or_down(1);
  if (go(g_host_nl))
    {
    failed("phy", name, "the card itself not set up");
    link_del(g_net_nl, vhost);
    return -1;
    }
  return 0;
}

int host_macvlan_del(char *name, char *vhost)
{
  if (link_del(g_net_nl, vhost))
    return failed("phy", name, "its macvlan not deleted");
  return 0;
}

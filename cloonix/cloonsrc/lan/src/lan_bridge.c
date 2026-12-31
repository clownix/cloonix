/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A lan is a bridge of the kernel, asked by rtnetlink. It is a wire: no
   snooping of multicast, no wait before a port forwards, the frames of the
   link layer (lldp, lacp, stp of the guests, 802.1x) cross it, and no mac is
   its own: neither those of its ports, that a frame for the guest behind a
   macvlan of the same mac would not pass, nor one taken from them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/random.h>
#include <net/if.h>
#include <linux/if_bridge.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "nl_ask.h"
#include "port_link.h"
#include "lan_bridge.h"

/* the macs a lan learns: beyond, a frame goes to all its ports. A kernel
   before 6.7 has no bound. */
#define LAN_MACS_MAX 8192
/* those of a bridge of the kernel */
#define LAN_PORTS_MAX 1024
/* 802.1D: the smallest the kernel takes, a port forwards 4 s after its plug,
   a loop opened is healed in 10 s. In hundredths of a second. */
#define STP_FORWARD_DELAY 200
#define STP_HELLO 100
#define STP_MAX_AGE 600
/* 01:80:c2:00:00:0x let by, but for pause, which the kernel refuses, and the
   spanning tree: let by when the one of the lan is off, taken when on */
#define LINK_LAYER_MASK 0xfffc

static t_nl_ask g_ask;

/* the socket of this process, that lives in the namespace of the net */
static int ask(t_nl_msg each, void *d)
{
  static int s = -1;
  if ((s < 0) && ((s = nl_sock()) < 0))
    KOUT("ERROR no netlink socket: %s", strerror(errno));
  return nl_go(s, &g_ask, each, d);
}

typedef struct t_port
{
  int idx;
  int master;
  int learns;
  uint8_t mac[6];
} t_port;

/* whether it learns the macs lies two nests down */
static void learns_attr(int type, void *data, int len, void *d)
{
  if (type == IFLA_INFO_SLAVE_DATA)
    nl_attrs((struct rtattr *) data, len, learns_attr, d);
  else if (type == IFLA_BRPORT_LEARNING)
    ((t_port *) d)->learns = *((uint8_t *) data);
}

static void port_attr(int type, void *data, int len, void *d)
{
  t_port *p = (t_port *) d;
  if (type == IFLA_LINKINFO)
    nl_attrs((struct rtattr *) data, len, learns_attr, d);
  else if (type == IFLA_MASTER)
    memcpy(&(p->master), data, 4);
  else if ((type == IFLA_ADDRESS) && (len == 6))
    memcpy(p->mac, data, 6);
}

static void port_each(struct nlmsghdr *h, void *d)
{
  t_port *p = (t_port *) d;
  p->idx = ((struct ifinfomsg *) NLMSG_DATA(h))->ifi_index;
  nl_msg_attrs(h, port_attr, d);
}

/* 0 or errno, ENODEV when it is not there */
static int port_get(char *vhost, t_port *p)
{
  memset(p, 0, sizeof(*p));
  nl_link(&g_ask, RTM_GETLINK, 0, 0);
  nl_str(&g_ask, IFLA_IFNAME, vhost);
  return ask(port_each, p);
}

static int neigh_ask(int type, int idx, uint8_t *mac, int who, int state)
{
  nl_neigh(&g_ask, type, 0, idx);
  g_ask.u.neigh.ndm_flags = who;
  g_ask.u.neigh.ndm_state = state;
  nl_add(&g_ask, NDA_LLADDR, mac, 6);
  return ask(NULL, NULL);
}

/* The mac of a port, or of a bridge: the bridge holds it for its own, a
   frame for it would end there. who: NTF_MASTER for a port, NTF_SELF.
   Before 6.18 a kernel lets no user namespace delete an entry, EPERM, but
   change it: a plain one of the port. That of a bridge, a mac drawn for it
   that nobody has, stays. */
static int mac_not_ours(char *name, int idx, uint8_t *mac, int who)
{
  int err = neigh_ask(RTM_DELNEIGH, idx, mac, who, NUD_PERMANENT);
  if (err == EPERM)
    err = (who == NTF_SELF) ? 0 :
          neigh_ask(RTM_NEWNEIGH, idx, mac, who, NUD_NOARP);
  if (err == ENOENT)
    err = 0;
  if (err)
    KERR("WARNING %s: the frames for its own mac end in the bridge: %s%s",
         name, strerror(err), nl_said());
  return err ? -1 : 0;
}

static int port_mac_not_ours(char *vhost, t_port *p)
{
  return mac_not_ours(vhost, p->idx, p->mac, NTF_MASTER);
}

static int master_set(int idx, int master)
{
  nl_link(&g_ask, RTM_SETLINK, 0, idx);
  nl_u32(&g_ask, IFLA_MASTER, master);
  return ask(NULL, NULL);
}

/* br_netfilter, there once docker or another asked for it, gives the frames
   of every bridge of the machine to iptables, those of a new namespace too */
static void frames_not_to_iptables(void)
{
  static char *names[] = {"iptables", "ip6tables", "arptables"};
  char path[MAX_PATH_LEN], c = 0;
  int i, fd;
  for (i = 0; i < 3; i++)
    {
    snprintf(path, sizeof(path), "/proc/sys/net/bridge/bridge-nf-call-%s",
             names[i]);
    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
      {
      if (errno == ENOENT)
        return;
      KERR("WARNING %s: %s, the frames of the lans go through the %s of this "
           "namespace", path, strerror(errno), names[i]);
      continue;
      }
    if ((read(fd, &c, 1) == 1) && (c != '0') && (pwrite(fd, "0", 1, 0) != 1))
      KERR("WARNING %s stays at %c: %s", path, c, strerror(errno));
    close(fd);
    }
}

/* The bridge of a lan has its name, or the start of it and a hash when an
   interface cannot bear it: the whole is in its alias. */
static char *bridge_of(char *lan)
{
  static char name[IFNAMSIZ];
  uint32_t h = 0x811c9dc5;
  char *p;
  if (strlen(LAN_BRIDGE) + strlen(lan) < IFNAMSIZ)
    snprintf(name, sizeof(name), "%s%s", LAN_BRIDGE, lan);
  else
    {
    for (p = lan; *p; p++)
      h = (h ^ (uint8_t) *p) * 0x01000193;
    snprintf(name, sizeof(name), "%s%.4s%08x", LAN_BRIDGE, lan, h);
    }
  return name;
}

static int bridge_make(char *br, char *lan)
{
  struct rtattr *info, *data;
  uint8_t mac[6];
  int err, idx;
  if (getrandom(mac, 6, 0) != 6)
    KOUT("ERROR getrandom: %s", strerror(errno));
  mac[0] = 0x02;
  nl_link(&g_ask, RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, 0);
  g_ask.u.link.ifi_flags = g_ask.u.link.ifi_change = IFF_UP;
  nl_str(&g_ask, IFLA_IFNAME, br);
  nl_add(&g_ask, IFLA_ADDRESS, mac, 6);
  info = nl_nest(&g_ask, IFLA_LINKINFO);
  nl_str(&g_ask, IFLA_INFO_KIND, "bridge");
  data = nl_nest(&g_ask, IFLA_INFO_DATA);
  nl_u32(&g_ask, IFLA_BR_FORWARD_DELAY, 0);
  nl_u32(&g_ask, IFLA_BR_STP_STATE, 0);
  nl_u8(&g_ask, IFLA_BR_MCAST_SNOOPING, 0);
  nl_u32(&g_ask, IFLA_BR_FDB_MAX_LEARNED, LAN_MACS_MAX);
  nl_nest_end(&g_ask, data);
  nl_nest_end(&g_ask, info);
  err = ask(NULL, NULL);
  if (err)
    return err;
  idx = (int) if_nametoindex(br);
  mac_not_ours(br, idx, mac, NTF_SELF);
  nl_link(&g_ask, RTM_SETLINK, 0, idx);
  nl_str(&g_ask, IFLA_IFALIAS, lan);
  return ask(NULL, NULL);
}

static int bridge_unmake(char *br)
{
  nl_link(&g_ask, RTM_DELLINK, 0, 0);
  nl_str(&g_ask, IFLA_IFNAME, br);
  return ask(NULL, NULL);
}

int lan_add(char *lan)
{
  char *br = bridge_of(lan);
  int err;
  frames_not_to_iptables();
  err = bridge_make(br, lan);
  if (err == EEXIST)
    {
    KERR("WARNING lan %s: its bridge %s is there already, a leftover, remade",
         lan, br);
    err = bridge_unmake(br);
    if (!err)
      err = bridge_make(br, lan);
    }
  if (err)
    KERR("ERROR lan %s: its bridge %s cannot be made: %s%s%s", lan, br,
         strerror(err), nl_said(), (err == EOPNOTSUPP) ?
         ", no bridge module in the kernel of the host" : "");
  return err ? -1 : 0;
}

int lan_del(char *lan)
{
  char *br = bridge_of(lan);
  int err = bridge_unmake(br);
  if (err)
    KERR("ERROR lan %s: its bridge %s not deleted: %s%s", lan, br,
         (err == ENODEV) ? "gone already" : strerror(err), nl_said());
  return err ? -1 : 0;
}

/* some 40 ms for the kernel, 20 each when they go as a group */
#define GROUP_LEAVING 1
int lan_leaves(char *lan)
{
  nl_link(&g_ask, RTM_SETLINK, 0, 0);
  nl_str(&g_ask, IFLA_IFNAME, bridge_of(lan));
  nl_u32(&g_ask, IFLA_GROUP, GROUP_LEAVING);
  return ask(NULL, NULL) ? -1 : 0;
}

int lans_left(void)
{
  nl_link(&g_ask, RTM_DELLINK, 0, 0);
  nl_u32(&g_ask, IFLA_GROUP, GROUP_LEAVING);
  return ask(NULL, NULL) ? -1 : 0;
}

static int bridge_flags(int idx, int up)
{
  nl_link(&g_ask, RTM_SETLINK, 0, idx);
  g_ask.u.link.ifi_flags = up ? IFF_UP : 0;
  g_ask.u.link.ifi_change = IFF_UP;
  return ask(NULL, NULL);
}

static int stp_ask(int idx, int stp, int delay, int with_times)
{
  struct rtattr *info, *data;
  nl_link(&g_ask, RTM_NEWLINK, 0, idx);
  info = nl_nest(&g_ask, IFLA_LINKINFO);
  nl_str(&g_ask, IFLA_INFO_KIND, "bridge");
  data = nl_nest(&g_ask, IFLA_INFO_DATA);
  if (delay >= 0)
    nl_u32(&g_ask, IFLA_BR_FORWARD_DELAY, delay);
  if (with_times)
    {
    nl_u32(&g_ask, IFLA_BR_HELLO_TIME, STP_HELLO);
    nl_u32(&g_ask, IFLA_BR_MAX_AGE, STP_MAX_AGE);
    }
  nl_u32(&g_ask, IFLA_BR_STP_STATE, stp);
  nl_nest_end(&g_ask, data);
  nl_nest_end(&g_ask, info);
  return ask(NULL, NULL);
}

/* Off, a port it blocked stays so until its bridge goes down and up, and the
   delay of 0 is refused before the spanning tree is off. */
int lan_stp(char *lan, int on)
{
  char *br = bridge_of(lan);
  int err, idx = (int) if_nametoindex(br);
  if (!idx)
    err = ENODEV;
  else if (on)
    err = stp_ask(idx, 1, STP_FORWARD_DELAY, 1);
  else
    {
    err = stp_ask(idx, 0, -1, 0);
    if (!err)
      err = stp_ask(idx, 0, 0, 0);
    if (!err)
      err = bridge_flags(idx, 0);
    if (!err)
      err = bridge_flags(idx, 1);
    }
  if (err)
    KERR("ERROR lan %s: its spanning tree not set %s: %s%s", lan,
         on ? "on" : "off", strerror(err), nl_said());
  return err ? -1 : 0;
}

static t_port g_ports[LAN_PORTS_MAX];
static int g_nb_ports;

static void ports_each(struct nlmsghdr *h, void *d)
{
  t_port p;
  memset(&p, 0, sizeof(p));
  port_each(h, &p);
  if ((p.master == *((int *) d)) && (g_nb_ports < LAN_PORTS_MAX))
    g_ports[g_nb_ports++] = p;
}

/* A lan of two ports is a cable: it learns no mac, so a machine that passes
   from behind one end to behind the other is not looked for at its old place.
   With a third port it is a switch. */
static void cable_or_switch(char *lan)
{
  struct rtattr *info;
  int i, err, learns, br = (int) if_nametoindex(bridge_of(lan));
  if (!br)
    return;
  g_nb_ports = 0;
  nl_link(&g_ask, RTM_GETLINK, NLM_F_DUMP, 0);
  nl_u32(&g_ask, IFLA_MASTER, br);
  nl_u32(&g_ask, IFLA_EXT_MASK, RTEXT_FILTER_SKIP_STATS);
  err = ask(ports_each, &br);
  learns = (g_nb_ports > 2);
  for (i = 0; (i < g_nb_ports) && (!err); i++)
    {
    if (g_ports[i].learns == learns)
      continue;
    nl_link(&g_ask, RTM_SETLINK, 0, g_ports[i].idx);
    g_ask.u.link.ifi_family = PF_BRIDGE;
    info = nl_nest(&g_ask, IFLA_PROTINFO);
    nl_u8(&g_ask, IFLA_BRPORT_LEARNING, learns);
    if (!learns)
      nl_add(&g_ask, IFLA_BRPORT_FLUSH, NULL, 0);
    nl_nest_end(&g_ask, info);
    err = ask(NULL, NULL);
    /* gone meanwhile */
    if (err == ENODEV)
      err = 0;
    }
  if (err)
    KERR("WARNING lan %s of %d ports: not made %s: %s%s", lan, g_nb_ports,
         learns ? "a switch" : "a cable", strerror(err), nl_said());
}

int lan_plug(char *lan, char *name, int num, char *vhost, int isolated)
{
  char who[4 * MAX_NAME_LEN];
  struct rtattr *info;
  t_port p;
  int err, br = (int) if_nametoindex(bridge_of(lan));
  snprintf(who, sizeof(who), "%s %d (%s) to lan %s", name, num, vhost, lan);
  frames_not_to_iptables();
  if (port_link_up_unless_cut(vhost))
    {
    KERR("ERROR plug of %s: its interface cannot be set up: %s", who,
         strerror(errno));
    return -1;
    }
  if (!br)
    {
    KERR("WARNING plug of %s: the lan was deleted before it", who);
    return -1;
    }
  err = port_get(vhost, &p);
  if ((!err) && p.master)
    KERR("WARNING plug of %s: the port was still in the bridge %d, moved",
         who, p.master);
  if (!err)
    err = master_set(p.idx, br);
  if (err)
    {
    KERR("ERROR plug of %s: %s%s", who, strerror(err), nl_said());
    return -1;
    }
  nl_link(&g_ask, RTM_SETLINK, 0, p.idx);
  g_ask.u.link.ifi_family = PF_BRIDGE;
  info = nl_nest(&g_ask, IFLA_PROTINFO);
  nl_u16(&g_ask, IFLA_BRPORT_GROUP_FWD_MASK, LINK_LAYER_MASK);
  nl_u8(&g_ask, IFLA_BRPORT_ISOLATED, isolated ? 1 : 0);
  nl_nest_end(&g_ask, info);
  err = ask(NULL, NULL);
  if (err)
    KERR("ERROR plug of %s: its port options: %s%s", who, strerror(err),
         nl_said());
  else
    err = port_mac_not_ours(vhost, &p);
  if (err)
    master_set(p.idx, 0);
  cable_or_switch(lan);
  return err ? -1 : 0;
}

/* a port gone, or in no lan, is the state asked for */
int lan_unplug(char *lan, char *name, int num, char *vhost)
{
  t_port p;
  int err = port_get(vhost, &p);
  if ((!err) && p.master)
    err = master_set(p.idx, 0);
  if (err && (err != ENODEV))
    {
    KERR("ERROR unplug of %s %d (%s) from lan %s: %s%s", name, num, vhost,
         lan, strerror(err), nl_said());
    return -1;
    }
  cable_or_switch(lan);
  return 0;
}

int lan_port_mac(char *vhost, char *mac)
{
  t_port p;
  int err = intf_set_mac(vhost, mac) ? errno : port_get(vhost, &p);
  if (err)
    {
    KERR("ERROR %s: mac %s not set: %s", vhost, mac, strerror(err));
    return -1;
    }
  return p.master ? port_mac_not_ours(vhost, &p) : 0;
}

/* a lan whose table of macs is full, told when it becomes so */
typedef struct t_full
{
  int idx;
  struct t_full *next;
} t_full;
static t_full *g_full;

typedef struct t_learned
{
  char *name;
  uint32_t nb;
} t_learned;

/* the counter lies two nests down */
static void learned_attr(int type, void *data, int len, void *d)
{
  if (type == IFLA_BR_FDB_N_LEARNED)
    memcpy(&(((t_learned *) d)->nb), data, 4);
}

static void info_attr(int type, void *data, int len, void *d)
{
  if (type == IFLA_INFO_DATA)
    nl_attrs((struct rtattr *) data, len, learned_attr, d);
}

static void lan_attr(int type, void *data, int len, void *d)
{
  if (type == IFLA_IFALIAS)
    ((t_learned *) d)->name = (char *) data;
  else if (type == IFLA_LINKINFO)
    nl_attrs((struct rtattr *) data, len, info_attr, d);
}

static void lan_each(struct nlmsghdr *h, void *d)
{
  int idx = ((struct ifinfomsg *) NLMSG_DATA(h))->ifi_index;
  t_learned l = { "?", 0 };
  t_full **cur, *one;
  nl_msg_attrs(h, lan_attr, &l);
  for (cur = &g_full; *cur && ((*cur)->idx != idx); cur = &((*cur)->next));
  one = *cur;
  if ((l.nb >= LAN_MACS_MAX) && (!one))
    {
    *cur = one = (t_full *) calloc(1, sizeof(t_full));
    if (!one)
      KOUT("ERROR out of memory");
    one->idx = idx;
    KERR("WARNING lan %s: %u macs learnt, the most it keeps, the frames for "
         "others go to all its ports", l.name, l.nb);
    }
  else if ((l.nb < LAN_MACS_MAX / 2) && one)
    {
    *cur = one->next;
    free(one);
    }
}

void lan_beat(void *data)
{
  struct rtattr *info;
  int err;
  /* a docker started since */
  frames_not_to_iptables();
  nl_link(&g_ask, RTM_GETLINK, NLM_F_DUMP, 0);
  info = nl_nest(&g_ask, IFLA_LINKINFO);
  nl_str(&g_ask, IFLA_INFO_KIND, "bridge");
  nl_nest_end(&g_ask, info);
  err = ask(lan_each, NULL);
  if (err)
    KERR("WARNING the lans are not looked at: %s%s", strerror(err), nl_said());
  clownix_timeout_every(LAN_BEAT, lan_beat, NULL);
}

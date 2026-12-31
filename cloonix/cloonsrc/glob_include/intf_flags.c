/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The flags of an interface, the taps of the helpers, shared by all. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <net/if.h>

#include "glob_common.h"
#include <fcntl.h>
#include <linux/if_tun.h>
#include <net/if_arp.h>
#include <linux/ethtool.h>
#include <linux/sockios.h>
#include <linux/if_bridge.h>
#include "io_clownix.h"
#include "intf_flags.h"
#include "nl_ask.h"

/* a call of an interface by its name, errno left by it */
static int intf_ioctl(char *intf, unsigned long what, struct ifreq *r)
{
  int err, result, s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  strncpy(r->ifr_name, intf, IFNAMSIZ - 1);
  result = (s < 0) ? -1 : ioctl(s, what, r);
  err = errno;
  if (s >= 0)
    close(s);
  errno = err;
  return result;
}

static int intf_flags(char *intf, int set, int clear)
{
  struct ifreq r = { 0 };
  if (intf_ioctl(intf, SIOCGIFFLAGS, &r))
    return -1;
  r.ifr_flags = (r.ifr_flags & ~clear) | set;
  return intf_ioctl(intf, SIOCSIFFLAGS, &r);
}

int set_intf_flags_iff_up_down(char *intf, int up)
{
  return intf_flags(intf, up ? IFF_UP : 0, up ? 0 : IFF_UP);
}

int intf_set_mac(char *intf, char *mac)
{
  struct ifreq r = { 0 };
  uint8_t *m = (uint8_t *) r.ifr_hwaddr.sa_data;
  r.ifr_hwaddr.sa_family = ARPHRD_ETHER;
  errno = EINVAL;
  if (sscanf(mac, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &m[0], &m[1], &m[2], &m[3],
             &m[4], &m[5]) != 6)
    return -1;
  return intf_ioctl(intf, SIOCSIFHWADDR, &r);
}

/* Open a tap of that name owned by the setuid caller, -1 with err set. ways:
   its queues when it has several, this one the number way. */
static int tap_create(char *tap, int way, int ways, char *err)
{
  int fd;
  struct ifreq ifr, there = { 0 };
  uid_t owner = cloonix_caller_uid();
  if ((fd = open("/dev/net/tun", O_RDWR)) < 0)
    {
    sprintf(err, "\nError open \"/dev/net/tun\": %s\n", strerror(errno));
    return -1;
    }
  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TAP | IFF_NO_PI | IFF_VNET_HDR |
                  ((ways > 1) ? IFF_MULTI_QUEUE : 0);
  strncpy(ifr.ifr_name, tap, sizeof(ifr.ifr_name) - 1);
  if ((way == 0) && (!intf_ioctl(tap, SIOCGIFFLAGS, &there)))
    sprintf(err, "\nError system already has %s\n\n", tap);
  else if (ioctl(fd, TUNSETIFF, (void *) &ifr) < 0)
    sprintf(err, "\nError ioctl TUNSETIFF \"%s\": %s", tap, strerror(errno));
  else if (ioctl(fd, TUNSETOWNER, owner) < 0)
    sprintf(err, "\nError ioctl TUNSETOWNER \"%s\": %s", tap,
            strerror(errno));
  else if (ioctl(fd, TUNSETGROUP, owner) < 0)
    sprintf(err, "\nError ioctl TUNSETGROUP \"%s\": %s", tap,
            strerror(errno));
  else
    return fd;
  close(fd);
  return -1;
}

void ipv6_off(char *conf)
{
  char path[MAX_PATH_LEN];
  int fd;
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1,
           "/proc/sys/net/ipv6/conf/%s/disable_ipv6", conf);
  fd = open(path, O_WRONLY);
  if (fd < 0)
    {
    if (errno != ENOENT)
      KERR("WARNING ipv6 stays on %s: %s", conf, strerror(errno));
    }
  else
    {
    if (write(fd, "1", 1) != 1)
      KERR("WARNING ipv6 stays on %s: %s", conf, strerror(errno));
    close(fd);
    }
}

static int ethtool_do(int fd, char *intf, void *arg)
{
  struct ifreq ifr;
  memset(&ifr, 0, sizeof(ifr));
  strncpy(ifr.ifr_name, intf, IFNAMSIZ-1);
  ifr.ifr_data = (char *) arg;
  return ioctl(fd, SIOCETHTOOL, &ifr);
}

#define MAX_FEATURES 256
void intf_sctp_whole(int fd, char *intf)
{
  static char *wanted[2] = {"tx-checksum-sctp", "tx-sctp-segmentation"};
  struct { struct ethtool_sset_info i; uint32_t nb; } set;
  struct { struct ethtool_gstrings s;
           char name[MAX_FEATURES][ETH_GSTRING_LEN]; } str;
  struct { struct ethtool_sfeatures f;
           struct ethtool_set_features_block b[MAX_FEATURES/32]; } feat;
  int i, j, found = 0, err = 0;
  memset(&set, 0, sizeof(set));
  memset(&str, 0, sizeof(str));
  memset(&feat, 0, sizeof(feat));
  set.i.cmd = ETHTOOL_GSSET_INFO;
  set.i.sset_mask = 1ULL << ETH_SS_FEATURES;
  if (ethtool_do(fd, intf, &set) || (set.nb > MAX_FEATURES))
    err = errno ? errno : E2BIG;
  str.s.cmd = ETHTOOL_GSTRINGS;
  str.s.string_set = ETH_SS_FEATURES;
  str.s.len = set.nb;
  if ((!err) && ethtool_do(fd, intf, &str))
    err = errno;
  for (i = 0; (!err) && (i < (int) set.nb); i++)
    for (j = 0; j < 2; j++)
      if (!strncmp(str.name[i], wanted[j], ETH_GSTRING_LEN))
        {
        feat.b[i/32].valid |= 1U << (i % 32);
        found += 1;
        }
  feat.f.cmd = ETHTOOL_SFEATURES;
  feat.f.size = (set.nb + 31) / 32;
  if ((!err) && (ethtool_do(fd, intf, &feat) < 0))
    err = errno;
  if (err || (found != 2))
    KERR("WARNING %s: its sctp stays left to the offload, a sniff does not "
         "show it (%d of 2 features found): %s", intf, found, strerror(err));
}

#define TAP_LOST_MS 1000
#define TAP_BEATS 20

/* /proc/net/dev of the namespace of the net, open since its first tap: the
   frames the kernel dropped, their reader a queue behind */
static int g_net_dev = -1;
static t_tap *g_taps;

/* the ioctl of the queue asks for root of the host, a toy has not */
int intf_set_mtu_qlen(char *intf, int mtu, int qlen)
{
  t_nl_ask q;
  int err, s = nl_sock();
  nl_link(&q, RTM_SETLINK, 0, (int) if_nametoindex(intf));
  nl_u32(&q, IFLA_MTU, mtu);
  if (qlen)
    nl_u32(&q, IFLA_TXQLEN, qlen);
  err = (s < 0) ? errno : nl_go(s, &q, NULL, NULL);
  if (err)
    KERR("WARNING %s: its mtu of %d%s not set: %s%s", intf, mtu,
         qlen ? " and its queue" : "", strerror(err), nl_said());
  if (s >= 0)
    close(s);
  return err ? -1 : 0;
}

/* A tap of several queues has 256 of them for the kernel, and the queueing
   that each would get when it goes up takes 25 to 50 MB in all: none, the
   tap has its own. */
static void tap_no_qdisc(char *intf)
{
  t_nl_ask q;
  int err, s = nl_sock();
  nl_qdisc(&q, RTM_NEWQDISC, NLM_F_CREATE | NLM_F_REPLACE,
           (int) if_nametoindex(intf));
  nl_str(&q, TCA_KIND, "noqueue");
  err = (s < 0) ? errno : nl_go(s, &q, NULL, NULL);
  if (err)
    KERR("WARNING %s: it keeps the 256 queues of the kernel, some 30 MB: "
         "%s%s", intf, strerror(err), nl_said());
  if (s >= 0)
    close(s);
}

/* in the namespace of the net; what the way back wants */
static int ns_in(t_tap *t, char *netns)
{
  int ns, own = open("/proc/thread-self/ns/net", O_RDONLY|O_CLOEXEC);
  if (own < 0)
    KOUT("ERROR /proc/thread-self/ns/net %s", strerror(errno));
  ns = open(netns, O_RDONLY|O_CLOEXEC);
  if (ns < 0)
    KOUT("ERROR %s: no netns %s: %s", t->label, netns, strerror(errno));
  if (setns(ns, CLONE_NEWNET))
    KOUT("ERROR %s: setns %s: %s", t->label, netns, strerror(errno));
  close(ns);
  return own;
}

static void ns_out(int own)
{
  if (setns(own, CLONE_NEWNET))
    KOUT("ERROR setns back %s", strerror(errno));
  close(own);
}

void tap_open_vnet(t_tap *t, int ways, char *netns, char *name,
                   const char *who, int mtu, int qlen)
{
  char err[MAX_PATH_LEN];
  int i, own;
  memset(t, 0, sizeof(t_tap));
  snprintf(t->name, MAX_NAME_LEN, "%s", name);
  snprintf(t->label, MAX_PATH_LEN, "%s tap %s", who, name);
  own = ns_in(t, netns);
  for (i = 0; i < ways; i++)
    {
    t[i] = t[0];
    t[i].fd = tap_create(name, i, ways, err);
    if (t[i].fd < 0)
      KOUT("ERROR %s: cannot be opened in %s: %s", t->label, netns, err);
    if (fcntl(t[i].fd, F_SETFL, fcntl(t[i].fd, F_GETFL) | O_NONBLOCK))
      KOUT("ERROR %s: nonblock: %s", t->label, strerror(errno));
    }
  if (ways > 1)
    tap_no_qdisc(name);
  if (intf_flags(name, IFF_UP | IFF_RUNNING | IFF_PROMISC, 0))
    KOUT("ERROR %s: cannot be set up in %s: %s", t->label, netns,
         strerror(errno));
  intf_set_mtu_qlen(name, mtu, qlen);
  if (g_net_dev < 0)
    {
    g_net_dev = open("/proc/self/net/dev", O_RDONLY|O_CLOEXEC);
    if (g_net_dev < 0)
      KERR("WARNING %s: its losses will not be known: %s", t->label,
           strerror(errno));
    }
  ns_out(own);
  for (i = 0; i < ways; i++)
    {
    t[i].next = g_taps;
    g_taps = &(t[i]);
    }
}

void tap_plug_open(t_tap *t, char *netns)
{
  struct sockaddr_nl a = { .nl_family = AF_NETLINK,
                           .nl_groups = RTMGRP_LINK };
  int own = ns_in(t, netns);
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK,
                  NETLINK_ROUTE);
  int one = 1;
  t->idx = (int) if_nametoindex(t->name);
  /* what it cannot hold is counted: an error of the socket, the loop would
     read it in the place of tap_plugged */
  if ((fd >= 0) && (bind(fd, (struct sockaddr *) &a, sizeof(a)) ||
      setsockopt(fd, SOL_NETLINK, NETLINK_NO_ENOBUFS, &one, sizeof(one))))
    {
    close(fd);
    fd = -1;
    }
  if (fd < 0)
    KERR("WARNING %s: put on a lan, it will not tell its address: %s",
         t->label, strerror(errno));
  ns_out(own);
  t->plug_fd = fd;
}

static void port_state(int type, void *data, int len, void *d)
{
  if (type == IFLA_PROTINFO)
    nl_attrs((struct rtattr *) data, len, port_state, d);
  else if ((type == IFLA_BRPORT_STATE) && (len == 1))
    *(int *) d = (*(uint8_t *) data == BR_STATE_FORWARDING);
}

int tap_plugged(t_tap *t)
{
  static char buf[32768] __attribute__((aligned(NLMSG_ALIGNTO)));
  struct nlmsghdr *h;
  struct ifinfomsg *l;
  int i, n, was, told = 0;
  uint32_t lost;
  for (i = 0; (i < TAP_BURST) && ((n = (int) recv(t->plug_fd, buf,
                                  sizeof(buf), 0)) > 0); i++)
    for (h = (struct nlmsghdr *) buf; NLMSG_OK(h, (unsigned int) n);
         h = NLMSG_NEXT(h, n))
      {
      l = (struct ifinfomsg *) NLMSG_DATA(h);
      if (((h->nlmsg_type != RTM_NEWLINK) && (h->nlmsg_type != RTM_DELLINK))
          || (l->ifi_family != AF_BRIDGE) || (l->ifi_index != t->idx))
        continue;
      was = t->on_lan;
      t->on_lan = 0;
      if (h->nlmsg_type == RTM_NEWLINK)
        nl_msg_attrs(h, port_state, &(t->on_lan));
      told |= t->on_lan && !was;
      }
  /* a crowd of links at once, some not told: said once too often */
  lost = nl_lost(t->plug_fd);
  told |= (lost != t->plug_lost);
  t->plug_lost = lost;
  return told;
}

static void tap_lost(char *line)
{
  char *dev = line + strspn(line, " "), *end = strchr(line, ':');
  unsigned long long lost;
  t_tap *t;
  if (!end)
    return;
  *end = 0;
  for (t = g_taps; t && strcmp(t->name, dev); t = t->next);
  if ((!t) || (sscanf(end + 1, "%*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s "
                      "%llu", &lost) != 1))
    return;
  t->lost = lost;
}

static void taps_lost(void)
{
  static char buf[8192];
  char *line, *end;
  int len = 0, n;
  if (lseek(g_net_dev, 0, SEEK_SET) == 0)
    while ((n = read(g_net_dev, buf + len, sizeof(buf) - 1 - len)) > 0)
      {
      len += n;
      buf[len] = 0;
      for (line = buf; (end = strchr(line, '\n')); line = end + 1)
        {
        *end = 0;
        tap_lost(line);
        }
      len -= line - buf;
      memmove(buf, line, len);
      }
}

static void tap_gone(t_tap *t, int err)
{
  KERR("ERROR %s: it is gone (%s), stopping", t->label, strerror(err));
  ctrl_link_stop();
}

static void tap_beat(void *data)
{
  static uint64_t read_ms;
  uint64_t now = cloonix_get_msec();
  unsigned long refused;
  t_tap *t;
  int gone;
  (void) data;
  if ((g_net_dev >= 0) && (now - read_ms >= TAP_LOST_MS))
    {
    read_ms = now;
    taps_lost();
    }
  for (t = g_taps; t; t = t->next)
    {
    gone = __atomic_load_n(&(t->gone), __ATOMIC_ACQUIRE);
    if (gone)
      tap_gone(t, gone);
    refused = __atomic_load_n(&(t->refused), __ATOMIC_ACQUIRE);
    if ((refused != t->refused_told) && say_due(&(t->say_refused)))
      {
      t->refused_told = refused;
      KERR("WARNING %s: %lu frames refused so far: %s", t->label, refused,
           strerror(t->refused_err));
      }
    if ((t->lost != t->lost_told) && say_due(&(t->say_lost)))
      {
      t->lost_told = t->lost;
      KERR("WARNING %s: not read as fast as frames come, %llu lost so far",
           t->label, t->lost);
      }
    }
  clownix_timeout_every(TAP_BEATS, tap_beat, NULL);
}

void tap_beat_start(void)
{
  static int beating;
  if (!beating)
    clownix_timeout_every(TAP_BEATS, tap_beat, NULL);
  beating = 1;
}

static void tap_err_cb(int llid, int err, int from)
{
  t_tap *t = g_taps;
  (void) err;
  (void) from;
  while (t->next && (get_fd_with_llid(llid) != t->fd))
    t = t->next;
  tap_gone(t, EBADFD);
}

int tap_watch(t_tap *t, t_fd_event rx_cb)
{
  int llid = msg_watch_fd(t->fd, rx_cb, tap_err_cb, "tap");
  if (llid == 0)
    KOUT("ERROR %s: it cannot be watched", t->label);
  tap_beat_start();
  return llid;
}

void tap_failed(t_tap *t, int err)
{
  /* EIO is a tap set down, it may come back up */
  if ((err == EBADFD) || (err == EFAULT) || (err == ENODEV))
    __atomic_store_n(&(t->gone), err, __ATOMIC_RELEASE);
  else
    {
    t->refused_err = err;
    __atomic_add_fetch(&(t->refused), 1, __ATOMIC_RELEASE);
    }
}

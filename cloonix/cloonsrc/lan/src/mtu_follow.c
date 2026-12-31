/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The mtu of a machine is set inside it, as on a real one, and its cable
   follows. The port of a kvm lets by LAN_MTU_MAX from its birth. That of a
   container, or of a tap of the host, is the end of a veth, that would drop
   the larger frames of its other end: this end takes the mtu of the other
   each time that one changes. Not LAN_MTU_MAX from the start: a container
   puts an xdp program on its eth only when the mtu of this end is under a
   page. The kernel tells the links of the other namespaces that share a
   veth with this one, NETLINK_LISTEN_ALL_NSID. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <net/if.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "util_sock.h"
#include "nl_ask.h"
#include "mtu_follow.h"

#define MTU_BASE 1500
#define RCV_BUF (1024 * 1024)
/* messages read in a turn of the loop */
#define TURN_MAX 256

typedef struct t_link
{
  int idx;
  int mtu;
  int peer;
  int peer_ns;
  char name[IFNAMSIZ];
} t_link;

static void link_attr(int type, void *data, int len, void *d)
{
  t_link *l = (t_link *) d;
  if (type == IFLA_MTU)
    memcpy(&(l->mtu), data, sizeof(int));
  else if (type == IFLA_LINK)
    memcpy(&(l->peer), data, sizeof(int));
  else if (type == IFLA_LINK_NETNSID)
    memcpy(&(l->peer_ns), data, sizeof(int));
  else if (type == IFLA_IFNAME)
    snprintf(l->name, IFNAMSIZ, "%s", (char *) data);
}

static void link_of(struct nlmsghdr *h, void *d)
{
  t_link *l = (t_link *) d;
  memset(l, 0, sizeof(*l));
  l->peer_ns = -1;
  l->idx = ((struct ifinfomsg *) NLMSG_DATA(h))->ifi_index;
  nl_msg_attrs(h, link_attr, d);
}

/* the link of that index of the namespace ns, -1 for this one; 0 when it is
   there */
static int link_get(int idx, int ns, t_link *l)
{
  t_nl_ask q;
  int err, s = nl_sock();
  nl_link(&q, RTM_GETLINK, 0, idx);
  if (ns >= 0)
    nl_u32(&q, IFLA_TARGET_NETNSID, (uint32_t) ns);
  err = (s < 0) ? errno : nl_go(s, &q, link_of, l);
  if (s >= 0)
    close(s);
  return err;
}

/* far: the other end of a cable of this namespace, as its namespace ns
   tells it; any other link of the machine is not for us */
static void follow(t_link *far, int ns)
{
  t_link l;
  int mtu = (far->mtu > MTU_BASE) ? far->mtu : MTU_BASE;
  if ((far->peer <= 0) || link_get(far->peer, -1, &l) || (l.mtu == mtu) ||
      (l.peer != far->idx) || (l.peer_ns != ns) ||
      strncmp(l.name, LAN_PORT, strlen(LAN_PORT)))
    return;
  if (!intf_set_mtu_qlen(l.name, mtu, 0))
    KTRC("the port %s follows the mtu of its other end, %s: %d", l.name,
         far->name, mtu);
}

/* the kernel had more to tell than the socket holds: every port asked */
static void follow_all(void)
{
  struct if_nameindex *all = if_nameindex(), *i;
  t_link l, far;
  int err, bad = all ? 0 : errno;
  for (i = all; i && i->if_index; i++)
    if (!strncmp(i->if_name, LAN_PORT, strlen(LAN_PORT)) &&
        !link_get((int) i->if_index, -1, &l) && (l.peer > 0) &&
        (l.peer_ns >= 0))
      {
      err = link_get(l.peer, l.peer_ns, &far);
      if (!err)
        follow(&far, l.peer_ns);
      else if (err != ENODEV)
        bad = err;
      }
  if (all)
    if_freenameindex(all);
  if (bad)
    KERR("WARNING an mtu set in a container may not have been followed: "
         "%s", strerror(bad));
  else
    KTRC("a crowd of links at once, the mtu of every port asked");
}

/* one message of the kernel, 0 when there is none left */
static int follow_one(int fd)
{
  static char buf[65536] __attribute__((aligned(NLMSG_ALIGNTO)));
  union { char b[CMSG_SPACE(sizeof(int))]; struct cmsghdr h; } c;
  struct iovec iov = { buf, sizeof(buf) };
  struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1 };
  struct nlmsghdr *h;
  struct cmsghdr *cm;
  t_link far;
  int n, ns = -1;
  msg.msg_control = c.b;
  msg.msg_controllen = sizeof(c.b);
  n = (int) recvmsg(fd, &msg, MSG_DONTWAIT);
  if (n < 0)
    {
    if ((errno != EAGAIN) && (errno != EINTR))
      KERR("WARNING an mtu set in a container may not have been followed: "
           "%s", strerror(errno));
    return 0;
    }
  for (cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm))
    if ((cm->cmsg_level == SOL_NETLINK) &&
        (cm->cmsg_type == NETLINK_LISTEN_ALL_NSID))
      memcpy(&ns, CMSG_DATA(cm), sizeof(int));
  for (h = (struct nlmsghdr *) buf; (ns >= 0) &&
       NLMSG_OK(h, (unsigned int) n); h = NLMSG_NEXT(h, n))
    if (h->nlmsg_type == RTM_NEWLINK)
      {
      link_of(h, &far);
      follow(&far, ns);
      }
  return 1;
}

void mtu_follow_rx(int fd)
{
  static uint32_t said;
  uint32_t now;
  int i;
  for (i = 0; (i < TURN_MAX) && follow_one(fd); i++);
  now = nl_lost(fd);
  /* the socket read empty, or its next turn asks */
  if ((i < TURN_MAX) && (now != said))
    {
    said = now;
    follow_all();
    }
}

/* in the namespace of the net: a socket, -1 with its KERR */
int mtu_follow_open(void)
{
  struct sockaddr_nl a = { .nl_family = AF_NETLINK,
                           .nl_groups = RTMGRP_LINK };
  int on = 1, rcv, snd;
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if ((fd < 0) || bind(fd, (struct sockaddr *) &a, sizeof(a)) ||
      setsockopt(fd, SOL_NETLINK, NETLINK_LISTEN_ALL_NSID, &on, sizeof(on)) ||
      setsockopt(fd, SOL_NETLINK, NETLINK_NO_ENOBUFS, &on, sizeof(on)))
    {
    KERR("WARNING the mtu set in a container is not followed, its frames "
         "over %d bytes are dropped: %s", MTU_BASE, strerror(errno));
    if (fd >= 0)
      close(fd);
    return -1;
    }
  /* enough but for a crowd born at once: its losses are counted, not told
     as an error of the socket, and follow_all asks */
  sock_bufs_set(fd, RCV_BUF, &rcv, &snd);
  return fd;
}

/* the port of a kvm, a tap: its other end is cloonix-kvm, no link to follow */
void mtu_follow_born(char *port)
{
  t_link l;
  if (!link_get((int) if_nametoindex(port), -1, &l) && (l.peer == 0))
    intf_set_mtu_qlen(port, LAN_MTU_MAX, 0);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The traffic of the interface, for the web: the counters the kernel keeps
   of its port in the netns, no frame is looked at. What the port receives,
   the item sent: its tx. The kernel answers behind its lock of the links,
   half a second when lans are deleted: a thread waits there, not the loop,
   that has the frames to take. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <net/if.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/if_link.h>

#include "io_clownix.h"
#include "points.h"
#include "ways.h"
#include "eventfull.h"
#include "port_ring.h"

/* the counters of the port read each 50 ms while they move, each 200 ms after
   a second still */
#define EVT_US 50000
#define EVT_REST_US 200000
#define EVT_STILL 20
/* 10 s of rest turns */
#define PORT_GONE_TURNS 50

/* from the thread to the loop: the index of the port, 0 for none; what it
   moved, tx then rx; why it is not read; the time the kernel took */
typedef struct t_news
{
  int ifindex, pkts[2], bytes[2], err, us;
} t_news;

static char g_name[MAX_NAME_LEN];
static int g_nl = -1;
static int g_ifindex;
static int g_pipe[2];

/* 0 with the counters of the port, or errno */
static int port_stats(int ifindex, struct rtnl_link_stats64 *st)
{
  struct { struct nlmsghdr h; struct if_stats_msg s; } req;
  char buf[1024];
  struct nlmsghdr *h = (struct nlmsghdr *) buf;
  struct nlattr *a;
  int len, off = NLMSG_LENGTH(sizeof(struct if_stats_msg));
  memset(st, 0, sizeof(*st));
  if (!ifindex)
    return ENODEV;
  memset(&req, 0, sizeof(req));
  req.h.nlmsg_len = sizeof(req);
  req.h.nlmsg_type = RTM_GETSTATS;
  req.h.nlmsg_flags = NLM_F_REQUEST;
  req.s.ifindex = ifindex;
  req.s.filter_mask = IFLA_STATS_FILTER_BIT(IFLA_STATS_LINK_64);
  if ((send(g_nl, &req, sizeof(req), 0) != sizeof(req)) ||
      ((len = recv(g_nl, buf, sizeof(buf), 0)) < 0))
    return errno;
  a = (struct nlattr *) (buf + off);
  if ((len >= (int) NLMSG_LENGTH(sizeof(struct nlmsgerr))) &&
      (h->nlmsg_type == NLMSG_ERROR))
    return -((struct nlmsgerr *) NLMSG_DATA(h))->error;
  if ((len < off + NLA_HDRLEN + (int) sizeof(*st)) ||
      (a->nla_type != IFLA_STATS_LINK_64))
    return EPROTO;
  memcpy(st, buf + off + NLA_HDRLEN, sizeof(*st));
  return 0;
}

static void *stats_run(void *id)
{
  struct rtnl_link_stats64 st, last = { 0 };
  int known = 0, gone = 0, still = 0, was = g_ifindex;
  uint64_t t0;
  t_news n = { .ifindex = was };
  (void) id;
  for (;;)
    {
    usleep((still == EVT_STILL) ? EVT_REST_US : EVT_US);
    if (!n.ifindex)
      n.ifindex = (int) if_nametoindex(g_name);
    t0 = point_now();
    n.err = port_stats(n.ifindex, &st);
    n.us = (int) (point_now() - t0);
    memset(n.pkts, 0, sizeof(n.pkts));
    if (n.err)
      {
      /* the port of an item goes before its snf: said when the snf stays */
      if (n.err != ENODEV)
        gone = PORT_GONE_TURNS;
      else if (gone < PORT_GONE_TURNS)
        gone += 1;
      if (gone < PORT_GONE_TURNS)
        n.err = 0;
      n.ifindex = known = 0;
      still = EVT_STILL;
      }
    else
      {
      gone = 0;
      still += (still < EVT_STILL);
      if (known)
        {
        n.pkts[0] = (int) (st.rx_packets - last.rx_packets);
        n.bytes[0] = (int) (st.rx_bytes - last.rx_bytes);
        n.pkts[1] = (int) (st.tx_packets - last.tx_packets);
        n.bytes[1] = (int) (st.tx_bytes - last.tx_bytes);
        }
      last = st;
      known = 1;
      }
    if (n.pkts[0] || n.pkts[1])
      still = 0;
    if ((n.err || n.pkts[0] || n.pkts[1] || (n.ifindex != was)) &&
        (write(g_pipe[1], &n, sizeof(n)) == sizeof(n)))
      was = n.ifindex;
    }
  return NULL;
}

static int news_rx(int llid, int fd)
{
  static t_say say;
  char resp[MAX_PATH_LEN];
  t_news n;
  if (read(fd, &n, sizeof(n)) != sizeof(n))
    return 1;
  point_note("wait", "stats", (uint64_t) n.us);
  port_ring_index(n.ifindex);
  if (n.err && say_due(&say))
    KERR("WARNING %s: the counters of its port not read: %s",
         port_ring_label(), strerror(n.err));
  if (n.pkts[0] || n.pkts[1])
    {
    snprintf(resp, sizeof(resp), "endp_eventfull_tx_rx %s %d %d %d %d",
             g_name, n.pkts[0], n.bytes[0], n.pkts[1], n.bytes[1]);
    rpct_send_poldiag_msg(ctrl_link_llid(), 0, resp);
    }
  return 1;
}

static void news_err(int llid, int err, int from)
{
  KOUT("ERROR %s: the pipe of its counters failed, error %d",
       port_ring_label(), err);
}

/* name: the one of the port */
void eventfull_open(char *name)
{
  snprintf(g_name, sizeof(g_name), "%s", name);
  /* before the first who watches */
  g_ifindex = (int) if_nametoindex(g_name);
  port_ring_index(g_ifindex);
  g_nl = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (g_nl < 0)
    KERR("ERROR %s: no netlink, its traffic is not shown: %s",
         port_ring_label(), strerror(errno));
}

void eventfull_start(void)
{
  static t_way way[1] = { stats_run };
  if (g_nl < 0)
    return;
  if (pipe2(g_pipe, O_CLOEXEC) ||
      (!msg_watch_fd(g_pipe[0], news_rx, news_err, "stats")))
    KOUT("ERROR %s: no pipe for its counters: %s", port_ring_label(),
         strerror(errno));
  ways_start(1, way, "snf", g_name);
}

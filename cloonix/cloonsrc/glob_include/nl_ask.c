/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <sys/time.h>
#include <net/if.h>
#include <linux/veth.h>
#include <linux/sock_diag.h>

#include "io_clownix.h"
#include "nl_ask.h"

#define NL_WAIT_S 5

static char g_said[MAX_PATH_LEN];

void nl_wait(int s, int secs)
{
  struct timeval tv = {secs, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

int nl_sock(void)
{
  int on = 1;
  int s = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (s >= 0)
    {
    setsockopt(s, SOL_NETLINK, NETLINK_EXT_ACK, &on, sizeof(on));
    nl_wait(s, NL_WAIT_S);
    }
  return s;
}

uint32_t nl_lost(int s)
{
  uint32_t mi[SK_MEMINFO_VARS] = { 0 };
  socklen_t len = sizeof(mi);
  if (getsockopt(s, SOL_SOCKET, SO_MEMINFO, mi, &len))
    KERR("WARNING SO_MEMINFO of the links: %s", strerror(errno));
  return mi[SK_MEMINFO_DROPS];
}

static void ask_begin(t_nl_ask *q, int type, int flags, int len)
{
  memset(q, 0, sizeof(*q));
  q->h.nlmsg_len = NLMSG_LENGTH(len);
  q->h.nlmsg_type = type;
  q->h.nlmsg_flags = NLM_F_REQUEST | flags;
  if ((flags & NLM_F_DUMP) != NLM_F_DUMP)
    q->h.nlmsg_flags |= NLM_F_ACK;
}

void nl_link(t_nl_ask *q, int type, int flags, int idx)
{
  ask_begin(q, type, flags, sizeof(struct ifinfomsg));
  q->u.link.ifi_index = idx;
}

void nl_neigh(t_nl_ask *q, int type, int flags, int idx)
{
  ask_begin(q, type, flags, sizeof(struct ndmsg));
  q->u.neigh.ndm_family = AF_BRIDGE;
  q->u.neigh.ndm_ifindex = idx;
}

void nl_qdisc(t_nl_ask *q, int type, int flags, int idx)
{
  ask_begin(q, type, flags, sizeof(struct tcmsg));
  q->u.tc.tcm_ifindex = idx;
  q->u.tc.tcm_parent = TC_H_ROOT;
}

struct rtattr *nl_add(t_nl_ask *q, int type, const void *data, int len)
{
  struct rtattr *ra;
  ra = (struct rtattr *) ((char *) q + NLMSG_ALIGN(q->h.nlmsg_len));
  if (NLMSG_ALIGN(q->h.nlmsg_len) + RTA_SPACE(len) > sizeof(*q))
    KOUT("ERROR a netlink request too long, attribute %d", type);
  ra->rta_type = type;
  ra->rta_len = RTA_LENGTH(len);
  if (len)
    memcpy(RTA_DATA(ra), data, len);
  q->h.nlmsg_len = NLMSG_ALIGN(q->h.nlmsg_len) + RTA_ALIGN(ra->rta_len);
  return ra;
}

void nl_u32(t_nl_ask *q, int type, uint32_t v)
{
  nl_add(q, type, &v, sizeof(v));
}

void nl_u16(t_nl_ask *q, int type, uint16_t v)
{
  nl_add(q, type, &v, sizeof(v));
}

void nl_u8(t_nl_ask *q, int type, uint8_t v)
{
  nl_add(q, type, &v, sizeof(v));
}

void nl_str(t_nl_ask *q, int type, const char *s)
{
  nl_add(q, type, s, strlen(s) + 1);
}

struct rtattr *nl_nest(t_nl_ask *q, int type)
{
  return nl_add(q, type | NLA_F_NESTED, NULL, 0);
}

void nl_nest_end(t_nl_ask *q, struct rtattr *nest)
{
  nest->rta_len = (char *) q + q->h.nlmsg_len - (char *) nest;
}

void nl_veth(t_nl_ask *q, char *name, uint8_t *mac, int up, char *peer,
             uint8_t *peer_mac, int ns)
{
  struct ifinfomsg other = { 0 };
  struct rtattr *info, *data, *end;
  nl_link(q, RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, 0);
  q->u.link.ifi_flags = up ? IFF_UP : 0;
  q->u.link.ifi_change = IFF_UP;
  nl_str(q, IFLA_IFNAME, name);
  if (mac)
    nl_add(q, IFLA_ADDRESS, mac, 6);
  info = nl_nest(q, IFLA_LINKINFO);
  nl_str(q, IFLA_INFO_KIND, "veth");
  data = nl_nest(q, IFLA_INFO_DATA);
  end = nl_add(q, VETH_INFO_PEER, &other, sizeof(other));
  nl_str(q, IFLA_IFNAME, peer);
  if (peer_mac)
    nl_add(q, IFLA_ADDRESS, peer_mac, 6);
  nl_u32(q, IFLA_NET_NS_FD, ns);
  nl_nest_end(q, end);
  nl_nest_end(q, data);
  nl_nest_end(q, info);
}

void nl_attrs(struct rtattr *ra, int len, t_nl_attr each, void *d)
{
  for (; RTA_OK(ra, len); ra = RTA_NEXT(ra, len))
    each(ra->rta_type & NLA_TYPE_MASK, RTA_DATA(ra), (int) RTA_PAYLOAD(ra), d);
}

void nl_msg_attrs(struct nlmsghdr *h, t_nl_attr each, void *d)
{
  int head = ((h->nlmsg_type == RTM_NEWLINK) || (h->nlmsg_type == RTM_DELLINK))
             ? sizeof(struct ifinfomsg) : sizeof(struct ndmsg);
  nl_attrs((struct rtattr *) ((char *) NLMSG_DATA(h) + NLMSG_ALIGN(head)),
           (int) h->nlmsg_len - (int) NLMSG_SPACE(head), each, d);
}

static void said_attr(int type, void *data, int len, void *d)
{
  if (type == NLMSGERR_ATTR_MSG)
    snprintf(g_said, sizeof(g_said), " (%.*s)", len, (char *) data);
}

static void said_of(struct nlmsghdr *h, struct nlmsgerr *e)
{
  char *ra = (char *) (e + 1);
  if (!(h->nlmsg_flags & NLM_F_ACK_TLVS))
    return;
  if (!(h->nlmsg_flags & NLM_F_CAPPED))
    ra += NLMSG_ALIGN(e->msg.nlmsg_len) - NLMSG_HDRLEN;
  nl_attrs((struct rtattr *) ra,
           (int) h->nlmsg_len - (int) (ra - (char *) h), said_attr, NULL);
}

char *nl_said(void)
{
  return g_said;
}

int nl_go(int s, t_nl_ask *q, t_nl_msg each, void *d)
{
  static char buf[32768] __attribute__((aligned(NLMSG_ALIGNTO)));
  static uint32_t seq;
  struct nlmsghdr *h;
  struct nlmsgerr *e;
  int n;
  g_said[0] = 0;
  q->h.nlmsg_seq = ++seq;
  if (send(s, q, q->h.nlmsg_len, 0) < 0)
    return errno;
  for (;;)
    {
    n = recv(s, buf, sizeof(buf), 0);
    if ((n < 0) && (errno == EINTR))
      continue;
    if (n < 0)
      return (errno == EAGAIN) ? ETIMEDOUT : errno;
    for (h = (struct nlmsghdr *) buf; NLMSG_OK(h, (unsigned int) n);
         h = NLMSG_NEXT(h, n))
      {
      /* the late answer of one timed out */
      if (h->nlmsg_seq != seq)
        continue;
      if (h->nlmsg_type == NLMSG_DONE)
        return 0;
      if (h->nlmsg_type == NLMSG_ERROR)
        {
        e = (struct nlmsgerr *) NLMSG_DATA(h);
        if (e->error)
          said_of(h, e);
        return -e->error;
        }
      if (each)
        each(h, d);
      }
    }
}

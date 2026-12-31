/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* radio_nl_add and radio_nl_flush: several genl messages in one datagram,
   the kernel answering each in turn, an error not stopping those after it;
   the fullest batches through a 32 kB send buffer */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <linux/genetlink.h>
#include "radio_wifi.h"

static int g_seq;

static int family_ask(char *m, const char *name)
{
  struct nlmsghdr *nh = (struct nlmsghdr *) m;
  struct genlmsghdr *gh = NLMSG_DATA(nh);
  struct nlattr *na;
  int len = strlen(name) + 1;
  memset(m, 0, 256);
  nh->nlmsg_type = GENL_ID_CTRL;
  nh->nlmsg_flags = NLM_F_REQUEST;
  nh->nlmsg_seq = ++g_seq;
  gh->cmd = CTRL_CMD_GETFAMILY;
  gh->version = 1;
  na = (struct nlattr *) ((char *) gh + GENL_HDRLEN);
  na->nla_type = CTRL_ATTR_FAMILY_NAME;
  na->nla_len = NLA_HDRLEN + len;
  memcpy((char *) na + NLA_HDRLEN, name, len);
  nh->nlmsg_len = NLMSG_HDRLEN + GENL_HDRLEN + NLA_ALIGN(na->nla_len);
  return nh->nlmsg_len;
}

/* NOOP messages, no answer: 8 batches of each length a frame can have */
static int full_batches(int fd)
{
  static t_nl_batch b;
  char m[2400];
  struct nlmsghdr *nh = (struct nlmsghdr *) m;
  int i, len, sz = 32768;
  if (setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sz, sizeof(sz)))
    return -1;
  memset(m, 0, sizeof(m));
  nh->nlmsg_type = NLMSG_NOOP;
  for (len = 100; len <= (int) sizeof(m); len += 4)
    {
    nh->nlmsg_len = len;
    for (i = 0; i < 8 * RADIO_NL_BATCH / len; i++)
      radio_nl_add(&b, fd, m, len);
    }
  radio_nl_flush(&b, fd);
  if (b.lost)
    printf("nlbatch_check: FAILED, %lu messages lost in full batches: %s\n",
           b.lost, strerror(b.err));
  return b.lost ? -1 : 0;
}

int main(void)
{
  static t_nl_batch b;
  static char rx[65536];
  const char *names[] = { "nlctrl", "no_such_family_x", "nlctrl" };
  char m[256];
  struct nlmsghdr *nh;
  int fd, i, len, got = 0, errs = 0, seen[4] = { 0, 0, 0, 0 };
  fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
  if (fd < 0)
    {
    printf("nlbatch_check: no generic netlink here, not checked: %s\n",
           strerror(errno));
    return 0;
    }
  for (i = 0; i < 3; i++)
    {
    len = family_ask(m, names[i]);
    radio_nl_add(&b, fd, m, len);
    }
  if ((b.count != 3) || (b.len % 4))
    {
    printf("nlbatch_check: FAILED, %d messages of %d bytes batched\n",
           b.count, b.len);
    return 1;
    }
  radio_nl_flush(&b, fd);
  if (b.lost || b.len || b.count)
    {
    printf("nlbatch_check: FAILED, the send: %s\n", strerror(b.err));
    return 1;
    }
  while (got + errs < 3)
    {
    len = recv(fd, rx, sizeof(rx), 0);
    if (len <= 0)
      break;
    for (nh = (struct nlmsghdr *) rx; NLMSG_OK(nh, len);
         nh = NLMSG_NEXT(nh, len))
      {
      if ((nh->nlmsg_seq >= 1) && (nh->nlmsg_seq <= 3))
        seen[nh->nlmsg_seq] += 1;
      if ((nh->nlmsg_type == NLMSG_ERROR) &&
          (((struct nlmsgerr *) NLMSG_DATA(nh))->error))
        errs += 1;
      else if (nh->nlmsg_type == GENL_ID_CTRL)
        got += 1;
      }
    }
  if ((got != 2) || (errs != 1) || (seen[1] != 1) || (seen[2] != 1) ||
      (seen[3] != 1))
    {
    printf("nlbatch_check: FAILED, %d answers and %d errors for 3 messages "
           "in one datagram\n", got, errs);
    return 1;
    }
  if (full_batches(fd))
    return 1;
  printf("nlbatch_check: 3 messages in one datagram, each answered in turn, "
         "the refused one alone, no full batch refused\n");
  close(fd);
  return 0;
}

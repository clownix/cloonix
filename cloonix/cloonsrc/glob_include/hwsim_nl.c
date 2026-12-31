/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/time.h>

#include "glob_common.h"
#include "radio_wifi.h"
#include "hwsim_nl.h"

int genl_sock(void)
{
  struct sockaddr_nl sa = { .nl_family = AF_NETLINK };
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
  if ((fd >= 0) && bind(fd, (struct sockaddr *) &sa, sizeof(sa)))
    {
    KERR("ERROR bind of a netlink socket: %s", strerror(errno));
    close(fd);
    fd = -1;
    }
  return fd;
}

uint32_t genl_begin(char *m, int type, int flags, int cmd)
{
  static uint32_t seq;
  struct nlmsghdr *nh = (struct nlmsghdr *) m;
  struct genlmsghdr *gh = (struct genlmsghdr *) NLMSG_DATA(nh);
  memset(m, 0, NLMSG_HDRLEN + GENL_HDRLEN);
  nh->nlmsg_len = NLMSG_HDRLEN + GENL_HDRLEN;
  nh->nlmsg_type = type;
  nh->nlmsg_flags = NLM_F_REQUEST | flags;
  nh->nlmsg_seq = ++seq;
  gh->cmd = cmd;
  gh->version = 1;
  return seq;
}

int genl_len(char *m)
{
  return ((struct nlmsghdr *) m)->nlmsg_len;
}

int genl_put(char *m, int max, int type, const void *data, int len)
{
  struct nlmsghdr *nh = (struct nlmsghdr *) m;
  struct nlattr *a = (struct nlattr *) (m + NLMSG_ALIGN(nh->nlmsg_len));
  int end = NLMSG_ALIGN(nh->nlmsg_len) + NLA_HDRLEN + len;
  if (NLA_ALIGN(end) > max)
    return -1;
  a->nla_type = type;
  a->nla_len = NLA_HDRLEN + len;
  if (len)
    memcpy(ADATA(a), data, len);
  memset(m + end, 0, NLA_ALIGN(end) - end);
  nh->nlmsg_len = NLA_ALIGN(end);
  return 0;
}

int genl_u32(char *m, int max, int type, uint32_t v)
{
  return genl_put(m, max, type, &v, sizeof(v));
}

void genl_attrs(struct nlmsghdr *nh, struct nlattr **tb, int max)
{
  struct nlattr *a;
  int rem = nh->nlmsg_len - NLMSG_HDRLEN - GENL_HDRLEN;
  memset(tb, 0, (max + 1) * sizeof(struct nlattr *));
  a = (struct nlattr *) ((char *) NLMSG_DATA(nh) + GENL_HDRLEN);
  while ((rem >= (int) NLA_HDRLEN) && (a->nla_len >= NLA_HDRLEN) &&
         (a->nla_len <= rem))
    {
    if ((a->nla_type & NLA_TYPE_MASK) <= max)
      tb[a->nla_type & NLA_TYPE_MASK] = a;
    rem -= NLA_ALIGN(a->nla_len);
    a = (struct nlattr *) ((char *) a + NLA_ALIGN(a->nla_len));
    }
}

int genl_request(int fd, char *m, t_genl_each each, void *d)
{
  static char rx[GENL_RX_LEN] __attribute__((aligned(NLMSG_ALIGNTO)));
  struct nlmsghdr *req = (struct nlmsghdr *) m, *nh;
  struct timeval tv = { 2, 0 };
  int len, err;
  if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)))
    KERR("WARNING no receive timeout on a netlink socket: %s",
         strerror(errno));
  if (send(fd, m, req->nlmsg_len, 0) < 0)
    return -errno;
  for (;;)
    {
    len = recv(fd, rx, sizeof(rx), 0);
    if ((len < 0) && (errno == EINTR))
      continue;
    if (len < 0)
      return (errno == EAGAIN) ? -ETIMEDOUT : -errno;
    for (nh = (struct nlmsghdr *) rx; NLMSG_OK(nh, len);
         nh = NLMSG_NEXT(nh, len))
      {
      if (nh->nlmsg_seq != req->nlmsg_seq)
        continue;
      if (nh->nlmsg_type == NLMSG_DONE)
        return 0;
      if (nh->nlmsg_type == NLMSG_ERROR)
        {
        /* a new radio is answered by its index, not 0 */
        err = ((struct nlmsgerr *) NLMSG_DATA(nh))->error;
        return (err < 0) ? err : 0;
        }
      if (each)
        each(nh, d);
      }
    }
}

static uint64_t now_us(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* may the medium wait that long now: WAIT_MAX_US ahead at most */
#define WAIT_MAX_US 5000
static int wait_given(int us)
{
  static uint64_t last;
  static int64_t left;
  uint64_t now = now_us();
  left += (int64_t) (now - last) / 8;
  last = now;
  if (left > WAIT_MAX_US)
    left = WAIT_MAX_US;
  if (left < us)
    return 0;
  left -= us;
  return 1;
}

/* the last frame of each radio, by its cookie: hwsim counts them by radio */
#define STATUS_OLD 32
#define SEEN_NB 64
static struct { uint8_t addr[6]; uint64_t cookie; } g_seen[SEEN_NB];

static int seen_slot(struct nlattr **a, uint8_t *addr, uint64_t *cookie)
{
  if ((!a[HWSIM_ATTR_ADDR_TRANSMITTER]) || (!a[HWSIM_ATTR_COOKIE]))
    return -1;
  memcpy(addr, ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]), 6);
  memcpy(cookie, ADATA(a[HWSIM_ATTR_COOKIE]), sizeof(uint64_t));
  return (addr[3] + addr[4] + addr[5]) % SEEN_NB;
}

void hwsim_frame_seen(struct nlattr **a)
{
  uint8_t addr[6];
  uint64_t cookie;
  int i = seen_slot(a, addr, &cookie);
  if (i < 0)
    return;
  memcpy(g_seen[i].addr, addr, 6);
  g_seen[i].cookie = cookie;
}

static int is_old(struct nlmsghdr *status)
{
  struct nlattr *a[HWSIM_ATTR_MAX_USED + 1];
  uint8_t addr[6];
  uint64_t cookie;
  int i;
  genl_attrs(status, a, HWSIM_ATTR_MAX_USED);
  i = seen_slot(a, addr, &cookie);
  return (i >= 0) && (!memcmp(g_seen[i].addr, addr, 6)) &&
         (g_seen[i].cookie >= cookie + STATUS_OLD);
}

/* the statuses that no wait serves, each until it is due */
#define KEPT_NB 32
#define KEPT_MS 5
static struct { uint64_t due; char m[512]; } g_kept[KEPT_NB];
static int g_kept_nb;

/* tries: those of KEPT_MS, 2 KEPT_MS and so on before this one */
static int status_keep(struct nlmsghdr *m, int tries)
{
  int i;
  for (i = 0; (i < KEPT_NB) && g_kept[i].due; i++)
    ;
  if ((i == KEPT_NB) || (m->nlmsg_len > sizeof(g_kept[i].m)))
    return 2;
  memcpy(g_kept[i].m, m, m->nlmsg_len);
  g_kept[i].due = now_us() + ((uint64_t) (1000 * KEPT_MS) << tries);
  g_kept_nb += 1;
  return 1;
}

void hwsim_status_due(t_nl_batch *b, int fd)
{
  uint64_t now = g_kept_nb ? now_us() : 0;
  int i;
  for (i = 0; g_kept_nb && (i < KEPT_NB); i++)
    if (g_kept[i].due && (g_kept[i].due <= now))
      {
      radio_nl_add(b, fd, g_kept[i].m,
                   ((struct nlmsghdr *) g_kept[i].m)->nlmsg_len);
      g_kept[i].due = 0;
      g_kept_nb -= 1;
      }
}

/* the refusal holds the whole message; its tries are in its pid, that the
   kernel does not read */
#define STATUS_TRIES 10
#define STATUS_LAST 18
int hwsim_status_again(t_nl_batch *b, int fd, struct nlmsghdr *nh)
{
  struct nlmsgerr *e = (struct nlmsgerr *) NLMSG_DATA(nh);
  int us, len = (int) nh->nlmsg_len - NLMSG_LENGTH(sizeof(int));
  if ((e->error != -EINVAL) || (len < NLMSG_LENGTH(GENL_HDRLEN)) ||
      ((int) e->msg.nlmsg_len > len) ||
      (((struct genlmsghdr *) NLMSG_DATA(&(e->msg)))->cmd !=
       HWSIM_CMD_TX_INFO_FRAME))
    return 0;
  if ((e->msg.nlmsg_pid >= STATUS_LAST) || is_old(&(e->msg)))
    return 2;
  e->msg.nlmsg_pid += 1;
  if (e->msg.nlmsg_pid > STATUS_TRIES)
    return status_keep(&(e->msg), e->msg.nlmsg_pid - STATUS_TRIES - 1);
  us = (e->msg.nlmsg_pid > 2) ? 10 << (e->msg.nlmsg_pid - 3) : 0;
  if (us > b->wait)
    {
    if (!wait_given(us - b->wait))
      return status_keep(&(e->msg), 0);
    b->wait = us;
    }
  radio_nl_add(b, fd, &(e->msg), e->msg.nlmsg_len);
  return 1;
}

static void family_each(struct nlmsghdr *nh, void *d)
{
  struct nlattr *tb[CTRL_ATTR_FAMILY_ID + 1];
  genl_attrs(nh, tb, CTRL_ATTR_FAMILY_ID);
  if (tb[CTRL_ATTR_FAMILY_ID])
    *((int *) d) = *((uint16_t *) ADATA(tb[CTRL_ATTR_FAMILY_ID]));
}

int genl_family(int fd, const char *name)
{
  char m[128];
  int fam = -1;
  genl_begin(m, GENL_ID_CTRL, NLM_F_ACK, CTRL_CMD_GETFAMILY);
  if (genl_put(m, sizeof(m), CTRL_ATTR_FAMILY_NAME, name, strlen(name) + 1) ||
      genl_request(fd, m, family_each, &fam))
    return -1;
  return fam;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The agent of a kvm with radios, its kernel and its host played here: two
   sockets in the place of the netlink one and of the virtio port. A ping, a
   flow one way out, a flow in: each frame arrives once, in order, each
   status comes back, with an ack; the flow out goes by several frames a
   write. The kernel refuses a status in SOONER, as hwsim does for one that
   comes before it has put the frame in its list: it comes again; one it
   refuses LATE_US, its cpu taken by another machine, is not lost; one it
   refuses always is left. An agent that starts says it has no radio. Built by
   check_io.sh, which wraps what would touch the machine. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include "glob_common.h"
#include "commun.h"
#include "hwsim_nl.h"

#define FAMILY 77
#define FRAME_LEN 1458
#define WINDOW 90
#define PINGS 200
#define FLOW 6000
#define ANSWER_MS 5000
#define SOONER 11
/* no frame yet in its list has more behind it */
#define NEW 16
#define GONE (PINGS + FLOW / 2)
/* sent once, then eighteen times at most, fewer with many frames behind it */
#define LEFT_AFTER 19
#define LATE 100
#define LATE_US 40000

static int g_nl[2], g_port[2];
static uint32_t g_sent, g_acked, g_given, g_to_host, g_writes, g_gone,
                g_soon, g_late;
static int g_wrong, g_none;

int __wrap_genl_sock(void) { return g_nl[1]; }
int __wrap_genl_family(int fd, char *name) { return FAMILY; }
int __wrap_genl_request(int fd, char *m, t_genl_each each, void *d)
{
  return 0;
}
int __wrap_daemon(int a, int b) { return 0; }
int __wrap_mkdir(const char *path, mode_t mode) { return 0; }
int __wrap_unlink(const char *path) { return 0; }
int __wrap_bind(int fd, void *addr, socklen_t len) { return 0; }
int __wrap_access(const char *path, int mode)
{
  return strcmp(path, "/sys/module/mac80211_hwsim") ? -1 : 0;
}
int __wrap_setsockopt(int fd, int level, int name, void *v, socklen_t len)
{
  return 0;
}
void __wrap_wifi_beat(void) { }

static uint64_t usec(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ((uint64_t) ts.tv_sec * 1000000) + (ts.tv_nsec / 1000);
}

/* a data frame, its number after its addresses */
static uint8_t *frame_of(uint32_t nb)
{
  static uint8_t f[FRAME_LEN] = { 8, 0, 0, 0, 2, 0, 0, 0, 0, 2,
                                  2, 0, 0, 0, 0, 1 };
  memcpy(f + 24, &nb, sizeof(nb));
  return f;
}

/* the radio of the guest sends one */
static void radio_sends(void)
{
  static uint8_t mac[6] = { 2, 0, 0, 0, 0, 1 };
  uint8_t info[8] = { 4, 1, 0xff, 0, 0xff, 0, 0xff, 0 };
  uint64_t cookie = g_sent;
  char m[4096];
  genl_begin(m, FAMILY, 0, HWSIM_CMD_FRAME);
  genl_put(m, sizeof(m), HWSIM_ATTR_ADDR_TRANSMITTER, mac, 6);
  genl_put(m, sizeof(m), HWSIM_ATTR_FRAME, frame_of(g_sent), FRAME_LEN);
  genl_u32(m, sizeof(m), HWSIM_ATTR_FLAGS, 0);
  genl_u32(m, sizeof(m), HWSIM_ATTR_FREQ, 2437);
  genl_put(m, sizeof(m), HWSIM_ATTR_TX_INFO, info, sizeof(info));
  genl_put(m, sizeof(m), HWSIM_ATTR_COOKIE, &cookie, sizeof(cookie));
  if (send(g_nl[0], m, genl_len(m), 0) < 0)
    g_wrong += 1;
  g_sent += 1;
}

/* the message refused, whole behind its error */
static void refuse(struct nlmsghdr *nh)
{
  char m[1024];
  struct nlmsghdr *to = (struct nlmsghdr *) m;
  memset(m, 0, sizeof(m));
  to->nlmsg_type = NLMSG_ERROR;
  to->nlmsg_len = NLMSG_LENGTH(sizeof(int)) + nh->nlmsg_len;
  *(int *) NLMSG_DATA(to) = -EINVAL;
  memcpy((char *) NLMSG_DATA(to) + sizeof(int), nh, nh->nlmsg_len);
  if (send(g_nl[0], m, to->nlmsg_len, 0) < 0)
    g_wrong += 1;
}

/* a status, the first time or again */
static void status_read(struct nlmsghdr *nh, struct nlattr **a)
{
  static uint8_t seen[PINGS + FLOW], soon[PINGS + FLOW];
  static uint32_t last;
  static uint64_t late;
  uint32_t nb = AU32(a[HWSIM_ATTR_COOKIE]);
  if (nb >= PINGS + FLOW)
    {
    g_wrong += 1;
    return;
    }
  if ((!nh->nlmsg_pid) && nb)
    {
    g_wrong += (nb <= last);
    last = nb;
    }
  seen[nb] += 1;
  if (nb == GONE)
    {
    g_acked += (g_gone == 0);
    g_gone += 1;
    }
  if ((nb % SOONER == 3) && (seen[nb] == 1) && (g_sent - nb < NEW))
    soon[nb] = 1, g_soon += 1;
  if (nb == LATE)
    {
    late = late ? late : usec() + LATE_US;
    if (usec() < late)
      refuse(nh);
    else
      g_late += 1, g_acked += 1;
    }
  else if ((nb == GONE) || (soon[nb] && (seen[nb] == 1)))
    refuse(nh);
  else
    {
    g_wrong += (seen[nb] != 1 + soon[nb]) ||
               (!(AU32(a[HWSIM_ATTR_FLAGS]) & HWSIM_TX_STAT_ACK));
    g_acked += 1;
    }
}

/* what the agent gives the radio: the statuses, the frames of the host */
static void radio_reads(void)
{
  static char rx[GENL_RX_LEN];
  struct nlattr *a[HWSIM_ATTR_MAX_USED + 1];
  struct nlmsghdr *nh;
  int len = recv(g_nl[0], rx, sizeof(rx), MSG_DONTWAIT);
  for (nh = (struct nlmsghdr *) rx; NLMSG_OK(nh, len);
       nh = NLMSG_NEXT(nh, len))
    {
    genl_attrs(nh, a, HWSIM_ATTR_MAX_USED);
    if (((struct genlmsghdr *) NLMSG_DATA(nh))->cmd == HWSIM_CMD_FRAME)
      g_wrong += memcmp((uint8_t *) ADATA(a[HWSIM_ATTR_FRAME]) + 24,
                        &g_given, 4) ? 1 : 0, g_given += 1;
    else
      status_read(nh, a);
    }
}

/* one write of the agent on its port */
static void host_reads(void)
{
  static char rx[2 * MAX_A2D_LEN];
  static int have;
  char *pay;
  int off = 0, head = sock_header_get_size(), llid, base, cid, type, val, plen;
  int len = recv(g_port[0], rx + have, MAX_A2D_LEN, MSG_DONTWAIT);
  if (len <= 0)
    return;
  g_writes += 1;
  have += len;
  while ((have - off >= head) &&
         (!sock_header_get_info(rx + off, &llid, &base, &cid, &type, &val,
                                &plen, &pay)) && (have - off >= head + plen))
    {
    if ((type == header_type_wifi_ctrl) && (val == header_val_wifi_off))
      g_none += 1;
    if (type == header_type_wifi_frame)
      g_wrong += memcmp(pay + KVMWIFI_FRAME_HEAD + 24, &g_to_host, 4) ? 1 : 0,
      g_to_host += 1;
    off += head + plen;
    }
  memmove(rx, rx + off, have - off);
  have -= off;
}

static void host_says(int type, int val, char *txt, int len)
{
  char buf[MAX_ASCII_LEN], *pay;
  sock_header_set_info(buf, 0, 0, 0, type, val, len, &pay);
  memcpy(pay, txt, len);
  if (send(g_port[0], buf, len + sock_header_get_size(), 0) < 0)
    g_wrong += 1;
}

/* nb frames for the guest, by pieces of a page as a virtio port gives them */
static void host_sends(int nb)
{
  static uint32_t seq;
  static char b[64 * (FRAME_LEN + 64)];
  char *pay;
  int i, len = 0;
  for (i = 0; i < nb; i++)
    {
    sock_header_set_info(b + len, 0, 0, 0, header_type_wifi_frame,
                         header_val_none, FRAME_LEN + KVMWIFI_FRAME_HEAD,
                         &pay);
    memset(pay, 0, KVMWIFI_FRAME_HEAD);
    memcpy(pay + KVMWIFI_FRAME_HEAD, frame_of(seq++), FRAME_LEN);
    len = pay + KVMWIFI_FRAME_HEAD + FRAME_LEN - b;
    }
  for (i = 0; i < len; i += 4096)
    if (send(g_port[0], b + i, (len - i < 4096) ? len - i : 4096, 0) < 0)
      g_wrong += 1;
}

/* until all is back, ANSWER_MS at most */
static void settle(uint32_t given)
{
  struct pollfd p[2] = { { g_nl[0], POLLIN, 0 }, { g_port[0], POLLIN, 0 } };
  uint64_t end = usec() + 1000 * ANSWER_MS;
  while (((g_acked != g_sent) || (g_to_host != g_sent) ||
          (g_given != given)) && (usec() < end) && (poll(p, 2, 1000) >= 0))
    {
    radio_reads();
    host_reads();
    }
}

int main(void)
{
  static char req[] = "kvmwifi_on nb=1 mac=02:00:00:00:00:01";
  static char peers[] = { 0, 0, 2, 0, 0, 0, 0, 2, (char) 255 };
  uint64_t next, t0;
  uint32_t writes;
  int i, k;
  pid_t pid;
  if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, g_nl) ||
      socketpair(AF_UNIX, SOCK_SEQPACKET, 0, g_port))
    return 1;
  pid = fork();
  if (pid == 0)
    {
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    agent_init();
    agent_run(g_port[1]);
    }
  /* what came before its loop is purged */
  usleep(200000);
  host_says(header_type_wifi_ctrl, header_val_wifi_on, req, sizeof(req));
  host_says(header_type_wifi_ctrl, header_val_wifi_peers, peers,
            sizeof(peers));
  t0 = usec();
  for (i = 0; i < PINGS; i++)
    {
    host_sends(1);
    while ((g_given <= (uint32_t) i) && (usec() - t0 < 1000 * ANSWER_MS))
      radio_reads();
    radio_sends();
    settle(i + 1);
    /* lost: the others are judged all the same */
    if ((i == LATE) && (!g_late))
      g_late = 100, g_acked += 1;
    }
  t0 = usec() - t0;
  /* one way out, a frame each 20 us while WINDOW have no status */
  writes = g_writes;
  next = usec();
  for (i = 0; i < FLOW; i++, next += 20)
    {
    radio_sends();
    do
      {
      radio_reads();
      host_reads();
      } while ((usec() < next) || ((g_sent - g_acked >= WINDOW) &&
                                   (usec() < next + 1000 * ANSWER_MS)));
    }
  settle(PINGS);
  writes = g_writes - writes;
  for (k = 0; k < FLOW / 64; k++)
    {
    host_sends(64);
    settle(PINGS + 64 * (k + 1));
    }
  kill(pid, SIGKILL);
  if (g_wrong || (g_acked != g_sent) || (g_to_host != g_sent) ||
      (g_given != PINGS + 64 * (FLOW / 64)) || (writes > FLOW / 2) ||
      (g_none != 1) || (g_late != 1) || (!g_gone) || (g_gone > LEFT_AFTER) ||
      (g_soon < PINGS / SOONER))
    {
    printf("agent_check: FAILED, one status late came %u times, 1 wanted "
           "and 100 for never; %u frames of the radio, %u to the host by "
           "%u writes, %u statuses; %u given; %d out of order; a status "
           "refused always came %u times\n", g_late, g_sent, g_to_host, writes,
           g_acked, g_given, g_wrong, g_gone);
    return 1;
    }
  printf("agent_check: %d pings of %d us, %d frames one way by %u writes, %u "
         "in, all in order, %u statuses refused once, one for 40 ms, one "
         "always left after %u\n", PINGS, (int) (t0 / PINGS), FLOW, writes,
         g_given, g_soon, g_gone);
  return 0;
}

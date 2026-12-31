/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The air of a net: its kvm reach it through doorways on the seqpacket
   <root>/a2b/b<air>, one connection a kvm, the controller of a kvm kept
   by its name with its place; its settings, its show and its capture on
   its control link to the server; asleep until the next event of the air. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <math.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "map_move.h"
#include "bt_link.h"
#include "bt.h"

#define BT_RX_BATCH 64

typedef struct t_kvm
{
  char name[MAX_NAME_LEN];
  int llid;
  int up;
} t_kvm;

static t_kvm g_kvm[BT_MAX_CTRL];
static int g_listen_llid;
static uint64_t g_t0_us;
static long long g_tick_abs;
static int g_tick_ref;
static double g_tick_due;

static double now_ms(void);
static void air_run(void);

char *get_item_kind(void)
{
  return "bt";
}

/* a controller c by the name of its kvm, who c + 1; the air 0 */
void who_word(int who, char *w, int len)
{
  if ((who >= 1) && (who <= BT_MAX_CTRL) && g_kvm[who - 1].name[0])
    snprintf(w, len, " %s", g_kvm[who - 1].name);
  else if (who >= 1)
    snprintf(w, len, " controller%d", who);
  else
    w[0] = 0;
}

static int kvm_of_llid(int llid)
{
  int c;
  for (c = 0; c < BT_MAX_CTRL; c++)
    if (g_kvm[c].llid == llid)
      return c;
  return -1;
}

/* the public address of a kvm, 02:cb and 4 bytes of its name, fnv-1a,
   one of the air's taken the next */
static void addr_of(int c, char *name)
{
  uint8_t *a = g_bt.c[c].addr;
  uint32_t h = 2166136261u;
  int i, taken;
  for (i = 0; name[i]; i++)
    h = (h ^ (uint8_t) name[i]) * 16777619u;
  do
    {
    a[0] = h & 0xff;
    a[1] = (h >> 8) & 0xff;
    a[2] = (h >> 16) & 0xff;
    a[3] = (h >> 24) & 0xff;
    a[4] = 0xcb;
    a[5] = 0x02;
    for (taken = 0, i = 0; i < BT_MAX_CTRL; i++)
      if ((i != c) && g_kvm[i].name[0] && !memcmp(g_bt.c[i].addr, a, 6))
        taken = 1;
    h += 1;
    } while (taken);
}

/* the slot of a kvm, kept with its address and its place once made, for
   another when none is left and it is off the air: -1 the air full */
static int kvm_slot(char *name)
{
  int c, k;
  for (c = 0; c < BT_MAX_CTRL; c++)
    if (!strcmp(g_kvm[c].name, name))
      return c;
  for (k = 0; k < 2 * BT_MAX_CTRL; k++)
    {
    c = k % BT_MAX_CTRL;
    if ((!g_kvm[c].name[0]) || ((k >= BT_MAX_CTRL) && (!g_kvm[c].llid)))
      {
      memset(g_kvm[c].name, 0, MAX_NAME_LEN);
      strncpy(g_kvm[c].name, name, MAX_NAME_LEN-1);
      g_bt.c[c].x = g_bt.c[c].y = 0;
      g_bt.c[c].tx_dbm = 0;
      addr_of(c, name);
      return c;
      }
    }
  return -1;
}

static void to_host(int c, uint8_t *h4, int len)
{
  uint8_t buf[BT_LINK_MAX];
  int fd;
  if ((c < 0) || (c >= BT_MAX_CTRL) || (!g_kvm[c].llid))
    return;
  if (len + 1 > BT_LINK_MAX)
    {
    warn_bound("an H4 packet too long for the link, dropped", c + 1);
    return;
    }
  fd = get_fd_with_llid(g_kvm[c].llid);
  buf[0] = BT_LINK_H4;
  memcpy(buf + 1, h4, len);
  if (send(fd, buf, len + 1, MSG_DONTWAIT | MSG_NOSIGNAL) < 0)
    {
    if ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == ENOBUFS))
      warn_bound("doorways is not taking packets, an H4 packet dropped", c + 1);
    else
      warn_bound("the link to doorways refused a packet", c + 1);
    }
}

/* the server told each kvm whose kernel drives its controller, from its
   first packet, and each that left: cnf <kvm> bt= answered on it */
static void kvm_up(int c, int up)
{
  char msg[MAX_PATH_LEN];
  if (g_kvm[c].up == up)
    return;
  g_kvm[c].up = up;
  if (!msg_exist_channel(ctrl_link_llid()))
    return;
  snprintf(msg, MAX_PATH_LEN-1, "bt_kvm_%s %s %s", up ? "up" : "down",
           get_item_name(), g_kvm[c].name);
  rpct_send_sigdiag_msg(ctrl_link_llid(), type_hop_a2b, msg);
}

/* a kvm gone from the air: its controller down, its place kept */
static void kvm_leave(int c)
{
  kvm_up(c, 0);
  if (g_kvm[c].llid && msg_exist_channel(g_kvm[c].llid))
    msg_delete_channel(g_kvm[c].llid);
  g_kvm[c].llid = 0;
  g_bt.c[c].on = 0;
  hci_reset(c);
}

static void link_lost(int llid)
{
  int c = kvm_of_llid(llid);
  if (c >= 0)
    {
    KTRC("%s %s: %s left the air", get_item_kind(), get_item_name(), g_kvm[c].name);
    kvm_leave(c);
    }
  else if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

static void link_err(int llid, int err, int from)
{
  g_bt.now_ms = now_ms();
  link_lost(llid);
  air_run();
}

/* the first message: the kvm of the connection, its controller reset */
static void kvm_join(int llid, uint8_t *pay, int len)
{
  char name[MAX_NAME_LEN];
  int c, old;
  memset(name, 0, MAX_NAME_LEN);
  memcpy(name, pay, (len < MAX_NAME_LEN) ? len : MAX_NAME_LEN - 1);
  if (!name_is_sane(name))
    {
    KERR("WARNING %s %s: a join of a bad name, the connection closed",
         get_item_kind(), get_item_name());
    msg_delete_channel(llid);
    return;
    }
  c = kvm_slot(name);
  if (c < 0)
    {
    KERR("WARNING %s %s: %s refused, %d controllers at most",
         get_item_kind(), get_item_name(), name, BT_MAX_CTRL);
    msg_delete_channel(llid);
    return;
    }
  old = g_kvm[c].llid;
  if (old)
    {
    KERR("WARNING %s %s: %s joins again, its old connection closed",
         get_item_kind(), get_item_name(), name);
    g_kvm[c].llid = 0;
    if (msg_exist_channel(old))
      msg_delete_channel(old);
    }
  kvm_up(c, 0);
  hci_reset(c);
  g_kvm[c].llid = llid;
  g_bt.c[c].on = 1;
  KTRC("%s %s: %s joins as controller %d", get_item_kind(), get_item_name(), name,
       c + 1);
}

static int link_rx(int llid, int fd)
{
  static uint8_t buf[BT_LINK_MAX + 1];
  int i, len, c;
  g_bt.now_ms = now_ms();
  for (i = 0; i < BT_RX_BATCH; i++)
    {
    len = recv(fd, buf, sizeof(buf), MSG_DONTWAIT);
    if ((len < 0) && ((errno == EAGAIN) || (errno == EINTR)))
      break;
    if (len <= 0)
      {
      link_lost(llid);
      break;
      }
    c = kvm_of_llid(llid);
    if (len > BT_LINK_MAX)
      warn_bound("a message too long on the link, dropped", c + 1);
    else if ((buf[0] == BT_LINK_JOIN) && (c < 0))
      {
      kvm_join(llid, buf + 1, len - 1);
      if (kvm_of_llid(llid) < 0)
        break;
      }
    else if ((buf[0] == BT_LINK_H4) && (c >= 0))
      {
      kvm_up(c, 1);
      hci_rx(c, buf + 1, len - 1);
      }
    else
      {
      KERR("WARNING %s %s: a message of type %d before its join, or joined "
           "twice, the connection closed", get_item_kind(), get_item_name(),
           buf[0]);
      link_lost(llid);
      break;
      }
    }
  air_run();
  return i;
}

static int listen_rx(int llid, int fd)
{
  int nfd, nllid;
  while ((nfd = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0)
    {
    nllid = msg_watch_fd(nfd, link_rx, link_err, "btlink");
    if (nllid <= 0)
      {
      KERR("ERROR %s %s: a connection of doorways cannot be watched",
           get_item_kind(), get_item_name());
      close(nfd);
      }
    }
  if ((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR))
    KERR("WARNING %s %s: accept: %s", get_item_kind(), get_item_name(),
         strerror(errno));
  return 1;
}

static void listen_err(int llid, int err, int from)
{
  KERR("ERROR %s %s: its socket for doorways failed, stopping",
       get_item_kind(), get_item_name());
  ctrl_link_stop();
}

static void listen_open(char *path)
{
  struct sockaddr_un addr;
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  if (strlen(path) >= sizeof(addr.sun_path))
    KOUT("ERROR %s %s: %s too long for a socket", get_item_kind(), get_item_name(),
         path);
  strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
  if ((fd < 0) || bind(fd, (struct sockaddr *) &addr, sizeof(addr)) ||
      listen(fd, BT_MAX_CTRL))
    KOUT("ERROR %s %s: socket %s: %s", get_item_kind(), get_item_name(), path,
         strerror(errno));
  g_listen_llid = msg_watch_fd(fd, listen_rx, listen_err, "btlisten");
  if (g_listen_llid <= 0)
    KOUT("ERROR %s %s: its socket cannot be watched", get_item_kind(), get_item_name());
}

static double now_ms(void)
{
  return (double) (cloonix_get_usec() - g_t0_us) / 1000.0;
}

static void timeout_tick(void *data)
{
  g_tick_abs = 0;
  g_tick_ref = 0;
  air_run();
}

/* the air at now, then its timer at its next event */
static void air_run(void)
{
  double due;
  bt_tick(now_ms());
  sky_flush();
  due = bt_due();
  if (g_tick_abs && (due == g_tick_due))
    return;
  if (g_tick_abs)
    clownix_timeout_del(g_tick_abs, g_tick_ref, __FILE__, __LINE__);
  g_tick_abs = 0;
  g_tick_ref = 0;
  if (due < 0)
    return;
  g_tick_due = due;
  due = ceil(due - now_ms());
  clownix_timeout_add((due > 1) ? (int) due : 1, timeout_tick, NULL,
                      &g_tick_abs, &g_tick_ref);
}

static int num(char *v, double lo, double hi, double *d)
{
  char *end;
  *d = strtod(v, &end);
  return (end != v) && (!*end) && isfinite(*d) && (*d >= lo) && (*d <= hi);
}

/* <kvm> x=<m> y=<m> tx=<dBm>, env=<env>: 0, else -1 and why */
static int bt_cnf(char *cmd, char *why, int len)
{
  char kvm[MAX_NAME_LEN], key[16], val[32];
  double d[3];
  int c, n = 0, k, set[3] = { 0, 0, 0 };
  char *p = cmd;
  if ((sscanf(cmd, "env=%31s%n", val, &n) == 1) && (!cmd[n]))
    {
    if ((k = radio_env_of(val)) < 0)
      return ko(why, len, "env=%s: indoor, open or free", val);
    g_bt.env = k;
    return 0;
    }
  if ((sscanf(cmd, "%63s%n", kvm, &n) != 1) || (!name_is_sane(kvm)) ||
      strchr(kvm, '='))
    return ko(why, len, "%s: <kvm> x=<m> y=<m> tx=<dBm>, or env=<env>", cmd);
  for (p = cmd + n; sscanf(p, " %15[^=]=%31s%n", key, val, &n) == 2; p += n)
    {
    k = !strcmp(key, "x") ? 0 : (!strcmp(key, "y") ? 1 :
                                 (!strcmp(key, "tx") ? 2 : -1));
    if ((k < 0) || (!num(val, (k < 2) ? -100000 : -20, (k < 2) ? 100000 : 20,
                         &(d[k]))))
      return ko(why, len, "%s=%s: x and y in m -100000..100000, tx in dBm "
                "-20..20", key, val);
    set[k] = 1;
    }
  while (*p == ' ')
    p++;
  if (*p || !(set[0] || set[1] || set[2]))
    return ko(why, len, "%s: <kvm> x=<m> y=<m> tx=<dBm>", cmd);
  if ((c = kvm_slot(kvm)) < 0)
    return ko(why, len, "%s: %d controllers at most", kvm, BT_MAX_CTRL);
  if (set[0])
    g_bt.c[c].x = d[0];
  if (set[1])
    g_bt.c[c].y = d[1];
  if (set[2])
    g_bt.c[c].tx_dbm = (int) lround(d[2]);
  return 0;
}

static int show(char *out, int len)
{
  t_ctrl *ct;
  t_link *l;
  int c, i, n = 0, nb = 0;
  for (c = 0; c < BT_MAX_CTRL; c++)
    nb += (g_kvm[c].llid != 0);
  n += snprintf(out + n, len - n, "bt %s: %d kvm on the air, env %s, "
                "capture %s", get_item_name(), nb, radio_env_name(g_bt.env),
                sky_is_on() ? "on" : "off");
  for (c = 0; (c < BT_MAX_CTRL) && (n < len); c++)
    {
    ct = &(g_bt.c[c]);
    if (!g_kvm[c].name[0])
      continue;
    n += snprintf(out + n, len - n, "\n  %s %02x:%02x:%02x:%02x:%02x:%02x "
                  "%s x=%.1f y=%.1f tx=%d adv=%s scan=%s, adv %lu, "
                  "reports %lu, pdus %lu, lost %lu, acl in %lu out "
                  "%lu", g_kvm[c].name, ct->addr[5], ct->addr[4], ct->addr[3],
                  ct->addr[2], ct->addr[1], ct->addr[0],
                  g_kvm[c].llid ? "on" : "off", ct->x, ct->y, ct->tx_dbm,
                  ct->adv_on ? "on" : "off", ct->scan_on ? "on" : "off",
                  ct->adv_sent, ct->reports, ct->pdus_sent, ct->pdus_lost,
                  ct->acl_rx, ct->acl_tx);
    }
  for (i = 0; (i < BT_MAX_LINK) && (n < len); i++)
    {
    l = &(g_bt.l[i]);
    if (l->used)
      n += snprintf(out + n, len - n, "\n  link %s to %s: interval %.2f "
                    "ms, latency %d, timeout %d ms, rssi %.1f dBm, %s",
                    g_kvm[l->c[0]].name, g_kvm[l->c[1]].name,
                    l->interval * 1.25, l->latency, l->timeout * 10,
                    bt_rssi(l->c[0], l->c[1]),
                    l->enc_ok ? "encrypted" : "in clear");
    }
  return n;
}

static uint32_t linktype(void)
{
  return 256;
}

static uint64_t now(void)
{
  return (uint64_t) llround(g_bt.now_ms * 1000.0);
}

const t_radio_item g_radio_item = { "bt", IO_MAX_BUF_LEN, linktype, now,
                                    bt_cnf, show, NULL, NULL, NULL, NULL,
                                    listen_open };

/* cloonix-bt-air <net> <root> <air> */
int bt_run(char **argv)
{
  item_open(argv + 1, 0);
  g_t0_us = cloonix_get_usec();
  bt_init(BT_MAX_CTRL, to_host);
  item_serve(item_path(BT_LINK_SOCK));
  return 0;
}

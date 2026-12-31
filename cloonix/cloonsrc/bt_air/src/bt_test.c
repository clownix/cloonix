/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-bt-air-selftest [capture]: three controllers driven as the kernel of a
   guest drives them, their HCI init of an LE-only controller as
   hci_sync.c of Linux gives it, advertising and scanning, the connection,
   acl data both ways, the control procedures, encryption, the
   disconnection, the supervision timeout, the accept list, a connection given
   up, the capture read back, the bounds. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "bt.h"
#include "../../sat/src/radio_check.h"

#define BOX 512

typedef struct t_rx
{
  uint8_t d[BT_H4_MAX + 1];
  int len;
  int used;
} t_rx;

static t_rx g_box[BT_MAX_CTRL][BOX];
static int g_nb[BT_MAX_CTRL];
static double g_t;

static void rx_host(int c, uint8_t *h4, int len)
{
  if (g_nb[c] == BOX)
    {
    memmove(g_box[c], g_box[c] + BOX / 2, (BOX / 2) * sizeof(t_rx));
    g_nb[c] = BOX / 2;
    }
  memcpy(g_box[c][g_nb[c]].d, h4, len);
  g_box[c][g_nb[c]].len = len;
  g_box[c][g_nb[c]].used = 0;
  g_nb[c] += 1;
}

static void run(int ms)
{
  int i;
  for (i = 0; i < ms; i++)
    {
    g_t += 1.0;
    bt_tick(g_t);
    }
}

/* the first event not taken of c, code and LE subevent (0 any), taken */
static uint8_t *take(int c, int code, int sub)
{
  int i;
  t_rx *r;
  for (i = 0; i < g_nb[c]; i++)
    {
    r = &(g_box[c][i]);
    if (r->used || (r->d[0] != h4_evt) || (r->d[1] != code))
      continue;
    if (sub && ((code != 0x3e) || (r->d[3] != sub)))
      continue;
    r->used = 1;
    return r->d + 3;
    }
  return NULL;
}

/* an event awaited up to ms, its parameters */
static uint8_t *await(int c, int code, int sub, int ms)
{
  uint8_t *p;
  int i;
  for (i = 0; i <= ms; i++)
    {
    if ((p = take(c, code, sub)) != NULL)
      return p;
    run(1);
    }
  return NULL;
}

static void clear(int c)
{
  g_nb[c] = 0;
}

/* a command, its Command Complete return parameters, NULL a status not 0 */
static uint8_t *cmd(int c, uint16_t op, uint8_t *p, int plen)
{
  uint8_t h4[4 + 255];
  uint8_t *r;
  int i;
  h4[0] = h4_cmd;
  put16(h4 + 1, op);
  h4[3] = (uint8_t) plen;
  memcpy(h4 + 4, p, plen);
  hci_rx(c, h4, plen + 4);
  for (i = g_nb[c] - 1; i >= 0; i--)
    {
    r = g_box[c][i].d;
    if (g_box[c][i].used || (r[0] != h4_evt))
      continue;
    if ((r[1] == 0x0e) && (get16(r + 4) == op))
      {
      g_box[c][i].used = 1;
      return r + 6;
      }
    if ((r[1] == 0x0f) && (get16(r + 5) == op))
      {
      g_box[c][i].used = 1;
      return r[3] ? NULL : r + 3;
      }
    }
  return NULL;
}

static int ok(uint8_t *r)
{
  return r && (r[0] == 0);
}

static void acl(int c, uint16_t handle, int pb, uint8_t *d, int len)
{
  uint8_t h4[5 + BT_ACL_MTU + 4];
  h4[0] = h4_acl;
  put16(h4 + 1, handle | (pb << 12));
  put16(h4 + 3, len);
  memcpy(h4 + 5, d, len);
  hci_rx(c, h4, len + 5);
}

/* the acl packets c got not taken, in order */
static int acls(int c, uint8_t out[][BT_ACL_MTU + 4], int max)
{
  int i, n = 0;
  for (i = 0; (i < g_nb[c]) && (n < max); i++)
    if (!g_box[c][i].used && (g_box[c][i].d[0] == h4_acl))
      {
      memcpy(out[n++], g_box[c][i].d + 1, g_box[c][i].len - 1);
      g_box[c][i].used = 1;
      }
  return n;
}

static int completed(int c, uint16_t handle)
{
  uint8_t *p;
  int n = 0;
  while ((p = take(c, 0x13, 0)) != NULL)
    if (get16(p + 1) == handle)
      n += get16(p + 3);
  return n;
}

/* the init of an LE-only controller by the kernel, hci_init_sync */
static void init_ctrl(int c)
{
  uint8_t p[16], *r;
  g_bt.c[c].on = 1;
  CHECK(ok(cmd(c, 0x0c03, p, 0)), "reset of %d", c);
  r = cmd(c, 0x1003, p, 0);
  CHECK(ok(r) && (r[5] == 0x60), "lmp features of %d: LE, no BR/EDR", c);
  r = cmd(c, 0x1001, p, 0);
  CHECK(ok(r) && (r[1] == 9) && (get16(r + 5) == 1521), "version");
  r = cmd(c, 0x1009, p, 0);
  CHECK(ok(r) && !memcmp(r + 1, g_bt.c[c].addr, 6), "bd_addr");
  r = cmd(c, 0x1002, p, 0);
  CHECK(ok(r) && (r[1 + 26] & 0x10) && (r[1 + 25] & 0x01) &&
        !(r[1 + 27] & 0x40) && !(r[1 + 28] & 0x10), "the commands: LE "
        "Create Connection, LE Set Event Mask, no LE Encrypt, no test mode");
  r = cmd(c, 0x2003, p, 0);
  CHECK(ok(r) && (r[1] == 0x0b), "le features");
  r = cmd(c, 0x2002, p, 0);
  CHECK(ok(r) && (get16(r + 1) == BT_ACL_MTU) && (r[3] == BT_ACL_PKTS),
        "le buffer size");
  r = cmd(c, 0x201c, p, 0);
  CHECK(ok(r) && (r[1] == 0xff), "le states");
  memset(p, 0xff, 8);
  CHECK(ok(cmd(c, 0x0c01, p, 8)), "event mask");
  memset(p, 0, 8);
  p[0] = 0xff;
  p[1] = 0x01;
  CHECK(ok(cmd(c, 0x2001, p, 8)), "le event mask");
  r = cmd(c, 0x2007, p, 0);
  CHECK(ok(r) && ((int8_t) r[1] == g_bt.c[c].tx_dbm), "adv tx power");
  r = cmd(c, 0x200f, p, 0);
  CHECK(ok(r) && (r[1] == BT_AL_MAX), "accept list size");
  CHECK(ok(cmd(c, 0x2010, p, 0)), "accept list cleared");
  r = cmd(c, 0x202a, p, 0);
  CHECK(ok(r) && r[1], "resolving list size");
  CHECK(ok(cmd(c, 0x2029, p, 0)), "resolving list cleared");
  put16(p, 900);
  CHECK(ok(cmd(c, 0x202e, p, 2)), "rpa timeout");
  r = cmd(c, 0x2023, p, 0);
  CHECK(ok(r) && (get16(r + 1) == BT_ACL_MTU), "default data length");
  r = cmd(c, 0x202f, p, 0);
  CHECK(ok(r) && (get16(r + 5) == BT_ACL_MTU), "max data length");
  r = cmd(c, 0x0c6c, p, 0);
  CHECK(ok(r) && (r[1] == 1), "le host supported");
}

static void ts_init(void)
{
  uint8_t p[4], *r;
  int c;
  for (c = 0; c < 3; c++)
    init_ctrl(c);
  r = cmd(0, 0x0c45, p, 0);
  CHECK(r && (r[0] == bt_unknown_cmd), "an unknown command, its status");
  CHECK(warn_taken("a command not known") == 1, "its warning");
}

static const uint8_t g_name_ad[] = { 2, 0x01, 0x06, 12, 0x09, 'c', 'l', 'o',
                                     'o', 'n', 'i', 'x', ' ', 'b', 't', '1' };

static void adv_on(int c, int type)
{
  uint8_t p[32];
  memset(p, 0, 15);
  put16(p, 0x00a0);
  put16(p + 2, 0x00a0);
  p[4] = (uint8_t) type;
  p[13] = 0x07;
  CHECK(ok(cmd(c, 0x2006, p, 15)), "adv parameters");
  memset(p, 0, 32);
  p[0] = sizeof(g_name_ad);
  memcpy(p + 1, g_name_ad, sizeof(g_name_ad));
  CHECK(ok(cmd(c, 0x2008, p, 32)), "adv data");
  memset(p, 0, 32);
  p[0] = 4;
  p[1] = 3;
  p[2] = 0x03;
  p[3] = 0x0d;
  p[4] = 0x18;
  CHECK(ok(cmd(c, 0x2009, p, 32)), "scan response: the heart rate service");
  p[0] = 1;
  CHECK(ok(cmd(c, 0x200a, p, 1)), "adv enable");
}

static void scan(int c, int active, int on)
{
  uint8_t p[7];
  if (on)
    {
    p[0] = (uint8_t) active;
    put16(p + 1, 0x0060);
    put16(p + 3, 0x0030);
    p[5] = 0;
    p[6] = 0;
    CHECK(ok(cmd(c, 0x200b, p, 7)), "scan parameters");
    }
  p[0] = (uint8_t) on;
  p[1] = 1;
  CHECK(ok(cmd(c, 0x200c, p, 2)), "scan enable %d", on);
}

static void ts_adv(void)
{
  uint8_t *r;
  double rssi = bt_rssi(0, 1);
  int n = 0;
  g_bt.c[2].x = 100.0;
  adv_on(0, 0);
  scan(1, 0, 1);
  scan(2, 0, 1);
  run(3000);
  while ((r = take(1, 0x3e, 0x02)) != NULL)
    {
    n += 1;
    CHECK((r[1] == 1) && (r[2] == 0) && (r[3] == 0) &&
          !memcmp(r + 4, g_bt.c[0].addr, 6) &&
          (r[10] == sizeof(g_name_ad)) &&
          !memcmp(r + 11, g_name_ad, sizeof(g_name_ad)) &&
          (fabs((int8_t) r[11 + sizeof(g_name_ad)] - rssi) <= 1.0),
          "the report of bt1 at 5 m, its name, its rssi %.1f", rssi);
    }
  CHECK(n == 1, "one report under the filter of duplicates, %d", n);
  CHECK(!take(2, 0x3e, 0x02), "nothing heard at 100 m, rssi %.1f",
        bt_rssi(0, 2));
  scan(1, 0, 0);
  scan(2, 0, 0);
  scan(1, 1, 1);
  r = await(1, 0x3e, 0x02, 3000);
  CHECK(r && (r[2] == 0), "an active scan, the advertisement");
  r = await(1, 0x3e, 0x02, 3000);
  CHECK(r && (r[2] == 4) && (r[10] == 4) && (r[13] == 0x0d),
        "then its scan response, the service 0x180d");
  scan(1, 1, 0);
  clear(1);
  clear(2);
}

static uint16_t g_h0, g_h1;

/* c1 connects to c0, advertising: both handles */
static int connect01(int timeout)
{
  uint8_t p[25], *r;
  put16(p, 0x0060);
  put16(p + 2, 0x0030);
  p[4] = 0;
  p[5] = 0;
  memcpy(p + 6, g_bt.c[0].addr, 6);
  p[12] = 0;
  put16(p + 13, 24);
  put16(p + 15, 40);
  put16(p + 17, 0);
  put16(p + 19, timeout);
  put16(p + 21, 0);
  put16(p + 23, 0);
  CHECK(cmd(1, 0x200d, p, 25) != NULL, "create connection");
  r = await(1, 0x3e, 0x01, 3000);
  CHECK(r && (r[1] == 0) && (r[4] == 0) && !memcmp(r + 6, g_bt.c[0].addr, 6)
        && (get16(r + 12) == 24) && (get16(r + 16) == timeout),
        "the central: its connection complete");
  if (!r)
    return -1;
  g_h1 = (uint16_t) get16(r + 2);
  r = await(0, 0x3e, 0x01, 10);
  CHECK(r && (r[1] == 0) && (r[4] == 1) && !memcmp(r + 6, g_bt.c[1].addr, 6),
        "the peripheral: its connection complete");
  if (!r)
    return -1;
  g_h0 = (uint16_t) get16(r + 2);
  CHECK(!g_bt.c[0].adv_on, "advertising stopped by the connection");
  return 0;
}

static void ts_acl(void)
{
  uint8_t d[3][BT_ACL_MTU], got[8][BT_ACL_MTU + 4];
  int i, n;
  for (i = 0; i < 3; i++)
    memset(d[i], 0x10 + i, BT_ACL_MTU);
  put16(d[0], 50);
  put16(d[0] + 2, 0x0004);
  acl(1, g_h1, 0, d[0], BT_ACL_MTU);
  acl(1, g_h1, 1, d[1], BT_ACL_MTU);
  acl(1, g_h1, 1, d[2], 4);
  run(200);
  n = acls(0, got, 8);
  CHECK((n == 3) && ((get16(got[0]) >> 12) == 2) &&
        ((get16(got[1]) >> 12) == 1) && ((get16(got[0]) & 0xfff) == g_h0) &&
        (get16(got[2] + 2) == 4) && !memcmp(got[0] + 4, d[0], BT_ACL_MTU) &&
        !memcmp(got[1] + 4, d[1], BT_ACL_MTU) && !memcmp(got[2] + 4, d[2], 4),
        "an l2cap packet of 50 bytes in three acl packets, %d", n);
  CHECK(completed(1, g_h1) == 3, "their completion");
  acl(0, g_h0, 2, d[2], 10);
  run(100);
  n = acls(1, got, 8);
  CHECK((n == 1) && !memcmp(got[0] + 4, d[2], 10) &&
        (completed(0, g_h0) == 1), "back to the central");
}

static void ts_procedures(void)
{
  uint8_t p[14], *r;
  put16(p, g_h1);
  CHECK(cmd(1, 0x041d, p, 2) != NULL, "read remote version");
  r = await(1, 0x0c, 0, 300);
  CHECK(r && (r[0] == 0) && (get16(r + 1) == g_h1) && (r[3] == 9) &&
        (get16(r + 4) == 1521), "its complete event");
  CHECK(cmd(1, 0x041d, p, 2) && take(1, 0x0c, 0), "asked again: told at once");
  CHECK(cmd(1, 0x2016, p, 2) != NULL, "le read remote features");
  r = await(1, 0x3e, 0x04, 300);
  CHECK(r && (r[1] == 0) && (r[4] == 0x0b), "its complete event");
  put16(p + 2, 40);
  put16(p + 4, 40);
  put16(p + 6, 0);
  put16(p + 8, 300);
  put16(p + 10, 0);
  put16(p + 12, 0);
  CHECK(cmd(1, 0x2013, p, 14) != NULL, "connection update");
  r = await(1, 0x3e, 0x03, 1000);
  CHECK(r && (r[1] == 0) && (get16(r + 4) == 40) && (get16(r + 8) == 300),
        "the update at its instant, the central");
  r = await(0, 0x3e, 0x03, 10);
  CHECK(r && (get16(r + 4) == 40), "the peripheral");
  put16(p, g_h0);
  CHECK(!cmd(0, 0x2013, p, 14), "an update asked by the peripheral refused");
}

static void ts_encrypt(uint8_t k0, uint8_t k1, int neg)
{
  uint8_t p[28], *r;
  put16(p, g_h1);
  memset(p + 2, 0x33, 8);
  put16(p + 10, 0x1234);
  memset(p + 12, k0, 16);
  CHECK(cmd(1, 0x2019, p, 28) != NULL, "start encryption");
  r = await(0, 0x3e, 0x05, 500);
  CHECK(r && (get16(r + 1) == g_h0) && (r[3] == 0x33) &&
        (get16(r + 11) == 0x1234), "the ltk request of the peripheral");
  put16(p, g_h0);
  memset(p + 2, k1, 16);
  CHECK(ok(cmd(0, neg ? 0x201b : 0x201a, p, neg ? 2 : 18)), "its reply");
}

static void ts_encryption(void)
{
  uint8_t *r;
  ts_encrypt(0x42, 0x42, 1);
  r = await(1, 0x08, 0, 500);
  CHECK(r && (r[0] == bt_key_missing) && (r[3] == 0),
        "a negative reply: the encryption refused, key missing");
  ts_encrypt(0x42, 0x42, 0);
  r = await(1, 0x08, 0, 500);
  CHECK(r && (r[0] == 0) && (get16(r + 1) == g_h1) && (r[3] == 1),
        "the same ltk: encrypted, the central");
  r = await(0, 0x08, 0, 10);
  CHECK(r && (r[0] == 0) && (r[3] == 1), "the peripheral");
}

static void ts_disconnect(void)
{
  uint8_t p[3], *r;
  put16(p, g_h1);
  p[2] = bt_remote_user;
  CHECK(cmd(1, 0x0406, p, 3) != NULL, "disconnect");
  r = await(1, 0x05, 0, 500);
  CHECK(r && (r[0] == 0) && (get16(r + 1) == g_h1) && (r[3] == bt_local_host),
        "the central: terminated by the local host");
  r = await(0, 0x05, 0, 10);
  CHECK(r && (get16(r + 1) == g_h0) && (r[3] == bt_remote_user),
        "the peripheral: the reason of the central");
  CHECK(!cmd(1, 0x0406, p, 3), "a second disconnect: no such connection");
}

static void ts_mic(void)
{
  uint8_t *r;
  adv_on(0, 0);
  if (connect01(200))
    return;
  ts_encrypt(0x42, 0x43, 0);
  r = await(1, 0x05, 0, 500);
  CHECK(r && (r[3] == bt_mic_failure), "two ltks: the link lost, mic");
  r = await(0, 0x05, 0, 10);
  CHECK(r && (r[3] == bt_mic_failure), "both ends");
}

static void ts_timeout(void)
{
  uint8_t *r;
  adv_on(0, 0);
  if (connect01(200))
    return;
  run(500);
  CHECK(!take(1, 0x05, 0), "the link kept at 5 m");
  g_bt.c[0].x = 300.0;
  r = await(1, 0x05, 0, 2500);
  CHECK(r && (r[3] == bt_conn_timeout), "300 m away: lost after 2 s, the "
        "central");
  r = await(0, 0x05, 0, 500);
  CHECK(r && (r[3] == bt_conn_timeout), "the peripheral");
  g_bt.c[0].x = 0.0;
}

/* parameters of a host out of their range, a command cut short: refused,
   nothing of them kept; the handles in their 12 bits */
static void ts_refused(void)
{
  uint8_t p[25], *r;
  int imin = g_bt.c[1].adv_imin, win = g_bt.c[1].scan_win;
  memset(p, 0, 25);
  r = cmd(1, 0x200b, p, 7);
  CHECK(r && (r[0] == bt_invalid_params) && (g_bt.c[1].scan_win == win),
        "a scan of interval 0");
  r = cmd(1, 0x2006, p, 15);
  CHECK(r && (r[0] == bt_invalid_params) && (g_bt.c[1].adv_imin == imin),
        "an advertising of interval 0");
  CHECK(!cmd(1, 0x200d, p, 25), "a connection of interval 0");
  r = cmd(1, 0x200b, p, 3);
  CHECK(r && (r[0] == bt_invalid_params) &&
        (warn_taken("shorter than its parameters") == 1), "a command cut");
  p[0] = 31;
  r = cmd(1, 0x2008, p, 10);
  CHECK(r && (r[0] == bt_invalid_params), "31 bytes of adv data in 9");
  g_bt.c[1].next_handle = 0x0eff;
  adv_on(0, 0);
  if (connect01(200))
    return;
  CHECK((g_h1 == 0x0eff) && (g_bt.c[1].next_handle == 1), "the last handle, "
        "then 1");
  ts_disconnect();
}

static void ts_bounds(void)
{
  uint8_t d[BT_ACL_MTU + 1], h4[8];
  int i;
  memset(d, 0, BT_ACL_MTU);
  acl(1, 0x0777, 2, d, 10);
  CHECK(warn_taken("an acl packet for no connection") == 1, "an acl for no "
        "connection");
  h4[0] = h4_cmd;
  put16(h4 + 1, 0x0c03);
  h4[3] = 5;
  hci_rx(1, h4, 4);
  CHECK(warn_taken("a command of a length not its own") == 1, "a command "
        "shorter than its length");
  acl(1, g_h1, 2, d, BT_ACL_MTU + 1);
  CHECK(warn_taken("past its buffer") == 1, "an acl past the buffer");
  adv_on(0, 0);
  if (connect01(200))
    return;
  g_bt.c[0].x = 300.0;
  for (i = 0; i < BT_TXQ_MAX + 4; i++)
    acl(1, g_h1, 2, d, 10);
  CHECK(warn_taken("the queue of a link full") == 4, "the queue of a link "
        "bounded");
  run(3000);
  g_bt.c[0].x = 0.0;
  clear(0);
  clear(1);
}

/* the accept list of a scan; a connection given up; what no guest of the
   others asks */
static void ts_lists(void)
{
  uint8_t p[25], *r, was[8];
  adv_on(0, 0);
  memset(p, 0, 25);
  memcpy(p + 1, g_bt.c[2].addr, 6);
  CHECK(ok(cmd(1, 0x2011, p, 7)), "bt3 in the accept list");
  memcpy(p + 1, g_bt.c[0].addr, 6);
  CHECK(ok(cmd(1, 0x2011, p, 7)) && ok(cmd(1, 0x2011, p, 7)) &&
        (g_bt.c[1].nb_al == 2), "bt1 there once, given twice");
  memset(p, 0, 25);
  put16(p + 1, 0x0060);
  put16(p + 3, 0x0030);
  p[6] = 1;
  CHECK(ok(cmd(1, 0x200b, p, 7)), "a scan of the list alone");
  p[0] = 1;
  p[1] = 0;
  CHECK(ok(cmd(1, 0x200c, p, 2)) && await(1, 0x3e, 0x02, 3000), "bt1 heard");
  memset(p, 0, 25);
  memcpy(p + 1, g_bt.c[0].addr, 6);
  CHECK(ok(cmd(1, 0x2012, p, 7)) && ok(cmd(1, 0x2012, p, 7)) &&
        (g_bt.c[1].nb_al == 1) && !memcmp(g_bt.c[1].al[0] + 1,
        g_bt.c[2].addr, 6), "bt1 out of the list, bt3 left in it");
  clear(1);
  run(3000);
  CHECK(!take(1, 0x3e, 0x02), "bt1 not heard any more");
  scan(1, 0, 0);
  p[0] = 0;
  CHECK(ok(cmd(0, 0x200a, p, 1)), "the advertising off");
  put16(p, 0x0060);
  put16(p + 2, 0x0030);
  p[4] = p[5] = p[12] = 0;
  memcpy(p + 6, g_bt.c[0].addr, 6);
  put16(p + 13, 24);
  put16(p + 15, 40);
  put16(p + 17, 0);
  put16(p + 19, 200);
  CHECK(!ok(cmd(1, 0x200e, p, 0)), "no connection to give up");
  CHECK(cmd(1, 0x200d, p, 25) != NULL, "a connection to who is not there");
  CHECK(!cmd(1, 0x200d, p, 25), "a second one meanwhile");
  run(1000);
  CHECK(!take(1, 0x3e, 0x01), "still asked after 1 s");
  CHECK(ok(cmd(1, 0x200e, p, 0)), "it is given up");
  r = take(1, 0x3e, 0x01);
  CHECK(r && (r[1] == bt_unknown_conn), "its complete event says so");
  r = cmd(1, 0x2018, p, 0);
  CHECK(ok(r), "le rand");
  if (r)
    memcpy(was, r + 1, 8);
  r = cmd(1, 0x2018, p, 0);
  CHECK(ok(r) && memcmp(was, r + 1, 8), "another one then");
  r = cmd(1, 0x202b, p, 7);
  CHECK(r && (r[0] == bt_unknown_conn), "no resolvable address of a peer");
  r = cmd(1, 0x20f0, p, 0);
  CHECK(r && (r[0] == bt_unknown_cmd) &&
        (warn_taken("an LE command not known") == 1), "an LE command that is "
        "none");
}

/* the capture read back: its header, the CRC of each pdu of the
   advertising channels, the data pdus of both directions */
static void ts_capture(const char *path)
{
  FILE *f = fopen(path, "r");
  uint8_t h[24], r[16 + 300], *pdu;
  int n = 0, bad = 0, dir[4] = { 0, 0, 0, 0 }, len, plen, fl, dec = 0;
  int dec_adv = 0;
  uint32_t crc;
  CHECK(f && (fread(h, 1, 24, f) == 24) && (h[20] == 0) && (h[21] == 1),
        "a pcap of linktype 256");
  while (f && (fread(r, 1, 16, f) == 16))
    {
    len = r[8] | (r[9] << 8);
    if ((len < 17) || (len > 300) ||
        (fread(r + 16, 1, len, f) != (size_t) len))
      break;
    n += 1;
    fl = r[24] | (r[25] << 8);
    dir[(fl >> 7) & 3] += 1;
    if (fl & 0x0008)
      {
      dec += 1;
      dec_adv += (((fl >> 7) & 3) == 0);
      }
    pdu = r + 16 + 14;
    plen = len - 17;
    crc = pdu[plen] | (pdu[plen + 1] << 8) | (pdu[plen + 2] << 16);
    if ((r[26] == 0xd6) && (r[29] == 0x8e) &&
        (crc != ble_crc(0x555555, pdu, plen)))
      bad += 1;
    }
  if (f)
    fclose(f);
  CHECK((n > 100) && (dir[0] > 50) && (dir[2] > 20) && (dir[3] > 20) &&
        !bad, "%d records, %d %d %d of the advertising channels, the central "
        "and the peripheral, %d of a bad CRC", n, dir[0], dir[2], dir[3],
        bad);
  CHECK((dec > 0) && (dec < dir[2] + dir[3]) && !dec_adv, "%d pdus of the "
        "encrypted link marked decrypted, %d of the advertising", dec,
        dec_adv);
}

int main(int argc, char **argv)
{
  const char *capture = (argc > 1) ? argv[1] : "/tmp/cloonix_bt_selftest.pcap";
  selftest_start();
  srand48(7);
  bt_init(3, rx_host);
  sky_file(capture);
  ts_init();
  ts_adv();
  if (!connect01(200))
    {
    ts_acl();
    ts_procedures();
    ts_encryption();
    ts_disconnect();
    }
  ts_mic();
  ts_timeout();
  ts_refused();
  ts_bounds();
  ts_lists();
  sky_off();
  ts_capture(capture);
  CHECK(warn_left("the air") + kerr_left("the air") == 0, "no warning left");
  return selftest_end();
}

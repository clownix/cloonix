/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The HCI of a controller, vol 4 part E: a command of its host answered by
   a Command Complete or a Command Status (7.7.14, 7.7.15), its procedure
   then left to the link layer; the events of the masks of the host
   (7.3.1, 7.8.1); the acl data both ways (5.4.2). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "item_warn.h"
#include "bt.h"

#define OP(ogf, ocf) ((uint16_t) (((ogf) << 10) | (ocf)))

/* the version told by Read Local Version: 5.0, the Linux Foundation */
#define BT_VERSION 0x09
#define BT_COMPANY 1521

/* Read Local Supported Commands (7.4.2): the bits of the octets set */
static const uint8_t g_cmd_bits[][2] =
{
  { 0, 0x20 },                      /* Disconnect */
  { 2, 0x80 },                      /* Read Remote Version Information */
  { 5, 0x40 }, { 5, 0x80 },         /* Set Event Mask, Reset */
  { 10, 0x20 }, { 10, 0x40 },       /* Host Flow Control, Host Buffer Size */
  { 14, 0x08 }, { 14, 0x10 },       /* Read Local Version, Commands */
  { 14, 0x20 }, { 14, 0x80 },       /* Read Local Features, Buffer Size */
  { 15, 0x02 },                     /* Read BD_ADDR */
  { 24, 0x20 },                     /* Read LE Host Supported */
  { 25, 0x01 }, { 25, 0x02 }, { 25, 0x04 }, { 25, 0x10 },
  { 25, 0x20 }, { 25, 0x40 }, { 25, 0x80 },
  { 26, 0x01 }, { 26, 0x02 }, { 26, 0x04 }, { 26, 0x08 },
  { 26, 0x10 }, { 26, 0x20 }, { 26, 0x40 }, { 26, 0x80 },
  { 27, 0x01 }, { 27, 0x02 }, { 27, 0x04 }, { 27, 0x20 }, { 27, 0x80 },
  { 28, 0x01 }, { 28, 0x02 }, { 28, 0x04 }, { 28, 0x08 },
  { 33, 0x10 }, { 33, 0x20 }, { 33, 0x80 },
  { 34, 0x01 }, { 34, 0x08 }, { 34, 0x10 }, { 34, 0x20 }, { 34, 0x40 },
  { 34, 0x80 },
  { 35, 0x01 }, { 35, 0x02 }, { 35, 0x04 }, { 35, 0x08 },
};

/* LE encryption, connection parameters request, peripheral-initiated
   features exchange */
const uint8_t g_bt_le_features[8] = { 0x0b, 0, 0, 0, 0, 0, 0, 0 };
/* the lmp features: BR/EDR not supported, LE supported */
static const uint8_t g_lmp_features[8] = { 0, 0, 0, 0, 0x60, 0, 0, 0 };
static const uint8_t g_le_states[8] = { 0xff, 0xff, 0xff, 0xff, 0xff,
                                        0x03, 0, 0 };

/* the parameters read of each command, bytes: a shorter one is refused */
static const uint16_t g_cmd_len[][2] =
{
  { OP(0x01, 0x06), 3 }, { OP(0x01, 0x1d), 2 }, { OP(0x03, 0x01), 8 },
  { OP(0x08, 0x01), 8 }, { OP(0x08, 0x05), 6 }, { OP(0x08, 0x06), 15 },
  { OP(0x08, 0x08), 1 }, { OP(0x08, 0x09), 1 }, { OP(0x08, 0x0a), 1 },
  { OP(0x08, 0x0b), 7 }, { OP(0x08, 0x0c), 2 }, { OP(0x08, 0x0d), 25 },
  { OP(0x08, 0x11), 7 }, { OP(0x08, 0x12), 7 }, { OP(0x08, 0x13), 14 },
  { OP(0x08, 0x16), 2 }, { OP(0x08, 0x19), 28 }, { OP(0x08, 0x1a), 18 },
  { OP(0x08, 0x1b), 2 }, { OP(0x08, 0x20), 2 }, { OP(0x08, 0x21), 2 },
};

static int cmd_short(uint16_t op, int plen)
{
  int i;
  for (i = 0; i < (int) (sizeof(g_cmd_len) / sizeof(g_cmd_len[0])); i++)
    if (g_cmd_len[i][0] == op)
      return plen < g_cmd_len[i][1];
  return 0;
}

static void to_host(int c, uint8_t type, uint8_t *p, int len)
{
  uint8_t h4[BT_H4_MAX + 1];
  if (len > BT_H4_MAX)
    {
    warn_bound("a packet to the host too long, dropped", c + 1);
    return;
    }
  h4[0] = type;
  memcpy(h4 + 1, p, len);
  if (g_bt.to_host)
    g_bt.to_host(c, h4, len + 1);
}

/* an event, unless the host masked it */
void hci_event(int c, uint8_t code, uint8_t *p, int len)
{
  t_ctrl *ct = &(g_bt.c[c]);
  uint8_t e[BT_H4_MAX];
  int bit = code - 1, may = (code == 0x05) || (code == 0x08) ||
                            (code == 0x0c) || (code == 0x3e);
  if (may && !(ct->evmask[bit / 8] & (1 << (bit % 8))))
    return;
  e[0] = code;
  e[1] = len;
  memcpy(e + 2, p, len);
  to_host(c, h4_evt, e, len + 2);
}

void hci_le_event(int c, uint8_t sub, uint8_t *p, int len)
{
  uint8_t e[BT_H4_MAX];
  int bit = sub - 1;
  if ((bit < 0) || !(g_bt.c[c].le_evmask[bit / 8] & (1 << (bit % 8))))
    return;
  e[0] = sub;
  memcpy(e + 1, p, len);
  hci_event(c, 0x3e, e, len + 1);
}

static void cmd_complete(int c, uint16_t op, uint8_t *ret, int len)
{
  uint8_t p[BT_H4_MAX];
  p[0] = 1;
  put16(p + 1, op);
  memcpy(p + 3, ret, len);
  hci_event(c, 0x0e, p, len + 3);
}

static void cmd_status_only(int c, uint16_t op, uint8_t status)
{
  cmd_complete(c, op, &status, 1);
}

static void hci_cmd_status(int c, uint16_t op, uint8_t status)
{
  uint8_t p[4];
  p[0] = status;
  p[1] = 1;
  put16(p + 2, op);
  hci_event(c, 0x0f, p, 4);
}

void hci_disconn_complete(int c, uint16_t handle, uint8_t reason)
{
  uint8_t p[4];
  p[0] = bt_ok;
  put16(p + 1, handle);
  p[3] = reason;
  hci_event(c, 0x05, p, 4);
}

/* Number Of Completed Packets (7.7.19), never masked */
void hci_completed(int c, uint16_t handle, int n)
{
  uint8_t p[5];
  p[0] = 1;
  put16(p + 1, handle);
  put16(p + 3, n);
  hci_event(c, 0x13, p, 5);
}

void hci_acl_to_host(int c, uint16_t handle, int llid, uint8_t *d, int len)
{
  uint8_t p[4 + BT_ACL_MTU];
  /* the packet boundary: first automatically flushable, or continuing */
  put16(p, handle | ((llid == llid_start ? 0x2 : 0x1) << 12));
  put16(p + 2, len);
  memcpy(p + 4, d, len);
  g_bt.c[c].acl_rx += 1;
  to_host(c, h4_acl, p, len + 4);
}

void hci_reset(int c)
{
  t_ctrl *ct = &(g_bt.c[c]);
  int i;
  ll_drop_all(c);
  ct->adv_on = ct->scan_on = ct->init_on = 0;
  ct->rnd_set = 0;
  ct->nb_al = 0;
  ct->adv_type = pdu_adv_ind;
  ct->adv_imin = 0x0800;
  ct->adv_len = ct->rsp_len = 0;
  ct->scan_int = 0x0010;
  ct->scan_win = 0x0010;
  ct->scan_active = 0;
  /* the defaults of 7.3.1 and 7.8.1 */
  for (i = 0; i < 8; i++)
    ct->evmask[i] = (i < 5) ? 0xff : 0;
  ct->evmask[5] = 0x1f;
  memset(ct->le_evmask, 0, 8);
  ct->le_evmask[0] = 0x1f;
}

/* the link of a command and the end of c, its status when there is none */
static t_link *cmd_link(int c, uint16_t op, uint8_t *p, int *end)
{
  t_link *l = ll_link_of(c, get16(p) & 0x0fff, end);
  if (!l)
    hci_cmd_status(c, op, bt_unknown_conn);
  return l;
}

static void read_remote_version(int c, uint16_t op, uint8_t *p)
{
  int end;
  t_link *l = cmd_link(c, op, p, &end);
  uint8_t d[8];
  if (!l)
    return;
  /* one exchange a connection, 5.1.5: already had, told at once */
  if (l->ver_sent[end] && !l->ver_wait[end])
    {
    hci_cmd_status(c, op, bt_ok);
    d[0] = bt_ok;
    put16(d + 1, l->handle[end]);
    d[3] = BT_VERSION;
    put16(d + 4, BT_COMPANY);
    put16(d + 6, 0);
    hci_event(c, 0x0c, d, 8);
    return;
    }
  if (!l->ver_sent[end])
    {
    d[0] = ll_version_ind;
    d[1] = BT_VERSION;
    put16(d + 2, BT_COMPANY);
    put16(d + 4, 0);
    l->ver_sent[end] = l->ver_wait[end] = !ll_ctrl_send(l, end, d, 6);
    }
  hci_cmd_status(c, op, l->ver_sent[end] ? bt_ok : bt_memory);
}

static void read_remote_features(int c, uint16_t op, uint8_t *p)
{
  int end;
  t_link *l = cmd_link(c, op, p, &end);
  uint8_t d[9];
  if (!l)
    return;
  d[0] = end ? ll_peripheral_feature_req : ll_feature_req;
  memcpy(d + 1, g_bt_le_features, 8);
  l->feat_wait[end] = !ll_ctrl_send(l, end, d, 9);
  hci_cmd_status(c, op, l->feat_wait[end] ? bt_ok : bt_memory);
}

static void start_encryption(int c, uint16_t op, uint8_t *p)
{
  int end;
  t_link *l = cmd_link(c, op, p, &end);
  uint8_t d[23];
  if (!l)
    return;
  if (end || l->enc == 1 || l->enc == 2)
    {
    hci_cmd_status(c, op, bt_cmd_disallowed);
    return;
    }
  memcpy(l->rand, p + 2, 8);
  l->ediv = get16(p + 10);
  memcpy(l->ltk, p + 12, 16);
  d[0] = ll_enc_req;
  memcpy(d + 1, l->rand, 8);
  put16(d + 9, l->ediv);
  memset(d + 11, 0x5a, 12);
  if (ll_ctrl_send(l, end, d, 23))
    {
    hci_cmd_status(c, op, bt_memory);
    return;
    }
  l->enc = 1;
  l->enc_ok = 0;
  hci_cmd_status(c, op, bt_ok);
}

static void ltk_reply(int c, uint16_t op, uint8_t *p, int neg)
{
  int end;
  t_link *l = ll_link_of(c, get16(p) & 0x0fff, &end);
  uint8_t r[3];
  r[0] = (l && end && l->enc == 1) ? bt_ok : bt_cmd_disallowed;
  put16(r + 1, get16(p));
  cmd_complete(c, op, r, 3);
  if (r[0] != bt_ok)
    return;
  ll_ltk_reply(l, neg ? NULL : p + 2);
}

/* the parameters of a connection, 7.8.12: 7.5 ms to 4 s, 100 ms to 32 s, a
   timeout over two intervals */
static int conn_param_bad(int inter, int lat, int to)
{
  return (inter < 6) || (inter > 3200) || (lat > 499) || (to < 10) ||
         (to > 3200) || (to * 4 <= (1 + lat) * inter);
}

static void conn_update(int c, uint16_t op, uint8_t *p)
{
  int end;
  t_link *l = cmd_link(c, op, p, &end);
  int imax = get16(p + 4), lat = get16(p + 6), to = get16(p + 8);
  if (!l)
    return;
  if (end || l->upd_on)
    hci_cmd_status(c, op, bt_cmd_disallowed);
  else if (conn_param_bad(imax, lat, to))
    hci_cmd_status(c, op, bt_invalid_params);
  else
    hci_cmd_status(c, op, ll_conn_update(l, imax, lat, to) ? bt_memory :
                          bt_ok);
}

static void create_conn(int c, uint16_t op, uint8_t *p)
{
  t_ctrl *ct = &(g_bt.c[c]);
  int n;
  for (n = 0; n < BT_MAX_CONN; n++)
    if (ct->link[n] < 0)
      break;
  if (ct->init_on || (n == BT_MAX_CONN))
    {
    hci_cmd_status(c, op, bt_cmd_disallowed);
    return;
    }
  ct->init_int = get16(p);
  ct->init_win = get16(p + 2);
  ct->init_filter = p[4];
  ct->init_peer_type = p[5];
  memcpy(ct->init_peer, p + 6, 6);
  ct->init_own = p[12];
  ct->init_imin = get16(p + 13);
  ct->init_latency = get16(p + 17);
  ct->init_timeout = get16(p + 19);
  if ((ct->init_win < 4) || (ct->init_win > ct->init_int) ||
      conn_param_bad(ct->init_imin, ct->init_latency, ct->init_timeout))
    {
    hci_cmd_status(c, op, bt_invalid_params);
    return;
    }
  hci_cmd_status(c, op, bt_ok);
  ll_init_start(c);
}

/* the parameters of the advertising, of the scanning, a device more on the
   accept list, one less: their status */
static int adv_params(t_ctrl *ct, uint8_t *p)
{
  static const uint8_t type[5] = { pdu_adv_ind, pdu_adv_direct_ind,
    pdu_adv_scan_ind, pdu_adv_nonconn_ind, pdu_adv_direct_ind };
  if (ct->adv_on)
    return bt_cmd_disallowed;
  if ((get16(p) < 0x20) || (p[4] > 4))
    return bt_invalid_params;
  ct->adv_imin = get16(p);
  ct->adv_type = type[p[4]];
  ct->adv_own = p[5];
  return bt_ok;
}

static int scan_params(t_ctrl *ct, uint8_t *p)
{
  if (ct->scan_on)
    return bt_cmd_disallowed;
  if ((get16(p + 3) < 4) || (get16(p + 3) > get16(p + 1)))
    return bt_invalid_params;
  ct->scan_active = p[0];
  ct->scan_int = get16(p + 1);
  ct->scan_win = get16(p + 3);
  ct->scan_own = p[5];
  ct->scan_filter = p[6];
  return bt_ok;
}

static int al_add(int c, t_ctrl *ct, uint8_t *p)
{
  if (ll_al_has(c, p[0], p + 1))
    return bt_ok;
  if (ct->nb_al == BT_AL_MAX)
    return bt_memory;
  memcpy(ct->al[ct->nb_al++], p, 7);
  return bt_ok;
}

static int al_del(t_ctrl *ct, uint8_t *p)
{
  int i;
  for (i = 0; (i < ct->nb_al) && memcmp(ct->al[i], p, 7); i++);
  if (i < ct->nb_al)
    {
    ct->nb_al -= 1;
    memmove(ct->al[i], ct->al[i + 1], (ct->nb_al - i) * 7);
    }
  return bt_ok;
}

/* an LE command: r[0] its status, n bytes with it, but those that answer by
   themselves */
static void le_cmd(int c, uint16_t op, uint8_t *p, int plen)
{
  t_ctrl *ct = &(g_bt.c[c]);
  uint8_t r[18] = { bt_ok };
  int i, n = 1;
  switch (op & 0x3ff)
    {
    case 0x01:
      memcpy(ct->le_evmask, p, 8);
      break;
    case 0x02:
      put16(r + 1, BT_ACL_MTU);
      r[3] = BT_ACL_PKTS;
      n = 4;
      break;
    case 0x03:
      memcpy(r + 1, g_bt_le_features, 8);
      n = 9;
      break;
    case 0x05:
      memcpy(ct->rnd, p, 6);
      ct->rnd_set = 1;
      break;
    case 0x06:
      r[0] = (uint8_t) adv_params(ct, p);
      break;
    case 0x07:
      r[1] = (uint8_t) ct->tx_dbm;
      n = 2;
      break;
    case 0x08:
    case 0x09:
      if ((p[0] > 31) || (plen < 1 + p[0]))
        r[0] = bt_invalid_params;
      else if ((op & 0x3ff) == 0x08)
        {
        ct->adv_len = p[0];
        memcpy(ct->adv_data, p + 1, p[0]);
        }
      else
        {
        ct->rsp_len = p[0];
        memcpy(ct->rsp_data, p + 1, p[0]);
        }
      break;
    case 0x0a:
      cmd_status_only(c, op, bt_ok);
      ll_adv_enable(c, p[0]);
      return;
    case 0x0b:
      r[0] = (uint8_t) scan_params(ct, p);
      break;
    case 0x0c:
      cmd_status_only(c, op, bt_ok);
      ll_scan_enable(c, p[0], p[1]);
      return;
    case 0x0d:
      create_conn(c, op, p);
      return;
    case 0x0e:
      i = ll_init_cancel(c);
      cmd_status_only(c, op, i ? bt_ok : bt_cmd_disallowed);
      r[0] = bt_unknown_conn;
      if (i)
        hci_le_event(c, 0x01, r, 18);
      return;
    case 0x0f:
    case 0x2a:
      r[1] = BT_AL_MAX;
      n = 2;
      break;
    case 0x10:
      ct->nb_al = 0;
      break;
    case 0x11:
      r[0] = (uint8_t) al_add(c, ct, p);
      break;
    case 0x12:
      r[0] = (uint8_t) al_del(ct, p);
      break;
    case 0x13:
      conn_update(c, op, p);
      return;
    case 0x16:
      read_remote_features(c, op, p);
      return;
    case 0x18:
      for (n = 1; n < 9; n++)
        r[n] = (uint8_t) (lrand48() & 0xff);
      break;
    case 0x19:
      start_encryption(c, op, p);
      return;
    case 0x1a:
    case 0x1b:
      ltk_reply(c, op, p, (op & 0x3ff) == 0x1b);
      return;
    case 0x1c:
      memcpy(r + 1, g_le_states, 8);
      n = 9;
      break;
    case 0x20:
    case 0x21:
      put16(r + 1, get16(p));
      n = 3;
      break;
    case 0x23:
    case 0x2f:
      for (n = 1; n < (((op & 0x3ff) == 0x23) ? 5 : 9); n += 4)
        {
        put16(r + n, BT_ACL_MTU);
        put16(r + n + 2, 328);
        }
      break;
    case 0x2b:
    case 0x2c:
      r[0] = bt_unknown_conn;
      n = 7;
      break;
    case 0x24:
    case 0x27:
    case 0x28:
    case 0x29:
    case 0x2d:
    case 0x2e:
      break;
    default:
      r[0] = bt_unknown_cmd;
      warn_bound("an LE command not known, answered unknown", c + 1);
      break;
    }
  cmd_complete(c, op, r, n);
}

static void cmd_rx(int c, uint16_t op, uint8_t *p, int plen)
{
  t_ctrl *ct = &(g_bt.c[c]);
  uint8_t r[66] = { bt_ok };
  int i, end, n = 1;
  t_link *l;
  if (cmd_short(op, plen))
    {
    cmd_status_only(c, op, bt_invalid_params);
    warn_bound("a command shorter than its parameters, refused", c + 1);
    return;
    }
  if ((op >> 10) == 0x08)
    {
    le_cmd(c, op, p, plen);
    return;
    }
  switch (op)
    {
    case OP(0x01, 0x06):
      if ((l = cmd_link(c, op, p, &end)) != NULL)
        hci_cmd_status(c, op, ll_disconnect(l, end, p[2]) ? bt_memory : bt_ok);
      return;
    case OP(0x01, 0x1d):
      read_remote_version(c, op, p);
      return;
    case OP(0x03, 0x01):
      memcpy(ct->evmask, p, 8);
      break;
    case OP(0x03, 0x03):
      hci_reset(c);
      break;
    case OP(0x03, 0x31):
    case OP(0x03, 0x33):
      break;
    case OP(0x03, 0x6c):
      r[1] = 1;
      n = 3;
      break;
    case OP(0x04, 0x01):
      r[1] = BT_VERSION;
      r[4] = BT_VERSION;
      put16(r + 5, BT_COMPANY);
      n = 9;
      break;
    case OP(0x04, 0x02):
      for (i = 0; i < (int) (sizeof(g_cmd_bits) / 2); i++)
        r[1 + g_cmd_bits[i][0]] |= g_cmd_bits[i][1];
      n = 65;
      break;
    case OP(0x04, 0x03):
      memcpy(r + 1, g_lmp_features, 8);
      n = 9;
      break;
    case OP(0x04, 0x05):
      n = 8;
      break;
    case OP(0x04, 0x09):
      memcpy(r + 1, ct->addr, 6);
      n = 7;
      break;
    default:
      r[0] = bt_unknown_cmd;
      warn_bound("a command not known, answered unknown", c + 1);
      break;
    }
  cmd_complete(c, op, r, n);
}

/* an H4 packet of the host of controller c */
void hci_rx(int c, uint8_t *h4, int len)
{
  int plen, handle;
  if ((c < 0) || (c >= g_bt.nb) || (len < 1))
    return;
  if ((h4[0] == h4_cmd) && (len >= 4))
    {
    plen = h4[3];
    if (len != plen + 4)
      warn_bound("a command of a length not its own, dropped", c + 1);
    else
      cmd_rx(c, (uint16_t) get16(h4 + 1), h4 + 4, plen);
    }
  else if ((h4[0] == h4_acl) && (len >= 5))
    {
    handle = get16(h4 + 1);
    plen = get16(h4 + 3);
    if ((len != plen + 5) || (plen > BT_ACL_MTU) || (plen == 0))
      warn_bound("an acl packet of the host past its buffer, dropped", c + 1);
    else if (ll_acl_from_host(c, handle & 0x0fff, (handle >> 12) & 3,
                              h4 + 5, plen))
      warn_bound("an acl packet for no connection, dropped", c + 1);
    else
      g_bt.c[c].acl_tx += 1;
    }
  else
    warn_bound("a packet of the host neither command nor acl, dropped", c + 1);
}

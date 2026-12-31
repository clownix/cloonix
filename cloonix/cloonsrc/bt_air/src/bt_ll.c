/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The link layer of BLE, vol 6 part B, and the radio of the air. An
   advertising event sends its pdu on channels 37, 38 and 39 (4.4.2); a
   scanner hears the channel of its scan interval inside its window
   (4.4.3), asks the scan response when active; an initiator answers a
   connectable advertiser by a CONNECT_IND (4.4.4). A connection event
   (4.5.1) is a round of a pdu of the central and one of the peripheral
   while either has more, each pdu heard or lost by the rssi of the map;
   the bits SN and NESN acknowledge them (4.5.9); no pdu heard for the
   supervision timeout, the link lost (4.5.2). The control procedures
   (5.1) run as their pdus cross. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "item_warn.h"
#include "map_move.h"
#include "bt.h"

/* the noise of a 1 MHz channel and the snr of a pdu half heard: a
   sensitivity of -95 dBm, that of a radio of class 2 */
#define BT_NOISE_DBM (-105.0)
#define BT_SNR_HALF 10.0
#define BT_FREQ 2440
/* the rounds of a connection event, its more data */
#define BT_ROUNDS 6
/* no pdu in the first events, the connection failed to be established */
#define BT_FIRST_EVENTS 6

t_bt g_bt;

void bt_init(int nb, void (*to_host)(int c, uint8_t *h4, int len))
{
  int c, n;
  memset(&g_bt, 0, sizeof(g_bt));
  g_bt.nb = (nb > BT_MAX_CTRL) ? BT_MAX_CTRL : nb;
  g_bt.to_host = to_host;
  g_bt.env = env_indoor;
  for (c = 0; c < g_bt.nb; c++)
    {
    for (n = 0; n < BT_MAX_CONN; n++)
      g_bt.c[c].link[n] = -1;
    /* a public address of the air: 02:cb:00:00:00:<c + 1> */
    g_bt.c[c].addr[0] = (uint8_t) (c + 1);
    g_bt.c[c].addr[4] = 0xcb;
    g_bt.c[c].addr[5] = 0x02;
    g_bt.c[c].x = 5.0 * c;
    g_bt.c[c].next_handle = 1;
    hci_reset(c);
    }
}

double bt_rssi(int from, int to)
{
  t_ctrl *a = &(g_bt.c[from]), *b = &(g_bt.c[to]);
  double d = hypot(a->x - b->x, a->y - b->y);
  return a->tx_dbm - radio_loss_db(d, BT_FREQ, g_bt.env);
}

/* a pdu of from heard by to, its chance by its snr */
static int bt_heard(int from, int to)
{
  double snr = bt_rssi(from, to) - BT_NOISE_DBM;
  return drand48() < 1.0 / (1.0 + exp(BT_SNR_HALF - snr));
}

static void ll_addr_of(int c, int own, uint8_t *a, int *type)
{
  t_ctrl *ct = &(g_bt.c[c]);
  if ((own & 1) && ct->rnd_set)
    {
    memcpy(a, ct->rnd, 6);
    *type = 1;
    }
  else
    {
    memcpy(a, ct->addr, 6);
    *type = 0;
    }
}

int ll_al_has(int c, int type, uint8_t *a)
{
  t_ctrl *ct = &(g_bt.c[c]);
  int i;
  for (i = 0; i < ct->nb_al; i++)
    if ((ct->al[i][0] == type) && !memcmp(ct->al[i] + 1, a, 6))
      return 1;
  return 0;
}

void ll_adv_enable(int c, int on)
{
  t_ctrl *ct = &(g_bt.c[c]);
  if (on && !ct->adv_on)
    ct->adv_next_ms = g_bt.now_ms + (double) (lrand48() % 10);
  ct->adv_on = on ? 1 : 0;
}

void ll_scan_enable(int c, int on, int dup)
{
  t_ctrl *ct = &(g_bt.c[c]);
  if (on && !ct->scan_on)
    {
    ct->scan_t0_ms = g_bt.now_ms;
    ct->nb_dup = 0;
    }
  ct->scan_on = on ? 1 : 0;
  ct->scan_dup = dup;
}

void ll_init_start(int c)
{
  g_bt.c[c].init_on = 1;
  g_bt.c[c].init_t0_ms = g_bt.now_ms;
}

int ll_init_cancel(int c)
{
  int was = g_bt.c[c].init_on;
  g_bt.c[c].init_on = 0;
  return was;
}

/* the channel a scanner or an initiator hears now, 0 none */
static int listening(int c)
{
  t_ctrl *ct = &(g_bt.c[c]);
  double t0, per, win, ph;
  if (!ct->on)
    return 0;
  if (ct->init_on)
    {
    t0 = ct->init_t0_ms;
    per = ct->init_int * 0.625;
    win = ct->init_win * 0.625;
    }
  else if (ct->scan_on)
    {
    t0 = ct->scan_t0_ms;
    per = ct->scan_int * 0.625;
    win = ct->scan_win * 0.625;
    }
  else
    return 0;
  ph = g_bt.now_ms - t0;
  if (fmod(ph, per) >= win)
    return 0;
  return BT_ADV_CH0 + (int) (((long long) (ph / per)) % 3);
}

static t_link *link_at(int i)
{
  return (i >= 0) ? &(g_bt.l[i]) : NULL;
}

t_link *ll_link_of(int c, uint16_t handle, int *end)
{
  t_link *l;
  int n, e;
  for (n = 0; n < BT_MAX_CONN; n++)
    if ((l = link_at(g_bt.c[c].link[n])) != NULL)
      for (e = 0; e < 2; e++)
        if ((l->c[e] == c) && (l->handle[e] == handle) && l->alive[e])
          {
          *end = e;
          return l;
          }
  return NULL;
}

static void q_free(t_link *l, int e)
{
  t_pdu *p;
  while ((p = l->txq[e]) != NULL)
    {
    l->txq[e] = p->next;
    free(p);
    }
  l->nq[e] = 0;
}

static int q_add(t_link *l, int e, int llid, uint8_t *d, int len, int host)
{
  t_pdu *p, **pp;
  if (l->nq[e] >= BT_TXQ_MAX)
    {
    warn_bound("the queue of a link full, a pdu dropped", l->c[e] + 1);
    return -1;
    }
  p = (t_pdu *) malloc(sizeof(t_pdu));
  memset(p, 0, sizeof(t_pdu));
  p->llid = (uint8_t) llid;
  p->len = (uint8_t) len;
  p->host = (uint8_t) host;
  memcpy(p->d, d, len);
  for (pp = &(l->txq[e]); *pp; pp = &((*pp)->next));
  *pp = p;
  l->nq[e] += 1;
  return 0;
}

/* an end gone: its controller forgets the link, the link freed with its
   second end */
static void end_gone(t_link *l, int e, int tell, uint8_t reason)
{
  t_ctrl *ct = &(g_bt.c[l->c[e]]);
  int n, idx = (int) (l - g_bt.l);
  if (!l->alive[e])
    return;
  l->alive[e] = 0;
  if (tell)
    hci_disconn_complete(l->c[e], l->handle[e], reason);
  for (n = 0; n < BT_MAX_CONN; n++)
    if (ct->link[n] == idx)
      ct->link[n] = -1;
  q_free(l, e);
  if (!l->alive[!e])
    {
    q_free(l, !e);
    memset(l, 0, sizeof(t_link));
    }
}

void ll_drop_all(int c)
{
  t_link *l;
  int n, e;
  for (n = 0; n < BT_MAX_CONN; n++)
    if ((l = link_at(g_bt.c[c].link[n])) != NULL)
      for (e = 0; e < 2; e++)
        if (l->c[e] == c)
          end_gone(l, e, 0, 0);
}

int ll_acl_from_host(int c, uint16_t handle, int pb, uint8_t *d, int len)
{
  int end;
  t_link *l = ll_link_of(c, handle, &end);
  if ((!l) || l->term_by)
    return -1;
  q_add(l, end, (pb == 0x1) ? llid_cont : llid_start, d, len, 1);
  return 0;
}

int ll_ctrl_send(t_link *l, int end, uint8_t *d, int len)
{
  return q_add(l, end, llid_ctrl, d, len, 0);
}

int ll_disconnect(t_link *l, int end, uint8_t reason)
{
  uint8_t d[2];
  if (l->term_by)
    return 0;
  d[0] = ll_terminate_ind;
  d[1] = reason;
  if (ll_ctrl_send(l, end, d, 2))
    return -1;
  l->term_by = end + 1;
  return 0;
}

int ll_conn_update(t_link *l, int interval, int latency, int timeout)
{
  uint8_t d[12];
  l->upd_interval = interval;
  l->upd_latency = latency;
  l->upd_timeout = timeout;
  l->upd_instant = (uint16_t) (l->evt_count + 6);
  d[0] = ll_conn_update_ind;
  d[1] = 1;
  put16(d + 2, 0);
  put16(d + 4, interval);
  put16(d + 6, latency);
  put16(d + 8, timeout);
  put16(d + 10, l->upd_instant);
  l->upd_on = !ll_ctrl_send(l, 0, d, 12);
  return l->upd_on ? 0 : -1;
}

/* the answer of the host of the peripheral to its LTK request, NULL the
   negative reply */
void ll_ltk_reply(t_link *l, uint8_t *ltk)
{
  uint8_t d[13];
  if (!ltk)
    {
    d[0] = ll_reject_ext_ind;
    d[1] = ll_enc_req;
    d[2] = bt_key_missing;
    ll_ctrl_send(l, 1, d, 3);
    return;
    }
  l->enc_ok = !memcmp(ltk, l->ltk, 16);
  d[0] = ll_enc_rsp;
  memset(d + 1, 0xa5, 12);
  ll_ctrl_send(l, 1, d, 13);
  d[0] = ll_start_enc_req;
  ll_ctrl_send(l, 1, d, 1);
}

static void enc_change(t_link *l, int e, uint8_t status, int on)
{
  uint8_t p[4];
  p[0] = status;
  put16(p + 1, l->handle[e]);
  p[3] = (uint8_t) on;
  hci_event(l->c[e], 0x08, p, 4);
}

/* a control pdu received by end e */
static void ctrl_rx(t_link *l, int e, uint8_t *d, int len)
{
  uint8_t r[12], p[14];
  int c = l->c[e];
  if (len < 1)
    return;
  switch (d[0])
    {
    case ll_feature_req:
    case ll_peripheral_feature_req:
      r[0] = ll_feature_rsp;
      memcpy(r + 1, g_bt_le_features, 8);
      ll_ctrl_send(l, e, r, 9);
      break;
    case ll_feature_rsp:
      if (l->feat_wait[e] && (len >= 9))
        {
        l->feat_wait[e] = 0;
        p[0] = bt_ok;
        put16(p + 1, l->handle[e]);
        memcpy(p + 3, d + 1, 8);
        hci_le_event(c, 0x04, p, 11);
        }
      break;
    case ll_version_ind:
      if (!l->ver_sent[e])
        {
        r[0] = ll_version_ind;
        r[1] = 0x09;
        put16(r + 2, 1521);
        put16(r + 4, 0);
        l->ver_sent[e] = 1;
        ll_ctrl_send(l, e, r, 6);
        }
      if (l->ver_wait[e] && (len >= 6))
        {
        l->ver_wait[e] = 0;
        p[0] = bt_ok;
        put16(p + 1, l->handle[e]);
        memcpy(p + 3, d + 1, 5);
        hci_event(c, 0x0c, p, 8);
        }
      break;
    case ll_conn_update_ind:
      l->upd_on = 2;
      break;
    case ll_terminate_ind:
      l->term_rx[e] = 0x100 | ((len >= 2) ? d[1] : bt_remote_user);
      break;
    case ll_enc_req:
      l->enc = 1;
      put16(p, l->handle[e]);
      memcpy(p + 2, l->rand, 8);
      put16(p + 10, l->ediv);
      hci_le_event(c, 0x05, p, 12);
      break;
    case ll_start_enc_req:
      if (!l->enc_ok)
        {
        end_gone(l, !e, 1, bt_mic_failure);
        end_gone(l, e, 1, bt_mic_failure);
        break;
        }
      l->enc = 2;
      r[0] = ll_start_enc_rsp;
      ll_ctrl_send(l, e, r, 1);
      break;
    case ll_start_enc_rsp:
      if (e)
        {
        r[0] = ll_start_enc_rsp;
        ll_ctrl_send(l, e, r, 1);
        }
      else
        l->enc = 3;
      enc_change(l, e, bt_ok, 1);
      break;
    case ll_reject_ext_ind:
      if ((!e) && (l->enc == 1) && (len >= 3))
        {
        l->enc = 0;
        enc_change(l, e, d[2], 0);
        }
      break;
    default:
      break;
    }
}

/* a pdu of end e received by the other end: new data told to its host, the
   acknowledgement of what it sent itself taken */
static void pdu_rx(t_link *l, int e, int sn, int nesn, t_pdu *p)
{
  int r = !e, ack;
  t_pdu *head;
  l->last_rx_ms[r] = (uint64_t) g_bt.now_ms;
  l->got_any[r] = 1;
  ack = (nesn != l->sn[r]);
  if (ack)
    {
    l->sn[r] ^= 1;
    if (l->sent_q[r] && (head = l->txq[r]) != NULL)
      {
      l->txq[r] = head->next;
      l->nq[r] -= 1;
      if (head->host)
        hci_completed(l->c[r], l->handle[r], 1);
      else if ((head->llid == llid_ctrl) && (head->d[0] == ll_terminate_ind))
        {
        free(head);
        end_gone(l, r, 1, bt_local_host);
        return;
        }
      free(head);
      }
    l->sent_q[r] = 0;
    }
  if (!l->used || !l->alive[r])
    return;
  if (sn != l->nesn[r])
    return;
  l->nesn[r] ^= 1;
  if (p && (p->llid == llid_ctrl))
    ctrl_rx(l, r, p->d, p->len);
  else if (p)
    hci_acl_to_host(l->c[r], l->handle[r], p->llid, p->d, p->len);
}

/* an end that received a termination leaves once it has sent its
   acknowledgement */
static void term_leave(t_link *l, int e)
{
  if (l->used && l->term_rx[e])
    end_gone(l, e, 1, (uint8_t) (l->term_rx[e] & 0xff));
}

/* end e sends: the head of its queue or an empty pdu, its bits */
static int pdu_tx(t_link *l, int e, int *sn, int *nesn, t_pdu **p)
{
  uint8_t buf[2 + BT_ACL_MTU];
  t_pdu *h = l->txq[e];
  int more;
  *sn = l->sn[e];
  *nesn = l->nesn[e];
  *p = h;
  l->sent_q[e] = (h != NULL);
  more = h && h->next;
  buf[0] = (uint8_t) ((h ? h->llid : llid_cont) | (*nesn << 2) | (*sn << 3) |
                      (more << 4));
  buf[1] = h ? h->len : 0;
  if (h)
    memcpy(buf + 2, h->d, h->len);
  cap_pdu(l->chan, bt_rssi(l->c[e], l->c[!e]), l->aa, l->crc_init,
          (e ? 3 : 2) | ((l->enc >= 2) ? CAP_CLEAR : 0), buf, 2 + buf[1]);
  g_bt.c[l->c[e]].pdus_sent += 1;
  return h != NULL;
}

static void conn_complete(t_link *l, int e)
{
  t_ctrl *peer = &(g_bt.c[l->c[!e]]);
  uint8_t p[18], a[6];
  int type;
  if (e)
    ll_addr_of(l->c[!e], peer->init_own, a, &type);
  else
    ll_addr_of(l->c[!e], peer->adv_own, a, &type);
  p[0] = bt_ok;
  put16(p + 1, l->handle[e]);
  p[3] = (uint8_t) e;
  p[4] = (uint8_t) type;
  memcpy(p + 5, a, 6);
  put16(p + 11, l->interval);
  put16(p + 13, l->latency);
  put16(p + 15, l->timeout);
  p[17] = 0;
  hci_le_event(l->c[e], 0x01, p, 18);
}

static void upd_complete(t_link *l, int e)
{
  uint8_t p[9];
  p[0] = bt_ok;
  put16(p + 1, l->handle[e]);
  put16(p + 3, l->interval);
  put16(p + 5, l->latency);
  put16(p + 7, l->timeout);
  hci_le_event(l->c[e], 0x03, p, 9);
}

static int free_slot(int c)
{
  int n;
  for (n = 0; n < BT_MAX_CONN; n++)
    if (g_bt.c[c].link[n] < 0)
      return n;
  return -1;
}

/* a handle of 12 bits, 1 to 0x0eff, that no connection of c has */
static uint16_t new_handle(int c)
{
  t_ctrl *ct = &(g_bt.c[c]);
  int h, end;
  do
    {
    h = ct->next_handle;
    ct->next_handle = h % 0x0eff + 1;
    } while (ll_link_of(c, (uint16_t) h, &end));
  return (uint16_t) h;
}

/* the CONNECT_IND of initiator s to advertiser a on channel ch, its link
   data (2.3.3.1): the access address, the CRCInit, the window, the
   parameters, all 37 channels, the hop */
static void conn_ind(int s, int a, int ch)
{
  t_ctrl *cs = &(g_bt.c[s]), *ca = &(g_bt.c[a]);
  uint8_t pdu[2 + 34], *ll = pdu + 14;
  t_link *l = NULL;
  int i, ns = free_slot(s), na = free_slot(a), ta, ts, hop;
  uint32_t aa = (uint32_t) lrand48(), crc = (uint32_t) lrand48() & 0xffffff;
  hop = 5 + (int) (lrand48() % 12);
  for (i = 0; i < BT_MAX_LINK; i++)
    if (!g_bt.l[i].used)
      {
      l = &(g_bt.l[i]);
      break;
      }
  ll_addr_of(s, cs->init_own, pdu + 2, &ts);
  ll_addr_of(a, ca->adv_own, pdu + 8, &ta);
  pdu[0] = (uint8_t) (pdu_connect_ind | (ts << 6) | (ta << 7));
  pdu[1] = 34;
  put16(ll, aa & 0xffff);
  put16(ll + 2, aa >> 16);
  put16(ll + 4, crc & 0xffff);
  ll[6] = (uint8_t) (crc >> 16);
  ll[7] = 1;
  put16(ll + 8, 0);
  put16(ll + 10, cs->init_imin);
  put16(ll + 12, cs->init_latency);
  put16(ll + 14, cs->init_timeout);
  ll[16] = ll[17] = ll[18] = ll[19] = 0xff;
  ll[20] = 0x1f;
  ll[21] = (uint8_t) hop;
  cap_pdu(ch, bt_rssi(s, a), 0x8e89bed6, 0x555555, 0, pdu, 36);
  if ((!l) || (na < 0))
    warn_bound("its connections all taken, one more refused", a + 1);
  if ((!l) || (ns < 0) || (na < 0) || !bt_heard(s, a))
    return;
  memset(l, 0, sizeof(t_link));
  l->used = 1;
  l->c[0] = s;
  l->c[1] = a;
  l->handle[0] = new_handle(s);
  l->handle[1] = new_handle(a);
  l->alive[0] = l->alive[1] = 1;
  l->aa = aa;
  l->crc_init = crc;
  l->interval = cs->init_imin;
  l->latency = cs->init_latency;
  l->timeout = cs->init_timeout;
  l->hop = hop;
  l->anchor_ms = g_bt.now_ms + 1.25 + l->interval * 1.25;
  l->last_rx_ms[0] = l->last_rx_ms[1] = (uint64_t) g_bt.now_ms;
  cs->link[ns] = ca->link[na] = (int) (l - g_bt.l);
  cs->init_on = 0;
  ca->adv_on = 0;
  conn_complete(l, 0);
  conn_complete(l, 1);
}

static int dup_seen(t_ctrl *ct, int rsp, int type, uint8_t *a)
{
  uint8_t key[8];
  unsigned int i;
  key[0] = (uint8_t) rsp;
  key[1] = (uint8_t) type;
  memcpy(key + 2, a, 6);
  for (i = 0; (i < ct->nb_dup) && (i < BT_DUP_MAX); i++)
    if (!memcmp(ct->dup[i], key, 8))
      return 1;
  memcpy(ct->dup[ct->nb_dup++ % BT_DUP_MAX], key, 8);
  return 0;
}

/* LE Advertising Report (7.7.65.2), one report */
static void report(int s, int etype, int type, uint8_t *a, uint8_t *d,
                   int len, double rssi)
{
  t_ctrl *ct = &(g_bt.c[s]);
  uint8_t p[11 + 31];
  if (ct->scan_dup && dup_seen(ct, etype == 4, type, a))
    return;
  p[0] = 1;
  p[1] = (uint8_t) etype;
  p[2] = (uint8_t) type;
  memcpy(p + 3, a, 6);
  p[9] = (uint8_t) len;
  memcpy(p + 10, d, len);
  p[10 + len] = (uint8_t) (int8_t) lround(rssi);
  ct->reports += 1;
  hci_le_event(s, 0x02, p, 11 + len);
}

static int report_type(int pdu)
{
  switch (pdu)
    {
    case pdu_adv_direct_ind:
      return 1;
    case pdu_adv_scan_ind:
      return 2;
    case pdu_adv_nonconn_ind:
      return 3;
    default:
      return 0;
    }
}

/* the advertising event of a, on its three channels */
static void adv_event(int a)
{
  t_ctrl *ca = &(g_bt.c[a]), *cs;
  uint8_t pdu[2 + 37], rsp[2 + 37], adva[6], sa[6];
  int ch, s, ta, ts, conn = (ca->adv_type == pdu_adv_ind);
  ll_addr_of(a, ca->adv_own, adva, &ta);
  pdu[0] = (uint8_t) (ca->adv_type | (ta << 6));
  pdu[1] = (uint8_t) (6 + ca->adv_len);
  memcpy(pdu + 2, adva, 6);
  memcpy(pdu + 8, ca->adv_data, ca->adv_len);
  ca->adv_sent += 1;
  for (ch = BT_ADV_CH0; ch < BT_ADV_CH0 + 3; ch++)
    {
    cap_pdu(ch, ca->tx_dbm, 0x8e89bed6, 0x555555, 0, pdu, 2 + pdu[1]);
    for (s = 0; s < g_bt.nb; s++)
      {
      cs = &(g_bt.c[s]);
      if ((s == a) || (listening(s) != ch) || !bt_heard(a, s))
        continue;
      if (cs->init_on)
        {
        if (conn && (cs->init_filter ? ll_al_has(s, ta, adva) :
                     ((cs->init_peer_type == ta) &&
                      !memcmp(cs->init_peer, adva, 6))))
          conn_ind(s, a, ch);
        if (!ca->adv_on)
          return;
        continue;
        }
      if ((cs->scan_filter & 1) && !ll_al_has(s, ta, adva))
        continue;
      report(s, report_type(ca->adv_type), ta, adva, ca->adv_data,
             ca->adv_len, bt_rssi(a, s));
      if (cs->scan_active && ((ca->adv_type == pdu_adv_ind) ||
                              (ca->adv_type == pdu_adv_scan_ind)))
        {
        ll_addr_of(s, cs->scan_own, sa, &ts);
        rsp[0] = (uint8_t) (pdu_scan_req | (ts << 6) | (ta << 7));
        rsp[1] = 12;
        memcpy(rsp + 2, sa, 6);
        memcpy(rsp + 8, adva, 6);
        cap_pdu(ch, cs->tx_dbm, 0x8e89bed6, 0x555555, 0, rsp, 14);
        if (!bt_heard(s, a))
          continue;
        rsp[0] = (uint8_t) (pdu_scan_rsp | (ta << 6));
        rsp[1] = (uint8_t) (6 + ca->rsp_len);
        memcpy(rsp + 2, adva, 6);
        memcpy(rsp + 8, ca->rsp_data, ca->rsp_len);
        cap_pdu(ch, ca->tx_dbm, 0x8e89bed6, 0x555555, 0, rsp, 2 + rsp[1]);
        if (bt_heard(a, s))
          report(s, 4, ta, adva, ca->rsp_data, ca->rsp_len, bt_rssi(a, s));
        }
      }
    }
}

/* a connection event of l: rounds while either end has more */
static void conn_event(t_link *l)
{
  t_ctrl *c0 = &(g_bt.c[l->c[0]]), *c1 = &(g_bt.c[l->c[1]]);
  t_pdu *p;
  int k, sn, nesn, d0, d1, e, heard;
  /* its instant passed too, the pdu sent again until heard */
  if ((l->upd_on == 2) && ((int16_t) (l->evt_count - l->upd_instant) >= 0))
    {
    l->upd_on = 0;
    l->interval = l->upd_interval;
    l->latency = l->upd_latency;
    l->timeout = l->upd_timeout;
    for (e = 0; e < 2; e++)
      if (l->alive[e])
        upd_complete(l, e);
    }
  l->chan = (l->chan + l->hop) % BT_NB_DATA_CH;
  l->evt_count += 1;
  for (k = 0; (k < BT_ROUNDS) && l->used && l->alive[0]; k++)
    {
    d0 = pdu_tx(l, 0, &sn, &nesn, &p);
    heard = l->alive[1] && bt_heard(l->c[0], l->c[1]);
    if (heard)
      pdu_rx(l, 0, sn, nesn, p);
    else
      c0->pdus_lost += 1;
    term_leave(l, 0);
    if (!heard || !l->used || !l->alive[0] || !l->alive[1])
      break;
    d1 = pdu_tx(l, 1, &sn, &nesn, &p);
    heard = bt_heard(l->c[1], l->c[0]);
    if (heard)
      pdu_rx(l, 1, sn, nesn, p);
    else
      c1->pdus_lost += 1;
    term_leave(l, 1);
    if (!heard || !l->used || !(d0 || d1 || l->txq[0] || l->txq[1]))
      break;
    }
}

/* each end of each link: its supervision timeout, its first events */
static void supervise(t_link *l)
{
  int e;
  uint64_t now = (uint64_t) g_bt.now_ms;
  for (e = 0; (e < 2) && l->used; e++)
    {
    if (!l->alive[e])
      continue;
    if ((!l->got_any[e]) && (l->evt_count >= BT_FIRST_EVENTS))
      end_gone(l, e, 1, bt_conn_fail);
    else if (now > l->last_rx_ms[e] + (uint64_t) l->timeout * 10)
      end_gone(l, e, 1, bt_conn_timeout);
    }
}

/* the air at now */
void bt_tick(double now_ms)
{
  t_ctrl *ct;
  t_link *l;
  int c, i;
  g_bt.now_ms = now_ms;
  for (c = 0; c < g_bt.nb; c++)
    {
    ct = &(g_bt.c[c]);
    if (ct->on && ct->adv_on && (now_ms >= ct->adv_next_ms))
      {
      adv_event(c);
      ct->adv_next_ms = now_ms + ct->adv_imin * 0.625 +
                        (double) (lrand48() % 10);
      }
    }
  for (i = 0; i < BT_MAX_LINK; i++)
    {
    l = &(g_bt.l[i]);
    while (l->used && (now_ms >= l->anchor_ms))
      {
      conn_event(l);
      l->anchor_ms += l->interval * 1.25;
      }
    if (l->used)
      supervise(l);
    }
}

/* when the next advertising or connection event is due, -1: none, only a
   kvm that asks brings one */
double bt_due(void)
{
  double due = -1.0;
  int k;
  for (k = 0; k < g_bt.nb; k++)
    if (g_bt.c[k].on && g_bt.c[k].adv_on &&
        ((due < 0) || (g_bt.c[k].adv_next_ms < due)))
      due = g_bt.c[k].adv_next_ms;
  for (k = 0; k < BT_MAX_LINK; k++)
    if (g_bt.l[k].used && ((due < 0) || (g_bt.l[k].anchor_ms < due)))
      due = g_bt.l[k].anchor_ms;
  return due;
}

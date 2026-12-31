/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* RLC of TS 38.322, sn of 12 bits: no concatenation, an sdu whole or a
   segment of it in a pdu, all its segments of its sn, the offset SO of
   those after the first; AM of status pdus naming the bytes missing,
   UM of a header of one byte for a whole sdu. The sdus go up in the
   order of their sn, where TS 38.322 gives each up when whole and the
   pdcp puts them back in order. A transmitter keeps 512 sns in flight,
   the arrays of the lte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

#define SN12 4096
#define MOD(x) ((x) & (SN12 - 1))
#define AT(sn) ((sn) & (LTE_SN - 1))

/* SI: 0 whole, 1 first, 2 last, 3 middle */
static int si_of(int so, int n, int len)
{
  if (so == 0)
    return (n == len) ? 0 : 1;
  return (so + n == len) ? 2 : 3;
}

static t_amtx *tx_new(t_rlc *r, int sn, t_pk *pk)
{
  t_amtx *t = item_alloc(sizeof(t_amtx));
  t->d = item_alloc(pk->len);
  memcpy(t->d, pk->d, pk->len);
  t->len = pk->len;
  t->end = pk->len;
  t->pend = 1;
  if (r->tx[AT(sn)])
    KOUT("ERROR %s %s: rlc sn %d in use", get_item_kind(), get_item_name(),
         sn);
  r->tx[AT(sn)] = t;
  r->nb_pend += 1;
  return t;
}

static void tx_free(t_rlc *r, int sn)
{
  t_amtx *t = r->tx[AT(sn)];
  if (!t)
    return;
  if (t->pend)
    r->nb_pend -= 1;
  free(t->d);
  free(t);
  r->tx[AT(sn)] = NULL;
}

/* t-Reassembly due: a gap below its highest sn, or the sdu after the
   last whole one in part */
static int reasm_due(t_rlc *r, int from)
{
  int d = MOD(r->vr_h - from);
  return (d > 1) || ((d == 1) && r->rx[AT(from)] && !rlc_full(r, from));
}

/* the byte ranges of an sdu not received, up to 8; 0xffff its end not
   known */
static int holes(t_amrx *x, int *a, int *b)
{
  int n = 0, cov = 0, i, best, lim = (x && (x->len >= 0)) ? x->len : 0xffff;
  if (!x)
    {
    a[0] = 0;
    b[0] = 0xffff;
    return 1;
    }
  while ((cov < lim) && (n < 8))
    {
    for (i = 0, best = -1; i < x->nr; i++)
      if ((x->ra[i] <= cov) && (x->rb[i] > cov))
        best = i;
    if (best >= 0)
      {
      cov = x->rb[best];
      continue;
      }
    for (i = 0, best = lim; i < x->nr; i++)
      if ((x->ra[i] > cov) && (x->ra[i] < best))
        best = x->ra[i];
    a[n] = cov;
    b[n++] = (best >= lim) ? ((x->len >= 0) ? lim - 1 : 0xffff) : best - 1;
    cov = best;
    }
  return n;
}

static int status_size(t_rlc *r)
{
  int sn, n = 3, k, a[8], b[8];
  for (sn = r->vr_r; sn != r->vr_ms; sn = MOD(sn + 1))
    if (!rlc_full(r, sn))
      {
      k = holes(r->rx[AT(sn)], a, b);
      n += (r->rx[AT(sn)] ? 6 * k : 2);
      }
  return n;
}

/* the bytes its next pdus would take */
int nr_rlc_pending(t_rlc *r, uint64_t now)
{
  int n = 0, sn, h = (r->mode == rlc_um) ? 1 : 2;
  t_amtx *t;
  rlc_late_drop(r, now);
  if (r->mode == rlc_tm)
    return (int) r->sdu.bytes;
  if (rlc_status_now(r, now))
    n += status_size(r);
  if ((r->mode == rlc_um) && (r->seg_sn >= 0) &&
      (t = r->tx[AT(r->seg_sn)]))
    n += t->len - t->so + 4;
  else if ((r->mode == rlc_am) && r->nb_pend)
    for (sn = r->vt_a; sn != r->vt_s; sn = MOD(sn + 1))
      if ((t = r->tx[AT(sn)]) && t->pend)
        n += t->end - t->so + 4;
  if (r->sdu.nb && ((r->mode == rlc_um) ||
                    (MOD(r->vt_s - r->vt_a) < LTE_WIN)))
    n += (int) r->sdu.bytes + h * r->sdu.nb;
  return n;
}

/* TS 38.322 6.2.2.5: D/C CPT ACK_SN E1, then each NACK_SN E1 E2 E3, its
   SOstart SOend when E2; the sns not whole up to RX_Highest_Status */
static int status_build(t_rlc *r, uint8_t *out, int room, uint64_t now)
{
  int sn, ack = r->vr_ms, n = 3, k, j, a[8], b[8], need, nn = 0, i;
  static int ns[LTE_WIN], sa[LTE_WIN], sb[LTE_WIN];
  if (room < 3)
    return 0;
  for (sn = r->vr_r; sn != r->vr_ms; sn = MOD(sn + 1))
    {
    if (rlc_full(r, sn))
      continue;
    k = holes(r->rx[AT(sn)], a, b);
    need = r->rx[AT(sn)] ? 6 * k : 2;
    if ((n + need > room) || (nn + k > LTE_WIN))
      {
      ack = sn;
      break;
      }
    n += need;
    for (j = 0; j < k; j++)
      {
      ns[nn] = sn;
      sa[nn] = r->rx[AT(sn)] ? a[j] : -1;
      sb[nn++] = b[j];
      }
    }
  out[0] = (uint8_t) ((ack >> 8) & 0x0f);
  out[1] = (uint8_t) ack;
  out[2] = nn ? 0x80 : 0;
  for (i = 0, n = 3; i < nn; i++)
    {
    put16(out + n, (ns[i] << 4) | ((i + 1 < nn) ? 0x08 : 0) |
          ((sa[i] >= 0) ? 0x04 : 0));
    n += 2;
    if (sa[i] >= 0)
      {
      put16(out + n, sa[i]);
      put16(out + n + 2, sb[i]);
      n += 4;
      }
    }
  r->status_due = 0;
  r->t_prohibit = now + (uint64_t) r->t_status_prohibit * 1000;
  return n;
}

/* an amd pdu of the part [so, end) of sn pending, as much as room holds */
static int am_seg(t_rlc *r, t_amtx *t, int sn, uint8_t *out, int room,
                  uint64_t now)
{
  int h = t->so ? 4 : 2, n, si, p;
  if (room < h + 1)
    return 0;
  n = t->end - t->so;
  if (n > room - h)
    n = room - h;
  si = si_of(t->so, n, t->len);
  if (t->so + n >= t->end)
    {
    t->pend = 0;
    r->nb_pend -= 1;
    }
  p = (t->so + n >= t->end) ? rlc_poll_needed(r, n, MOD(r->vt_s - r->vt_a)) : 0;
  out[0] = (uint8_t) (0x80 | (p << 6) | (si << 4) | ((sn >> 8) & 0x0f));
  out[1] = (uint8_t) sn;
  if (h == 4)
    put16(out + 2, t->so);
  memcpy(out + h, t->d + t->so, n);
  t->so += n;
  if (p)
    rlc_poll_set(r, MOD(r->vt_s - 1), now);
  return h + n;
}

/* a umd pdu: a whole sdu of a byte of header, or a segment of its sn */
static int um_build(t_rlc *r, uint8_t *out, int room, uint64_t now)
{
  t_amtx *t;
  t_pk *pk;
  int h, n, si, sn;
  rlc_late_drop(r, now);
  if (r->seg_sn < 0)
    {
    if ((!(pk = r->sdu.head)) || (room < 2))
      return 0;
    if (pk->len + 1 <= room)
      {
      out[0] = 0;
      memcpy(out + 1, pk->d, pk->len);
      n = pk->len + 1;
      free(pq_get(&(r->sdu)));
      return n;
      }
    if (room < 3)
      return 0;
    r->seg_sn = r->vt_s;
    r->vt_s = MOD(r->vt_s + 1);
    pk = pq_get(&(r->sdu));
    tx_new(r, r->seg_sn, pk);
    free(pk);
    }
  sn = r->seg_sn;
  t = r->tx[AT(sn)];
  h = t->so ? 4 : 2;
  if (room < h + 1)
    return 0;
  n = t->len - t->so;
  if (n > room - h)
    n = room - h;
  si = si_of(t->so, n, t->len);
  out[0] = (uint8_t) ((si << 6) | ((sn >> 8) & 0x0f));
  out[1] = (uint8_t) sn;
  if (h == 4)
    put16(out + 2, t->so);
  memcpy(out + h, t->d + t->so, n);
  t->so += n;
  if (t->so >= t->len)
    {
    tx_free(r, sn);
    r->seg_sn = -1;
    }
  return h + n;
}

/* one pdu of room bytes at most: a status, a part pending, a new sdu */
int nr_rlc_build(t_rlc *r, uint8_t *out, int room, uint64_t now)
{
  t_amtx *t;
  t_pk *pk;
  int sn;
  if (room > LTE_TB_MAX)
    room = LTE_TB_MAX;
  if (r->mode == rlc_tm)
    return rlc_tm_build(r, out, room);
  if (r->mode == rlc_um)
    return um_build(r, out, room, now);
  rlc_late_drop(r, now);
  if (rlc_status_now(r, now))
    return status_build(r, out, room, now);
  if (r->nb_pend)
    for (sn = r->vt_a; sn != r->vt_s; sn = MOD(sn + 1))
      if ((t = r->tx[AT(sn)]) && t->pend)
        return am_seg(r, t, sn, out, room, now);
  if ((!r->sdu.nb) || (room < 3) || (MOD(r->vt_s - r->vt_a) >= LTE_WIN))
    return 0;
  sn = r->vt_s;
  r->vt_s = MOD(r->vt_s + 1);
  pk = pq_get(&(r->sdu));
  t = tx_new(r, sn, pk);
  free(pk);
  return am_seg(r, t, sn, out, room, now);
}

/* the part [a, b] of sn again, b 0xffff its end; the sdu given up past
   its retransmissions */
static void nack(t_rlc *r, int sn, int a, int b)
{
  t_amtx *t = r->tx[AT(sn)];
  int end;
  if (!t)
    return;
  end = ((b == 0xffff) || (b + 1 > t->len)) ? t->len : b + 1;
  if ((a < 0) || (a >= end))
    return;
  if (t->pend)
    {
    if (a < t->so)
      t->so = a;
    if (end > t->end)
      t->end = end;
    return;
    }
  if (t->retx >= r->max_retx)
    {
    if (!r->fail)
      lte_lost();
    r->fail = 1;
    return;
    }
  t->retx += 1;
  t->pend = 1;
  t->so = a;
  t->end = end;
  r->nb_pend += 1;
}

static void status_rx(t_rlc *r, uint8_t *d, int len)
{
  int ack, e1, e2, e3, p = 3, ns, na = 0, i, acked, sn;
  int nl[LTE_WIN], sa[LTE_WIN], sb[LTE_WIN];
  if (len < 3)
    {
    warn_bound("a status pdu shorter than its header, ignored", r->who);
    return;
    }
  ack = ((d[0] & 0x0f) << 8) | d[1];
  e1 = d[2] >> 7;
  while (e1)
    {
    if ((p + 2 > len) || (na >= LTE_WIN))
      {
      warn_bound("a status pdu of a bad nack list, ignored", r->who);
      return;
      }
    ns = get16(d + p) >> 4;
    e1 = (d[p + 1] >> 3) & 1;
    e2 = (d[p + 1] >> 2) & 1;
    e3 = (d[p + 1] >> 1) & 1;
    p += 2;
    sa[na] = 0;
    sb[na] = 0xffff;
    if (e2)
      {
      if (p + 4 > len)
        {
        warn_bound("a status pdu of a bad nack list, ignored", r->who);
        return;
        }
      sa[na] = get16(d + p);
      sb[na] = get16(d + p + 2);
      p += 4;
      }
    if (e3)
      {
      warn_bound("a status pdu of a nack range, its first sn taken", r->who);
      p += 1;
      }
    nl[na++] = ns;
    }
  /* behind vt_a: an older status overtaken by a newer one on the harq of
     the radio, a radio event; ahead of what was sent: a fault */
  if (MOD(ack - r->vt_a) > MOD(r->vt_s - r->vt_a))
    {
    if (MOD(r->vt_a - ack) > LTE_WIN)
      warn_bound("a status pdu out of its window, ignored", r->who);
    return;
    }
  if (r->t_poll && (MOD(r->poll_sn - r->vt_a) < MOD(ack - r->vt_a)))
    r->t_poll = 0;
  for (sn = r->vt_a; sn != ack; sn = MOD(sn + 1))
    {
    for (i = 0, acked = 1; i < na; i++)
      if (nl[i] == sn)
        {
        acked = 0;
        nack(r, sn, sa[i], sb[i]);
        }
    if (acked)
      tx_free(r, sn);
    }
  while ((r->vt_a != r->vt_s) && (!r->tx[AT(r->vt_a)]))
    r->vt_a = MOD(r->vt_a + 1);
}

/* the bytes of a segment kept; full when they cover its length known */
static void rx_store(t_rlc *r, int sn, int si, int so, uint8_t *d, int n,
                     uint64_t now)
{
  t_amrx *x = r->rx[AT(sn)];
  if (x && (x->sn != sn))
    {
    r->sdu_lost += 1;
    free(x->d);
    free(x);
    x = r->rx[AT(sn)] = NULL;
    }
  if (!x)
    {
    x = item_alloc(sizeof(t_amrx));
    x->sn = sn;
    x->len = -1;
    x->t = now;
    r->rx[AT(sn)] = x;
    }
  if (x->full)
    return;
  if (so + n > LTE_SDU_MAX + 8)
    {
    warn_bound("an rlc segment past its bound, dropped", r->who);
    return;
    }
  if (so + n > x->cap)
    {
    x->cap = so + n;
    x->d = item_more(x->d, x->cap);
    }
  memcpy(x->d + so, d, n);
  if ((si == 0) || (si == 2))
    x->len = so + n;
  x->full = rx_part(r, x, so, so + n);
}

/* 1 when its delivery reset or freed the entity */
static int deliver(t_rlc *r, t_amrx *x)
{
  uint32_t ep = r->epoch;
  r->deliver(r->owner, r->lcid, x->d, x->len);
  return r->epoch != ep;
}

static void am_rx(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  int p, si, sn, so = 0, h;
  if (!(d[0] & 0x80))
    {
    if ((d[0] & 0x70) == 0)
      status_rx(r, d, len);
    else
      warn_bound("a control pdu of an unknown type, ignored", r->who);
    return;
    }
  p = (d[0] >> 6) & 1;
  si = (d[0] >> 4) & 3;
  sn = ((d[0] & 0x0f) << 8) | d[1];
  h = ((si == 2) || (si == 3)) ? 4 : 2;
  if (h > len)
    {
    warn_bound("an am pdu of a bad header, dropped", r->who);
    return;
    }
  if (h == 4)
    so = get16(d + 2);
  if (p)
    r->status_due = 1;
  if ((!rlc_in_win(sn, r->vr_r)) || rlc_full(r, sn))
    return;
  rx_store(r, sn, si, so, d + h, len - h, now);
  rlc_am_seen(r, sn);
  while (rlc_full(r, r->vr_r))
    {
    if (deliver(r, r->rx[AT(r->vr_r)]))
      return;
    rlc_rx_free(r, r->vr_r);
    r->vr_r = MOD(r->vr_r + 1);
    }
  rlc_am_moved(r);
  if ((!r->t_reord) && reasm_due(r, r->vr_r))
    rlc_reord_start(r, now);
}

/* TS 38.322 5.2.2.2: a whole sdu up at once, the segments of an sn put
   back, those not whole after t-Reassembly dropped */
static void um_rx(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  int si = d[0] >> 6, sn, so = 0, h;
  t_amrx *x;
  if (si == 0)
    {
    r->deliver(r->owner, r->lcid, d + 1, len - 1);
    return;
    }
  h = (si == 1) ? 2 : 4;
  if (h > len)
    {
    warn_bound("an um pdu of a bad header, dropped", r->who);
    return;
    }
  sn = ((d[0] & 0x0f) << 8) | d[1];
  if (h == 4)
    so = get16(d + 2);
  rx_store(r, sn, si, so, d + h, len - h, now);
  x = r->rx[AT(sn)];
  if (x && x->full)
    {
    if (deliver(r, x))
      return;
    rlc_rx_free(r, sn);
    }
}

void nr_rlc_rx(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  if (rlc_tm_rx(r, d, len))
    return;
  if ((r->mode == rlc_um) && (len >= 2))
    um_rx(r, d, len, now);
  else if (len < 3)
    warn_bound("an rlc pdu shorter than its header, dropped", r->who);
  else
    am_rx(r, d, len, now);
}

void nr_rlc_timers(t_rlc *r, uint64_t now)
{
  int sn;
  for (sn = 0; (r->mode == rlc_um) && (sn < LTE_SN); sn++)
    if (r->rx[sn] &&
        (now > r->rx[sn]->t + (uint64_t) r->t_reordering * 1000))
      {
      r->sdu_lost += 1;
      rlc_rx_free(r, sn);
      }
  if ((r->mode != rlc_am) || (!(r->t_reord | r->t_poll)))
    return;
  if (rlc_reord_due(r, now) && reasm_due(r, r->vr_ms))
    rlc_reord_start(r, now);
  if ((sn = rlc_poll_due(r, now)) >= 0)
    nack(r, sn, 0, 0xffff);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* RLC of TS 36.322: TM, UM and AM of 10 bit sequence numbers, sdus
   concatenated and segmented, AM pdus resegmented, the status pdu, the UM
   reordering window. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

#define MOD(x) ((x) & (LTE_SN - 1))
/* in what the nr has too, of its own sns, kept in as many places */
#define RSN(x) ((x) & g_rat->sn_mask)

int rlc_in_win(int sn, int base)
{
  return RSN(sn - base) < LTE_WIN;
}

int rlc_full(t_rlc *r, int sn)
{
  t_amrx *x = r->rx[MOD(sn)];
  return x && x->full && (x->sn == sn);
}

void rlc_rx_free(t_rlc *r, int sn)
{
  if (r->rx[MOD(sn)])
    {
    free(r->rx[MOD(sn)]->d);
    free(r->rx[MOD(sn)]);
    r->rx[MOD(sn)] = NULL;
    }
}

/* t-Reordering, t-Reassembly in an nr, up to the highest sn received */
void rlc_reord_start(t_rlc *r, uint64_t now)
{
  r->t_reord = now + (uint64_t) r->t_reordering * 1000;
  r->vr_x = r->vr_h;
}

/* am: the pdu sn came, the state variables of the window */
void rlc_am_seen(t_rlc *r, int sn)
{
  if (RSN(sn - r->vr_r) >= RSN(r->vr_h - r->vr_r))
    r->vr_h = RSN(sn + 1);
  if (sn == r->vr_ms)
    while ((r->vr_ms != r->vr_h) && rlc_full(r, r->vr_ms))
      r->vr_ms = RSN(r->vr_ms + 1);
}

/* am: vr_r moved, the timer it passed stopped */
void rlc_am_moved(t_rlc *r)
{
  if (RSN(r->vr_ms - r->vr_r) > RSN(r->vr_h - r->vr_r))
    r->vr_ms = r->vr_r;
  if (r->t_reord && ((r->vr_x == r->vr_r) ||
                     ((!rlc_in_win(r->vr_x, r->vr_r)) &&
                      (r->vr_x != RSN(r->vr_r + LTE_WIN)))))
    r->t_reord = 0;
}

/* am: 1 when the timer of the window ended, a status due */
int rlc_reord_due(t_rlc *r, uint64_t now)
{
  int sn;
  if ((!r->t_reord) || (now < r->t_reord))
    return 0;
  r->t_reord = 0;
  for (sn = r->vr_x; (sn != r->vr_h) && rlc_full(r, sn); sn = RSN(sn + 1));
  r->vr_ms = sn;
  r->status_due = 1;
  return 1;
}

/* am: t-PollRetransmit ended, the sn to send again, -1 none */
int rlc_poll_due(t_rlc *r, uint64_t now)
{
  int sn;
  if ((!r->t_poll) || (now < r->t_poll))
    return -1;
  r->t_poll = 0;
  if (r->vt_a == r->vt_s)
    return -1;
  r->pdu_wo_poll = r->poll_pdu;
  sn = RSN(r->vt_s - 1);
  if (!r->tx[MOD(sn)])
    for (sn = r->vt_a; (sn != r->vt_s) && (!r->tx[MOD(sn)]);
         sn = RSN(sn + 1));
  return (sn != r->vt_s) ? sn : -1;
}

/* tm: the sdu waiting, when room holds it */
int rlc_tm_build(t_rlc *r, uint8_t *out, int room)
{
  int len = r->sdu.head ? r->sdu.head->len : 0;
  if ((!len) || (len > room))
    return 0;
  memcpy(out, r->sdu.head->d, len);
  free(pq_get(&(r->sdu)));
  return len;
}

/* 1 when the pdu is done with: an empty one, one of tm */
int rlc_tm_rx(t_rlc *r, uint8_t *d, int len)
{
  if (len <= 0)
    warn_bound("an empty rlc pdu, dropped", r->who);
  else if (r->mode != rlc_tm)
    return 0;
  else
    {
    r->deliver(r->owner, r->lcid, d, len);
    }
  return 1;
}

/* the bytes of the LI fields of k LIs */
static int li_bytes(int k)
{
  return (3 * k + 1) / 2;
}

typedef struct t_bits
{
  uint8_t *d;
  int pos;
  int max;
} t_bits;

static void bw(t_bits *b, uint32_t v, int n)
{
  int i;
  for (i = n - 1; i >= 0; i--, b->pos++)
    {
    if (b->pos / 8 >= b->max)
      KOUT("ERROR %s %s: rlc header past %d bytes", get_item_kind(),
           get_item_name(),
           b->max);
    if (v & (1u << i))
      b->d[b->pos / 8] |= (uint8_t) (0x80 >> (b->pos % 8));
    else
      b->d[b->pos / 8] &= (uint8_t) ~(0x80 >> (b->pos % 8));
    }
}

/* -1 past the end */
static int br(t_bits *b, int n)
{
  int i, v = 0;
  for (i = 0; i < n; i++, b->pos++)
    {
    if (b->pos / 8 >= b->max)
      return -1;
    v = (v << 1) | ((b->d[b->pos / 8] >> (7 - (b->pos % 8))) & 1);
    }
  return v;
}

/* the drbs: t-PollRetransmit 120, pollPDU 64, pollByte 750 kB,
   maxRetxThreshold 16 at the ue and 32 at the cell, t-Reordering 50,
   t-StatusProhibit 50, 0 in FR2 where 512 sns a status of 50 ms would
   stop the rate near 110 Mbit/s; the srbs those of TS 36.331 9.2.1 */
static void params(t_rlc *r)
{
  if (r->lcid >= LTE_DRB)
    {
    r->t_poll_retx = 120;
    r->poll_pdu = 64;
    r->poll_byte = 750;
    r->max_retx = r->who > 0 ? 16 : 32;
    r->t_reordering = 50;
    r->t_status_prohibit = (g_lte.mu >= 2) ? 0 : 50;
    }
  else
    {
    r->t_poll_retx = 45;
    r->poll_pdu = 1 << 30;
    r->poll_byte = 1 << 30;
    r->max_retx = 8;
    r->t_reordering = 35;
    r->t_status_prohibit = 0;
    }
}

/* who: the ue or its leg, or minus its cell, as warn_bound names it */
static uint32_t g_epoch;

void rlc_init(t_rlc *r, int mode, int lcid, int who,
              void (*deliver)(void *, int, uint8_t *, int), void *owner)
{
  memset(r, 0, sizeof(t_rlc));
  r->epoch = ++g_epoch ? g_epoch : ++g_epoch;
  r->mode = mode;
  r->lcid = lcid;
  r->who = who;
  r->sdu.max = LTE_RLC_Q;
  r->deliver = deliver;
  r->owner = owner;
  r->seg_sn = -1;
  params(r);
}

void rlc_free(t_rlc *r)
{
  int i;
  pq_flush(&(r->sdu));
  for (i = 0; i < LTE_SN; i++)
    {
    if (r->tx[i])
      {
      free(r->tx[i]->d);
      free(r->tx[i]);
      }
    if (r->rx[i])
      {
      free(r->rx[i]->d);
      free(r->rx[i]);
      }
    }
  free(r->as);
  memset(r->tx, 0, sizeof(r->tx));
  memset(r->rx, 0, sizeof(r->rx));
  r->as = NULL;
  r->epoch = 0;
}

/* -1 when its queue is full */
int rlc_sdu(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  t_pk *pk;
  if ((len <= 0) || (len > LTE_SDU_MAX + 8))
    {
    warn_bound("an sdu of a size out of bounds to the rlc, dropped", r->who);
    return -1;
    }
  pk = pk_new(d, len);
  pk->t = now;
  if (pq_put(&(r->sdu), pk))
    {
    free(pk);
    warn_bound("an rlc queue is full, an sdu is dropped", r->who);
    lte_lost();
    return -1;
    }
  return 0;
}

static int status_size(t_rlc *r)
{
  int sn, n = 0;
  for (sn = r->vr_r; sn != r->vr_ms; sn = MOD(sn + 1))
    if ((!r->rx[sn]) || (!r->rx[sn]->full))
      n += 1;
  return (15 + 12 * n + 7) / 8;
}

int rlc_status_now(t_rlc *r, uint64_t now)
{
  return r->status_due && (now >= r->t_prohibit);
}

/* the sdus waiting past the delay budget of their bearer, dropped unsent */
void rlc_late_drop(t_rlc *r, uint64_t now)
{
  t_pk *pk;
  while (r->discard_ms && (!r->sdu_off) && ((pk = r->sdu.head) != NULL) &&
         (now > pk->t + (uint64_t) r->discard_ms * 1000))
    {
    free(pq_get(&(r->sdu)));
    if ((r->who >= 1) && (r->who <= g_lte.nb_uex))
      g_lte.ue[ue_main(r->who)].b_late += 1;
    warn_bound("an sdu older than the delay budget of its bearer, dropped",
               r->who);
    }
}

/* the bytes its next pdus would take */
int rlc_pending(t_rlc *r, uint64_t now)
{
  int n = 0, sn;
  rlc_late_drop(r, now);
  if (rlc_status_now(r, now))
    n += status_size(r);
  if (r->nb_pend)
    for (sn = r->vt_a; sn != r->vt_s; sn = MOD(sn + 1))
      if (r->tx[sn] && r->tx[sn]->pend)
        n += r->tx[sn]->len - r->tx[sn]->so + 4 + li_bytes(r->tx[sn]->nli);
  if (r->sdu.nb)
    {
    if ((r->mode == rlc_am) && (MOD(r->vt_s - r->vt_a) >= LTE_WIN))
      return n;
    n += (int) r->sdu.bytes - r->sdu_off;
    if (r->mode != rlc_tm)
      n += 2 + li_bytes(r->sdu.nb - 1);
    }
  return n;
}

static int status_build(t_rlc *r, uint8_t *out, int room, uint64_t now)
{
  t_bits b = { out, 0, room };
  int sn, ack = r->vr_ms, nn = 0;
  if (room < 2)
    return 0;
  memset(out, 0, room);
  for (sn = r->vr_r; sn != r->vr_ms; sn = MOD(sn + 1))
    if ((!r->rx[sn]) || (!r->rx[sn]->full))
      {
      if ((15 + 12 * (nn + 1) + 7) / 8 > room)
        {
        ack = sn;
        break;
        }
      nn += 1;
      }
  bw(&b, 0, 1);
  bw(&b, 0, 3);
  bw(&b, ack, 10);
  bw(&b, nn ? 1 : 0, 1);
  for (sn = r->vr_r; nn && (sn != ack); sn = MOD(sn + 1))
    if ((!r->rx[sn]) || (!r->rx[sn]->full))
      {
      nn -= 1;
      bw(&b, sn, 10);
      bw(&b, nn ? 1 : 0, 1);
      bw(&b, 0, 1);
      }
  r->status_due = 0;
  r->t_prohibit = now + (uint64_t) r->t_status_prohibit * 1000;
  return (b.pos + 7) / 8;
}

static void li_put(t_bits *b, int nli, int *li)
{
  int i;
  for (i = 0; i < nli; i++)
    {
    bw(b, (i + 1 < nli) ? 1 : 0, 1);
    bw(b, li[i], 11);
    }
  if (nli & 1)
    bw(b, 0, 4);
}

/* the LIs after an E of 1; -1 a bad one */
static int li_get(t_bits *b, int e, int *li)
{
  int nli = 0, v;
  while ((e == 1) && (nli < LTE_LI_MAX))
    {
    e = br(b, 1);
    v = br(b, 11);
    if ((v <= 0) || (e < 0))
      return -1;
    li[nli++] = v;
    }
  if (e == 1)
    return -1;
  if (nli & 1)
    br(b, 4);
  return nli;
}

/* the fixed header of an amd pdu and its LIs */
static int header(uint8_t *out, int rf, int p, int fi, int sn, int seg,
                  int lsf, int so, int nli, int *li)
{
  t_bits b = { out, 0, 4 + li_bytes(LTE_LI_MAX) };
  bw(&b, 1, 1);
  bw(&b, rf, 1);
  bw(&b, p, 1);
  bw(&b, fi, 2);
  bw(&b, nli ? 1 : 0, 1);
  bw(&b, sn, 10);
  if (seg)
    {
    bw(&b, lsf, 1);
    bw(&b, so, 15);
    }
  li_put(&b, nli, li);
  return b.pos / 8;
}

/* the umd pdu of 10 bit sn: R1 R1 R1 FI E SN, its LIs */
static int um_header(uint8_t *out, int fi, int sn, int nli, int *li)
{
  t_bits b = { out, 0, 2 + li_bytes(LTE_LI_MAX) };
  bw(&b, 0, 3);
  bw(&b, fi, 2);
  bw(&b, nli ? 1 : 0, 1);
  bw(&b, sn, 10);
  li_put(&b, nli, li);
  return b.pos / 8;
}

/* the sdus of the queue in one data field of room bytes at most */
static int fill(t_rlc *r, int room, int hdr0, uint8_t *data, int *fi,
                int *nli, int *li)
{
  t_pk *pk = r->sdu.head;
  int left, n, len = 0;
  *nli = 0;
  *fi = r->sdu_off ? 2 : 0;
  while (pk)
    {
    left = pk->len - r->sdu_off;
    if (hdr0 + li_bytes(*nli) + len + left <= room)
      {
      memcpy(data + len, pk->d + r->sdu_off, left);
      len += left;
      r->sdu_off = 0;
      free(pq_get(&(r->sdu)));
      pk = r->sdu.head;
      if ((!pk) || (*nli + 1 >= LTE_LI_MAX) || (left > 2047) ||
          (hdr0 + li_bytes(*nli + 1) + len + 1 > room))
        break;
      li[(*nli)++] = left;
      }
    else
      {
      n = room - hdr0 - li_bytes(*nli) - len;
      if (n <= 0)
        break;
      memcpy(data + len, pk->d + r->sdu_off, n);
      len += n;
      r->sdu_off += n;
      *fi |= 1;
      break;
      }
    }
  return len;
}

/* flying: the pdus sent and not acknowledged */
int rlc_poll_needed(t_rlc *r, int bytes, int flying)
{
  r->pdu_wo_poll += 1;
  r->byte_wo_poll += bytes;
  return (r->pdu_wo_poll >= r->poll_pdu) ||
         (r->byte_wo_poll >= r->poll_byte) ||
         ((!r->sdu.nb) && (!r->nb_pend)) || (flying >= LTE_WIN);
}

void rlc_poll_set(t_rlc *r, int sn, uint64_t now)
{
  r->pdu_wo_poll = 0;
  r->byte_wo_poll = 0;
  r->poll_sn = sn;
  r->t_poll = now + (uint64_t) r->t_poll_retx * 1000;
}

/* a pdu pending, whole or a segment of it from its so */
static int retx_build(t_rlc *r, t_amtx *t, int sn, uint8_t *out, int room,
                      uint64_t now)
{
  int k, j, e, n, li[LTE_LI_MAX], nli, fi, first, last, lsf, p, h;
  if ((!t->so) && (2 + li_bytes(t->nli) + t->len <= room))
    {
    t->pend = 0;
    r->nb_pend -= 1;
    t->retx += 1;
    p = rlc_poll_needed(r, t->len, MOD(r->vt_s - r->vt_a));
    h = header(out, 0, p, t->fi, sn, 0, 0, 0, t->nli, t->li);
    memcpy(out + h, t->d, t->len);
    if (p)
      rlc_poll_set(r, MOD(r->vt_s - 1), now);
    return h + t->len;
    }
  n = room - 4;
  if (n > t->len - t->so)
    n = t->len - t->so;
  for (;;)
    {
    if (n <= 0)
      return 0;
    for (j = 0, e = 0, nli = 0, k = t->so; j < t->nli; j++)
      {
      e += t->li[j];
      if ((e > t->so) && (e < t->so + n))
        {
        li[nli++] = e - k;
        k = e;
        }
      }
    if (4 + li_bytes(nli) + n <= room)
      break;
    n = room - 4 - li_bytes(nli);
    }
  for (j = 0, e = 0, first = 1, last = 1; j < t->nli; j++)
    {
    e += t->li[j];
    if (e == t->so)
      first = 0;
    if (e == t->so + n)
      last = 0;
    }
  if (!t->so)
    first = (t->fi >> 1) & 1;
  lsf = (t->so + n == t->len);
  if (lsf)
    last = t->fi & 1;
  fi = (first << 1) | last;
  if (!t->so)
    t->retx += 1;
  p = lsf ? rlc_poll_needed(r, n, MOD(r->vt_s - r->vt_a)) : 0;
  h = header(out, 1, p, fi, sn, 1, lsf, t->so, nli, li);
  memcpy(out + h, t->d + t->so, n);
  t->so += n;
  if (lsf)
    {
    t->so = 0;
    t->pend = 0;
    r->nb_pend -= 1;
    }
  if (p)
    rlc_poll_set(r, MOD(r->vt_s - 1), now);
  return h + n;
}

/* new data in an umd pdu, never kept */
static int um_build(t_rlc *r, uint8_t *out, int room, uint64_t now)
{
  uint8_t data[LTE_TB_MAX];
  int len, fi, nli, li[LTE_LI_MAX], h;
  rlc_late_drop(r, now);
  if ((!r->sdu.nb) || (room < 3))
    return 0;
  len = fill(r, room, 2, data, &fi, &nli, li);
  if (len <= 0)
    return 0;
  h = um_header(out, fi, r->vt_s, nli, li);
  memcpy(out + h, data, len);
  r->vt_s = MOD(r->vt_s + 1);
  return h + len;
}

/* one pdu of room bytes at most: a status, a retransmission, new data */
int rlc_build(t_rlc *r, uint8_t *out, int room, uint64_t now)
{
  uint8_t data[LTE_TB_MAX];
  t_amtx *t;
  int len, fi, nli, li[LTE_LI_MAX], sn, h, p = 0;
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
      if (r->tx[sn] && r->tx[sn]->pend)
        return retx_build(r, r->tx[sn], sn, out, room, now);
  if ((!r->sdu.nb) || (room < 3))
    return 0;
  if (MOD(r->vt_s - r->vt_a) >= LTE_WIN)
    return 0;
  len = fill(r, room, 2, data, &fi, &nli, li);
  if (len <= 0)
    return 0;
  sn = r->vt_s;
  r->vt_s = MOD(r->vt_s + 1);
  t = item_alloc(sizeof(t_amtx));
  t->d = item_alloc(len);
  memcpy(t->d, data, len);
  t->len = len;
  t->fi = fi;
  t->nli = nli;
  memcpy(t->li, li, sizeof(li));
  if (r->tx[sn])
    KOUT("ERROR %s %s: rlc sn %d in use", get_item_kind(), get_item_name(),
         sn);
  r->tx[sn] = t;
  p = rlc_poll_needed(r, len, MOD(r->vt_s - r->vt_a));
  h = header(out, 0, p, fi, sn, 0, 0, 0, nli, li);
  memcpy(out + h, data, len);
  if (p)
    rlc_poll_set(r, MOD(r->vt_s - 1), now);
  return h + len;
}

static void nack(t_rlc *r, int sn)
{
  t_amtx *t = r->tx[sn];
  if ((!t) || t->pend)
    return;
  if (t->retx >= r->max_retx)
    {
    if (!r->fail)
      lte_lost();
    r->fail = 1;
    return;
    }
  t->pend = 1;
  t->so = 0;
  r->nb_pend += 1;
}

static void status_rx(t_rlc *r, uint8_t *d, int len)
{
  t_bits b = { d, 4, len };
  int ack, e1, e2 = 0, sn, ns, na = 0, nl[LTE_WIN], i, acked;
  ack = br(&b, 10);
  e1 = br(&b, 1);
  while (e1 == 1)
    {
    ns = br(&b, 10);
    e1 = br(&b, 1);
    e2 = br(&b, 1);
    if ((ns < 0) || (e1 < 0) || (e2 < 0) || (na >= LTE_WIN))
      break;
    if (e2 && ((br(&b, 15) < 0) || (br(&b, 15) < 0)))
      break;
    nl[na++] = ns;
    }
  if ((ack < 0) || (e1 < 0) || (e2 < 0) ||
      (MOD(ack - r->vt_a) > MOD(r->vt_s - r->vt_a)))
    {
    warn_bound("a status pdu out of its window, ignored", r->who);
    return;
    }
  if (r->t_poll && (MOD(r->poll_sn - r->vt_a) < MOD(ack - r->vt_a)))
    r->t_poll = 0;
  for (sn = r->vt_a; sn != ack; sn = MOD(sn + 1))
    {
    for (i = 0, acked = 1; i < na; i++)
      if (nl[i] == sn)
        acked = 0;
    if (!r->tx[sn])
      continue;
    if (acked)
      {
      if (r->tx[sn]->pend)
        r->nb_pend -= 1;
      free(r->tx[sn]->d);
      free(r->tx[sn]);
      r->tx[sn] = NULL;
      }
    else
      nack(r, sn);
    }
  while ((r->vt_a != r->vt_s) && (!r->tx[r->vt_a]))
    r->vt_a = MOD(r->vt_a + 1);
}

static void as_put(t_rlc *r, uint8_t *d, int n)
{
  if (r->as_len + n > LTE_SDU_MAX + 8)
    {
    warn_bound("an sdu put back past its bound, dropped", r->who);
    r->as_ok = 0;
    return;
    }
  if (!r->as)
    r->as = item_alloc(LTE_SDU_MAX + 8);
  memcpy(r->as + r->as_len, d, n);
  r->as_len += n;
}

/* the sdus of a pdu whole, its first and last part joined by fi */
/* 1 when a delivery reset or freed the entity */
static int reassemble(t_rlc *r, t_amrx *x)
{
  uint32_t ep = r->epoch;
  int i, k = 0, e;
  for (i = 0; i <= x->nb; i++)
    {
    e = (i < x->nb) ? x->bnd[i] : x->len;
    if ((e < k) || (e > x->len))
      {
      warn_bound("an rlc pdu of bad length indicators, dropped", r->who);
      r->as_len = 0;
      r->as_ok = 0;
      return 0;
      }
    if ((i == 0) && x->fi_first)
      {
      if (r->as_ok)
        as_put(r, x->d + k, e - k);
      else if (!r->as_skip)
        {
        r->sdu_lost += 1;
        r->as_skip = 1;
        }
      }
    else
      {
      if (r->as_ok && r->as_len)
        r->sdu_lost += 1;
      r->as_len = 0;
      r->as_ok = 1;
      r->as_skip = 0;
      as_put(r, x->d + k, e - k);
      }
    if ((i < x->nb) || (!x->fi_last))
      {
      if (r->as_ok && r->as_len)
        {
        r->deliver(r->owner, r->lcid, r->as, r->as_len);
        if (r->epoch != ep)
          return 1;
        }
      r->as_len = 0;
      r->as_ok = 0;
      r->as_skip = 0;
      }
    k = e;
    }
  return 0;
}

/* the bytes [a, b) of x came, the parts that touch made one; 1 when it is
   whole */
int rx_part(t_rlc *r, t_amrx *x, int a, int b)
{
  int i = 0;
  while (i < x->nr)
    {
    if ((a > x->rb[i]) || (b < x->ra[i]))
      {
      i += 1;
      continue;
      }
    a = (x->ra[i] < a) ? x->ra[i] : a;
    b = (x->rb[i] > b) ? x->rb[i] : b;
    x->nr -= 1;
    x->ra[i] = x->ra[x->nr];
    x->rb[i] = x->rb[x->nr];
    }
  if (x->nr == LTE_PARTS)
    {
    warn_bound("an rlc pdu of too many parts apart, one not counted",
               r->who);
    return 0;
    }
  x->ra[x->nr] = a;
  x->rb[x->nr++] = b;
  return (x->len >= 0) && (a == 0) && (b >= x->len);
}

/* an sdu ends at e, kept in order, once */
static void bnd_add(t_amrx *x, int e)
{
  int i;
  for (i = 0; (i < x->nb) && (x->bnd[i] < e); i++);
  if ((x->nb == LTE_LI_MAX) || ((i < x->nb) && (x->bnd[i] == e)))
    return;
  memmove(x->bnd + i + 1, x->bnd + i, (x->nb - i) * sizeof(int));
  x->bnd[i] = e;
  x->nb += 1;
}

static void rx_store(t_rlc *r, int sn, int seg, int lsf, int so, int fi,
                     int nli, int *li, uint8_t *d, int n)
{
  t_amrx *x = r->rx[sn];
  int i, e;
  if (!x)
    {
    x = item_alloc(sizeof(t_amrx));
    x->sn = sn;
    x->len = -1;
    r->rx[sn] = x;
    }
  if (x->full)
    return;
  if (so + n > LTE_TB_MAX)
    {
    warn_bound("an rlc segment past its bound, dropped", r->who);
    return;
    }
  if ((so + n > x->cap) || (!x->d))
    {
    x->cap = (so + n > 0) ? so + n : 1;
    x->d = item_more(x->d, x->cap);
    }
  memcpy(x->d + so, d, n);
  if ((!seg) || (so == 0))
    x->fi_first = (fi >> 1) & 1;
  else if (!((fi >> 1) & 1))
    bnd_add(x, so);
  if ((!seg) || lsf)
    {
    x->fi_last = fi & 1;
    if (so + n > x->len)
      x->len = so + n;
    }
  else if (!(fi & 1))
    bnd_add(x, so + n);
  for (i = 0, e = so; i < nli; i++)
    {
    e += li[i];
    bnd_add(x, e);
    }
  x->full = rx_part(r, x, so, so + n);
}

static void am_rx(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  t_bits b = { d, 0, len };
  int rf, p, fi, e, sn, lsf = 0, so = 0, nli, li[LTE_LI_MAX], h;
  if (!(d[0] & 0x80))
    {
    if ((d[0] & 0x70) == 0)
      status_rx(r, d, len);
    else
      warn_bound("a control pdu of an unknown type, ignored", r->who);
    return;
    }
  br(&b, 1);
  rf = br(&b, 1);
  p = br(&b, 1);
  fi = br(&b, 2);
  e = br(&b, 1);
  sn = br(&b, 10);
  if (rf)
    {
    lsf = br(&b, 1);
    so = br(&b, 15);
    }
  nli = li_get(&b, e, li);
  h = (b.pos + 7) / 8;
  if ((sn < 0) || (so < 0) || (nli < 0) || (h > len))
    {
    warn_bound("an am pdu of a bad header, dropped", r->who);
    return;
    }
  if (p)
    r->status_due = 1;
  if ((!rlc_in_win(sn, r->vr_r)) || rlc_full(r, sn))
    return;
  rx_store(r, sn, rf, lsf, so, fi, nli, li, d + h, len - h);
  rlc_am_seen(r, sn);
  while (rlc_full(r, r->vr_r))
    {
    if (reassemble(r, r->rx[r->vr_r]))
      return;
    rlc_rx_free(r, r->vr_r);
    r->vr_r = MOD(r->vr_r + 1);
    }
  rlc_am_moved(r);
  if ((!r->t_reord) && (r->vr_h != r->vr_r))
    rlc_reord_start(r, now);
}

/* UM receive of 5.1.2.2, by the distance of an sn behind VR(UH), vr_h:
   VR(UR) vr_r, VR(UX) vr_x, the next sn to reassemble vr_ms */
static int behind(t_rlc *r, int sn)
{
  return MOD(r->vr_h - sn);
}

/* the pdus before sn put back whole, a missing one cutting the sdu it
   held; 1 when a delivery reset or freed the entity */
static int um_upto(t_rlc *r, int sn)
{
  while (behind(r, r->vr_ms) > behind(r, sn))
    {
    if (r->rx[r->vr_ms])
      {
      if (reassemble(r, r->rx[r->vr_ms]))
        return 1;
      rlc_rx_free(r, r->vr_ms);
      }
    else
      {
      if (r->as_ok && r->as_len)
        {
        r->sdu_lost += 1;
        r->as_skip = 1;
        }
      r->as_len = 0;
      r->as_ok = 0;
      }
    r->vr_ms = MOD(r->vr_ms + 1);
    }
  return 0;
}

static void um_reord(t_rlc *r, uint64_t now)
{
  if (r->t_reord && ((behind(r, r->vr_x) >= behind(r, r->vr_r)) ||
                     (behind(r, r->vr_x) > LTE_WIN)))
    r->t_reord = 0;
  if ((!r->t_reord) && behind(r, r->vr_r))
    rlc_reord_start(r, now);
}

static void um_rx(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  t_bits b = { d, 3, len };
  int fi, e, sn, nli, li[LTE_LI_MAX], h, dx;
  fi = br(&b, 2);
  e = br(&b, 1);
  sn = br(&b, 10);
  nli = li_get(&b, e, li);
  h = (b.pos + 7) / 8;
  if ((sn < 0) || (nli < 0) || (h > len))
    {
    warn_bound("an um pdu of a bad header, dropped", r->who);
    return;
    }
  dx = behind(r, sn);
  if (r->rx[sn] || ((dx >= 1) && (dx <= LTE_WIN) &&
                    (dx > behind(r, r->vr_r))))
    return;
  rx_store(r, sn, 0, 0, 0, fi, nli, li, d + h, len - h);
  if ((!dx) || (dx > LTE_WIN))
    {
    r->vr_h = MOD(sn + 1);
    if (um_upto(r, MOD(r->vr_h - LTE_WIN)))
      return;
    if (behind(r, r->vr_r) > LTE_WIN)
      r->vr_r = MOD(r->vr_h - LTE_WIN);
    }
  if (r->rx[r->vr_r])
    {
    while ((r->vr_r != r->vr_h) && r->rx[r->vr_r])
      r->vr_r = MOD(r->vr_r + 1);
    if (um_upto(r, r->vr_r))
      return;
    }
  um_reord(r, now);
}

static void um_timer(t_rlc *r, uint64_t now)
{
  int sn;
  if ((!r->t_reord) || (now < r->t_reord))
    return;
  r->t_reord = 0;
  for (sn = r->vr_x; (sn != r->vr_h) && r->rx[sn]; sn = MOD(sn + 1));
  r->vr_r = sn;
  if (um_upto(r, r->vr_r))
    return;
  um_reord(r, now);
}

void rlc_rx(t_rlc *r, uint8_t *d, int len, uint64_t now)
{
  if (rlc_tm_rx(r, d, len))
    return;
  if (len < 2)
    warn_bound("an rlc pdu shorter than its header, dropped", r->who);
  else if (r->mode == rlc_um)
    um_rx(r, d, len, now);
  else
    am_rx(r, d, len, now);
}

void rlc_timers(t_rlc *r, uint64_t now)
{
  int sn;
  if (r->mode == rlc_um)
    um_timer(r, now);
  if ((r->mode != rlc_am) || (!(r->t_reord | r->t_poll)))
    return;
  if (rlc_reord_due(r, now) && (r->vr_h != r->vr_ms))
    rlc_reord_start(r, now);
  if ((sn = rlc_poll_due(r, now)) >= 0)
    nack(r, sn);
}

/* the sdus not sent yet, whole, moved to out: what a handover forwards */
int rlc_unacked(t_rlc *r, t_pq *out)
{
  t_pk *pk;
  int n = 0;
  r->sdu_off = 0;
  while ((pk = pq_get(&(r->sdu))) != NULL)
    {
    if (pq_put(out, pk))
      {
      warn_bound("an sdu not sent past the bound of a handover, dropped",
                 r->who);
      free(pk);
      lte_lost();
      }
    else
      n += 1;
    }
  return n;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* MAC of TS 36.321 and the scheduler of the cell: the pdus of the dl-sch
   and of the ul-sch byte for byte, harq of 8 processes, random access,
   scheduling requests, buffer status, cqi; each tti the cell gives its
   prbs and its cces, proportional fair or round robin, retransmissions
   first, the mcs from the cqi and an outer loop on the harq outcome. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

#define MAX_HARQ_TX 4
#define MSG3_PRB 3
#define MSG3_MCS 4
#define RAR_DELAY 3
#define RAR_WIN 10
#define CR_TIMER 64
#define PREAMBLE_MAX 10
#define SR_PERIOD 20
#define CQI_PERIOD 40
#define BSR_PERIOD 20
#define DSR_MAX 64
#define PUCCH_MIN (-8.0)
#define PRACH_MIN (-10.0)
#define AL_COMMON 4
#define CFI_SPARE 200
#define TARGET_BLER 0.05
#define OLLA_STEP 0.001
#define OLLA_MAX 5.0
#define SR_BYTES 64


/* the slot counted, its ms, its subframe and frame; the first slot of
   its subframe; the slot in its frame. The lte: a slot a ms, mu 0 */
uint64_t tti_now(void)
{
  return g_lte.tti;
}

uint64_t ms_now(void)
{
  return g_lte.tti >> g_lte.mu;
}

int sf_first(void)
{
  return !(g_lte.tti & ((1u << g_lte.mu) - 1));
}

int sf_now(void)
{
  return (int) (ms_now() % 10);
}

int sfn_now(void)
{
  return (int) ((ms_now() / 10) % 1024);
}

int slot_now(void)
{
  return (int) (g_lte.tti % (10u << g_lte.mu));
}

/* what a slot of a cell carries in its pattern of tdd: the downlink in D
   and S, the pucch in U and in the S of an nr, the pusch and the prach in
   U; all in fdd */
enum { sl_dl, sl_pucch, sl_ul };

static int slot_has(t_enb *e, int kind, uint64_t t)
{
  char s;
  if (!e->tdd_n)
    return 1;
  s = e->tdd[t % (uint64_t) e->tdd_n];
  if (kind == sl_dl)
    return s != 'U';
  if (kind == sl_pucch)
    return (s == 'U') || ((s == 'S') && g_rat->s_pucch);
  return s == 'U';
}

/* the capture of a transport block at its receiver */
static void sky_tx(int kind, int verdict, t_tx *tx, double s, int flags,
                   uint32_t extra)
{
  sky_rec(kind, verdict, tx->c, tx->rnti, tx->u, tx->harq, tx->ntx, tx->mcs,
          tx->nprb, tx->prb0, s, flags, tx->tbs, extra, tx->d, tx->len);
}

static void sky_prach(int verdict, int c, t_prx *p)
{
  sky_rec(sk_prach, verdict, c, 0, p->u, 0, 0, 0, 6, 0, p->snr, 0, 0,
          (uint32_t) p->preamble, NULL, 0);
}

/* the first slot of that kind from t */
static uint64_t slot_next(t_enb *e, int kind, uint64_t t)
{
  while (!slot_has(e, kind, t))
    t++;
  return t;
}

/* now the first slot of that kind since n */
static int first_since(t_enb *e, int kind, uint64_t n)
{
  uint64_t t = g_lte.tti, s;
  if (n > t)
    return 0;
  for (s = n; s < t; s++)
    if (slot_has(e, kind, s))
      return 0;
  return slot_has(e, kind, t);
}

/* now the first slot of that kind since subframe sf of this frame or of
   the one before, its sfn a multiple of every; that sfn */
static int frame_occ(t_enb *e, int kind, int sf, int every, int *sfn)
{
  uint64_t fl = 10u << g_lte.mu, fs = g_lte.tti - (uint64_t) slot_now();
  int f = sfn_now(), i;
  for (i = 0; (i < 2) && (fs >= (uint64_t) i * fl); i++)
    {
    if ((((f + 1024 - i) % 1024) % every == 0) &&
        first_since(e, kind, fs - (uint64_t) i * fl +
                    ((uint64_t) sf << g_lte.mu)))
      {
      if (sfn)
        *sfn = (f + 1024 - i) % 1024;
      return 1;
      }
    }
  return 0;
}

/* now the first pucch slot since the last occasion of a period, at off */
static int pucch_occ(t_enb *e, int period, int off)
{
  uint64_t t = g_lte.tti, d = (t + (uint64_t) (period - off)) % period;
  return (t >= d) && first_since(e, sl_pucch, t - d);
}

/* an s slot: its 10 symbols of downlink of 14 */
static int nre_of_slot(t_enb *e, int nre)
{
  if (e->tdd_n && (e->tdd[g_lte.tti % (uint64_t) e->tdd_n] == 'S'))
    return nre * 10 / 14;
  return nre;
}

/* the slot of the uplink retransmission of process h of a ue, failed
   now: the first uplink slot eight on that no other process of the ue
   holds, 0 none within the ring of the cell */
static uint64_t ul_rtx(t_enb *e, t_ue *ue, int h)
{
  uint64_t t = g_lte.tti, s = slot_next(e, sl_ul, t + 8);
  int k;
  for (k = 0; k < LTE_UL_HARQ; k++)
    if ((k != h) && ((ue->ul[k].grant && (ue->ul[k].due == s)) ||
        (ue->ul[k].busy && ue->ul_nack[k] && (ue->ul[k].rtx == s))))
      {
      s = slot_next(e, sl_ul, s + 1);
      k = -1;
      if (s >= t + LTE_UL_RING)
        return 0;
      }
  return s;
}

/* the block of a process: its slot, its mcs, its prbs and what they hold */
static void harq_set(t_harq *hq, uint64_t due, int mcs, int nprb, int prb0,
                     int nre, int tbs)
{
  hq->due = due;
  hq->mcs = mcs;
  hq->nprb = nprb;
  hq->prb0 = prb0;
  hq->nre = nre;
  hq->tbs = tbs;
}

/* the block of process h on the air */
static void tx_of(t_tx *tx, t_harq *hq, int h, int c, int u, int rnti)
{
  memset(tx, 0, sizeof(t_tx));
  tx->c = c;
  tx->u = u;
  tx->rnti = rnti;
  tx->harq = h;
  tx->ntx = hq->ntx;
  tx->mcs = hq->mcs;
  tx->nprb = hq->nprb;
  tx->prb0 = hq->prb0;
  tx->nre = hq->nre;
  tx->tbs = hq->tbs;
  tx->d = hq->d;
  tx->len = hq->len;
}

/* a context of a cell: srb0 to srb2, the drb later */
static t_ctx *ctx_make(int c, int u, int rnti)
{
  static int conns;
  t_ctx *x = item_alloc(sizeof(t_ctx));
  int l;
  x->conn = ++conns;
  x->cell = c;
  x->ue = u;
  x->rnti = rnti;
  x->cqi = 5;
  x->ri = 1;
  x->ul_snr = 5.0;
  x->act_t = g_lte.now;
  x->state_t = g_lte.now;
  for (l = LTE_SRB0; l <= LTE_SRB2; l++)
    rb_init(&(x->rb[l]), l, 1, u, ctx_deliver, x);
  return x;
}

t_ctx *ctx_new(int c, int u, int rnti)
{
  if (g_lte.enb[c].ctx[u])
    ctx_free(g_lte.enb[c].ctx[u]);
  g_lte.enb[c].ctx[u] = ctx_make(c, u, rnti);
  return g_lte.enb[c].ctx[u];
}

/* the context of a msg3, its ue not known before it is heard */
static t_ctx *ctx_tmp_new(int c, int rnti)
{
  t_enb *e = &(g_lte.enb[c]);
  int k;
  for (k = 0; (k < 8) && e->tctx[k]; k++);
  if (k == 8)
    {
    warn_bound("eight msg3 contexts wait, a random access is dropped", -c);
    return NULL;
    }
  e->tctx[k] = ctx_make(c, 0, rnti);
  e->tctx[k]->state = cx_msg3;
  return e->tctx[k];
}

/* a msg3 context to the slot of its ue, an old one there freed */
void ctx_place(t_ctx *x, int u)
{
  t_enb *e = &(g_lte.enb[x->cell]);
  int k, l;
  for (k = 0; k < 8; k++)
    if (e->tctx[k] == x)
      e->tctx[k] = NULL;
  if (e->ctx[u] && (e->ctx[u] != x))
    ctx_free(e->ctx[u]);
  x->ue = u;
  for (l = 0; l < LTE_NB_LC; l++)
    x->rb[l].rlc.who = u;
  e->ctx[u] = x;
}

void ctx_free(t_ctx *x)
{
  t_enb *e;
  int l;
  if (!x)
    return;
  e = &(g_lte.enb[x->cell]);
  for (l = 0; l < LTE_NB_LC; l++)
    rb_free(&(x->rb[l]));
  pq_flush(&(x->hold[0]));
  pq_flush(&(x->hold[1]));
  if (x->ue && (e->ctx[x->ue] == x))
    {
    e->ctx[x->ue] = NULL;
    e->lost_t[x->ue] = g_lte.now;
    }
  for (l = 0; l < 8; l++)
    if (e->tctx[l] == x)
      e->tctx[l] = NULL;
  free(x);
}

static t_ctx *ctx_of_rnti(int c, int rnti)
{
  int u;
  for (u = 1; u <= g_lte.nb_uex; u++)
    if (g_lte.enb[c].ctx[u] && (g_lte.enb[c].ctx[u]->rnti == rnti))
      return g_lte.enb[c].ctx[u];
  for (u = 0; u < 8; u++)
    if (g_lte.enb[c].tctx[u] && (g_lte.enb[c].tctx[u]->rnti == rnti))
      return g_lte.enb[c].tctx[u];
  return NULL;
}

/* from 0x46, never one in use */
int rnti_alloc(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  int i;
  for (i = 0; i < 0xffff; i++)
    {
    if ((e->rnti_next < 0x46) || (e->rnti_next > 0xfff3))
      e->rnti_next = 0x46;
    if (!ctx_of_rnti(c, e->rnti_next))
      return e->rnti_next++;
    e->rnti_next++;
    }
  KOUT("ERROR %s %s: no rnti left", get_item_kind(), get_item_name());
  return 0;
}

/* the subheader of an sdu of len bytes, not the last */
static int subh_len(int len)
{
  return (len < 128) ? 2 : 3;
}

static int put_subh(uint8_t *d, int lcid, int len, int with_l)
{
  d[0] = (uint8_t) (0x20 | (lcid & 0x1f));
  if (!with_l)
    return 1;
  if (len < 128)
    {
    d[1] = (uint8_t) len;
    return 2;
    }
  d[1] = (uint8_t) (0x80 | ((len >> 8) & 0x7f));
  d[2] = (uint8_t) len;
  return 3;
}

/* the bearers by priority: the srbs, the dedicated drb, the default one */
static const int g_lcp[LTE_NB_LC] = { LTE_SRB0, LTE_SRB1, LTE_SRB2,
                                      LTE_DRB2, LTE_DRB };

/* what a pdu of room bytes holds: the ces given, then the rlc pdus of
   each bearer in the order of their priority, a padding subheader kept;
   nce ces of lcid ce[i], cel[i] bytes from ced; the elements in lc and
   ln, a ce of minus its length, their bytes in body; subh the bytes of
   the subheader of an element of that lcid and length */
int mac_gather(t_rb *rb, int room, int *ce, int nce, uint8_t *ced, int *cel,
               uint64_t now, int (*subh)(int lcid, int len), uint8_t *body,
               int *lc, int *ln, int *used)
{
  int ne = 0, hdr = 1, i, j, l, n, k, avail;
  const char *was;
  *used = 0;
  if ((room <= 0) || (room > LTE_TB_MAX))
    KOUT("ERROR %s %s: a mac pdu of %d bytes", get_item_kind(),
         get_item_name(), room);
  for (i = 0, k = 0; i < nce; i++)
    {
    if (hdr + *used + subh(ce[i], cel[i]) + cel[i] > room)
      break;
    memcpy(body + *used, ced + k, cel[i]);
    k += cel[i];
    lc[ne] = ce[i];
    ln[ne++] = -cel[i];
    *used += cel[i];
    hdr += subh(ce[i], cel[i]);
    }
  was = part("rlc");
  for (j = 0; rb && (j < LTE_NB_LC); j++)
    while (rb[(l = g_lcp[j])].on && (ne < 60))
      {
      avail = room - hdr - *used;
      avail -= subh(l, avail);
      if (avail < 2)
        break;
      n = g_rat->rlc_build(&(rb[l].rlc), body + *used, avail, now);
      if (n <= 0)
        break;
      lc[ne] = l;
      ln[ne++] = n;
      *used += n;
      hdr += subh(l, n);
      }
  part(was);
  return ne;
}

static int lte_subh(int lcid, int len)
{
  return (lcid > 10) ? 1 : subh_len(len);
}

/* TS 36.321 6.1.2: the subheaders, then the ces and the sdus, a padding
   subheader last */
int mac_pdu_build(t_rb *rb, int room, uint8_t *out, int *ce, int nce,
                  uint8_t *ced, int *cel, uint64_t now)
{
  uint8_t body[LTE_TB_MAX];
  int lc[64], ln[64], ne, used, i, off = 0;
  ne = mac_gather(rb, room, ce, nce, ced, cel, now, lte_subh, body, lc, ln,
                  &used);
  for (i = 0; i < ne; i++)
    off += put_subh(out + off, lc[i], ln[i] > 0 ? ln[i] : 0, ln[i] > 0);
  out[off++] = LC_PAD;
  memcpy(out + off, body, used);
  memset(out + off + used, 0, room - off - used);
  return room;
}

/* each sdu and ce of a pdu to its callback; -1 a bad pdu */
int mac_pdu_parse(uint8_t *d, int len, int ul,
                  void (*sdu)(void *, int, uint8_t *, int),
                  void (*ce)(void *, int, uint8_t *, int), void *ctx)
{
  int lc[64], ln[64], ne = 0, p = 0, e = 1, lcid, l, i, fix, tot = 0;
  while (e && (p < len) && (ne < 64))
    {
    e = (d[p] >> 5) & 1;
    lcid = d[p] & 0x1f;
    p += 1;
    if (lcid == LC_PAD)
      {
      l = e ? 0 : -1;
      }
    else if (lcid <= 10)
      {
      if (!e)
        l = -1;
      else if (p >= len)
        return -1;
      else if (d[p] & 0x80)
        {
        if (p + 1 >= len)
          return -1;
        l = ((d[p] & 0x7f) << 8) | d[p + 1];
        p += 2;
        }
      else
        l = d[p++];
      }
    else
      {
      fix = ul ? ((lcid == LC_PHR) ? 1 : (lcid == LC_CRNTI) ? 2 :
                  ((lcid == LC_TBSR) || (lcid == LC_SBSR)) ? 1 :
                  (lcid == LC_LBSR) ? 3 : -1) :
                 ((lcid == LC_CR) ? 6 : (lcid == LC_TA) ? 1 :
                  (lcid == 30) ? 0 : -1);
      if (fix < 0)
        return -1;
      l = fix;
      }
    lc[ne] = lcid;
    ln[ne++] = l;
    }
  for (i = 0; i < ne; i++)
    {
    l = ln[i];
    if (l < 0)
      l = (lc[i] == LC_PAD) ? 0 : len - p - tot;
    if ((l < 0) || (p + tot + l > len))
      return -1;
    if ((lc[i] <= 10) && l)
      sdu(ctx, lc[i], d + p + tot, l);
    else if ((lc[i] > 10) && (lc[i] != LC_PAD) && ce)
      ce(ctx, lc[i], d + p + tot, l);
    tot += l;
    }
  return 0;
}

static void ue_ra_tti(int u);

static t_ue *ue_of(void *owner)
{
  return (t_ue *) owner;
}

/* an rlc sdu of the ue: rrc, or an ip packet for its lan; that of a leg
   for the lan of its ue */
void ue_deliver(void *owner, int lcid, uint8_t *d, int len)
{
  t_ue *ue = ue_of(owner);
  const char *was;
  uint8_t sdu[LTE_SDU_MAX + 16];
  int n, u = ue_main(ue->id);
  if (lcid == LTE_SRB0)
    {
    ue_rrc_rx(ue->id, lcid, d, len);
    return;
    }
  was = part("pdcp");
  n = pdcp_rx(&(ue->rb[lcid].pdcp), lcid, d, len, sdu);
  part(was);
  if (n == -2)
    warn_bound("a pdcp control pdu at the ue, ignored", u);
  else if (n < 0)
    warn_bound("a pdcp pdu the ue cannot read, dropped", u);
  else if (lcid >= LTE_DRB)
    {
    g_lte.ue[u].rate_dl_b += n;
    if (lcid == LTE_DRB2)
      ue->b_rx += 1;
    modem_tx_ip(u, sdu, n);
    }
  else
    ue_rrc_rx(ue->id, lcid, sdu, n);
}

/* an rlc sdu of the cell side: rrc, or an ip packet for the core; at a
   gnb that of a leg, its activity that of its ue at the enb */
void ctx_deliver(void *owner, int lcid, uint8_t *d, int len)
{
  t_ctx *x = (t_ctx *) owner, *y;
  const char *was;
  uint8_t sdu[LTE_SDU_MAX + 16];
  int n, u = ue_main(x->ue);
  x->act_t = g_lte.now;
  if ((u != x->ue) && x->ho_peer &&
      ((y = g_lte.enb[x->ho_peer].ctx[u]) != NULL))
    y->act_t = g_lte.now;
  if (lcid == LTE_SRB0)
    {
    enb_rrc_rx(x->cell, x, lcid, d, len);
    return;
    }
  was = part("pdcp");
  n = pdcp_rx(&(x->rb[lcid].pdcp), lcid, d, len, sdu);
  part(was);
  if (n == -2)
    warn_bound("a pdcp control pdu at the cell, ignored", u);
  else if (n < 0)
    warn_bound("a pdcp pdu the cell cannot read, dropped", u);
  else if (lcid >= LTE_DRB)
    {
    x->rx_bytes += n;
    g_lte.enb[x->cell].rate_ul_b += n;
    s1_send(s1_gtpu, x->cell, 0, u, 0, 0,
            (lcid == LTE_DRB2) ? x->teid_ul2 : x->teid_ul, sdu, n);
    }
  else
    enb_rrc_rx(x->cell, x, lcid, sdu, n);
}

static int ue_ul_pending(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int l, n = 0;
  for (l = 0; l < LTE_NB_LC; l++)
    if (ue->rb[l].on)
      n += g_rat->rlc_pending(&(ue->rb[l].rlc), g_lte.now);
  return n;
}

/* an uplink process of a ue done with, a grant to come kept */
static void ul_end(t_ue *ue, int h)
{
  ue->ul[h].busy = 0;
  ue->ul[h].ntx = 0;
  ue->ul_nack[h] = 0;
}

static void ul_clear(t_ue *ue)
{
  int h;
  for (h = 0; h < LTE_UL_HARQ; h++)
    {
    ul_end(ue, h);
    ue->ul[h].grant = 0;
    }
}

/* the mac of a ue to its start: harq, grants, random access */
void ue_mac_reset(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int h;
  for (h = 0; h < LTE_DL_HARQ; h++)
    {
    ue->dl[h].busy = 0;
    ue->dl[h].comb = 0;
    ue->dl_ndi[h] = -1;
    ue->dl_fb[h] = -1;
    }
  ul_clear(ue);
  ue->sr = 0;
  ue->sr_count = 0;
  ue->bsr_due = 1;
  ue->ra = ra_none;
}

/* the uplink control of a ue reaches its cell */
static int pucch_ok(int u, int c)
{
  return (!link_cut(u)) && (pucch_snr(u, c) >= PUCCH_MIN);
}

static void olla(double *off, int ack, int mcs)
{
  double inc = OLLA_STEP, dec = (1.0 - TARGET_BLER) * OLLA_STEP / TARGET_BLER;
  if (ack && (mcs < 28))
    *off += inc;
  else if ((!ack) && (mcs > 0))
    *off -= dec;
  if (*off > OLLA_MAX)
    *off = OLLA_MAX;
  if (*off < -OLLA_MAX)
    *off = -OLLA_MAX;
}

static int cqi_used(int cqi, double off)
{
  double v = cqi + off;
  if (v < 0)
    return 0;
  if (v > 15)
    return 15;
  return (int) floor(v);
}

/* each tti of a ue: the harq feedback due, its cqi and its scheduling
   request at their occasions, its random access */
void ue_mac_tti(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_enb *e;
  t_ctx *x;
  int h, c = ue->cell, cqi, pend;
  uint64_t t = g_lte.tti;
  double s;
  if ((!ue->power) || (c < 1))
    return;
  part("rlc");
  for (h = 0; h < LTE_NB_LC; h++)
    if (ue->rb[h].on)
      g_rat->rlc_timers(&(ue->rb[h].rlc), g_lte.now);
  part("ue_mac");
  ue_ra_tti(u);
  e = &(g_lte.enb[c]);
  x = e->ctx[u];
  for (h = 0; h < LTE_DL_HARQ; h++)
    if ((ue->dl_fb[h] >= 0) && (ue->dl_fb_t[h] == t))
      {
      if (x && (x->rnti == ue->rnti || x->rnti == ue->tc_rnti) &&
          x->dl[h].busy && (x->dl[h].fb < 0) && pucch_ok(u, c))
        {
        x->dl[h].fb = ue->dl_fb[h];
        olla(&(x->cqi_off), ue->dl_fb[h], x->dl[h].mcs);
        }
      ue->dl_fb[h] = -1;
      }
  if ((ue->rrc != rrc_conn) || (ue->ra != ra_none))
    return;
  if (x && (x->rnti != ue->rnti))
    x = NULL;
  if (x && pucch_occ(e, CQI_PERIOD, ue->rnti % CQI_PERIOD))
    {
    s = dl_sinr(u, c, 1);
    cqi = g_rat->cqi_of_sinr(s);
    if (pucch_ok(u, c))
      {
      x->cqi = cqi;
      x->ri = ((g_lte.enb[c].tm >= 3) && (s > 10.0)) ? 2 : 1;
      sky_rec(sk_pucch, vd_ok, c, ue->rnti, u, 0, 0, 0, 1, 0,
              pucch_snr(u, c), 1, 0, (uint32_t) cqi, NULL, 0);
      }
    }
  pend = ue_ul_pending(u);
  if (pend && (!ue->sr))
    {
    for (h = 0; h < LTE_UL_HARQ; h++)
      if (ue->ul[h].grant || ue->ul[h].busy)
        break;
    if (h == LTE_UL_HARQ)
      ue->sr = 1;
    }
  if (ue->sr && pucch_occ(e, SR_PERIOD, ue->rnti % SR_PERIOD))
    {
    ue->sr_count += 1;
    if (ue->sr_count > DSR_MAX)
      {
      ue->sr = 0;
      ue->sr_count = 0;
      ue_ra_start(u, 0);
      return;
      }
    if (x && pucch_ok(u, c))
      {
      x->sr = 1;
      sky_rec(sk_pucch, vd_ok, c, ue->rnti, u, 0, 0, 0, 1, 0,
              pucch_snr(u, c), 2, 0, 0, NULL, 0);
      }
    }
}

/* the buffers after this pdu: lcg 0 the srbs, lcg 1 the dedicated drb,
   lcg 3 the default one; its bsr ce by the rules of the rat */
static int bsr_ce(t_ue *ue, uint8_t *d, int *lcid)
{
  int b[4] = { 0, 0, 0, 0 }, l;
  for (l = LTE_SRB1; l <= LTE_SRB2; l++)
    if (ue->rb[l].on)
      b[0] += g_rat->rlc_pending(&(ue->rb[l].rlc), g_lte.now);
  if (ue->rb[LTE_DRB2].on)
    b[1] = g_rat->rlc_pending(&(ue->rb[LTE_DRB2].rlc), g_lte.now);
  if (ue->rb[LTE_DRB].on)
    b[3] = g_rat->rlc_pending(&(ue->rb[LTE_DRB].rlc), g_lte.now);
  return g_rat->bsr_ce(b, d, lcid);
}

/* TS 36.321 6.1.3.1: short when one lcg has data, long else */
int lte_bsr_ce(int *b, uint8_t *d, int *lcid)
{
  int g, nb = 0, last = 3;
  for (g = 0; g < 4; g++)
    if (b[g])
      {
      nb += 1;
      last = g;
      }
  if (nb > 1)
    {
    *lcid = LC_LBSR;
    d[0] = (uint8_t) ((bsr_index(b[0]) << 2) | (bsr_index(b[1]) >> 4));
    d[1] = (uint8_t) (((bsr_index(b[1]) & 0xf) << 4) | (bsr_index(b[2]) >> 2));
    d[2] = (uint8_t) (((bsr_index(b[2]) & 3) << 6) | bsr_index(b[3]));
    return 3;
    }
  *lcid = LC_SBSR;
  d[0] = (uint8_t) ((last << 6) | bsr_index(b[last]));
  return 1;
}

/* the pusch a ue sends this tti: a new tb or a retransmission */
void ue_tti_tx(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_harq *hq;
  t_enb *e;
  uint64_t t = g_lte.tti;
  uint8_t ced[16];
  int h, ce[4], cel[4], nce = 0, n, lcid, off = 0;
  if ((!ue->power) || (ue->cell < 1))
    return;
  for (h = 0; h < LTE_UL_HARQ; h++)
    if ((ue->ul[h].grant && (ue->ul[h].due == t)) ||
        (ue->ul[h].busy && ue->ul_nack[h] && (ue->ul[h].rtx == t)))
      break;
  if (h == LTE_UL_HARQ)
    return;
  hq = &(ue->ul[h]);
  e = &(g_lte.enb[ue->cell]);
  if (hq->grant && (hq->due == t))
    {
    hq->grant = 0;
    if (hq->ntx == 0)
      {
      if ((ue->ra == ra_msg3) && ue->rnti)
        {
        ce[nce] = LC_CRNTI;
        put16(ced + off, ue->rnti);
        cel[nce++] = 2;
        off += 2;
        }
      if (ue->bsr_due || (t >= ue->bsr_t))
        {
        n = bsr_ce(ue, ced + off, &lcid);
        ce[nce] = lcid;
        cel[nce++] = n;
        off += n;
        }
      hq->len = g_rat->mac_pdu_build(ue->rb, hq->tbs / 8, hq->d, ce, nce, ced,
                                     cel, g_lte.now);
      ue->bsr_due = 0;
      ue->bsr_t = t + BSR_PERIOD;
      ue->sr = 0;
      ue->sr_count = 0;
      hq->busy = 1;
      }
    }
  /* given up after its last transmission, a cell not following it */
  else if (hq->ntx >= MAX_HARQ_TX)
    {
    ul_end(ue, h);
    lte_lost();
    return;
    }
  hq->ntx += 1;
  hq->due = t;
  ue->ul_nack[h] = 0;
  if (ue->ra == ra_msg3)
    {
    ue->ra = ra_wait_msg4;
    ue->ra_t = t;
    if (ue->ra_dedicated)
      ue_ra_done(u);
    }
  if (e->nb_ultx >= LTE_MAX_UE)
    KOUT("ERROR %s %s: %d pusch in one tti", get_item_kind(), get_item_name(),
         e->nb_ultx);
  /* a msg3 on the temporary c-rnti, its c-rnti inside */
  tx_of(&(e->ultx[e->nb_ultx++]), hq, h, ue->cell, u,
        ((ue->ra == ra_wait_msg4) || (!ue->rnti)) ? ue->tc_rnti : ue->rnti);
  g_lte.ue[ue_main(u)].rate_ul_b += hq->len;
}

typedef struct t_rxctx
{
  t_ctx *x;
  int crnti;
} t_rxctx;

static void ctx_sdu(void *p, int lcid, uint8_t *d, int len)
{
  t_rxctx *r = (t_rxctx *) p;
  t_ctx *x = r->x;
  const char *was;
  if (r->crnti && (r->crnti != x->rnti))
    return;
  if ((lcid < LTE_NB_LC) && x->rb[lcid].on)
    {
    was = part("rlc");
    g_rat->rlc_rx(&(x->rb[lcid].rlc), d, len, g_lte.now);
    part(was);
    }
  else
    warn_bound("an uplink sdu of a bearer not set up, dropped",
               x ? x->ue : 0);
}

static void ctx_ce(void *p, int lcid, uint8_t *d, int len)
{
  t_rxctx *r = (t_rxctx *) p;
  t_ctx *x = r->x, *y;
  if (lcid == LC_CRNTI)
    {
    r->crnti = get16(d);
    y = ctx_of_rnti(x->cell, r->crnti);
    if (!y)
      warn_bound("a msg3 of a c-rnti the cell does not know, dropped", x->ue);
    else if (y != x)
      {
      if (x->state == cx_msg3)
        x->state = cx_gone;
      y->sr = 1;
      r->x = y;
      }
    }
  else if ((lcid == LC_SBSR) || (lcid == LC_TBSR) || (lcid == LC_LBSR))
    g_rat->bsr_read(lcid, d, len, x->bsr);
}

void lte_bsr_read(int lcid, uint8_t *d, int len, int *bsr)
{
  (void) len;
  if ((lcid == LC_SBSR) || (lcid == LC_TBSR))
    {
    memset(bsr, 0, 4 * sizeof(int));
    bsr[d[0] >> 6] = bsr_bytes(d[0] & 0x3f);
    }
  else
    {
    bsr[0] = bsr_bytes(d[0] >> 2);
    bsr[1] = bsr_bytes(((d[0] & 3) << 4) | (d[1] >> 4));
    bsr[2] = bsr_bytes(((d[1] & 0xf) << 2) | (d[2] >> 6));
    bsr[3] = bsr_bytes(d[2] & 0x3f);
    }
}

/* a pusch decoded */
static void ul_decoded(t_ctx *x, t_tx *tx)
{
  t_rxctx r = { x, 0 };
  if (g_rat->mac_pdu_parse(tx->d, tx->len, 1, ctx_sdu, ctx_ce, &r))
    {
    warn_bound("an uplink mac pdu of a bad header, dropped", x->ue);
    return;
    }
  r.x->act_t = g_lte.now;
}

/* the nack of a pusch to its ue: its retransmission eight slots on, the
   next uplink slot free in tdd; given up when none is in the ring */
static void ul_nack(t_enb *e, int u, int h)
{
  t_ue *ue = &(g_lte.ue[u]);
  ue->ul_nack[h] = 1;
  ue->ul[h].rtx = ul_rtx(e, ue, h);
  if (!ue->ul[h].rtx)
    {
    warn_bound("an uplink retransmission past the ring of its cell, given "
               "up", u);
    ul_end(ue, h);
    }
}

/* the pusch of this tti at the cell: decoded or not, msg3 of the same
   grant colliding, the stronger kept by 3 dB */
static void enb_ul_rx(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  t_tx *tx;
  t_ctx *x;
  t_ue *ue;
  t_harq *hq;
  uint64_t t = g_lte.tti;
  double snr, second;
  int i, j, ok, win;
  for (i = 0; i < e->nb_ultx; i++)
    {
    tx = &(e->ultx[i]);
    if (tx->u < 0)
      continue;
    ue = &(g_lte.ue[tx->u]);
    x = ctx_of_rnti(c, tx->rnti);
    hq = x ? &(x->ul[tx->harq]) : NULL;
    snr = link_cut(tx->u) ? -100.0 : ul_snr_re(tx->u, c, tx->nprb);
    tx->sinr = snr;
    win = 1;
    second = -1000;
    for (j = 0; j < e->nb_ultx; j++)
      if ((j != i) && (e->ultx[j].u >= 0) && (e->ultx[j].rnti == tx->rnti))
        {
        double o = ul_snr_re(e->ultx[j].u, c, e->ultx[j].nprb);
        if (o > second)
          second = o;
        if (o > snr)
          win = 0;
        }
    if (second > -1000)
      {
      e->coll += 1;
      if (snr - second < 3.0)
        win = 0;
      }
    if ((!x) || (!hq->busy) || (hq->due != t) || (!win))
      {
      sky_tx(sk_ul, win ? vd_miss : vd_coll, tx, snr, 0, 0);
      ul_nack(e, tx->u, tx->harq);
      continue;
      }
    if (x->state == cx_msg3)
      x->ue = tx->u;
    hq->comb += lin(snr);
    ok = (rnd_u() >= bler(db_of(hq->comb), hq->tbs, hq->nre));
    if (tx->ntx <= 1)
      {
      e->ul_first += 1;
      e->ul_first_lost += !ok;
      }
    e->ul_tb += 1;
    if (x->state != cx_msg3)
      x->ul_snr = 0.95 * x->ul_snr + 0.05 * snr;
    olla(&(x->ul_off), ok, hq->mcs);
    sky_tx(sk_ul, ok ? vd_ok : vd_lost, tx, snr, 0, 0);
    if (ok)
      {
      hq->busy = 0;
      ul_end(ue, tx->harq);
      ul_decoded(x, tx);
      if ((x->state == cx_ho_in) && cell_gnb(c))
        gnb_ue_connected(c, x);
      }
    else
      {
      e->ul_lost += 1;
      if (hq->ntx < MAX_HARQ_TX)
        ul_nack(e, tx->u, tx->harq);
      if ((hq->ntx >= MAX_HARQ_TX) || (!ue->ul_nack[tx->harq]))
        {
        hq->busy = 0;
        ul_end(ue, tx->harq);
        lte_lost();
        if (x->state == cx_msg3)
          x->state = cx_gone;
        }
      else
        {
        hq->ntx += 1;
        hq->due = ue->ul[tx->harq].rtx;
        for (j = hq->prb0; j < hq->prb0 + hq->nprb; j++)
          e->ulmap[hq->due % LTE_UL_RING][j] = 1;
        }
      }
    }
  memset(e->ulmap[t % LTE_UL_RING], 0, sizeof(e->ulmap[0]));
  for (i = 1; i <= g_lte.nb_uex; i++)
    if (e->ctx[i] && (e->ctx[i]->state == cx_gone) &&
        (g_lte.now >= e->ctx[i]->gone_t))
      ctx_free(e->ctx[i]);
  for (i = 0; i < 8; i++)
    if (e->tctx[i] && ((e->tctx[i]->state == cx_gone) ||
        (g_lte.now > e->tctx[i]->state_t + 100000)))
      ctx_free(e->tctx[i]);
}

/* the preambles of this tti: one rar per preamble heard, a collision of
   two ues on one preamble unknown to the cell */
static void enb_prach_rx(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  t_rar *r;
  t_ctx *x;
  int i, j, k, best, n;
  for (i = 0; i < e->nb_prx; i++)
    {
    if (e->prx[i].u < 0)
      continue;
    for (j = i + 1, best = i, n = 1; j < e->nb_prx; j++)
      if (e->prx[j].preamble == e->prx[i].preamble)
        {
        n += 1;
        if (e->prx[j].snr > e->prx[best].snr)
          best = j;
        }
    for (j = i; j < e->nb_prx; j++)
      if ((e->prx[j].preamble == e->prx[i].preamble) && (j != best))
        {
        sky_prach((e->prx[j].snr < PRACH_MIN) ? vd_miss : vd_coll, c,
                  &(e->prx[j]));
        if (j > i)
          e->prx[j].u = -1;
        }
    if (n > 1)
      e->coll += 1;
    if (e->prx[best].snr < PRACH_MIN)
      {
      sky_prach(vd_miss, c, &(e->prx[best]));
      continue;
      }
    e->prach += 1;
    sky_prach(vd_ok, c, &(e->prx[best]));
    /* dedicated: the context of its handover, else no answer */
    x = (e->prx[best].preamble >= 52) ? e->ctx[e->prx[best].u] : NULL;
    if ((e->prx[best].preamble >= 52) && ((!x) || (x->state != cx_ho_in)))
      {
      KTRC("%s %s: ue%d at %s%d, the preamble of a handover the cell no "
           "longer awaits, not answered", get_item_kind(), get_item_name(),
           e->prx[best].u, g_rat->cell, c);
      continue;
      }
    for (k = 0; (k < 8) && e->rar[k].used; k++);
    if (k == 8)
      {
      warn_bound("eight random access responses wait, a preamble is "
                 "dropped", -c);
      continue;
      }
    r = &(e->rar[k]);
    memset(r, 0, sizeof(t_rar));
    r->used = 1;
    r->preamble = e->prx[best].preamble;
    r->t_prach = g_lte.tti;
    r->ue = e->prx[best].u;
    r->ta = 0;
    r->tc_rnti = x ? x->rnti : rnti_alloc(c);
    }
  e->nb_prx = 0;
}

/* first prb of n free contiguous in a uplink map, the pucch edges out */
static int ul_find(t_enb *e, uint8_t *map, int n)
{
  int edge = (e->nprb >= 25) ? 2 : 1, p, k;
  for (p = edge; p + n <= e->nprb - edge; p++)
    {
    for (k = 0; (k < n) && (!map[p + k]); k++);
    if (k == n)
      return p;
    }
  return -1;
}

/* riv of TS 36.213 8.1.1 and of TS 38.214 5.1.2.2.2 */
int riv(int n, int start, int len)
{
  if ((len - 1) <= n / 2)
    return n * (len - 1) + start;
  return n * (n - len + 1) + (n - 1 - start);
}

int riv_dec(int n, int v, int *start, int *len)
{
  int a, b;
  if (n < 1)
    return -1;
  a = v / n;
  b = v % n;
  *len = (a + b < n) ? a + 1 : n - a + 1;
  *start = (a + b < n) ? b : n - 1 - b;
  return 0;
}

/* TS 36.213 6.2: the grant of a msg3, 20 bits: hopping, its riv, its
   mcs, its tpc 0 dB, no delay, no csi */
uint32_t lte_grant_of(int nprb, int prb0, int len, int mcs)
{
  return ((uint32_t) (riv(nprb, prb0, len) & 0x3ff) << 9) | ((mcs & 0xf) << 5) |
         (3 << 2);
}

int lte_grant_dec(int nprb, uint32_t grant, int *start, int *len, int *mcs)
{
  *mcs = (grant >> 5) & 0xf;
  return riv_dec(nprb, (grant >> 9) & 0x3ff, start, len);
}

/* TS 36.321 6.1.5: the subheaders E T RAPID, then each rar: TA of 11
   bits, the grant, the TC-RNTI */
int lte_rar_put(uint8_t *pdu, int n, int *rapid, int *ta, uint32_t *grant,
                int *tc_rnti)
{
  int j, pos;
  for (j = 0; j < n; j++)
    pdu[j] = (uint8_t) (((j + 1 < n) ? 0x80 : 0) | 0x40 | (rapid[j] & 0x3f));
  for (j = 0, pos = n; j < n; j++, pos += 6)
    {
    pdu[pos] = (uint8_t) ((ta[j] >> 4) & 0x7f);
    pdu[pos + 1] = (uint8_t) (((ta[j] & 0x0f) << 4) |
                              ((grant[j] >> 16) & 0x0f));
    pdu[pos + 2] = (uint8_t) (grant[j] >> 8);
    pdu[pos + 3] = (uint8_t) grant[j];
    put16(pdu + pos + 4, tc_rnti[j]);
    }
  return pos;
}

/* 1 and the grant and tc-rnti of the rar of that preamble, 0 none */
int lte_rar_get(uint8_t *d, int len, int preamble, uint32_t *grant,
                int *tc_rnti)
{
  uint8_t *r;
  int n = 0, k;
  while ((n < len) && (d[n] & 0x80))
    n++;
  n += 1;
  for (k = 0; (k < n) && (n + 6 * k + 6 <= len); k++)
    if ((d[k] & 0x3f) == preamble)
      {
      r = d + n + 6 * k;
      *grant = ((uint32_t) (r[1] & 0x0f) << 16) | (r[2] << 8) | r[3];
      *tc_rnti = get16(r + 4);
      return 1;
      }
  return 0;
}

/* sib1 in subframe 5, the other si in subframe 0: the plmn, the tac, the
   cell identity, the pci, the earfcn; the tdd-Config of a sib1 of band 40,
   its configuration and its special subframe 7, 10 symbols down */
int lte_sib_put(uint8_t *sib, int c, int sib1)
{
  t_enb *e = &(g_lte.enb[c]);
  sib[0] = sib1 ? 1 : 2;
  plmn_bytes(g_lte.mcc, g_lte.mnc, sib + 1);
  put16(sib + 4, g_lte.tac);
  put32(sib + 6, (uint32_t) ((0x19b << 8) | c));
  put16(sib + 10, e->pci);
  put16(sib + 12, e->earfcn);
  if ((!sib1) || (!e->tdd_n))
    return 14;
  sib[14] = (uint8_t) e->tdd_cfg;
  sib[15] = 7;
  return 16;
}

/* the aggregation level of a cqi, no more than the cces of the cell */
static int al_of(t_enb *e, int cqi)
{
  int al = cce_al(g_rat->cqi_eff[cqi]);
  while ((al > 1) && (al > e->ncce))
    al /= 2;
  return al;
}

static int cce_take(t_enb *e, int al)
{
  if (e->cce_used + al > e->ncce)
    {
    e->pdcch_full += 1;
    return -1;
    }
  e->cce_used += al;
  return 0;
}

/* the prbs of the rbg from g, none when one is taken */
static int rbg_free(t_enb *e, int g, int p)
{
  int k, n = (g + p < e->nprb) ? p : e->nprb - g;
  for (k = 0; (k < n) && (!e->dlmap[g + k]); k++);
  return (k == n) ? n : 0;
}

/* the prbs of a dl allocation: free rbgs from the first, at least need */
static int dl_take(t_enb *e, int need, int *prb0)
{
  int p = g_rat->rbg_size(e->nprb), g, k, n = 0;
  *prb0 = -1;
  for (g = 0; (g < e->nprb) && (n < need); g += p)
    if ((k = rbg_free(e, g, p)))
      {
      memset(e->dlmap + g, 1, k);
      n += k;
      if (*prb0 < 0)
        *prb0 = g;
      }
  return n;
}

/* the prbs of the rbgs wholly free */
static int dl_free_rbg(t_enb *e)
{
  int p = g_rat->rbg_size(e->nprb), g, n = 0;
  for (g = 0; g < e->nprb; g += p)
    n += rbg_free(e, g, p);
  return n;
}

/* a common transmission, si, paging or rar, of nprb prbs; -1 no room */
static int dl_common(int c, int nprb, int rk, int rnti, t_tx *tx)
{
  t_enb *e = &(g_lte.enb[c]);
  int n, prb0;
  if (cce_take(e, AL_COMMON))
    return -1;
  n = dl_take(e, nprb, &prb0);
  if (n <= 0)
    {
    e->cce_used -= AL_COMMON;
    return -1;
    }
  memset(tx, 0, sizeof(t_tx));
  tx->c = c;
  tx->rk = rk;
  tx->rnti = rnti;
  tx->ntx = 1;
  tx->mcs = 2;
  tx->nprb = n;
  tx->prb0 = prb0;
  tx->nre = nre_of_slot(e, g_rat->nre_dl(e->nprb, prb0, n, e->cfi,
                                         (e->tm >= 2) ? 2 : 1, sf_now()));
  tx->tbs = g_rat->tb_bits(2, n, tx->nre, 0);
  return 0;
}

static void dl_common_sent(t_tx *tx, uint8_t *pdu, int len)
{
  tx->d = pdu;
  tx->len = len;
  sky_tx(sk_dl, vd_ok, tx, 0, tx->rk << 1, 0);
  g_lte.enb[tx->c].dl_tb += 1;
}

/* the rar of the preambles of one occasion to the ues that sent one: a
   subheader E T RAPID each, then TA, the grant of the msg3, TC-RNTI */
static void dl_rar(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  uint8_t pdu[64];
  t_tx tx;
  t_ctx *x;
  int k, j, n = 0, ul0[8], idx[8], h, u, nre;
  int rapid[8], ta[8], tc[8];
  t_ctx *xs[8];
  uint32_t grant[8];
  uint64_t t = g_lte.tti, tp = 0, m = slot_next(e, sl_ul, t + 6);
  for (k = 0; k < 8; k++)
    if (e->rar[k].used && (t >= e->rar[k].t_prach + RAR_DELAY))
      {
      tp = e->rar[k].t_prach;
      break;
      }
  if (k == 8)
    return;
  if (t >= tp + RAR_DELAY + RAR_WIN)
    {
    for (k = 0; k < 8; k++)
      if (e->rar[k].used && (e->rar[k].t_prach == tp))
        {
        e->rar[k].used = 0;
        warn_bound("a random access response not sent in its window, "
                   "dropped", -c);
        }
    return;
    }
  if (dl_common(c, 2, rk_ra, 2, &tx))
    return;
  for (k = 0; k < 8; k++)
    {
    if ((!e->rar[k].used) || (e->rar[k].t_prach != tp))
      continue;
    e->rar[k].used = 0;
    ul0[n] = ul_find(e, e->ulmap[m % LTE_UL_RING], MSG3_PRB);
    if (ul0[n] < 0)
      {
      warn_bound("no prb for a msg3, a random access response dropped", -c);
      continue;
      }
    xs[n] = ctx_of_rnti(c, e->rar[k].tc_rnti);
    if (!xs[n])
      xs[n] = ctx_tmp_new(c, e->rar[k].tc_rnti);
    if (!xs[n])
      continue;
    for (j = ul0[n]; j < ul0[n] + MSG3_PRB; j++)
      e->ulmap[m % LTE_UL_RING][j] = 1;
    idx[n++] = k;
    }
  for (j = 0; j < n; j++)
    {
    k = idx[j];
    x = xs[j];
    h = (int) (m % LTE_UL_HARQ);
    memset(&(x->ul[h]), 0, sizeof(t_harq) - LTE_TB_MAX);
    x->ul[h].busy = 1;
    x->ul[h].ntx = 1;
    nre = g_rat->nre_ul(MSG3_PRB);
    harq_set(&(x->ul[h]), m, MSG3_MCS, MSG3_PRB, ul0[j], nre,
             g_rat->tb_bits(MSG3_MCS, MSG3_PRB, nre, 1));
    x->msg3_harq = h;
    x->state_t = g_lte.now;
    rapid[j] = e->rar[k].preamble;
    ta[j] = e->rar[k].ta;
    tc[j] = e->rar[k].tc_rnti;
    grant[j] = g_rat->grant_of(e->nprb, ul0[j], MSG3_PRB, MSG3_MCS);
    }
  if (!n)
    {
    e->cce_used -= AL_COMMON;
    for (k = tx.prb0; k < tx.prb0 + tx.nprb; k++)
      e->dlmap[k] = 0;
    return;
    }
  memset(pdu, 0, sizeof(pdu));
  dl_common_sent(&tx, pdu, g_rat->rar_put(pdu, n, rapid, ta, grant, tc));
  for (u = 1; u <= g_lte.nb_uex; u++)
    if ((g_lte.ue[u].ra == ra_wait_rar) && (g_lte.ue[u].cell == c) &&
        (g_lte.ue[u].ra_t == tp))
      {
      tx.u = u;
      tx.sinr = dl_sinr(u, c, 0);
      ue_rx_dl(&tx);
      }
}

/* the paging of this paging occasion, subframe 9, of T 128 frames; in tdd
   the first downlink slot from there */
static void dl_paging(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  uint8_t pdu[64];
  t_tx tx;
  int u, n = 0, pos = 2, any = 0, sfn;
  if (!frame_occ(e, sl_dl, 9, 1, &sfn))
    return;
  for (u = 1; u <= g_lte.nb_ue; u++)
    if (e->page[u] && ((sfn % 128) == (g_lte.ue[u].id % 1024) % 128))
      any = 1;
  if (!any)
    return;
  if (dl_common(c, 2, rk_p, 0xfffe, &tx))
    {
    warn_bound("no room for a paging, left to the next occasion", -c);
    return;
    }
  memset(pdu, 0, sizeof(pdu));
  pdu[0] = rr_paging;
  for (u = 1; u <= g_lte.nb_ue; u++)
    if (e->page[u] && ((sfn % 128) == (g_lte.ue[u].id % 1024) % 128) &&
        (pos + 5 <= (int) sizeof(pdu)))
      {
      if ((e->page[u] == 2) && e->ctx[u])
        {
        pdu[pos] = 0x1b;
        put32(pdu + pos + 1, e->ctx[u]->irnti);
        }
      else
        {
        pdu[pos] = 0x1a;
        put32(pdu + pos + 1, g_lte.emm[u].mtmsi);
        }
      pos += 5;
      n += 1;
      if (g_lte.now >= e->page_until[u])
        e->page[u] = 0;
      }
  pdu[1] = (uint8_t) n;
  dl_common_sent(&tx, pdu, pos);
  for (u = 1; u <= g_lte.nb_ue; u++)
    if (((g_lte.ue[u].rrc == rrc_idle) ||
         (g_lte.ue[u].rrc == rrc_inactive)) && (g_lte.ue[u].cell == c) &&
        ((sfn % 128) == (g_lte.ue[u].id % 1024) % 128))
      {
      tx.u = u;
      tx.sinr = dl_sinr(u, c, 0);
      ue_rx_dl(&tx);
      }
}

/* sib1 every 20 ms in subframe 5, the other si every 160 ms in 0; in
   tdd the first downlink slot from there */
static void dl_si(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  uint8_t sib[32];
  t_tx tx;
  int sib1 = frame_occ(e, sl_dl, 5, 2, NULL);
  if ((!sib1) && (!frame_occ(e, sl_dl, 0, 16, NULL)))
    return;
  if (dl_common(c, (e->nprb >= 25) ? 4 : 2, rk_si, 0xffff, &tx))
    {
    warn_bound("no room for a system information, not sent", -c);
    return;
    }
  memset(sib, 0, sizeof(sib));
  dl_common_sent(&tx, sib, g_rat->sib_put(sib, c, sib1));
}

static int dl_pending(t_ctx *x)
{
  int l, n = 0;
  for (l = 0; l < LTE_NB_LC; l++)
    if (x->rb[l].on)
      n += g_rat->rlc_pending(&(x->rb[l].rlc), g_lte.now);
  if (x->msg4_due)
    n += 7;
  return n;
}

/* a dl tb to a ue on its harq process: new, or again */
static void dl_send(int c, t_ctx *x, int h, int retx, int al)
{
  t_enb *e = &(g_lte.enb[c]);
  t_harq *hq = &(x->dl[h]);
  t_tx tx;
  int ce[2], cel[2], nce = 0;
  uint8_t ced[8];
  if (!retx)
    {
    if (x->msg4_due)
      {
      ce[nce] = LC_CR;
      memcpy(ced, x->cr_id, 6);
      cel[nce++] = 6;
      x->msg4_due = 0;
      }
    hq->len = g_rat->mac_pdu_build(x->rb, hq->tbs / 8, hq->d, ce, nce, ced,
                                   cel, g_lte.now);
    x->dl_ndi[h] ^= 1;
    hq->ndi = x->dl_ndi[h];
    hq->ntx = 0;
    hq->comb = 0;
    hq->busy = 1;
    }
  hq->ntx += 1;
  hq->tti = g_lte.tti;
  hq->fb = -1;
  tx_of(&tx, hq, h, c, x->ue, x->rnti);
  tx.rk = ((x->state == cx_setup) || (x->state == cx_msg3) ||
           (x->state == cx_resume)) ? rk_tc : rk_c;
  tx.ndi = hq->ndi;
  tx.rank = hq->rank;
  tx.al = al;
  tx.sinr = dl_sinr(x->ue, c, 1) - ((hq->rank == 2) ? 3.0 : 0.0);
  e->dl_tb += 1;
  if (!retx)
    {
    e->dl_bytes += hq->len;
    x->tx_bytes += hq->len;
    }
  x->act_t = g_lte.now;
  ue_rx_dl(&tx);
}

/* the dl of one ue this tti: a retransmission due, or new data */
static int dl_ue(int c, t_ctx *x)
{
  t_enb *e = &(g_lte.enb[c]);
  t_harq *hq;
  uint64_t t = g_lte.tti;
  int h, free_h = -1, retx = -1, need, n, prb0, nre, tbs, mcs, cqi, al, k;
  int room, rbg = g_rat->rbg_size(e->nprb);
  int ports = (e->tm >= 2) ? 2 : 1, rank;
  for (h = 0; h < LTE_DL_HARQ; h++)
    {
    hq = &(x->dl[h]);
    if (hq->busy && (t >= slot_next(e, sl_pucch, hq->tti + 4) + 4))
      {
      if (hq->fb == 1)
        {
        hq->busy = 0;
        x->dl_kos = 0;
        }
      else if (hq->ntx >= MAX_HARQ_TX)
        {
        hq->busy = 0;
        e->dl_lost += 1;
        lte_lost();
        x->dl_kos += 1;
        }
      else if (retx < 0)
        retx = h;
      }
    if ((!hq->busy) && (free_h < 0))
      free_h = h;
    }
  cqi = cqi_used(x->cqi, x->cqi_off);
  al = al_of(e, cqi);
  if (retx >= 0)
    {
    hq = &(x->dl[retx]);
    if (dl_free_rbg(e) < hq->nprb)
      return 0;
    if (cce_take(e, al))
      return 0;
    hq->nprb = dl_take(e, hq->nprb, &prb0);
    hq->prb0 = prb0;
    dl_send(c, x, retx, 1, al);
    return hq->tbs / 8;
    }
  need = dl_pending(x);
  if ((!need) || (free_h < 0) || (!(room = dl_free_rbg(e))))
    return 0;
  if (cce_take(e, al))
    return 0;
  hq = &(x->dl[free_h]);
  rank = ((e->tm >= 3) && (x->ri == 2)) ? 2 : 1;
  for (k = rbg;; k += rbg)
    {
    if (k > room)
      k = room;
    nre = nre_of_slot(e, g_rat->nre_dl(e->nprb, 0, k, e->cfi, ports,
                                       sf_now()));
    mcs = g_rat->mcs_select(cqi, k, nre, 0, &tbs);
    if ((rank * tbs / 8 >= need + 8) || (k >= room))
      break;
    }
  n = dl_take(e, k, &prb0);
  if (n <= 0)
    {
    e->cce_used -= al;
    return 0;
    }
  nre = nre_of_slot(e, g_rat->nre_dl(e->nprb, prb0, n, e->cfi, ports,
                                     sf_now()));
  mcs = g_rat->mcs_select(cqi, n, nre, 0, &tbs);
  hq->mcs = mcs;
  hq->nprb = n;
  hq->prb0 = prb0;
  hq->nre = nre * rank;
  hq->tbs = tbs * rank;
  hq->rank = rank;
  if (hq->tbs / 8 > LTE_TB_MAX)
    {
    warn_bound("a transport block past its bound, cut", x->ue);
    hq->tbs = LTE_TB_MAX * 8;
    }
  dl_send(c, x, free_h, 0, al);
  return hq->tbs / 8;
}

/* a process of the ue for a grant in slot t: the one of the slot, else
   one free; -1 when the ue already sends in that slot */
static int ul_proc(t_ctx *x, t_ue *ue, uint64_t t)
{
  int h = (int) (t % LTE_UL_HARQ), k;
  for (k = 0; k < LTE_UL_HARQ; k++)
    if ((x->ul[k].busy && (x->ul[k].due == t)) ||
        ((k != h) && ((ue->ul[k].grant && (ue->ul[k].due == t)) ||
         (ue->ul[k].busy && ue->ul_nack[k] && (ue->ul[k].rtx == t)))))
      return -1;
  if ((!x->ul[h].busy) && (!ue->ul[h].grant) &&
      ((!ue->ul[h].busy) || (ue->ul[h].rtx == t)))
    return h;
  for (k = 0; k < LTE_UL_HARQ; k++)
    if ((!x->ul[k].busy) && (!ue->ul[k].grant) && (!ue->ul[k].busy))
      return k;
  return -1;
}

/* a grant of ue x for its pusch in slot t */
static int ul_ue(int c, t_ctx *x, uint64_t t)
{
  t_enb *e = &(g_lte.enb[c]);
  t_ue *ue = &(g_lte.ue[x->ue]);
  int h, need, n, p0, mcs, tbs, cqi, al, k;
  uint8_t *map = e->ulmap[t % LTE_UL_RING];
  t_harq *hq;
  if ((x->state == cx_msg3) || (x->state == cx_gone) ||
      (x->state == cx_inactive))
    return 0;
  h = ul_proc(x, ue, t);
  if (h < 0)
    return 0;
  hq = &(x->ul[h]);
  need = x->bsr[0] + x->bsr[1] + x->bsr[2] + x->bsr[3];
  if (x->sr && (need < SR_BYTES))
    need = SR_BYTES;
  if (!need)
    return 0;
  cqi = g_rat->cqi_of_sinr(x->ul_snr + x->ul_off);
  al = al_of(e, cqi_used(x->cqi, x->cqi_off));
  for (n = 1; n <= e->nprb; n++)
    {
    if (!g_rat->ul_nprb_ok(n))
      continue;
    if (ul_find(e, map, n) < 0)
      break;
    mcs = g_rat->mcs_select(cqi, n, g_rat->nre_ul(n), 1, &tbs);
    if (tbs / 8 >= need + 4)
      break;
    }
  for (; (n > 0) && ((!g_rat->ul_nprb_ok(n)) || (ul_find(e, map, n) < 0));
       n--);
  if (n <= 0)
    return 0;
  if (cce_take(e, al))
    return 0;
  p0 = ul_find(e, map, n);
  for (k = p0; k < p0 + n; k++)
    map[k] = 1;
  mcs = g_rat->mcs_select(cqi, n, g_rat->nre_ul(n), 1, &tbs);
  memset(hq, 0, sizeof(t_harq) - LTE_TB_MAX);
  hq->busy = 1;
  hq->ntx = 1;
  harq_set(hq, t, mcs, n, p0, g_rat->nre_ul(n), tbs);
  ue->ul[h].grant = 1;
  ue->ul[h].ntx = 0;
  harq_set(&(ue->ul[h]), t, mcs, n, p0, hq->nre, tbs);
  if ((ue->ra == ra_wait_msg4) && ue->rnti && (ue->rnti == x->rnti))
    ue_ra_done(x->ue);
  x->sr = 0;
  for (k = 0, n = tbs / 8; k < 4; k++)
    {
    if (x->bsr[k] > n)
      {
      x->bsr[k] -= n;
      n = 0;
      }
    else
      {
      n -= x->bsr[k];
      x->bsr[k] = 0;
      }
    }
  return tbs / 8;
}

/* the class of a ue this tti: 10 less the priority of the qci of its
   dedicated drb when that drb has data, 0 otherwise */
static int ded_class(t_ctx *x, int ul)
{
  int has;
  if ((!x->qci2) || (!x->rb[LTE_DRB2].on))
    return 0;
  has = ul ? (x->bsr[1] > 0) : (g_rat->rlc_pending(&(x->rb[LTE_DRB2].rlc),
                                            g_lte.now) > 0);
  return has ? 10 - qci_prio(x->qci2) : 0;
}

/* the order of the ues this tti: the class of their dedicated drb first,
   then proportional fair of the rate each would get over its average, or
   round robin; a context of a handover not confirmed yet in the uplink
   only, for a ue whose first block was lost */
static void order(int c, int *ord, int *nb, int ul)
{
  t_enb *e = &(g_lte.enb[c]);
  double prio[LTE_MAX_UE + 1], r, a;
  int cls[LTE_MAX_UE + 1], u, i, j, n = 0, tmp;
  t_ctx *x;
  for (i = 0; i < g_lte.nb_uex; i++)
    {
    u = 1 + (i + (ul ? e->rr_ul : e->rr_dl)) % g_lte.nb_uex;
    x = e->ctx[u];
    if ((!x) || (x->state == cx_msg3) || (x->state == cx_inactive) ||
        ((x->state == cx_ho_in) && (!ul)))
      continue;
    if (ul)
      r = g_rat->cqi_eff[g_rat->cqi_of_sinr(x->ul_snr + x->ul_off)];
    else
      r = g_rat->cqi_eff[cqi_used(x->cqi, x->cqi_off)];
    a = ul ? x->pf_ul : x->pf_dl;
    prio[u] = (a > 0) ? r / pow(a, g_lte.pf) : 1e30 + r;
    if (g_lte.sched != sch_pf)
      prio[u] = 0;
    cls[u] = ded_class(x, ul);
    ord[n++] = u;
    }
  for (i = 1; i < n; i++)
    for (j = i; (j > 0) && ((cls[ord[j]] > cls[ord[j - 1]]) ||
                            ((cls[ord[j]] == cls[ord[j - 1]]) &&
                             (prio[ord[j]] > prio[ord[j - 1]]))); j--)
      {
      tmp = ord[j];
      ord[j] = ord[j - 1];
      ord[j - 1] = tmp;
      }
  *nb = n;
  if (ul)
    e->rr_ul = (e->rr_ul + 1) % (g_lte.nb_uex ? g_lte.nb_uex : 1);
  else
    e->rr_dl = (e->rr_dl + 1) % (g_lte.nb_uex ? g_lte.nb_uex : 1);
}

static void pf_save(double *avg, int *nb, double v)
{
  if (*nb < 100)
    {
    *nb += 1;
    *avg += (v - *avg) / *nb;
    }
  else
    *avg = 0.99 * *avg + 0.01 * v;
}

/* the least cfi whose cces take a common dci */
static int cfi_low(int nprb)
{
  int cfi;
  for (cfi = 1; (cfi < 3) && (g_rat->nb_cce(nprb, cfi) < AL_COMMON); cfi++);
  return cfi;
}

/* the cfi of a tti: the one set, else the one of the last tti */
static void cfi_set(t_enb *e)
{
  int low = cfi_low(e->nprb);
  if (e->cfi_fix)
    e->cfi = (e->cfi_fix > low) ? e->cfi_fix : low;
  else if (e->cfi < low)
    e->cfi = low;
}

/* auto: up when the cces lacked, down after CFI_SPARE ttis half spare */
static void cfi_adapt(t_enb *e, uint64_t full_before)
{
  if (e->cfi_fix)
    return;
  if ((e->pdcch_full > full_before) && (e->cfi < 3))
    {
    e->cfi += 1;
    e->cfi_spare = 0;
    }
  else if ((e->cfi > cfi_low(e->nprb)) &&
           (e->cce_used < g_rat->nb_cce(e->nprb, e->cfi - 1) / 2))
    {
    e->cfi_spare += 1;
    if (e->cfi_spare >= CFI_SPARE)
      {
      e->cfi -= 1;
      e->cfi_spare = 0;
      }
    }
  else
    e->cfi_spare = 0;
}

/* each tti of a cell: the preambles and the pusch heard, then the dl of
   this tti and the grants of the u slots it is the last to reach, four
   on at least; a u slot of tdd sends nothing down */
void enb_tti(int c)
{
  static uint64_t full_last[LTE_MAX_ENB + 1];
  t_enb *e = &(g_lte.enb[c]);
  int ord[LTE_MAX_UE], nb, i, k, sim, got;
  uint64_t t = g_lte.tti, ul, u;
  t_ctx *x;
  enb_prach_rx(c);
  enb_ul_rx(c);
  e->nb_ultx = 0;
  if (!e->power)
    {
    e->dl_load = 0;
    return;
    }
  part("rlc");
  for (i = 1; i <= g_lte.nb_uex; i++)
    if ((x = e->ctx[i]) != NULL)
      for (k = 0; k < LTE_NB_LC; k++)
        if (x->rb[k].on)
          g_rat->rlc_timers(&(x->rb[k].rlc), g_lte.now);
  part("cell_rrc");
  if (e->nr)
    gnb_tti(c);
  else
    enb_rrc_tti(c);
  part("cell_mac");
  memset(e->dlmap, 0, sizeof(e->dlmap));
  /* dl_load kept: the interference of its last downlink slot */
  if (!slot_has(e, sl_dl, t))
    {
    e->dl_used = 0;
    return;
    }
  cfi_set(e);
  e->ncce = g_rat->nb_cce(e->nprb, e->cfi);
  e->cce_used = 0;
  /* an en-gnb, non-standalone, broadcasts no system information */
  if (!e->nr)
    dl_si(c);
  dl_paging(c);
  dl_rar(c);
  sim = e->load * e->nprb / 100;
  for (k = e->nprb - 1, i = 0; (k >= 0) && (i < sim); k--)
    if (!e->dlmap[k])
      {
      e->dlmap[k] = 1;
      i += 1;
      }
  ul = slot_next(e, sl_ul, t + 4);
  for (k = e->nprb - sim; k < e->nprb; k++)
    e->ulmap[ul % LTE_UL_RING][k] = 1;
  /* the u slots granted now: from t + 4 to the last one the next slot of
     downlink cannot reach, t + 4 alone in fdd */
  for (u = ul; u < slot_next(e, sl_dl, t + 1) + 4;
       u = slot_next(e, sl_ul, u + 1))
    {
    for (k = e->nprb - sim; k < e->nprb; k++)
      e->ulmap[u % LTE_UL_RING][k] = 1;
    order(c, ord, &nb, 1);
    for (i = 0; i < nb; i++)
      {
      x = e->ctx[ord[i]];
      got = ul_ue(c, x, u);
      pf_save(&(x->pf_ul), &(x->pf_nul), got);
      }
    }
  order(c, ord, &nb, 0);
  for (i = 0; i < nb; i++)
    {
    x = e->ctx[ord[i]];
    if (!x)
      continue;
    got = dl_ue(c, x);
    pf_save(&(x->pf_dl), &(x->pf_ndl), got);
    }
  for (k = 0, e->dl_used = 0; k < e->nprb; k++)
    e->dl_used += e->dlmap[k];
  e->dl_load = (double) e->dl_used / e->nprb;
  cfi_adapt(e, full_last[c]);
  full_last[c] = e->pdcch_full;
}

static void ue_rar(int u, uint32_t grant, int tc_rnti);
static void ue_deliver_sdu(void *p, int lcid, uint8_t *d, int len);
static void ue_deliver_ce(void *p, int lcid, uint8_t *d, int len);

/* the dl tb a ue receives: the rar of its preamble, the paging, its own
   tb decoded or not, harq combining, its feedback four tti later */
void ue_rx_dl(t_tx *tx)
{
  t_ue *ue = &(g_lte.ue[tx->u]);
  t_harq *hq;
  uint32_t grant;
  int ok, h = tx->harq, tc;
  double s = link_cut(tx->u) ? -100.0 : tx->sinr;
  if ((tx->rk == rk_ra) || (tx->rk == rk_p))
    {
    ok = (rnd_u() >= bler(s, tx->tbs, tx->nre));
    if (ok && (tx->rk == rk_p))
      ue_paging(tx->u, tx->d, tx->len);
    else if (ok && g_rat->rar_get(tx->d, tx->len, ue->preamble, &grant, &tc))
      ue_rar(tx->u, grant, tc);
    return;
    }
  if ((tx->c != ue->cell) ||
      ((tx->rnti != ue->rnti) && (tx->rnti != ue->tc_rnti)))
    return;
  if ((ue->ra == ra_wait_msg4) && ue->rnti && (tx->rnti == ue->rnti))
    ue_ra_done(tx->u);
  if (rnd_u() < bler(s, 43, 36 * tx->al))
    {
    sky_tx(sk_dl, vd_miss, tx, s, (tx->rk << 1) | tx->ndi, 0);
    return;
    }
  hq = &(ue->dl[h]);
  if (tx->ndi != ue->dl_ndi[h])
    {
    hq->comb = 0;
    hq->busy = 1;
    ue->dl_ndi[h] = tx->ndi;
    }
  ue->dl_fb_t[h] = slot_next(&(g_lte.enb[tx->c]), sl_pucch, g_lte.tti + 4);
  if (!hq->busy)
    {
    ue->dl_fb[h] = 1;
    sky_tx(sk_dl, vd_ok, tx, s, (tx->rk << 1) | tx->ndi, 1);
    return;
    }
  hq->comb += lin(s);
  ok = (rnd_u() >= bler(db_of(hq->comb), tx->tbs, tx->nre));
  ue->dl_fb[h] = ok;
  sky_tx(sk_dl, ok ? vd_ok : vd_lost, tx, s, (tx->rk << 1) | tx->ndi |
         ((tx->rank == 2) ? 16 : 0), 0);
  if (!ok)
    return;
  hq->busy = 0;
  if (g_rat->mac_pdu_parse(tx->d, tx->len, 0, ue_deliver_sdu, ue_deliver_ce,
                    ue))
    warn_bound("a downlink mac pdu of a bad header, dropped", tx->u);
}

/* each tti: the interference each cell gets from the pusch of the others */
void ul_ifc_update(void)
{
  int c, k, i;
  t_enb *e;
  for (c = 1; c <= g_lte.nb_enb; c++)
    g_lte.enb[c].ul_ifc_next = 0;
  for (k = 1; k <= g_lte.nb_enb; k++)
    {
    e = &(g_lte.enb[k]);
    for (i = 0; i < e->nb_ultx; i++)
      for (c = 1; c <= g_lte.nb_enb; c++)
        if ((c != k) && (g_lte.enb[c].earfcn == e->earfcn))
          g_lte.enb[c].ul_ifc_next += ul_ifc_mw(e->ultx[i].u, c,
                                                e->ultx[i].nprb,
                                                g_lte.enb[c].nprb);
    }
  for (c = 1; c <= g_lte.nb_enb; c++)
    g_lte.enb[c].ul_ifc = g_lte.enb[c].ul_ifc_next;
}

/* a ue starts a random access at the next occasion, subframe 1, in tdd
   the first uplink slot from there;
   dedicated: the preamble a handover gave */
void ue_ra_start(int u, int dedicated)
{
  t_ue *ue = &(g_lte.ue[u]);
  ul_clear(ue);
  ue->ra = ra_pre;
  ue->ra_try = 0;
  ue->ra_dedicated = dedicated;
  ue->backoff_t = 0;
  ue->tc_rnti = 0;
}

/* the contention lost: the msg3 flushed, another preamble at the next
   occasion, the ccch of the msg3 again in the next */
static void ue_ra_retry(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  ul_clear(ue);
  ue->ra = ra_pre;
  ue->tc_rnti = 0;
  if ((ue->rrc == rrc_ra) && ue->rb[LTE_SRB0].on &&
      (!ue->rb[LTE_SRB0].rlc.sdu.nb))
    rb_send(&(ue->rb[LTE_SRB0]), LTE_SRB0, ue->cr_id, 6, g_lte.now);
}

/* the rar of its preamble: its tc-rnti, the grant of its msg3 in the
   first uplink slot six on; a dedicated preamble ends the random access
   there */
static void ue_rar(int u, uint32_t grant, int tc_rnti)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_enb *e = &(g_lte.enb[ue->cell]);
  uint64_t t = slot_next(e, sl_ul, g_lte.tti + 6);
  int h = (int) (t % LTE_UL_HARQ), start, len, mcs, nre;
  if (ue->ra != ra_wait_rar)
    return;
  if (g_rat->grant_dec(e->nprb, grant, &start, &len, &mcs) ||
      (start < 0) || (len < 1) || (start + len > e->nprb))
    {
    warn_bound("a random access response of a bad grant, ignored", u);
    return;
    }
  ue->tc_rnti = tc_rnti;
  if (ue->ra_dedicated)
    ue->rnti = ue->tc_rnti;
  memset(&(ue->ul[h]), 0, sizeof(t_harq) - LTE_TB_MAX);
  ue->ul[h].grant = 1;
  nre = g_rat->nre_ul(len);
  harq_set(&(ue->ul[h]), t, mcs, len, start, nre,
           g_rat->tb_bits(mcs, len, nre, 1));
  ue->ra = ra_msg3;
}

static void ue_deliver_sdu(void *p, int lcid, uint8_t *d, int len)
{
  t_ue *ue = (t_ue *) p;
  const char *was;
  if ((lcid >= LTE_NB_LC) || (!ue->rb[lcid].on))
    {
    warn_bound("a downlink sdu of a bearer not set up, dropped", ue->id);
    return;
    }
  if ((lcid == LTE_SRB0) && (ue->ra == ra_wait_msg4))
    return;
  was = part("rlc");
  g_rat->rlc_rx(&(ue->rb[lcid].rlc), d, len, g_lte.now);
  part(was);
}

/* the contention resolution of its msg4: its tc-rnti its c-rnti, or the
   random access again */
static void ue_deliver_ce(void *p, int lcid, uint8_t *d, int len)
{
  t_ue *ue = (t_ue *) p;
  (void) len;
  if ((lcid != LC_CR) || (ue->ra != ra_wait_msg4))
    return;
  if (!memcmp(d, ue->cr_id, 6))
    {
    ue->rnti = ue->tc_rnti;
    ue_ra_done(ue->id);
    }
  else
    ue_ra_retry(ue->id);
}

void ue_ra_done(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  ue->ra = ra_none;
  ue->ra_dedicated = 0;
  if (ue->rrc == rrc_ho)
    {
    ue->rrc = rrc_conn;
    ue->ho += 1;
    ue->rrc_t = g_lte.now;
    }
}

/* the random access of a ue each tti: its preamble at the occasion, the
   window of its rar, the timer of its contention resolution */
static void ue_ra_tti(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_enb *e = &(g_lte.enb[ue->cell]);
  uint64_t t = g_lte.tti;
  if ((ue->ra == ra_pre) && frame_occ(e, sl_ul, 1, 1, NULL) &&
      (t >= ue->backoff_t))
    {
    if (ue->ra_try >= PREAMBLE_MAX)
      {
      ue->ra = ra_none;
      ue_ra_failed(u);
      return;
      }
    ue->ra_try += 1;
    ue->preamble = ue->ra_dedicated ? ue->ra_dedicated : (int) (rnd() % 52);
    if (e->nb_prx >= LTE_MAX_UE)
      KOUT("ERROR %s %s: %d preambles in one tti", get_item_kind(),
           get_item_name(),
           e->nb_prx);
    e->prx[e->nb_prx].u = u;
    e->prx[e->nb_prx].preamble = ue->preamble;
    e->prx[e->nb_prx++].snr = link_cut(u) ? -100.0 :
                               prach_snr(u, ue->cell, ue->ra_try);
    ue->ra = ra_wait_rar;
    ue->ra_t = t;
    }
  else if ((ue->ra == ra_wait_rar) && (t >= ue->ra_t + RAR_DELAY + RAR_WIN))
    ue->ra = ra_pre;
  else if ((ue->ra == ra_wait_msg4) && (t >= ue->ra_t + CR_TIMER))
    ue_ra_retry(u);
}

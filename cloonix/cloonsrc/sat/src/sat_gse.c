/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* GSE (TS 102 606-1) in BBFrames (EN 302 307-1 5.1.6), RLE (TS 103 179) in
   DVB-RCS2 bursts; a 6 byte label: src, dst, qos. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "sat.h"

#define GSE_HDR_FULL 10
#define GSE_HDR_START 13
#define GSE_HDR_CONT 3
#define GSE_CRC 4

/* pdus a lost frame left incomplete */
uint64_t g_reasm_drop;

void label_put(uint8_t *d, int src, int dst, int qos)
{
  d[0] = src & 0x1F;
  d[1] = dst & 0x1F;
  d[2] = qos & 0x07;
  d[3] = d[4] = d[5] = 0;
}

/* LT: 00 a 6 byte label on a start, 11 re-use on the fragments after */
static void gse_len(uint8_t *d, int s, int e, int glen)
{
  d[0] = (uint8_t) ((s << 7) | (e << 6) | ((s ? 0 : 3) << 4) |
                    ((glen >> 8) & 0x0F));
  d[1] = (uint8_t) (glen & 0xFF);
}

/* the bytes the crc covers ahead of the pdu: total length, type, label */
static void gse_crc_head(uint8_t *h, int total, int src, int dst, int qos)
{
  put16(h, total);
  put16(h + 2, SAT_GSE_PTYPE);
  label_put(h + 4, src, dst, qos);
}

/* one gse packet of at most room bytes: the whole pdu, or a fragment of
   it; 0 when room holds nothing of it */
int gse_put(t_gse_tx *tx, uint8_t *out, int room, t_pk *pk, int *frag_next,
            int *done)
{
  uint8_t h[10];
  int n, rest, total;
  *done = 0;
  if (tx->pk)
    {
    pk = tx->pk;
    rest = pk->len - tx->off;
    if (room >= GSE_HDR_CONT + rest + GSE_CRC)
      {
      gse_len(out, 0, 1, 1 + rest + GSE_CRC);
      out[2] = (uint8_t) tx->frag;
      memcpy(out + 3, pk->d + tx->off, rest);
      put32(out + 3 + rest, tx->crc);
      memset(tx, 0, sizeof(t_gse_tx));
      *done = 1;
      return 3 + rest + GSE_CRC;
      }
    /* an end keeps one byte at least */
    n = room - GSE_HDR_CONT;
    if (n > rest - 1)
      n = rest - 1;
    if (n < 1)
      return 0;
    gse_len(out, 0, 0, 1 + n);
    out[2] = (uint8_t) tx->frag;
    memcpy(out + 3, pk->d + tx->off, n);
    tx->off += n;
    return 3 + n;
    }
  if ((pk->len + GSE_HDR_FULL <= room) && (pk->len + 8 <= 4095))
    {
    gse_len(out, 1, 1, 8 + pk->len);
    put16(out + 2, SAT_GSE_PTYPE);
    label_put(out + 4, pk->src, pk->dst, pk->qos);
    memcpy(out + GSE_HDR_FULL, pk->d, pk->len);
    *done = 1;
    return GSE_HDR_FULL + pk->len;
    }
  n = room - GSE_HDR_START;
  if (n > pk->len - 1)
    n = pk->len - 1;
  if (n > 4095 - 11)
    n = 4095 - 11;
  if (n < 1)
    return 0;
  total = 8 + pk->len;
  tx->pk = pk;
  tx->off = n;
  tx->frag = (*frag_next)++ & 0xFF;
  gse_crc_head(h, total, pk->src, pk->dst, pk->qos);
  tx->crc = crc32_mpeg(0xFFFFFFFF, h, 10);
  tx->crc = crc32_mpeg(tx->crc, pk->d, pk->len);
  gse_len(out, 1, 0, 11 + n);
  out[2] = (uint8_t) tx->frag;
  memcpy(out + 3, h, 10);
  memcpy(out + GSE_HDR_START, pk->d, n);
  return GSE_HDR_START + n;
}

static void ctx_drop(t_gse_ctx *c)
{
  free(c->d);
  memset(c, 0, sizeof(t_gse_ctx));
}

void gse_rx_flush(t_gse_rx *rx)
{
  int i;
  for (i = 0; i < 256; i++)
    if (rx->ctx[i].used)
      ctx_drop(&(rx->ctx[i]));
}

static int for_me(int me, int dst)
{
  return ((me < 0) || (dst == me) || (dst == SAT_BCAST));
}

/* a pdu dropped: a loss of the emulation when it lost something since,
   else a fault */
static void gse_drop(t_gse_rx *rx, t_gse_ctx *c, const char *fault)
{
  g_reasm_drop += 1;
  if (g_sat_lost == c->lost)
    warn_bound(fault, rx->who);
  ctx_drop(c);
}

/* the gse packets of a data field; me < 0 takes all, the gateway */
void gse_rx_frame(t_gse_rx *rx, uint8_t *d, int len, int me,
                  t_pdu_cb *cb, void *ctx)
{
  int off = 0, s, e, lt, glen, f, total, n;
  uint32_t crc;
  t_gse_ctx *c;
  while (off + 2 <= len)
    {
    s = d[off] >> 7;
    e = (d[off] >> 6) & 1;
    lt = (d[off] >> 4) & 3;
    glen = ((d[off] & 0x0F) << 8) | d[off+1];
    if ((!s) && (!e) && (!lt))
      break;
    if ((lt != (s ? 0 : 3)) || (off + 2 + glen > len) ||
        (glen < (s ? (e ? 8 : 11) : (e ? 1 + GSE_CRC : 1))))
      {
      warn_bound("a gse packet it cannot read, the data field skipped",
                 rx->who);
      break;
      }
    if (s && e)
      {
      if (for_me(me, d[off+5]))
        cb(d[off+4], d + off + 10, glen - 8, ctx);
      }
    else if (s)
      {
      f = d[off+2];
      c = &(rx->ctx[f]);
      if (c->used)
        gse_drop(rx, c, "a gse frag id started again before its end while "
                 "nothing was lost");
      total = get16(d + off + 3);
      n = glen - 11;
      if (total <= 8 + n)
        warn_bound("a gse first fragment of a pdu it holds whole, skipped",
                   rx->who);
      else if (for_me(me, d[off+8]))
        {
        c->used = 1;
        c->total = total;
        c->src = d[off+7];
        c->dst = d[off+8];
        c->lost = g_sat_lost;
        c->d = item_alloc(total + 2);
        memcpy(c->d, d + off + 3, 10);
        memcpy(c->d + 10, d + off + 13, n);
        c->got = 10 + n;
        }
      }
    else
      {
      f = d[off+2];
      c = &(rx->ctx[f]);
      n = glen - 1 - (e ? GSE_CRC : 0);
      if (c->used && (c->got + n <= c->total + 2))
        {
        memcpy(c->d + c->got, d + off + 3, n);
        c->got += n;
        if (e)
          {
          crc = crc32_mpeg(0xFFFFFFFF, c->d, c->got);
          if ((c->got == c->total + 2) && (crc == get32(d + off + 3 + n)))
            {
            cb(c->src, c->d + 10, c->got - 10, ctx);
            ctx_drop(c);
            }
          else
            gse_drop(rx, c, "a gse pdu put back wrong while nothing was "
                     "lost");
          }
        }
      else if (c->used)
        gse_drop(rx, c, "a gse fragment past the length of its pdu while "
                 "nothing was lost");
      }
    off += 2 + glen;
    }
}

/* MATYPE: generic continuous, single stream, ACM, roll-off; DFL in bits */
void bbf_header(t_bbf *f, int ro_bits)
{
  memset(f->d, 0, SAT_BBHDR);
  f->d[0] = (uint8_t) (0x40 | 0x20 | (ro_bits & 3));
  put16(f->d + 4, (f->len - SAT_BBHDR) * 8);
  f->d[9] = crc8_s2(f->d, 9);
}

/* 0 and the data field length in bytes when the BBHEADER is good */
int bbf_check(uint8_t *d, int len, int *dfl)
{
  if ((len < SAT_BBHDR) || (crc8_s2(d, 9) != d[9]))
    return -1;
  *dfl = get16(d + 4) / 8;
  if (*dfl > len - SAT_BBHDR)
    return -1;
  return 0;
}

/* rle ppdu headers: S E len(11) then frag id(3), or for a complete ppdu
   label type(2) T(1) */
static void ppdu_hdr(uint8_t *o, int s, int e, int plen, int low3)
{
  put16(o, (s << 15) | (e << 14) | ((plen & 0x7FF) << 3) | (low3 & 7));
}

/* the label is that of the burst: none in the alpdu */
#define RLE_LT_NONE 2

static void trailer(t_rle_tx *tx, uint8_t *o, int crc)
{
  if (crc)
    put32(o, tx->crc);
  else
    o[0] = (uint8_t) tx->seq;
}

/* one ppdu of at most room bytes; alpdu = protocol type, pdu, and once cut
   a trailer: a sequence number, counting the alpdus that carry one, or the
   crc-32 of the alpdu with crc; the trailer of a cut alpdu that of its cut */
int rle_put(t_rle_tx *tx, int frag, uint8_t *out, int room, t_pk *pk,
            int crc, int *done)
{
  uint8_t pt[2] = { (uint8_t) (SAT_GSE_PTYPE >> 8), (uint8_t) SAT_GSE_PTYPE };
  int tl, alen, rest, n, total;
  *done = 0;
  if (tx->pk)
    crc = tx->cut_crc;
  tl = crc ? 4 : 1;
  if (tx->pk)
    {
    pk = tx->pk;
    alen = 2 + pk->len;
    rest = alen - tx->off;
    if (room >= 2 + rest + tl)
      {
      ppdu_hdr(out, 0, 1, rest + tl, frag);
      memcpy(out + 2, pk->d + tx->off - 2, rest);
      trailer(tx, out + 2 + rest, crc);
      n = 2 + rest + tl;
      tx->pk = NULL;
      tx->off = 0;
      if (!crc)
        tx->seq = (tx->seq + 1) & 0xFF;
      *done = 1;
      return n;
      }
    /* the trailer goes whole in the end */
    n = room - 2;
    if (n > rest)
      n = rest;
    if (n < 1)
      return 0;
    ppdu_hdr(out, 0, 0, n, frag);
    memcpy(out + 2, pk->d + tx->off - 2, n);
    tx->off += n;
    return 2 + n;
    }
  alen = 2 + pk->len;
  if ((room >= 2 + alen) && (alen <= 2047))
    {
    ppdu_hdr(out, 1, 1, alen, RLE_LT_NONE << 1);
    out[2] = pt[0];
    out[3] = pt[1];
    memcpy(out + 4, pk->d, pk->len);
    *done = 1;
    return 4 + pk->len;
    }
  n = room - 4;
  if (n > alen)
    n = alen;
  if (n < 3)
    return 0;
  total = alen + tl;
  ppdu_hdr(out, 1, 0, n, frag);
  out[2] = (uint8_t) (total >> 4);
  out[3] = (uint8_t) (((total & 0x0F) << 4) | (RLE_LT_NONE << 2) | (crc & 1));
  out[4] = pt[0];
  out[5] = pt[1];
  memcpy(out + 6, pk->d, n - 2);
  tx->pk = pk;
  tx->off = n;
  tx->cut_crc = crc;
  if (crc)
    tx->crc = crc32_mpeg(crc32_mpeg(0xFFFFFFFF, pt, 2), pk->d, pk->len);
  return 4 + n;
}

void rle_rx_flush(t_rle_rx *rx)
{
  int i;
  for (i = 0; i < 8; i++)
    {
    free(rx->d[i]);
    rx->d[i] = NULL;
    rx->used[i] = 0;
    rx->seq_ok[i] = 0;
    }
}

/* a whole alpdu: its sequence number the one awaited, any for the first
   one heard of its frag id, or its crc good */
static int alpdu_ok(t_rle_rx *rx, int low)
{
  uint8_t *a = rx->d[low];
  int t = rx->total[low];
  if (rx->got[low] != t)
    return 0;
  if (!rx->crc[low])
    return ((t > 3) && ((!rx->seq_ok[low]) || (a[t - 1] == rx->seq[low])));
  return (t > 6) && (crc32_mpeg(0xFFFFFFFF, a, t - 4) == get32(a + t - 4));
}

/* the end of an alpdu, its frag id free */
static void rle_end(t_rle_rx *rx, int low)
{
  free(rx->d[low]);
  rx->d[low] = NULL;
  rx->used[low] = 0;
  rx->mark[low] = g_sat_lost;
}

/* an alpdu dropped: a loss of the emulation when it lost something since
   the last end of its frag id, else a fault */
static void rle_drop(t_rle_rx *rx, int low, const char *fault)
{
  g_reasm_drop += 1;
  if (g_sat_lost == rx->mark[low])
    warn_bound(fault, rx->who);
  rle_end(rx, low);
}

/* the ppdus after the label of a burst; delivered pdus counted back */
int rle_rx_burst(t_rle_rx *rx, uint8_t *d, int len,
                 t_pdu_cb *cb, void *ctx)
{
  int off = SAT_LABEL, v, s, e, plen, low, total, ok, nb = 0;
  while (off + 2 <= len)
    {
    v = get16(d + off);
    s = v >> 15;
    e = (v >> 14) & 1;
    plen = (v >> 3) & 0x7FF;
    low = v & 7;
    if (plen == 0)
      break;
    if ((off + (s && !e ? 4 : 2) + plen > len) || (s && e && (plen <= 2)) ||
        (s && !e && (plen < 3)))
      {
      warn_bound("an rle ppdu it cannot read, the burst skipped", rx->who);
      break;
      }
    if (s && e)
      {
      cb(0, d + off + 4, plen - 2, ctx);
      nb += 1;
      off += 2 + plen;
      }
    else if (s)
      {
      total = (d[off+2] << 4) | (d[off+3] >> 4);
      if (rx->used[low])
        rle_drop(rx, low, "an rle frag id started again before its end "
                 "while nothing was lost");
      if (plen > total)
        {
        warn_bound("an rle first ppdu longer than its alpdu, skipped",
                   rx->who);
        off += 4 + plen;
        continue;
        }
      rx->d[low] = item_alloc(total + 1);
      rx->used[low] = 1;
      rx->total[low] = total;
      rx->crc[low] = d[off+3] & 1;
      memcpy(rx->d[low], d + off + 4, plen);
      rx->got[low] = plen;
      off += 4 + plen;
      }
    else
      {
      if (rx->used[low] && (rx->got[low] + plen <= rx->total[low]))
        {
        memcpy(rx->d[low] + rx->got[low], d + off + 2, plen);
        rx->got[low] += plen;
        if (e)
          {
          ok = alpdu_ok(rx, low);
          /* the sequence goes on from the one received */
          if ((!rx->crc[low]) && (rx->got[low] == rx->total[low]))
            {
            rx->seq[low] = (uint8_t) (rx->d[low][rx->total[low] - 1] + 1);
            rx->seq_ok[low] = 1;
            }
          if (!ok)
            rle_drop(rx, low, "an rle alpdu put back wrong while nothing "
                     "was lost");
          else
            {
            cb(0, rx->d[low] + 2,
               rx->total[low] - 2 - (rx->crc[low] ? 4 : 1), ctx);
            nb += 1;
            rle_end(rx, low);
            }
          }
        }
      else if (rx->used[low])
        rle_drop(rx, low, "an rle ppdu past the length of its alpdu while "
                 "nothing was lost");
      off += 2 + plen;
      }
    }
  return nb;
}

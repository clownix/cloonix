/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* PDCP of TS 36.323 and of TS 38.323: srbs of an sn of 5 bits, 12 in an nr,
   and of MAC-I, drbs of a D/C bit and 12 bits; in an nr the drbs then have
   the SDAP header of TS 37.324, not ciphered, but those of en-dc, their core
   the epc; the count of each direction, the integrity and the cipher once
   the security is on. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

/* dl: the cell side, it sends the downlink */
void pdcp_init(t_pdcp *p, int srb, int dl)
{
  memset(p, 0, sizeof(t_pdcp));
  p->srb = srb;
  p->dl = dl;
}

/* the keys of the rrc or of the user plane from KeNB or KgNB; the
   integrity of the family of the cipher, eia2 or nia2 under the null one */
void pdcp_keys(t_pdcp *p, uint8_t *kenb, int eea, int srb)
{
  if (srb)
    {
    g_rat->key_alg(kenb, 3, eea, p->k_enc);
    g_rat->key_alg(kenb, 4, eia_of(eea), p->k_int);
    p->integ = 1;
    }
  else
    g_rat->key_alg(kenb, 5, eea, p->k_enc);
  p->ealg = eea;
  p->ialg = eia_of(eea);
  p->cipher = (eea != 0);
}

/* the bytes before the ciphered part, 1 of an srb of the lte, 3 with sdap */
static int hdr_of(t_pdcp *p, int lcid)
{
  return g_rat->pdcp_hdr + (lcid >= LTE_DRB) - p->nosdap;
}

/* the BEARER of its keys */
static int bearer_of(int lcid)
{
  return (lcid < LTE_DRB) ? lcid - 1 : g_rat->drb_bearer + lcid - LTE_DRB;
}

/* sdap: the QFI of the flow, 1 the default, 2 the second */
static int qfi_of(int lcid)
{
  return (lcid == LTE_DRB2) ? 2 : 1;
}

/* the pdu of an sdu in out, its length */
int pdcp_tx(t_pdcp *p, int lcid, uint8_t *sdu, int len, uint8_t *out)
{
  uint32_t count = p->tx_count++;
  int h = hdr_of(p, lcid), b = bearer_of(lcid), n = len;
  if (h == 1)
    out[0] = (uint8_t) (count & 0x1f);
  else
    put16(out, (p->srb ? 0 : 0x8000) | (count & 0x0fff));
  if (h == 3)
    out[2] = (uint8_t) ((p->dl ? 0 : 0x80) | qfi_of(lcid));
  memcpy(out + h, sdu, len);
  if (p->srb && p->integ)
    eia(p->ialg, p->k_int, count, b, p->dl, out, h + len, out + h + len);
  else if (p->srb)
    memset(out + h + len, 0, 4);
  if (p->srb)
    n += 4;
  if (p->cipher)
    eea(p->ealg, p->k_enc, count, b, p->dl, out + h, n);
  return h + n;
}

/* the count nearest to the one awaited of that sn */
static uint32_t pdcp_count_of(uint32_t next, int sn, int bits)
{
  uint32_t mod = 1u << bits, half = mod / 2;
  uint32_t c = (next & ~(mod - 1)) | (uint32_t) sn;
  if (c + half < next)
    c += mod;
  else if ((c > next + half) && (c >= mod))
    c -= mod;
  return c;
}

/* the sdu of a pdu in out, its length; -1 dropped, -2 a control pdu */
int pdcp_rx(t_pdcp *p, int lcid, uint8_t *pdu, int len, uint8_t *out)
{
  uint8_t buf[LTE_SDU_MAX + 16], mac[4];
  int h = hdr_of(p, lcid), b = bearer_of(lcid), dir = !p->dl, sn;
  int n = len - h - (p->srb ? 4 : 0);
  uint32_t count;
  if ((n < 0) || (n > LTE_SDU_MAX))
    return -1;
  if ((!p->srb) && (!(pdu[0] & 0x80)))
    return -2;
  if ((h == 3) && ((pdu[2] & 0x3f) != qfi_of(lcid)))
    warn_bound("an sdap header of a qfi not of its drb, its packet kept",
               0);
  sn = (h == 1) ? pdu[0] & 0x1f : get16(pdu) & 0x0fff;
  count = pdcp_count_of(p->rx_count, sn, (h == 1) ? 5 : 12);
  memcpy(buf, pdu, len);
  if (p->cipher)
    eea(p->ealg, p->k_enc, count, b, dir, buf + h, len - h);
  if (p->srb && p->integ)
    {
    eia(p->ialg, p->k_int, count, b, dir, buf, h + n, mac);
    if (memcmp(mac, buf + h + n, 4))
      return -1;
    }
  memcpy(out, buf + h, n);
  if (count + 1 > p->rx_count)
    p->rx_count = count + 1;
  return n;
}

static void rb_new(t_rb *rb, int lcid, int mode, int dl, int who,
                   void (*deliver)(void *, int, uint8_t *, int), void *owner)
{
  rb_free(rb);
  memset(rb, 0, sizeof(t_rb));
  rb->on = 1;
  rlc_init(&(rb->rlc), mode, lcid, who, deliver, owner);
  pdcp_init(&(rb->pdcp), lcid < LTE_DRB, dl);
}

/* srb0 tm, srb1 srb2 and the drb of qci 9 am */
void rb_init(t_rb *rb, int lcid, int dl, int who,
             void (*deliver)(void *, int, uint8_t *, int), void *owner)
{
  rb_new(rb, lcid, lcid ? rlc_am : rlc_tm, dl, who, deliver, owner);
}

/* the dedicated drb: the rlc mode of its qci, its sdus dropped past the
   delay budget of its qci */
void rb_init_ded(t_rb *rb, int qci, int dl, int who,
                 void (*deliver)(void *, int, uint8_t *, int), void *owner)
{
  rb_new(rb, LTE_DRB2, qci_mode(qci), dl, who, deliver, owner);
  rb->rlc.discard_ms = qci_pdb(qci);
}

void rb_free(t_rb *rb)
{
  if (rb->on)
    rlc_free(&(rb->rlc));
  rb->on = 0;
}

/* a bearer of a side whose rlc gave up */
int rb_failed(t_rb *rb)
{
  int k;
  for (k = 0; k < LTE_NB_LC; k++)
    if (rb[k].on && rb[k].rlc.fail)
      return 1;
  return 0;
}

/* an sdu down the pdcp and into the rlc; -1 not taken */
int rb_send(t_rb *rb, int lcid, uint8_t *sdu, int len, uint64_t now)
{
  uint8_t pdu[LTE_SDU_MAX + 16];
  const char *was;
  int n;
  if (!rb->on)
    {
    warn_bound("an sdu for a bearer not set up, dropped", rb->rlc.who);
    return -1;
    }
  if ((len <= 0) || (len > LTE_SDU_MAX))
    {
    warn_bound("an sdu of a size out of bounds to the pdcp, dropped",
               rb->rlc.who);
    return -1;
    }
  if (lcid == LTE_SRB0)
    return rlc_sdu(&(rb->rlc), sdu, len, now);
  was = part("pdcp");
  n = pdcp_tx(&(rb->pdcp), lcid, sdu, len, pdu);
  part(was);
  if (!rlc_sdu(&(rb->rlc), pdu, n, now))
    return 0;
  /* its count to the next one, those of a queue follow each other */
  rb->pdcp.tx_count -= 1;
  return -1;
}

/* the pdcp pdus still queued in the rlc back to their sdus, oldest first,
   the tx count given back to the first: what a handover sends again */
int rb_unwrap(t_rb *rb, int lcid, t_pq *out)
{
  t_pq q;
  t_pk *pk, *sdu;
  uint32_t base, count;
  int n, k = 0, h = hdr_of(&(rb->pdcp), lcid);
  int tail = rb->pdcp.srb ? 4 : 0;
  memset(&q, 0, sizeof(q));
  q.max = LTE_RLC_Q + 8;
  if ((!rb->on) || (lcid == LTE_SRB0))
    return 0;
  rlc_unacked(&(rb->rlc), &q);
  n = q.nb;
  base = rb->pdcp.tx_count - (uint32_t) n;
  while ((pk = pq_get(&q)) != NULL)
    {
    count = base + (uint32_t) k++;
    if (pk->len < h + tail)
      {
      warn_bound("a queued pdcp pdu shorter than its header, dropped",
                 rb->rlc.who);
      free(pk);
      continue;
      }
    if (rb->pdcp.cipher)
      eea(rb->pdcp.ealg, rb->pdcp.k_enc, count, bearer_of(lcid),
          rb->pdcp.dl, pk->d + h, pk->len - h);
    sdu = pk_new(pk->d + h, pk->len - h - tail);
    free(pk);
    if (pq_put(out, sdu))
      {
      warn_bound("an sdu of a bearer past the bound of its unwrap, "
                 "dropped", rb->rlc.who);
      free(sdu);
      lte_lost();
      }
    }
  rb->pdcp.tx_count = base;
  return n;
}

/* the re-establishment of a handover: the rlc anew, the keys of the new
   cell; an srb drops what waited and counts from 0, a drb sends its sdus
   again under the new keys, its counts kept in am, from 0 in um */
void rb_reestablish(t_rb *rb, int lcid, uint8_t *kenb, int eea, int srb_keep,
                    int *nb)
{
  t_pq q;
  t_pk *pk;
  uint32_t tx, rx;
  int dl = rb->pdcp.dl, who = rb->rlc.who, mode = rb->rlc.mode;
  int discard = rb->rlc.discard_ms, nosdap = rb->pdcp.nosdap;
  void (*deliver)(void *, int, uint8_t *, int) = rb->rlc.deliver;
  void *owner = rb->rlc.owner;
  memset(&q, 0, sizeof(q));
  q.max = LTE_RLC_Q + 8;
  if (!rb->on)
    return;
  if (lcid >= LTE_DRB)
    rb_unwrap(rb, lcid, &q);
  tx = rb->pdcp.tx_count;
  rx = rb->pdcp.rx_count;
  rlc_free(&(rb->rlc));
  rlc_init(&(rb->rlc), mode, lcid, who, deliver, owner);
  rb->rlc.discard_ms = discard;
  pdcp_init(&(rb->pdcp), lcid < LTE_DRB, dl);
  rb->pdcp.nosdap = nosdap;
  if (((lcid >= LTE_DRB) && (mode == rlc_am)) || srb_keep)
    {
    rb->pdcp.tx_count = tx;
    rb->pdcp.rx_count = rx;
    }
  if (kenb)
    pdcp_keys(&(rb->pdcp), kenb, eea, lcid < LTE_DRB);
  if (nb)
    *nb = q.nb;
  while ((pk = pq_get(&q)) != NULL)
    {
    rb_send(rb, lcid, pk->d, pk->len, g_lte.now);
    free(pk);
    }
}

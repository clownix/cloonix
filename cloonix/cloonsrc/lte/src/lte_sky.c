/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The capture of the air and of the core: every transport block at its
   receiver, decoded or lost, the preambles, the uplink control, the s1 and
   x2 messages, the gtp-u packets, as pcap records of link type 148 (USER1)
   for an lte, 149 (USER2) for an nr, the records of the en-gnbs of an lte
   those of an nr in its capture, by their magic, to the subscribers of
   <snf_dir>/<item>_<LTE_SKY_NUM>_pcap_sock; a record is the cloonix header of
   32 bytes then the bytes sent. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

#define SKY_HDR 32
#define SKY_VERSION 1

/* what the receiver deciphers: bit l the pdcp of lcid l 1 to 3, bit 4
   the nas, bit 5 the pdcp of lcid 4; bit 6 lcid 4 in rlc um; bit 7 the
   drb of en-dc, no sdap */
static int ciphered(int kind, int enb, int ue)
{
  t_rb *rb = NULL;
  int l, m = 0;
  if ((ue < 1) || (ue > g_lte.nb_uex))
    return 0;
  if (g_lte.emm[ue_main(ue)].nsec.on && g_lte.emm[ue_main(ue)].nsec.eea)
    m |= 0x10;
  if (kind == sk_dl)
    rb = g_lte.ue[ue].rb;
  else if ((kind == sk_ul) && (enb >= 1) && (enb <= g_lte.nb_enb) &&
           g_lte.enb[enb].ctx[ue])
    rb = g_lte.enb[enb].ctx[ue]->rb;
  for (l = LTE_SRB1; rb && (l < LTE_NB_LC); l++)
    if (rb[l].on && rb[l].pdcp.cipher)
      m |= 1 << ((l == LTE_DRB2) ? 5 : l);
  if (rb && rb[LTE_DRB2].on && (rb[LTE_DRB2].rlc.mode == rlc_um))
    m |= 0x40;
  if (rb && rb[LTE_DRB].on && rb[LTE_DRB].pdcp.nosdap)
    m |= 0x80;
  return m;
}

/* the lte: 3 the verdict, 11 nprb, 12 prb0, 13 flags, 18 the subframe */
void lte_sky_hdr(uint8_t *h, int verdict, int nprb, int prb0, int flags)
{
  h[3] = (uint8_t) verdict;
  h[11] = (uint8_t) nprb;
  h[12] = (uint8_t) prb0;
  h[13] = (uint8_t) flags;
  h[18] = (uint8_t) sf_now();
}

/* the nr: 3 the verdict, the numerology in bits 4 to 6; 11 and 12 nprb
   and prb0, their ninth bits in bits 5 and 6 of the flags of 13; 18 the
   slot in its frame */
void nr_sky_hdr(uint8_t *h, int verdict, int nprb, int prb0, int flags)
{
  h[3] = (uint8_t) (verdict | (g_lte.mu << 4));
  h[11] = (uint8_t) nprb;
  h[12] = (uint8_t) prb0;
  h[13] = (uint8_t) (flags | (((nprb >> 8) & 1) << 5) |
                     (((prb0 >> 8) & 1) << 6));
  h[18] = (uint8_t) slot_now();
}

/* a record: the header of 32 bytes then the bytes; sinr nan not known;
   on the air of an en-gnb, an nr record of gnb<k> and of the ue of the
   leg; in a message, an en-gnb is 0x80 | k.
   0 magic, 1 version, 2 kind, 3 verdict, 4 enb, 5 ue, 6 rnti, 8 harq,
   9 ntx, 10 mcs, 11 nprb, 12 prb0, 13 flags, 14 sinr, 16 sfn, 18 sf,
   19 ciphered, 20 tbs, 24 extra, 28 tti. flags: dl ndi bit 0, rnti kind
   bits 1-3, rank 2 bit 4; pucch 1 cqi, 2 sr, 4 a beam report; s1 its
   kind; gtpu 1 down. extra: dl 1 a duplicate; prach the preamble; pucch
   the cqi, the beam reported; s1 the peer; gtpu the teid; of a cell of
   ssb beams, the beam of the ue plus 1 in its high byte, byte 24, for dl,
   ul, pucch and prach. */
void sky_rec(int kind, int verdict, int enb, int rnti, int ue, int harq,
             int ntx, int mcs, int nprb, int prb0, double sinr, int flags,
             int tbs, uint32_t extra, uint8_t *d, int len)
{
  uint8_t h[SKY_HDR];
  int msg = (kind == sk_s1) || (kind == sk_gtpu), gnb = cell_gnb(enb);
  const t_rat *r = (gnb && !msg) ? &g_rat_nr : g_rat_item;
  if (!sky_takes())
    return;
  if ((len < 0) || (len > 65535 + 24) || (len && !d))
    {
    warn_bound("a record of a bad length, not captured", 0);
    return;
    }
  memset(h, 0, SKY_HDR);
  h[0] = (uint8_t) r->magic;
  h[1] = SKY_VERSION;
  h[2] = (uint8_t) kind;
  h[4] = (uint8_t) (gnb ? (msg ? 0x80 : 0) | gnb_k(enb) : enb);
  h[5] = (uint8_t) ue_main(ue);
  put16(h + 6, rnti);
  h[8] = (uint8_t) harq;
  h[9] = (uint8_t) ntx;
  h[10] = (uint8_t) mcs;
  r->sky_hdr(h, verdict, nprb, prb0, flags);
  put16(h + 14, msg ? 0x8000 : centi(sinr));
  put16(h + 16, sfn_now());
  h[19] = (uint8_t) ciphered(kind, enb, ue);
  put32(h + 20, (uint32_t) tbs);
  if ((enb >= 1) && (enb <= g_lte.nb_enb) && (g_lte.enb[enb].beams > 1) &&
      (ue >= 1) && (ue <= g_lte.nb_uex) && (kind >= sk_dl) &&
      (kind <= sk_pucch))
    extra = (extra & 0x00ffffffu) |
            ((uint32_t) (((kind == sk_prach) ? g_lte.ue[ue].bbest[enb] :
                          g_lte.ue[ue].beam) + 1) << 24);
  put32(h + 24, extra);
  put32(h + 28, (uint32_t) tti_now());
  sky_put(h, SKY_HDR, d, len);
}

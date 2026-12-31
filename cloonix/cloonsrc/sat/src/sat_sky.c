/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The capture of the sky: every reception of the system, a BBFrame at a
   terminal, a burst at the gateway, a control message, what was lost and
   where, as pcap records of link type 147 (USER0) to the subscribers of
   <snf_dir>/<sat>_<SAT_SKY_NUM>_pcap_sock; a record is the cloonix sat header
   of 32 bytes then the bytes of the transmission. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "sat.h"

#define SKY_HDR 32
#define SKY_MAGIC 0xC5
#define SKY_VERSION 1

/* the bytes of a control message: type, terminal, then its fields */
static int ctl_bytes(t_it *it, uint8_t *d)
{
  t_st *s = &(g_sat.st[it->st]);
  int n = 2;
  d[0] = (uint8_t) it->ctl;
  d[1] = (uint8_t) it->st;
  switch (it->ctl)
    {
    case ctl_logon_req:
      put32(d + 2, s->cra);
      put32(d + 6, s->rbdc_max);
      put32(d + 10, s->vbdc_max);
      n = 14;
      break;
    case ctl_logon_resp:
      d[2] = (uint8_t) it->v1;
      n = 3;
      break;
    case ctl_ttp:
      put16(d + 2, it->v1);
      d[4] = (uint8_t) it->v2;
      put16(d + 5, it->v3);
      n = 7;
      break;
    case ctl_sac:
      put32(d + 2, it->v1);
      put32(d + 6, it->v2);
      put16(d + 10, centi(it->x));
      n = 12;
      break;
    case ctl_sa_ack:
      put16(d + 2, it->v1);
      n = 4;
      break;
    case ctl_cni:
      put16(d + 2, centi(it->x));
      n = 4;
      break;
    case ctl_logoff:
      break;
    }
  return n;
}

/* the stations of a transmission: gateway 0, terminal k, satellite 32 */
static void ends(t_it *it, int kind, int rx, int *src, int *dst)
{
  *src = it->st;
  *dst = SAT_GW_TAL;
  if (kind == sk_ctl)
    {
    if ((it->ctl == ctl_logon_req) || (it->ctl == ctl_sac) ||
        (it->ctl == ctl_logoff))
      return;
    *src = it->obp ? SAT_OBP : SAT_GW_TAL;
    *dst = it->st;
    }
  else if (kind == sk_bbf)
    {
    *src = it->obp ? SAT_OBP : SAT_GW_TAL;
    if (rx == SAT_GW_TAL)
      *dst = SAT_GW_TAL;
    else if ((rx > 0) && (rx <= SAT_MAX_ST) && (it->dmask & (1u << rx)))
      *dst = rx;
    else
      *dst = SAT_BCAST;
    }
  else if ((kind == sk_burst) && it->buf && (it->buf->len >= SAT_LABEL))
    *dst = it->buf->d[1];
}

/* a reception: the record of 32 bytes then the transmission */
void sky_rx(t_it *it, int kind, int link, int verdict, int rx, double cn,
            double thr)
{
  uint8_t h[SKY_HDR], cb[16];
  uint8_t *data = cb;
  uint64_t delay;
  int dlen, src, dst, slot = 0, rep = 0, sf = 0;
  if (!sky_takes())
    return;
  if (kind == sk_ctl)
    dlen = ctl_bytes(it, cb);
  else if (it->buf)
    {
    data = it->buf->d;
    dlen = it->buf->len;
    }
  else
    {
    warn_bound("a transmission of no bytes, not captured", 0);
    return;
    }
  ends(it, kind, rx, &src, &dst);
  if (kind == sk_sa)
    {
    slot = it->v2;
    rep = (it->buf->len > 8) ? it->buf->d[8] : 0;
    sf = it->ctl;
    }
  else if (kind == sk_burst)
    {
    slot = it->v2;
    sf = it->v3;
    }
  else if ((kind == sk_ctl) && (it->ctl == ctl_ttp))
    sf = it->v3;
  delay = (g_sat.now > it->sent) ? g_sat.now - it->sent : 0;
  memset(h, 0, SKY_HDR);
  h[0] = SKY_MAGIC;
  h[1] = SKY_VERSION;
  h[2] = (uint8_t) kind;
  h[3] = (uint8_t) link;
  h[4] = (uint8_t) verdict;
  h[5] = (uint8_t) it->spot;
  h[6] = (uint8_t) src;
  h[7] = (uint8_t) dst;
  h[8] = (uint8_t) ((kind == sk_ctl) ? it->ctl : it->mc);
  h[9] = (uint8_t) rx;
  put16(h + 10, centi(cn));
  put16(h + 12, (kind == sk_ctl) ? 0x8000 : centi(thr));
  put16(h + 14, sf);
  put32(h + 16, it->seq);
  put32(h + 20, (uint32_t) ((delay > 0xFFFFFFFFULL) ? 0xFFFFFFFFULL : delay));
  put32(h + 24, it->dmask);
  put16(h + 28, slot);
  h[30] = (uint8_t) rep;
  h[31] = (uint8_t) ((it->vcm ? 1 : 0) | (it->obp ? 2 : 0));
  sky_put(h, SKY_HDR, data, dlen);
}

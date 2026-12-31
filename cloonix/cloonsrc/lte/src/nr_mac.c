/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The mac pdu of TS 38.321 6.1.2: subpdus of a subheader and its sdu or
   ce, the ces before the sdus downlink, after them uplink, padding last;
   lcid 4 and 5 the two drbs. The engine keeps its ce codes of the lte,
   their bytes those of the nr. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

#define NR_CR 62
#define NR_TA 61
#define NR_DRX 60
#define NR_LBSR 62
#define NR_SBSR 61
#define NR_LTBSR 60
#define NR_STBSR 59
#define NR_CRNTI 58
#define NR_PHR 57
#define NR_PAD 63

/* a long bsr of a length, the others fixed */
static int nr_subh(int lcid, int len)
{
  if (lcid > 10)
    return (lcid == LC_LBSR) ? 2 : 1;
  return (len < 256) ? 2 : 3;
}

static int air_of(int lcid, int ul)
{
  if (lcid <= LTE_SRB2)
    return lcid;
  if (lcid == LTE_DRB)
    return 4;
  if (lcid == LTE_DRB2)
    return 5;
  if (ul)
    return (lcid == LC_CRNTI) ? NR_CRNTI : (lcid == LC_SBSR) ? NR_SBSR :
           (lcid == LC_TBSR) ? NR_STBSR : (lcid == LC_LBSR) ? NR_LBSR :
           (lcid == LC_PHR) ? NR_PHR : -1;
  return (lcid == LC_CR) ? NR_CR : (lcid == LC_TA) ? NR_TA : -1;
}

static int put_sub(uint8_t *out, int air, int len, int with_l)
{
  if (!with_l)
    {
    out[0] = (uint8_t) air;
    return 1;
    }
  if (len < 256)
    {
    out[0] = (uint8_t) air;
    out[1] = (uint8_t) len;
    return 2;
    }
  out[0] = (uint8_t) (0x40 | air);
  put16(out + 1, len);
  return 3;
}

/* the ces and sdus of the engine laid out as subpdus of room bytes */
int nr_mac_pdu_build(t_rb *rb, int room, uint8_t *out, int *ce, int nce,
                     uint8_t *ced, int *cel, uint64_t now)
{
  uint8_t body[LTE_TB_MAX];
  int lc[64], ln[64], at[64], ne, used, i, k, pass, off = 0, air, ul;
  for (k = 0; (k < LTE_NB_LC) && (!rb[k].on); k++);
  ul = (k < LTE_NB_LC) ? !rb[k].pdcp.dl : 0;
  ne = mac_gather(rb, room, ce, nce, ced, cel, now, nr_subh, body, lc, ln,
                  &used);
  for (i = 0, k = 0; i < ne; i++)
    {
    at[i] = k;
    k += (ln[i] > 0) ? ln[i] : -ln[i];
    }
  for (pass = 0; pass < 2; pass++)
    for (i = 0; i < ne; i++)
      {
      if ((ln[i] > 0) != ((pass == 0) == ul))
        continue;
      air = air_of(lc[i], ul);
      if (air < 0)
        KOUT("ERROR %s %s: a ce %d with no lcid of the nr", get_item_kind(),
             get_item_name(), lc[i]);
      k = (ln[i] > 0) ? ln[i] : -ln[i];
      off += put_sub(out + off, air, k, (ln[i] > 0) || (lc[i] == LC_LBSR));
      memcpy(out + off, body + at[i], k);
      off += k;
      }
  if (off > room)
    KOUT("ERROR %s %s: a mac pdu of %d bytes in %d", get_item_kind(),
         get_item_name(), off, room);
  if (off < room)
    {
    out[off] = NR_PAD;
    memset(out + off + 1, 0, room - off - 1);
    }
  return room;
}

/* the length of a ce of no L field, -1 one not known */
static int fixed_len(int air, int ul)
{
  if (ul)
    return (air == NR_CRNTI) ? 2 : (air == NR_PHR) ? 2 :
           ((air == NR_SBSR) || (air == NR_STBSR)) ? 1 : -1;
  return (air == NR_CR) ? 6 : (air == NR_TA) ? 1 : (air == NR_DRX) ? 0 : -1;
}

static int engine_of(int air, int ul)
{
  if (air <= 2)
    return air;
  if (air == 4)
    return LTE_DRB;
  if (air == 5)
    return LTE_DRB2;
  if (ul)
    return (air == NR_CRNTI) ? LC_CRNTI : (air == NR_SBSR) ? LC_SBSR :
           (air == NR_STBSR) ? LC_TBSR :
           ((air == NR_LBSR) || (air == NR_LTBSR)) ? LC_LBSR :
           (air == NR_PHR) ? LC_PHR : -1;
  return (air == NR_CR) ? LC_CR : (air == NR_TA) ? LC_TA : -1;
}

/* each sdu and ce of a pdu to its callback; -1 a bad pdu */
int nr_mac_pdu_parse(uint8_t *d, int len, int ul,
                     void (*sdu)(void *, int, uint8_t *, int),
                     void (*ce)(void *, int, uint8_t *, int), void *ctx)
{
  int p = 0, air, l, var, lc;
  while (p < len)
    {
    air = d[p] & 0x3f;
    if (air == NR_PAD)
      return 0;
    var = (air <= 32) || (ul && ((air == NR_LBSR) || (air == NR_LTBSR)));
    if (var)
      {
      if (d[p] & 0x40)
        {
        if (p + 3 > len)
          return -1;
        l = get16(d + p + 1);
        p += 3;
        }
      else
        {
        if (p + 2 > len)
          return -1;
        l = d[p + 1];
        p += 2;
        }
      }
    else
      {
      l = fixed_len(air, ul);
      if (l < 0)
        return -1;
      p += 1;
      }
    if (p + l > len)
      return -1;
    lc = engine_of(air, ul);
    if (lc < 0)
      warn_bound("a mac subpdu of an lcid the engine does not use, skipped",
                 0);
    else if ((lc <= LTE_DRB2) && l)
      sdu(ctx, lc, d + p, l);
    else if ((lc > LTE_DRB2) && ce)
      ce(ctx, lc, d + p, l);
    p += l;
    }
  return 0;
}

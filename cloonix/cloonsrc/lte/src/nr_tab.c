/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The tables of the nr: the bands of TS 38.101-1 and -2 and their
   nr-arfcn, the prbs of a width and a subcarrier spacing, the mcs of TS 38.214 tables
   5.1.3.1-1 and -2, the cqi of table 5.2.2.1-3, the transport block of
   5.1.3.2, the resource elements of a slot, the cces of a coreset, the rbg
   of table 5.1.2.2.1-1, the grant of a msg3 and the random access
   response of TS 38.213 and 38.321, the buffer sizes of TS 38.321. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

/* the bands, the centre of their downlink, their narrowest and widest
   carrier, tdd or fdd, the most ssb beams of TS 38.213 4.1 */
typedef struct t_band
{
  int band;
  double mhz;
  int minbw;
  int maxbw;
  int tdd;
  int lmax;
} t_band;

static const t_band g_bands[] = { { 1, 2140.0, 5, 50, 0, 4 },
                                  { 3, 1842.5, 5, 50, 0, 4 },
                                  { 7, 2655.0, 5, 50, 0, 4 },
                                  { 28, 780.5, 5, 30, 0, 4 },
                                  { 78, 3549.99, 10, 50, 1, 8 },
                                  { 258, 25875.0, 50, 200, 1, 64 } };

#define NB_BANDS ((int) (sizeof(g_bands) / sizeof(g_bands[0])))

static const t_band *band_of(int band)
{
  int i;
  for (i = 0; i < NB_BANDS; i++)
    if (g_bands[i].band == band)
      return &(g_bands[i]);
  return NULL;
}

/* TS 38.104 5.4.2.1: 5 kHz a step below 3 GHz, 15 kHz up to 24.25 GHz,
   60 kHz above */
int nr_band_arfcn(int band)
{
  const t_band *b = band_of(band);
  if (!b)
    return 0;
  if (b->mhz < 3000.0)
    return (int) lround(b->mhz / 0.005);
  if (b->mhz < 24250.0)
    return 600000 + (int) lround((b->mhz - 3000.0) / 0.015);
  return 2016667 + (int) lround((b->mhz - 24250.08) / 0.06);
}

/* FR2, the millimetre waves */
int nr_band_fr2(int band)
{
  const t_band *b = band_of(band);
  return b && (b->mhz >= 24250.0);
}

/* a count of ssb beams of the band: 1, or up to its lmax by powers of 2 */
int nr_band_beams_ok(int band, int n)
{
  const t_band *b = band_of(band);
  return b && (n >= 1) && (n <= b->lmax) && (!(n & (n - 1))) &&
         ((n == 1) || (n >= 4));
}

int nr_band_lmax(int band)
{
  const t_band *b = band_of(band);
  return b ? b->lmax : 1;
}

/* a width of the band, MHz */
int nr_band_bw_ok(int band, int bw)
{
  const t_band *b = band_of(band);
  return b && (bw >= b->minbw) && (bw <= b->maxbw);
}

int nr_band_tdd(int band)
{
  const t_band *b = band_of(band);
  return b && b->tdd;
}

/* TS 38.331 tdd-UL-DL-ConfigurationCommon, one pattern: D slots, one S or
   none, U slots, at most 10 U for a random access answered in its
   window; its period one of TS 38.213 11.1 that divides 20 ms, at the
   numerology mu, 0.625 ms at 120 kHz alone, 1.25 ms at 60 and 120; 0 ok */
int nr_tdd_bad(const char *p, int mu)
{
  static const int per[] = { 500, 625, 1000, 1250, 2000, 2500, 4000, 5000,
                             10000 };
  int n = (int) strlen(p), d = 0, s = 0, u = 0, i;
  while (p[d] == 'D')
    d++;
  s = (p[d] == 'S') ? 1 : 0;
  while (p[d + s + u] == 'U')
    u++;
  if ((d < 1) || (u < 1) || (u > 10) || (d + s + u != n))
    return -1;
  for (i = 0; i < (int) (sizeof(per) / sizeof(per[0])); i++)
    if (n * (1000 >> mu) == per[i])
      return 0;
  return -1;
}

double nr_arfcn_mhz(int n)
{
  if ((n > 0) && (n < 600000))
    return 0.005 * n;
  if ((n >= 600000) && (n < 2016667))
    return 3000.0 + 0.015 * (n - 600000);
  if ((n >= 2016667) && (n <= 3279165))
    return 24250.08 + 0.06 * (n - 2016667);
  return 0;
}

/* TS 38.101-1 table 5.3.2-1, 15 and 30 kHz in FR1, and TS 38.101-2 table
   5.3.2-1, 60 and 120 kHz in FR2: the prbs of a width in MHz; 0 a width
   not there, or of fewer than the 24 prbs whose coreset holds a common
   dci, or of a transport block past LTE_TB_MAX: 400 MHz is not */
int nr_nprb_of_bw(int bw, int mu)
{
  static const int w[2][8] = { { 5, 10, 15, 20, 25, 30, 40, 50 },
                               { 50, 100, 200, 400, 0, 0, 0, 0 } };
  static const int p[4][8] = { { 25, 52, 79, 106, 133, 160, 216, 270 },
                               { 11, 24, 38, 51, 65, 78, 106, 133 },
                               { 66, 132, 264, 0, 0, 0, 0, 0 },
                               { 32, 66, 132, 264, 0, 0, 0, 0 } };
  int i;
  if ((mu < 0) || (mu > 3))
    return 0;
  for (i = 0; i < 8; i++)
    if ((w[mu / 2][i] == bw) && (p[mu][i] >= 24) && (p[mu][i] <= 133))
      return p[mu][i];
  return 0;
}

/* TS 38.214 table 5.1.3.1-1, 64qam, the pusch and the common pdsch, and
   table 5.1.3.1-2, 256qam, the pdsch: Qm and the code rate x 1024 */
static const double g_mcs64[29][2] = {
  { 2, 120 }, { 2, 157 }, { 2, 193 }, { 2, 251 }, { 2, 308 }, { 2, 379 },
  { 2, 449 }, { 2, 526 }, { 2, 602 }, { 2, 679 }, { 4, 340 }, { 4, 378 },
  { 4, 434 }, { 4, 490 }, { 4, 553 }, { 4, 616 }, { 4, 658 }, { 6, 438 },
  { 6, 466 }, { 6, 517 }, { 6, 567 }, { 6, 616 }, { 6, 666 }, { 6, 719 },
  { 6, 772 }, { 6, 822 }, { 6, 873 }, { 6, 910 }, { 6, 948 } };

static const double g_mcs256[28][2] = {
  { 2, 120 }, { 2, 193 }, { 2, 308 }, { 2, 449 }, { 2, 602 }, { 4, 378 },
  { 4, 434 }, { 4, 490 }, { 4, 553 }, { 4, 616 }, { 4, 658 }, { 6, 466 },
  { 6, 517 }, { 6, 567 }, { 6, 616 }, { 6, 666 }, { 6, 719 }, { 6, 772 },
  { 6, 822 }, { 6, 873 }, { 8, 682.5 }, { 8, 711 }, { 8, 754 }, { 8, 797 },
  { 8, 841 }, { 8, 885 }, { 8, 916.5 }, { 8, 948 } };

/* TS 38.214 table 5.2.2.1-3, 256qam: the efficiency of each cqi */
const double g_nr_cqi_eff[16] = {
  0, 0.1523, 0.3770, 0.8770, 1.4766, 1.9141, 2.4063, 2.7305, 3.3223,
  3.9023, 4.5234, 5.1152, 5.5547, 6.2266, 6.9141, 7.4063 };

/* TS 38.214 table 5.1.3.2-1: the sizes up to 3824 bits */
static const int g_tbs_small[93] = {
  24, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112, 120, 128, 136, 144, 152,
  160, 168, 176, 184, 192, 208, 224, 240, 256, 272, 288, 304, 320, 336, 352,
  368, 384, 408, 432, 456, 480, 504, 528, 552, 576, 608, 640, 672, 704, 736,
  768, 808, 848, 888, 928, 984, 1032, 1064, 1128, 1160, 1192, 1224, 1256,
  1288, 1320, 1352, 1416, 1480, 1544, 1608, 1672, 1736, 1800, 1864, 1928,
  2024, 2088, 2152, 2216, 2280, 2408, 2472, 2536, 2600, 2664, 2728, 2792,
  2856, 2976, 3104, 3240, 3368, 3496, 3624, 3752, 3824 };

/* TS 38.321 tables 6.1.3.1-1 and -2: the upper bound of each buffer size
   index of 5 and of 8 bits */
static const uint32_t g_bsr5[31] = {
  0, 10, 14, 20, 28, 38, 53, 74, 102, 142, 198, 276, 384, 535, 745, 1038,
  1446, 2014, 2806, 3909, 5446, 7587, 10570, 14726, 20516, 28581, 39818,
  55474, 77284, 107669, 150000 };

static const uint32_t g_bsr8[255] = {
  0, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 22, 23, 25, 26, 28, 30, 32,
  34, 36, 38, 40, 43, 46, 49, 52, 55, 59, 62, 66, 71, 75, 80, 85, 91, 97, 103,
  110, 117, 124, 132, 141, 150, 160, 170, 181, 193, 205, 218, 233, 248, 264,
  281, 299, 318, 339, 361, 384, 409, 436, 464, 494, 526, 560, 597, 635, 677,
  720, 767, 817, 870, 926, 987, 1051, 1119, 1191, 1269, 1351, 1439, 1532,
  1631, 1737, 1850, 1970, 2098, 2234, 2379, 2533, 2698, 2873, 3059, 3258,
  3469, 3694, 3934, 4189, 4461, 4751, 5059, 5387, 5737, 6109, 6506, 6928,
  7378, 7857, 8367, 8910, 9488, 10104, 10760, 11458, 12202, 12994, 13838,
  14736, 15692, 16711, 17795, 18951, 20181, 21491, 22885, 24371, 25953,
  27638, 29431, 31342, 33376, 35543, 37850, 40307, 42923, 45709, 48676,
  51836, 55200, 58784, 62599, 66663, 70990, 75598, 80505, 85730, 91295,
  97221, 103532, 110252, 117409, 125030, 133146, 141789, 150992, 160793,
  171231, 182345, 194182, 206786, 220209, 234503, 249725, 265935, 283197,
  301579, 321155, 342002, 364202, 387842, 413018, 439827, 468377, 498780,
  531156, 565634, 602350, 641449, 683087, 727427, 774645, 824928, 878475,
  935498, 996222, 1060888, 1129752, 1203085, 1281179, 1364342, 1452903,
  1547213, 1647644, 1754595, 1868488, 1989774, 2118933, 2256475, 2402946,
  2558924, 2725027, 2901912, 3090279, 3290873, 3504487, 3731968, 3974215,
  4232186, 4506902, 4799451, 5110989, 5442750, 5796046, 6172275, 6572925,
  6999582, 7453933, 7937777, 8453028, 9001725, 9586039, 10208280, 10870913,
  11576557, 12328006, 13128233, 13980403, 14887889, 15854280, 16883401,
  17979324, 19146385, 20389201, 21712690, 23122088, 24622972, 26221280,
  27923336, 29735875, 31666069, 33721553, 35910462, 38241455, 40723756,
  43367187, 46182206, 49179951, 52372284, 55771835, 59392055, 63247269,
  67352729, 71724679, 76380419, 81338368 };

static const double *mcs_row(int mcs, int ul)
{
  if ((mcs < 0) || (mcs > (ul ? 28 : 27)))
    KOUT("ERROR %s %s: an mcs %d out of the tables", get_item_kind(),
         get_item_name(), mcs);
  return ul ? g_mcs64[mcs] : g_mcs256[mcs];
}

/* TS 38.214 5.1.3.2: the size of a transport block of one layer on nre
   resource elements; ul the table of 64qam, as the common pdsch */
int nr_tb_bits(int mcs, int nprb, int nre, int ul)
{
  const double *r = mcs_row(mcs, ul);
  double ninfo = nre * (r[1] / 1024.0) * r[0], np;
  int n, i, c;
  (void) nprb;
  if (ninfo < 1)
    return 24;
  if (ninfo <= 3824)
    {
    n = (int) floor(log2(ninfo)) - 6;
    if (n < 3)
      n = 3;
    np = ldexp(floor(ldexp(ninfo, -n)), n);
    if (np < 24)
      np = 24;
    for (i = 0; i < 93; i++)
      if (g_tbs_small[i] >= np)
        return g_tbs_small[i];
    return 3824;
    }
  n = (int) floor(log2(ninfo - 24)) - 5;
  np = ldexp(round(ldexp(ninfo - 24, -n)), n);
  if (np < 3840)
    np = 3840;
  if (r[1] <= 256)
    {
    c = (int) ceil((np + 24) / 3816);
    return 8 * c * (int) ceil((np + 24) / (8.0 * c)) - 24;
    }
  if (np > 8424)
    {
    c = (int) ceil((np + 24) / 8424);
    return 8 * c * (int) ceil((np + 24) / (8.0 * c)) - 24;
    }
  return 8 * (int) ceil((np + 24) / 8) - 24;
}

/* the highest mcs whose efficiency fits the cqi above the one reported,
   the one link adaptation corrects; the uplink, its cqi from a mean of
   its sinr, halfway between the two: some 6 % of its first transmissions
   lost, not 12 to 30; its tbs in bits */
int nr_mcs_select(int cqi, int nprb, int nre, int ul, int *tbs)
{
  const double *r;
  double maxeff;
  int mcs;
  if (cqi < 0)
    cqi = 0;
  if (cqi > 15)
    cqi = 15;
  maxeff = g_nr_cqi_eff[(cqi + 1 > 15) ? 15 : cqi + 1];
  if (ul)
    maxeff = 0.5 * (g_nr_cqi_eff[cqi] + maxeff);
  for (mcs = ul ? 28 : 27; mcs > 0; mcs--)
    {
    r = mcs_row(mcs, ul);
    if (r[0] * r[1] / 1024.0 <= maxeff)
      break;
    }
  *tbs = nr_tb_bits(mcs, nprb, nre, ul);
  return mcs;
}

/* the highest cqi of a 10 % bler at that sinr, by the curve of the lte */
int nr_cqi_of_sinr(double sinr)
{
  static double thr[16];
  int k;
  if (!thr[1])
    for (k = 1; k < 16; k++)
      thr[k] = s10_of_eff(g_nr_cqi_eff[k]);
  for (k = 15; k > 0; k--)
    if (sinr >= thr[k])
      return k;
  return 0;
}

/* the res of a pdsch on prb0 to prb0+n-1 of a slot: 14 symbols, the
   coreset of cfi symbols, a symbol of dmrs, 156 at most a prb; the ssb of
   the first slot of even frames, 4 symbols of the 20 central prbs */
int nr_nre_dl(int nprb, int prb0, int n, int cfi, int ports, int sf)
{
  int per = 12 * (14 - cfi) - 12, nre;
  int ssb = (sf == 0) && sf_first() && !(sfn_now() % 2);
  (void) ports;
  nre = n * ((per > 156) ? 156 : per);
  if (ssb)
    nre -= 48 * prb_common(prb0, n, nprb / 2 - 10, 20);
  return (nre > 0) ? nre : 0;
}

/* 14 symbols, one of dmrs */
int nr_nre_ul(int n)
{
  return 156 * n;
}

/* cp-ofdm: any number of prbs */
int nr_ul_nprb_ok(int n)
{
  return n > 0;
}

/* TS 38.214 table 5.1.2.2.1-1, configuration 1 */
int nr_rbg_size(int nprb)
{
  return (nprb <= 36) ? 2 : (nprb <= 72) ? 4 : (nprb <= 144) ? 8 : 16;
}

/* TS 38.211 7.3.2: a coreset of the prbs of the cell by 6 and of cfi
   symbols, a cce of 6 regs */
int nr_nb_cce(int nprb, int cfi)
{
  return (nprb / 6) * cfi;
}

/* TS 38.213 table 8.2-1: the grant of a msg3, 27 bits: no hopping, the
   riv of 14 bits, the time 0, its mcs, its tpc 0 dB, no csi */
uint32_t nr_grant_of(int nprb, int prb0, int len, int mcs)
{
  return ((uint32_t) (riv(nprb, prb0, len) & 0x3fff) << 12) |
         ((mcs & 0xf) << 4) | (3 << 1);
}

int nr_grant_dec(int nprb, uint32_t grant, int *start, int *len, int *mcs)
{
  *mcs = (grant >> 4) & 0xf;
  return riv_dec(nprb, (int) (grant >> 12) & 0x3fff, start, len);
}

/* TS 38.321 6.1.5 and 6.2.3: each subpdu a subheader E T RAPID and its
   rar: TA of 12 bits, the grant of 27, the TC-RNTI */
int nr_rar_put(uint8_t *pdu, int n, int *rapid, int *ta, uint32_t *grant,
               int *tc_rnti)
{
  int j, pos = 0;
  for (j = 0; j < n; j++)
    {
    pdu[pos++] = (uint8_t) (((j + 1 < n) ? 0x80 : 0) | 0x40 |
                            (rapid[j] & 0x3f));
    PUT(pdu, pos, (ta[j] >> 5) & 0x7f,
        ((ta[j] & 0x1f) << 3) | ((grant[j] >> 24) & 7), grant[j] >> 16,
        grant[j] >> 8, (uint8_t) grant[j], B16(tc_rnti[j]));
    }
  return pos;
}

int nr_rar_get(uint8_t *d, int len, int preamble, uint32_t *grant,
               int *tc_rnti)
{
  int pos = 0, more = 1;
  while (more && (pos < len))
    {
    more = d[pos] & 0x80;
    if (!(d[pos] & 0x40))
      {
      pos += 1;
      continue;
      }
    if (pos + 8 > len)
      return 0;
    if ((d[pos] & 0x3f) == preamble)
      {
      *grant = ((uint32_t) (d[pos + 2] & 7) << 24) |
               ((uint32_t) d[pos + 3] << 16) | (d[pos + 4] << 8) | d[pos + 5];
      *tc_rnti = get16(d + pos + 6);
      return 1;
      }
    pos += 8;
    }
  return 0;
}

static int idx5(int bytes)
{
  int i;
  if (bytes <= 0)
    return 0;
  for (i = 1; i < 31; i++)
    if ((uint32_t) bytes <= g_bsr5[i])
      return i;
  return 31;
}

static int idx8(int bytes)
{
  int i;
  if (bytes <= 0)
    return 0;
  for (i = 1; i < 255; i++)
    if ((uint32_t) bytes <= g_bsr8[i])
      return i;
  return 254;
}

/* TS 38.321 6.1.3.1: a short bsr, lcg of 3 bits and an index of 5, when
   one lcg has data; a long one else, a bitmap of the lcgs then an index of
   8 bits of each in its order */
int nr_bsr_ce(int *b, uint8_t *d, int *lcid)
{
  int g, nb = 0, last = 3, k = 1;
  for (g = 0; g < 4; g++)
    if (b[g])
      {
      nb += 1;
      last = g;
      }
  if (nb <= 1)
    {
    *lcid = LC_SBSR;
    d[0] = (uint8_t) ((last << 5) | idx5(b[last]));
    return 1;
    }
  *lcid = LC_LBSR;
  d[0] = 0;
  for (g = 0; g < 4; g++)
    if (b[g])
      {
      d[0] |= (uint8_t) (1 << g);
      d[k++] = (uint8_t) idx8(b[g]);
      }
  return k;
}

void nr_bsr_read(int lcid, uint8_t *d, int len, int *bsr)
{
  int g, k = 1, v;
  memset(bsr, 0, 4 * sizeof(int));
  if ((lcid == LC_SBSR) || (lcid == LC_TBSR))
    {
    g = d[0] >> 5;
    v = d[0] & 0x1f;
    if (g < 4)
      bsr[g] = (v >= 31) ? 150001 : (int) g_bsr5[v];
    return;
    }
  for (g = 0; (g < 8) && (k < len); g++)
    if (d[0] & (1 << g))
      {
      v = d[k++];
      if (g < 4)
        bsr[g] = (v >= 254) ? 81338369 : (int) g_bsr8[v];
      }
}

/* sib1 every 20 ms, the other si every 160 ms: the plmn, the tac of 24
   bits, the nr cell identity of 36 bits, gnb 0x19b and the cell, the pci,
   the nr-arfcn of 22 bits in 3 bytes */
int nr_sib_put(uint8_t *sib, int c, int sib1)
{
  t_enb *e = &(g_lte.enb[c]);
  uint64_t nci = ((uint64_t) 0x19b << 14) | (uint64_t) c;
  sib[0] = sib1 ? 1 : 2;
  plmn_bytes(g_lte.mcc, g_lte.mnc, sib + 1);
  sib[4] = (uint8_t) (g_lte.tac >> 16);
  put16(sib + 5, g_lte.tac & 0xffff);
  sib[7] = (uint8_t) (nci >> 32);
  put32(sib + 8, (uint32_t) nci);
  put16(sib + 12, e->pci);
  sib[14] = (uint8_t) (e->earfcn >> 16);
  put16(sib + 15, e->earfcn & 0xffff);
  if ((!sib1) || (!e->tdd_n))
    return 17;
  /* sib1 of a tdd cell, its pattern: the slots of its period, the D, S
     and U slots, the symbols of an S down and up */
  sib[17] = (uint8_t) e->tdd_n;
  sib[18] = (uint8_t) (strchr(e->tdd, 'S') ? strchr(e->tdd, 'S') - e->tdd :
                       strchr(e->tdd, 'U') - e->tdd);
  sib[19] = strchr(e->tdd, 'S') ? 1 : 0;
  sib[20] = (uint8_t) (e->tdd_n - sib[18] - sib[19]);
  sib[21] = sib[19] ? 10 : 0;
  sib[22] = sib[19] ? 2 : 0;
  return 23;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The tables of TS 36.213, the link curves, the random draws, the queues,
   the bounds and their KERR, the bytes of ip. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <math.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "lte.h"

/* TS 36.213 table 7.1.7.2.1-1: the bits of I_TBS 0 to 26 on N_PRB 1 to 110,
   as steps in the list of its sizes: the place of the first prb, then a
   letter for each prb after it, d the size of the one before, e the next */
static const uint32_t g_tbs_size[178] = {
  16, 24, 32, 40, 56, 72, 88, 104, 120, 136, 144, 152, 176, 208, 224, 256,
  280, 288, 296, 328, 336, 344, 376, 392, 408, 424, 440, 456, 472, 488, 504,
  520, 536, 552, 568, 584, 600, 616, 632, 648, 680, 696, 712, 744, 776, 808,
  840, 872, 904, 936, 968, 1000, 1032, 1064, 1096, 1128, 1160, 1192, 1224,
  1256, 1288, 1320, 1352, 1384, 1416, 1480, 1544, 1608, 1672, 1736, 1800,
  1864, 1928, 1992, 2024, 2088, 2152, 2216, 2280, 2344, 2408, 2472, 2536,
  2600, 2664, 2728, 2792, 2856, 2984, 3112, 3240, 3368, 3496, 3624, 3752,
  3880, 4008, 4136, 4264, 4392, 4584, 4776, 4968, 5160, 5352, 5544, 5736,
  5992, 6200, 6456, 6712, 6968, 7224, 7480, 7736, 7992, 8248, 8504, 8760,
  9144, 9528, 9912, 10296, 10680, 11064, 11448, 11832, 12216, 12576, 12960,
  13536, 14112, 14688, 15264, 15840, 16416, 16992, 17568, 18336, 19080,
  19848, 20616, 21384, 22152, 22920, 23688, 24496, 25456, 26416, 27376,
  28336, 29296, 30576, 31704, 32856, 34008, 35160, 36696, 37888, 39232,
  40576, 42368, 43816, 45352, 46888, 48936, 51024, 52752, 55056, 57336,
  59256, 61664, 63776, 66592, 68808, 71112, 73712, 75376 };
static const uint8_t g_tbs_first[27] = {
  0, 1, 2, 3, 4, 5, 19, 7, 8, 9, 10, 12, 13, 14, 15, 16, 19, 20, 22, 24, 26,
  29, 31, 33, 35, 37, 42 };
static const char *g_tbs_step[27] = {
  "ffffgeeeefffeefffefffefefeedeeeeeeeedeeeeeeedeeeeededed"
  "eddedededdedededeeddedededdededededdedededdededdedddde",
  "gfhfeeehfegfffgffffeeefeeeeeefeeeeefeedeededeedededeede"
  "ededeededeedededeedededdeddeddedddeddedddeddedddeddedd",
  "gifefgeggggggfffefefeefefefeefeeedeedeedeeeeedeedeedeee"
  "deedeeeddededdeddeddeddeddededdeddeddeddeddeddddeddded",
  "hiefhhghhgggffefffffeffeeeeeeeeeeeeeeeeeeedeeeeedededed"
  "edededdededededededdeddedddeddeddedddeddedddedddeddded",
  "hifhiihiggffgfffgffeeefeeeefeeeeeefeeeeedededeedededeed"
  "ededededdededdeddededdeddedddeddedddeddedddeddedddedde",
  "ihijijhhggfgggffefefefefeefefeeeeedeeedeedeedeeedededde"
  "dededededdeddeddededdeddeddeddeddeddeddededddedddedddd",
  "]glkjjghggghgefeffffefeffefdeeeedeeeeedeeedededededeede"
  "ddededdededdedededdededdededdedddedddeddedddedddeddedd",
  "kimkkhhhhghfeffgfffefffeeedeeeeeeeeedeedeedeedededededd"
  "ededededededededdeddeddeddeddeddeddedddeddeddeddeddded",
  "klmliihihgfffgffgfffeeeeeeeefeedeedeeedeedededeedededed"
  "edeedededdeddeddededdeddeddededdeddeddedddedddedddeddd",
  "mmnkiiiifgfggfgfgeefeeefeeeeeeedeeedeedeededeedeededeed"
  "eddedededdededdededdedededdedddedddeddedddeddedddeddde",
  "monkijigggggggffefefeefeeeeeeeedeedeedeeedeedeedeeddede"
  "dededededdededededdeddeddedddeddeddeddedddeddeddddeddd",
  "nqmkjjhghggggfffefefeeeefeeedeeeedeeedeeeededededeedede"
  "dedededededdeddeddededdeddeddeddedddedddedddeddedddedd",
  "qrlkkighhghgfeffffeeefeeeeeedeeeeeeeedeededeededeededed"
  "edededdededdededdededdeddedddeddeddedddeddeddedddeddde",
  "srllkhhhhiffffffefeefeeeeeeeeeeeeedeedeedeedeedeededede"
  "ddededededdededdeddeddeddeddeddeddeddeddedddedddeddded",
  "vqmmihiihfgfffffefeeeefeeeeeeeeeedeeedeeedeedededededed"
  "ededededdededdeddededdeddededdedddeddeddedddedddeddded",
  "xpnlhjihhffgfffefefeeeefeeeeeeeedeeeedeeededeededededed"
  "ededdedededdededdededdeddeddeddeddeddedddedddedddedded",
  "wpnkijiifgfgffeffeeefeeefeeeedeeeeeedeeedededeedededede"
  "dededdedededdedededdeddeddeddeddeddedddedddeddedddeddd",
  "ypojjjiggggffeffeefefefeeeedeeeeeeeedeededeedeedededede"
  "ddedededededdededdeddededdedddeddeddeddedddedddeddeddd",
  "zpnkjkghggffffeffefefeeeeeeeeeeeeedeedeedeededededeeded"
  "edededdedededdededdeddeddeddeddeddeddedddeddedddeddded",
  "zrmkkihgggfffffeffefeeeeeefeeedeeedeeedeededeededededee"
  "deddededededdeddededdeddeddeddeddeddedddeddedddeddeddd",
  "zsllkhhgggffffffefefeeeefeeeeedeeeedeedeededeededeedede"
  "dedededdededdededdeddeddededdeddedddeddeddedddeddddedd",
  "zrllkhhhfgfffffffeefeefeeeeeeedeeeedeedeedeedeedededede"
  "dedededdedededdeddededdeddeddeddeddedddedddedddedddedd",
  "zrmljhhgggffffffefefefeeeeeeeedeeedeeedeedeededeededede"
  "dedededdededdedededdeddeddeddeddedddedddeddedddedddedd",
  "zrmmihhggfgfffffefefeeeeeeeeeeeeedeeedeeededeededededed"
  "edededededdededdededdeddeddeddedddeddedddedddedddeddde",
  "zqnliihgfgfgfffefeffeeeeeeeeeeedeeeedeeededeededeededed"
  "ededdededededdededdeddeddeddedddeddedddeddedddedddeddd",
  "zpokiihgfgfgfffeffefeeeeeeeeeeedeeeeedeedeededeedededed"
  "ededededdededdededdeddeddeddedddeddeddedddedddedddedde",
  "{pojihhgggfffffffeeefeeeeeeeeeeeedeeeededeedeedededeedd"
  "edededededdededdedddeddeddeddeddeddeddeddededddddddddd" };

/* TS 36.213 table 7.1.7.1-1, pdsch: mcs to I_TBS */
static const uint8_t g_dl_itbs[29] = {
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 10, 11, 12, 13, 14, 15, 15, 16, 17, 18,
  19, 20, 21, 22, 23, 24, 25, 26 };

/* TS 36.213 table 8.6.1-1, pusch: mcs to I_TBS */
static const uint8_t g_ul_itbs[29] = {
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14, 15, 16, 17, 18,
  19, 19, 20, 21, 22, 23, 24, 25, 26 };

/* TS 36.213 table 7.2.3-1: efficiency of each cqi */
const double g_cqi_eff[16] = {
  0, 0.1523, 0.2344, 0.3770, 0.6016, 0.8770, 1.1758, 1.4766, 1.9141,
  2.4063, 2.7305, 3.3223, 3.9023, 4.5234, 5.1152, 5.5547 };

/* the sinr of a 10 % bler of each cqi, link level, awgn */
const double g_cqi_snr[16] = {
  -100, -6.7, -4.7, -2.3, 0.2, 2.4, 4.3, 5.9, 8.1, 10.3, 11.7, 14.1, 16.3,
  18.7, 21.0, 22.7 };

/* TS 36.321 table 6.1.3.1-1: the upper bound of each buffer size index */
static const uint32_t g_bsr[63] = {
  0, 10, 12, 14, 17, 19, 22, 26, 31, 36, 42, 49, 57, 67, 78, 91, 107, 125,
  146, 171, 200, 234, 274, 321, 376, 440, 515, 603, 706, 826, 967, 1132,
  1326, 1552, 1817, 2127, 2490, 2915, 3413, 3995, 4667, 5476, 6411, 7505,
  8787, 10287, 12043, 14099, 16507, 19325, 22624, 26487, 31009, 36304,
  42502, 49759, 58255, 68201, 79846, 93479, 109439, 128125, 150000 };

static uint32_t g_tbs[27][110];

static void __attribute__((noinline)) tbs_table(void)
{
  int i, k, at;
  for (i = 0; i < 27; i++)
    for (k = 0, at = g_tbs_first[i]; k < 110; k++)
      {
      at += k ? g_tbs_step[i][k - 1] - 'd' : 0;
      g_tbs[i][k] = g_tbs_size[at];
      }
}

int tbs_bits(int itbs, int nprb)
{
  if ((itbs < 0) || (itbs > 26) || (nprb < 1) || (nprb > 110))
    KOUT("ERROR %s %s: tbs of I_TBS %d and %d prb", get_item_kind(),
         get_item_name(), itbs, nprb);
  if (!g_tbs[0][0])
    tbs_table();
  return (int) g_tbs[itbs][nprb - 1];
}

int mcs_itbs(int mcs, int ul)
{
  if ((mcs < 0) || (mcs > 28))
    KOUT("ERROR %s %s: an mcs %d out of the tables", get_item_kind(),
         get_item_name(), mcs);
  return ul ? g_ul_itbs[mcs] : g_dl_itbs[mcs];
}

/* bits per symbol; a ue of no 64qam on its uplink keeps 16qam */
int mcs_qm(int mcs, int ul)
{
  if (ul)
    return (mcs <= 10) ? 2 : 4;
  return (mcs <= 9) ? 2 : ((mcs <= 16) ? 4 : 6);
}

/* the mcs of the most bits whose code rate fits the cqi above the one
   reported; its tbs in bits */
int mcs_select(int cqi, int nprb, int nre, int ul, int *tbs)
{
  int mcs, t, maxmcs = 28, qmax = ul ? 4 : 6;
  double maxcr, cr;
  if (cqi < 0)
    cqi = 0;
  maxcr = g_cqi_eff[(cqi + 1 > 15) ? 15 : cqi + 1];
  if (maxcr > 0.93 * qmax)
    maxcr = 0.93 * qmax;
  while (maxmcs >= 0)
    {
    t = (int) (nre * maxcr - 24);
    if (t < 16)
      break;
    for (mcs = maxmcs; (mcs > 0) &&
         (tbs_bits(mcs_itbs(mcs, ul), nprb) > t); mcs--);
    t = tbs_bits(mcs_itbs(mcs, ul), nprb);
    cr = (t + 24.0) / nre;
    if (maxcr > 0.93 * mcs_qm(mcs, ul))
      maxcr = 0.93 * mcs_qm(mcs, ul);
    if ((cr <= maxcr) || (mcs == 0))
      {
      *tbs = t;
      return mcs;
      }
    maxmcs = mcs - 1;
    }
  *tbs = tbs_bits(0, nprb);
  return 0;
}

/* the highest cqi of a 10 % bler at that sinr, 0 under the first */
int cqi_of_sinr(double sinr)
{
  int k;
  for (k = 15; k > 0; k--)
    if (sinr >= g_cqi_snr[k])
      return k;
  return 0;
}

/* the sinr of a 10 % bler of a code of that efficiency, bits per re */
double s10_of_eff(double eff)
{
  int k;
  if (eff <= g_cqi_eff[1])
    k = 1;
  else
    for (k = 1; (k < 14) && (eff > g_cqi_eff[k + 1]); k++);
  return g_cqi_snr[k] + (eff - g_cqi_eff[k]) *
         (g_cqi_snr[k + 1] - g_cqi_snr[k]) / (g_cqi_eff[k + 1] - g_cqi_eff[k]);
}

/* the block error rate of a tb at that sinr: 10 % at the sinr of its
   efficiency, 2 per dB on a logistic around it */
double bler(double sinr, int tbs, int nre)
{
  double s10;
  if (nre <= 0)
    return 1.0;
  s10 = s10_of_eff((tbs + 24.0) / nre);
  return 1.0 / (1.0 + exp(2.0 * (sinr - s10) + log(9.0)));
}

/* bw10: the bandwidth in tenths of MHz; 0 not one of TS 36.101 */
int nprb_of_bw(int bw10)
{
  static const int b[6][2] = { { 14, 6 }, { 30, 15 }, { 50, 25 },
                               { 100, 50 }, { 150, 75 }, { 200, 100 } };
  int i;
  for (i = 0; i < 6; i++)
    if (b[i][0] == bw10)
      return b[i][1];
  return 0;
}

/* TS 36.213 table 7.1.6.1-1 */
int rbg_size(int nprb)
{
  if (nprb <= 10)
    return 1;
  if (nprb <= 26)
    return 2;
  if (nprb <= 63)
    return 3;
  return 4;
}

/* a pusch of 2^a 3^b 5^c prb */
int ul_nprb_ok(int n)
{
  if (n < 1)
    return 0;
  while (!(n % 2))
    n /= 2;
  while (!(n % 3))
    n /= 3;
  while (!(n % 5))
    n /= 5;
  return n == 1;
}

/* the res of a pdsch on prb0 to prb0+n-1: the control symbols, the cell
   reference signals of its ports, the synchronisation of subframes 0 and
   5 and the broadcast channel of subframe 0 on the 6 central prb */
/* TS 36.211 table 6.7-1: the ofdm symbols of the control region */
static int ctrl_sym(int nprb, int cfi)
{
  return (nprb <= 10) ? cfi + 1 : cfi;
}

/* the prbs of p0 to p0+n-1 among c0 to c0+nc-1 */
int prb_common(int p0, int n, int c0, int nc)
{
  int a = (p0 > c0) ? p0 : c0;
  int b = (p0 + n < c0 + nc) ? p0 + n : c0 + nc;
  return (b > a) ? b - a : 0;
}

int nre_dl(int nprb, int prb0, int n, int cfi, int ports, int sf)
{
  int nre = n * (12 * (14 - ctrl_sym(nprb, cfi)) - ((ports > 1) ? 12 : 6));
  int mid = prb_common(prb0, n, nprb / 2 - 3, 6);
  if ((sf == 0) || (sf == 5))
    nre -= 24 * mid;
  if (sf == 0)
    nre -= 36 * mid;
  return nre;
}

/* 12 data symbols of 12 subcarriers per prb, 2 for the demodulation */
int nre_ul(int n)
{
  return 144 * n;
}

/* TS 36.211 6.2.4: the regs of the control region less the pcfich and
   the phich groups of Ng 1/6, 9 a cce */
int nb_cce(int nprb, int cfi)
{
  int regs, sym = ctrl_sym(nprb, cfi);
  int phich = (nprb + 47) / 48;
  regs = nprb * (2 + 3 * (sym - 1)) - 4 - 3 * phich;
  return (regs > 0) ? regs / 9 : 0;
}

/* the aggregation level of a dci for a cqi */
int cce_al(double cqi_eff)
{
  int l;
  for (l = 0; l < 3; l++)
    if (1.5 * (27.0 + 16.0) / (18.0 * (1 << l)) <= cqi_eff)
      break;
  return 1 << l;
}

/* TS 23.203 table 6.1.7: the priority and the delay budget, ms, of qci
   1 to 9, the first 4 of a guaranteed bit rate */
static const int g_qci_prio[10] = { 9, 2, 4, 3, 5, 1, 6, 7, 8, 9 };
static const int g_qci_pdb[10] = { 300, 100, 150, 50, 300, 100, 300, 100,
                                   300, 300 };

int qci_prio(int qci)
{
  return ((qci >= 1) && (qci <= 9)) ? g_qci_prio[qci] : 9;
}

int qci_pdb(int qci)
{
  return ((qci >= 1) && (qci <= 9)) ? g_qci_pdb[qci] : 300;
}

int qci_gbr(int qci)
{
  return (qci >= 1) && (qci <= 4);
}

/* um for the real time ones: voice, video, gaming, 7 the live */
int qci_mode(int qci)
{
  return (((qci >= 1) && (qci <= 3)) || (qci == 7)) ? rlc_um : rlc_am;
}

/* a packet of a port in the range of the bearer, its source or its
   destination: the local and the remote filter of its tft; ipv4 not a
   fragment after the first, ipv6 of no extension header */
int tft_match(t_tft *t, uint8_t *ip, int len)
{
  int off, proto, sp, dp;
  if ((!t->qci) || (len < 20))
    return 0;
  if ((ip[0] >> 4) == 4)
    {
    off = (ip[0] & 0x0f) * 4;
    proto = ip[9];
    if (get16(ip + 6) & 0x1fff)
      return 0;
    }
  else if ((ip[0] >> 4) == 6)
    {
    off = 40;
    proto = ip[6];
    }
  else
    return 0;
  if (((proto != 6) && (proto != 17)) || (t->proto && (proto != t->proto)) ||
      (len < off + 4))
    return 0;
  sp = get16(ip + off);
  dp = get16(ip + off + 2);
  return ((sp >= t->lo) && (sp <= t->hi)) || ((dp >= t->lo) && (dp <= t->hi));
}

/* off, or <qci>:<udp|tcp|any>:<lo>-<hi> */
char *tft_word(t_tft *t, char *w, int len)
{
  if (!t->qci)
    snprintf(w, len, "off");
  else
    snprintf(w, len, "%d:%s:%d-%d", t->qci, (t->proto == 17) ? "udp" :
             (t->proto == 6) ? "tcp" : "any", t->lo, t->hi);
  return w;
}

/* -1 not a word of tft_word */
int tft_parse(char *v, t_tft *t)
{
  char p[8];
  int q, lo, hi, n = 0;
  memset(t, 0, sizeof(t_tft));
  if (!strcmp(v, "off"))
    return 0;
  if ((sscanf(v, "%d:%7[a-z]:%d-%d%n", &q, p, &lo, &hi, &n) != 4) ||
      v[n] || (q < 1) || (q > 9) || (lo < 1) || (lo > hi) || (hi > 65535))
    return -1;
  if (!strcmp(p, "udp"))
    t->proto = 17;
  else if (!strcmp(p, "tcp"))
    t->proto = 6;
  else if (strcmp(p, "any"))
    return -1;
  t->qci = q;
  t->lo = lo;
  t->hi = hi;
  return 0;
}

int bsr_index(int bytes)
{
  int i;
  if (bytes <= 0)
    return 0;
  for (i = 1; i < 63; i++)
    if ((uint32_t) bytes <= g_bsr[i])
      return i;
  return 63;
}

int bsr_bytes(int idx)
{
  if (idx <= 0)
    return 0;
  if (idx >= 63)
    return 150001;
  return (int) g_bsr[idx];
}

/* TS 36.101 table 5.7.3-1, the bands of the defaults and a few others */
double earfcn_mhz(int n)
{
  if ((n >= 0) && (n <= 599))
    return 2110.0 + 0.1 * n;
  if ((n >= 1200) && (n <= 1949))
    return 1805.0 + 0.1 * (n - 1200);
  if ((n >= 2750) && (n <= 3449))
    return 2620.0 + 0.1 * (n - 2750);
  if ((n >= 3450) && (n <= 3799))
    return 925.0 + 0.1 * (n - 3450);
  if ((n >= 6150) && (n <= 6449))
    return 791.0 + 0.1 * (n - 6150);
  if ((n >= 9210) && (n <= 9659))
    return 758.0 + 0.1 * (n - 9210);
  if ((n >= 38650) && (n <= 39649))
    return 2300.0 + 0.1 * (n - 38650);
  return 0;
}

/* band 40, of tdd */
int earfcn_tdd(int n)
{
  return (n >= 38650) && (n <= 39649);
}

/* TS 36.211 table 4.2-2, the uplink-downlink configurations */
const char *lte_tdd_pattern(int cfg)
{
  static const char *p[7] = { "DSUUUDSUUU", "DSUUDDSUUD", "DSUDDDSUDD",
                              "DSUUUDDDDD", "DSUUDDDDDD", "DSUDDDDDDD",
                              "DSUUUDSUUD" };
  return ((cfg >= 0) && (cfg <= 6)) ? p[cfg] : NULL;
}

/* xorshift32 of the seed of the lte */
static uint32_t g_rnd = 2463534242U;

void rnd_seed(uint32_t s)
{
  g_rnd = s ? s : 2463534242U;
}

uint32_t rnd(void)
{
  g_rnd ^= g_rnd << 13;
  g_rnd ^= g_rnd >> 17;
  g_rnd ^= g_rnd << 5;
  return g_rnd;
}

double rnd_u(void)
{
  return (rnd() + 0.5) / 4294967296.0;
}

double rnd_n(void)
{
  return sqrt(-2.0 * log(rnd_u())) * cos(2.0 * M_PI * rnd_u());
}

/* what the emulation lost: a tb past its last harq, a queue full, a
   context gone with its data */
uint64_t g_lte_lost;

void lte_lost(void)
{
  g_lte_lost += 1;
}

/* who: ue<who>, the leg of a ue past nb_ue, the cell -who, pdn<who-100>,
   the lte 0 */
void who_word(int who, char *w, int len)
{
  char s[16];
  if (who > 100)
    snprintf(w, len, " pdn%d", who - 100);
  else if ((who > g_lte.nb_ue) && (who <= g_lte.nb_uex))
    snprintf(w, len, " ue%d leg", ue_main(who));
  else if (who > 0)
    snprintf(w, len, " ue%d", who);
  else if (who < 0)
    snprintf(w, len, " %s", cell_name(-who, s, sizeof(s)));
  else
    w[0] = 0;
}

/* a.b.c.d or a.b.c.d/len; plen NULL refuses a length */
int ip_parse(char *s, uint32_t *ip, int *plen)
{
  unsigned int a, b, c, d;
  int l = 32, n = 0;
  char tail;
  /* plen asked: the length too, 8..30 */
  if (plen)
    {
    if ((sscanf(s, "%u.%u.%u.%u/%d%n", &a, &b, &c, &d, &l, &n) != 5) ||
        s[n] || (l < 8) || (l > 30))
      return -1;
    }
  else if ((sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4))
    return -1;
  if ((a > 255) || (b > 255) || (c > 255) || (d > 255))
    return -1;
  *ip = (a << 24) | (b << 16) | (c << 8) | d;
  if (plen)
    *plen = l;
  return 0;
}

char *ip_str(uint32_t ip, char *s)
{
  sprintf(s, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 0xff, (ip >> 8) & 0xff,
          ip & 0xff);
  return s;
}

/* the internet checksum of d, sum carrying a pseudo header */
uint16_t ip_csum(uint8_t *d, int len, uint32_t sum)
{
  return ntohs(sum_end(htons(sum_fold(sum)), d, len));
}

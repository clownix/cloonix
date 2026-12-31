/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-lte-selftest [nr] [capture]: the vectors of the security, the tables, the
   rlc over a channel that loses, the pdcp, the mac, then whole systems on
   a clock of their own, their lans played by the test; 0 when all hold. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <fcntl.h>

#include "io_clownix.h"
#include "lte.h"
#include "../../sat/src/radio_check.h"

/* the capture kept there, those of the other tests beside it */
static const char *g_keep;

static uint64_t g_clock;
static char g_why[MAX_PATH_LEN];

/* a line of keys refused, why; SET one that is taken */
static int refused(const char *line)
{
  return lte_cnf((char *) line, g_why, sizeof(g_why), g_clock) != 0;
}

#define SET(line) CHECK(!refused(line), "%s: %s", line, g_why)

static int hexeq(uint8_t *d, const char *hex, int n)
{
  unsigned int b;
  int i;
  for (i = 0; i < n; i++)
    {
    if (sscanf(hex + 2 * i, "%2x", &b) != 1)
      return 0;
    if (d[i] != b)
      return 0;
    }
  return 1;
}

static void hexin(uint8_t *d, const char *hex, int n)
{
  unsigned int b;
  int i;
  for (i = 0; i < n; i++)
    {
    sscanf(hex + 2 * i, "%2x", &b);
    d[i] = (uint8_t) b;
    }
}

static void ts_vectors(void)
{
  uint8_t k[16], rand[16], sqn[6], amf[2], opc[16], mac_a[8], mac_s[8];
  uint8_t res[8], ck[16], ik[16], ak[6], akstar[6], kasme[32], key[16];
  uint8_t x[64], m[64], mac[16], b[100];
  int i;
  hexin(k, "465b5ce8b199b49faa5f0a2ee238a6bc", 16);
  hexin(rand, "23553cbe9637a89d218ae64dae47bf35", 16);
  hexin(sqn, "ff9bb4d0b607", 6);
  hexin(amf, "b9b9", 2);
  hexin(opc, "cd63cb71954a9f4e48a5994e37a02baf", 16);
  milenage(k, opc, rand, sqn, amf, mac_a, mac_s, res, ck, ik, ak, akstar);
  CHECK(hexeq(mac_a, "4a9ffac354dfafb3", 8), "milenage f1");
  CHECK(hexeq(mac_s, "01cfaf9ec4e871e9", 8), "milenage f1*");
  CHECK(hexeq(res, "a54211d5e3ba50bf", 8), "milenage f2");
  CHECK(hexeq(ck, "b40ba9a3c58b2a05bbf0d987b21bf8cb", 16), "milenage f3");
  CHECK(hexeq(ik, "f769bcd751044604127672711c6d3441", 16), "milenage f4");
  CHECK(hexeq(ak, "aa689c648370", 6), "milenage f5");
  CHECK(hexeq(akstar, "451e8beca43b", 6), "milenage f5*");
  hexin(ck, "7bc15d69309cf3ec5d324404edd6f0f9", 16);
  hexin(ik, "c15d69309cf3ec5d324404edd6f0f97b", 16);
  hexin(ak, "5d69309cf3ec", 6);
  hexin(sqn, "0000000012d9", 6);
  for (i = 0; i < 6; i++)
    sqn[i] ^= ak[i];
  kasme_of(ck, ik, sqn, 1, 1, kasme);
  CHECK(hexeq(kasme, "d5ef4d8f33266902295d42f322a2f2cf11fb2ccc124c09b4d88d"
              "361597037990", 32), "kasme");
  key_alg(kasme, 1, 0, key);
  CHECK(hexeq(key, "e4cf7fecbad4b8c37db4a190e119225c", 16), "k nas enc");
  key_alg(kasme, 2, 1, key);
  CHECK(hexeq(key, "b79408e243dd367dc8c6392295b3b451", 16), "k nas int");
  hexin(key, "2b7e151628aed2a6abf7158809cf4f3c", 16);
  cmac(key, x, 0, mac);
  CHECK(hexeq(mac, "bb1d6929e95937287fa37d129b756746", 16), "cmac empty");
  hexin(m, "6bc1bee22e409f96e93d7e117393172a", 16);
  cmac(key, m, 16, mac);
  CHECK(hexeq(mac, "070a16b46b4d4144f79bdd9dd04a287c", 16), "cmac 16");
  hexin(key, "d3c5d592327fb11c4035c6680af8c6d1", 16);
  hexin(m, "484583d5afe082ae", 8);
  eia2(key, 0x398a59b4, 0x1a, 1, m, 8, mac);
  CHECK(hexeq(mac, "b93787e6", 4), "eia2 test set 2 %02x%02x%02x%02x",
        mac[0], mac[1], mac[2], mac[3]);
  hexin(m, "981ba6824c1bfb1ab485472029b71d808ce33e2cc3c0b5fc1f3de8a6dc66b1f0",
        32);
  eea2(key, 0x398a59b4, 0x15, 1, m, 32);
  CHECK(hexeq(m, "e9fed8a63d155304d71df20bf3e82214b20ed7dad2f233dc3c22d7bdee"
              "ed8e", 31), "eea2 test set 1");
  /* SNOW 3G and ZUC: vectors of TS 33.401 annex C and TS 35.223, those
     of the unit tests of Open5GS */
  hexin(key, "2bd6459f82c5b300952c49104881ff48", 16);
  hexin(b, "3332346263393861373479", 11);
  eia1(key, 0x38a6f056, 0x1f, 0, b, 11, mac);
  CHECK(hexeq(mac, "731f1165", 4), "eia1 %02x%02x%02x%02x", mac[0], mac[1],
        mac[2], mac[3]);
  hexin(b, "7ec61272743bf1614726446a6c38ced166f6ca76eb5430044286346cef130f"
        "92922b03450d3a9975e5bd2ea0eb55ad8e1b199e3ec4316020e9a1b285e76279"
        "5359b7bdfd39bef4b2484583d5afe082aee638bf5fd5a606193901a08f4ab41a"
        "ab9b134880", 100);
  eea1(key, 0x72a4f20f, 0x0c, 1, b, 100);
  CHECK(hexeq(b, "8ceba62943dced3a0990b06ea1b0a2c4fb3cedc71b369f42ba64c1eb66"
              "65e72aa1c9bb0deaa20fe86058b8baee2c2e7f0becce48b52932a53c9d5f"
              "931a3a7c532259af4325e2a65e3084ad5f6a513b7bddc1b65f0aa0d97a05"
              "3db55a88c4c4f9605e4143", 100), "eea1");
  hexin(key, "c9e6cec4607c72db000aefa88385ab0a", 16);
  hexin(b, "983b41d47d780c9e1ad11d7eb70391b1de0b35da2dc62f83e7b78d6306ca0e"
        "a07e941b7be91348f9fcb170e2217fecd97f9f68adb16e5d7d21e569d280ed77"
        "5cebde3f4093c5388100", 73);
  eia3(key, 0xa94059da, 0xa, 1, b, 73, mac);
  CHECK(hexeq(mac, "24a842b3", 4), "eia3 test set 3 %02x%02x%02x%02x",
        mac[0], mac[1], mac[2], mac[3]);
  hexin(key, "173d14ba5003731d7a60049470f00a29", 16);
  hexin(b, "6cf65340735552ab0c9752fa6f9025fe0bd675d9005875b200", 25);
  eea3(key, 0x66035492, 0xf, 0, b, 25);
  CHECK(hexeq(b, "a6c85fc66afb8533aafc2518dfe784940ee1e4b030238cc810", 25),
        "eea3 test set 1");
  plmn_bytes(1, 1, x);
  CHECK(hexeq(x, "00f110", 3), "plmn 001 01");
}

static void ts_tables(void)
{
  int tbs, mcs, k, last = -1;
  CHECK(tbs_bits(0, 1) == 16, "tbs 0 1");
  CHECK(tbs_bits(26, 100) == 75376, "tbs 26 100");
  CHECK(tbs_bits(9, 50) == 7992, "tbs 9 50 %d", tbs_bits(9, 50));
  CHECK((mcs_itbs(10, 0) == 9) && (mcs_itbs(10, 1) == 10) &&
        (mcs_itbs(28, 0) == 26), "mcs to itbs");
  CHECK((mcs_qm(9, 0) == 2) && (mcs_qm(10, 0) == 4) && (mcs_qm(17, 0) == 6) &&
        (mcs_qm(28, 1) == 4), "qm");
  CHECK((cqi_of_sinr(-10) == 0) && (cqi_of_sinr(0.2) == 4) &&
        (cqi_of_sinr(30) == 15), "cqi of sinr");
  for (k = 0; k <= 15; k++)
    {
    mcs = mcs_select(k, 50, nre_dl(50, 0, 50, 1, 1, 1), 0, &tbs);
    CHECK(mcs >= last, "mcs of cqi %d: %d after %d", k, mcs, last);
    last = mcs;
    }
  CHECK(last == 28, "mcs of cqi 15 %d", last);
  CHECK(nre_dl(50, 0, 1, 1, 1, 1) == 150, "nre of a prb %d",
        nre_dl(50, 0, 1, 1, 1, 1));
  CHECK((nb_cce(50, 1) == 10) && (nb_cce(50, 2) == 26) &&
        (nb_cce(50, 3) == 43), "cces %d %d %d", nb_cce(50, 1),
        nb_cce(50, 2), nb_cce(50, 3));
  CHECK((bsr_index(0) == 0) && (bsr_index(10) == 1) && (bsr_index(11) == 2) &&
        (bsr_index(200000) == 63) && (bsr_bytes(bsr_index(1000)) >= 1000),
        "bsr");
  CHECK(ul_nprb_ok(12) && ul_nprb_ok(25) && (!ul_nprb_ok(7)) &&
        (!ul_nprb_ok(14)), "pusch sizes");
  CHECK((bler(30, 1000, 1000) < 0.001) && (bler(-10, 20000, 1000) > 0.99),
        "bler");
  CHECK(fabs(earfcn_mhz(3350) - 2680.0) < 0.01, "earfcn");
}

/* rlc over a channel: two am entities, the pdus of one lost at random */
static int g_got[2000], g_nb_got, g_bad;

static void got_sdu(void *o, int lcid, uint8_t *d, int len)
{
  int id = (d[0] << 8) | d[1], i;
  (void) o;
  (void) lcid;
  for (i = 2; i < len; i++)
    if (d[i] != (uint8_t) (id + i))
      g_bad += 1;
  if (g_nb_got < 2000)
    g_got[g_nb_got++] = id;
}

static void no_sdu(void *o, int lcid, uint8_t *d, int len)
{
  (void) o;
  (void) lcid;
  (void) d;
  (void) len;
}

/* nb sdus of random sizes over pdus of random sizes, loss of them, swap
   each pair of pdus delivered in the reverse order; um sdu_lost in lost */
static void rlc_run(int mode, double loss, int swap, int nb, int *got,
                    int *lost)
{
  t_rlc a, b;
  uint8_t sdu[LTE_SDU_MAX], pdu[LTE_TB_MAX], held[LTE_TB_MAX];
  uint64_t t = 1000;
  int i, j, n, len, sent = 0, nh = 0;
  memset(&a, 0, sizeof(a));
  memset(&b, 0, sizeof(b));
  rlc_init(&a, mode, LTE_DRB, 1, no_sdu, NULL);
  rlc_init(&b, mode, LTE_DRB, 1, got_sdu, NULL);
  g_nb_got = g_bad = 0;
  for (i = 0; i < 20000; i++, t += 1000)
    {
    while ((sent < nb) && (a.sdu.nb < 100))
      {
      len = 3 + (int) (rnd() % 1400);
      sdu[0] = (uint8_t) (sent >> 8);
      sdu[1] = (uint8_t) sent;
      for (j = 2; j < len; j++)
        sdu[j] = (uint8_t) (sent + j);
      rlc_sdu(&a, sdu, len, t);
      sent += 1;
      }
    for (j = 0; j < 3; j++)
      {
      n = g_rat->rlc_build(&a, pdu, 50 + (int) (rnd() % 3000), t);
      if ((n <= 0) || (rnd_u() < loss))
        continue;
      if (swap && (!nh))
        {
        memcpy(held, pdu, n);
        nh = n;
        continue;
        }
      g_rat->rlc_rx(&b, pdu, n, t);
      if (nh)
        g_rat->rlc_rx(&b, held, nh, t);
      nh = 0;
      }
    n = g_rat->rlc_build(&b, pdu, 200, t);
    if ((n > 0) && (rnd_u() >= loss))
      g_rat->rlc_rx(&a, pdu, n, t);
    g_rat->rlc_timers(&a, t);
    g_rat->rlc_timers(&b, t);
    if ((sent == nb) && (!a.sdu.nb) && (a.vt_a == a.vt_s) && (i > 100) &&
        (mode == rlc_am))
      break;
    if ((sent == nb) && (!a.sdu.nb) && nh)
      {
      g_rat->rlc_rx(&b, held, nh, t);
      nh = 0;
      }
    }
  *got = g_nb_got;
  *lost = (int) b.sdu_lost;
  rlc_free(&a);
  rlc_free(&b);
}

static int got_in_order(void)
{
  int i;
  for (i = 1; i < g_nb_got; i++)
    if (g_got[i] <= g_got[i - 1])
      return 0;
  return 1;
}

static void ts_rlc(void)
{
  int got, lost, i, inorder = 1;
  rlc_run(rlc_am, 0.0, 0, 300, &got, &lost);
  CHECK((got == 300) && (!g_bad), "am clean: %d of 300, %d bad", got, g_bad);
  rlc_run(rlc_am, 0.2, 0, 500, &got, &lost);
  for (i = 0; i < got; i++)
    if (g_got[i] != i)
      inorder = 0;
  CHECK((got == 500) && inorder && (!g_bad), "am lossy: %d of 500, in "
        "order %d, %d bad", got, inorder, g_bad);
  rlc_run(rlc_um, 0.0, 0, 300, &got, &lost);
  CHECK((got == 300) && got_in_order() && (!g_bad) && (!lost),
        "um clean: %d of 300, %d bad, %d lost", got, g_bad, lost);
  rlc_run(rlc_um, 0.0, 1, 300, &got, &lost);
  CHECK((got == 300) && got_in_order() && (!g_bad) && (!lost),
        "um reordered: %d of 300, in order %d, %d bad, %d lost", got,
        got_in_order(), g_bad, lost);
  rlc_run(rlc_um, 0.2, 1, 500, &got, &lost);
  CHECK((got < 500) && (got > 150) && got_in_order() && (!g_bad) &&
        lost && (got + lost <= 500), "um lossy and "
        "reordered: %d of 500, %d counted lost, in order %d, %d bad", got,
        lost, got_in_order(), g_bad);
}

/* a pdu lost then sent again in parts of 50 bytes, the sdus ending where a
   part does */
static void ts_parts(void)
{
  t_rlc a, b;
  uint8_t sdu[1000], pdu[LTE_TB_MAX];
  uint64_t t = 1000;
  int i, j, n;
  rlc_init(&a, rlc_am, LTE_DRB, 1, no_sdu, NULL);
  rlc_init(&b, rlc_am, LTE_DRB, 1, got_sdu, NULL);
  g_nb_got = g_bad = 0;
  for (i = 0; i < 6; i++)
    {
    sdu[0] = 0;
    sdu[1] = (uint8_t) i;
    for (j = 2; j < 1000; j++)
      sdu[j] = (uint8_t) (i + j);
    rlc_sdu(&a, sdu, 1000, t);
    }
  g_rat->rlc_build(&a, pdu, 4000, t);
  for (i = 0; (i < 3000) && (g_nb_got < 6); i++, t += 1000)
    {
    if ((n = g_rat->rlc_build(&a, pdu, 54, t)) > 0)
      g_rat->rlc_rx(&b, pdu, n, t);
    if ((n = g_rat->rlc_build(&b, pdu, 200, t)) > 0)
      g_rat->rlc_rx(&a, pdu, n, t);
    g_rat->rlc_timers(&a, t);
    g_rat->rlc_timers(&b, t);
    }
  CHECK((g_nb_got == 6) && (!g_bad) && got_in_order() && (!a.fail),
        "a pdu in parts of 50 bytes: %d sdus of 6, %d bad, failed %d",
        g_nb_got, g_bad, a.fail);
  rlc_free(&a);
  rlc_free(&b);
}

/* sdus refused by a full queue, then others: each one unwrapped whole */
static void ts_unwrap(void)
{
  t_rb rb;
  t_pq q;
  t_pk *pk;
  uint8_t kenb[32], sdu[100], pdu[2000];
  int i, k, nb = 0, bad = 0, last = -1;
  memset(kenb, 5, 32);
  memset(&rb, 0, sizeof(rb));
  memset(&q, 0, sizeof(q));
  q.max = 2 * LTE_RLC_Q;
  rb_init(&rb, LTE_DRB, 0, 1, no_sdu, NULL);
  pdcp_keys(&(rb.pdcp), kenb, 2, 0);
  for (i = 0; i < LTE_RLC_Q + 50; i++)
    {
    for (k = 0; k < 100; k++)
      sdu[k] = (uint8_t) (i + k);
    put16(sdu, i);
    if (i == LTE_RLC_Q + 40)
      for (k = 0; k < 20; k++)
        g_rat->rlc_build(&(rb.rlc), pdu, 1000, 1000);
    rb_send(&rb, LTE_DRB, sdu, 100, 1000);
    }
  warn_taken("an rlc queue is full");
  rb_unwrap(&rb, LTE_DRB, &q);
  while ((pk = pq_get(&q)) != NULL)
    {
    i = get16(pk->d);
    if ((pk->len != 100) || (i <= last))
      bad += 1;
    for (k = 2; k < pk->len; k++)
      bad += (pk->d[k] != (uint8_t) (i + k));
    last = i;
    nb += 1;
    free(pk);
    }
  CHECK((nb > 10) && (!bad) && (last == LTE_RLC_Q + 49),
        "the sdus around a full queue: %d, %d bad, the last %d", nb, bad,
        last);
  rb_free(&rb);
}

static void ts_pdcp(void)
{
  t_pdcp tx, rx;
  uint8_t kenb[32], sdu[100], pdu[200], out[200];
  int n, i, ok = 1;
  for (i = 0; i < 32; i++)
    kenb[i] = (uint8_t) i;
  for (i = 0; i < 100; i++)
    sdu[i] = (uint8_t) (i * 7);
  pdcp_init(&tx, 1, 1);
  pdcp_init(&rx, 1, 0);
  pdcp_keys(&tx, kenb, 2, 1);
  pdcp_keys(&rx, kenb, 2, 1);
  for (i = 0; i < 40; i++)
    {
    n = pdcp_tx(&tx, LTE_SRB1, sdu, 100, pdu);
    n = pdcp_rx(&rx, LTE_SRB1, pdu, n, out);
    if ((n != 100) || memcmp(out, sdu, 100))
      ok = 0;
    }
  CHECK(ok, "srb eia2 eea2, 40 sdus over the wrap of the sn");
  n = pdcp_tx(&tx, LTE_SRB1, sdu, 100, pdu);
  pdu[10] ^= 1;
  CHECK(pdcp_rx(&rx, LTE_SRB1, pdu, n, out) == -1, "a pdu altered fails");
  pdcp_init(&tx, 0, 0);
  pdcp_init(&rx, 0, 1);
  pdcp_keys(&tx, kenb, 2, 0);
  pdcp_keys(&rx, kenb, 2, 0);
  for (i = 0, ok = 1; i < 5000; i++)
    {
    n = pdcp_tx(&tx, LTE_DRB, sdu, 100, pdu);
    if ((i % 7) == 3)
      continue;
    n = pdcp_rx(&rx, LTE_DRB, pdu, n, out);
    if ((n != 100) || memcmp(out, sdu, 100))
      ok = 0;
    }
  CHECK(ok, "drb eea2, 5000 sdus over the wrap of the sn, some lost");
}

static int g_sdu_lc[16], g_sdu_len[16], g_ce_lc[8], g_nsdu, g_nce;

static void p_sdu(void *c, int lcid, uint8_t *d, int len)
{
  (void) c;
  (void) d;
  if (g_nsdu < 16)
    {
    g_sdu_lc[g_nsdu] = lcid;
    g_sdu_len[g_nsdu++] = len;
    }
}

static void p_ce(void *c, int lcid, uint8_t *d, int len)
{
  (void) c;
  (void) d;
  (void) len;
  if (g_nce < 8)
    g_ce_lc[g_nce++] = lcid;
}

static void ts_mac(void)
{
  t_rb rb[LTE_NB_LC];
  uint8_t out[2000], sdu[300], ced[8] = { 1, 2, 3, 4, 5, 6, 0, 0 };
  int ce[1] = { 28 }, cel[1] = { 6 }, l;
  memset(rb, 0, sizeof(rb));
  memset(sdu, 0x55, sizeof(sdu));
  for (l = LTE_SRB1; l < LTE_NB_LC; l++)
    rb_init(&(rb[l]), l, 1, 1, no_sdu, NULL);
  rb_send(&(rb[LTE_SRB1]), LTE_SRB1, sdu, 20, 0);
  rb_send(&(rb[LTE_DRB]), LTE_DRB, sdu, 300, 0);
  g_rat->mac_pdu_build(rb, 1000, out, ce, 1, ced, cel, 0);
  g_nsdu = g_nce = 0;
  CHECK(!g_rat->mac_pdu_parse(out, 1000, 0, p_sdu, p_ce, NULL), "parse");
  CHECK((g_nce == 1) && (g_ce_lc[0] == 28) && (g_nsdu == 2) &&
        (g_sdu_lc[0] == LTE_SRB1) && (g_sdu_lc[1] == LTE_DRB) &&
        (g_sdu_len[1] == 300 + g_rat->pdcp_hdr + 1 + 2), "a pdu of a "
        "ce and two sdus: %d %d %d", g_nce, g_nsdu, g_sdu_len[1]);
  CHECK(g_rat->mac_pdu_parse((uint8_t *) ((g_rat == &g_rat_lte) ? "\x1a\x00" :
                                          "\x35\x00"), 2, 0, p_sdu, p_ce,
                             NULL) == -1, "a pdu of a bad lcid refused");
  for (l = LTE_SRB1; l < LTE_NB_LC; l++)
    rb_free(&(rb[l]));
}

/* the lans of a system played by the test: a server 172.17.0.2 on each
   pdn lan, a guest on each ue lan */
#define LAN_Q 256
typedef struct t_lan
{
  int nb;
  int len[LAN_Q];
  uint8_t d[LAN_Q][1520];
} t_lan;

static t_lan g_lan[LTE_MAX_SIDE];
static const uint8_t g_srv_mac[6] = { 0x02, 0, 0, 0, 0, 0x02 };
static const uint8_t g_gst_mac[6] = { 0x02, 0, 0, 0, 0, 0x11 };
static int g_srv_echo;
static uint64_t g_udp_rx[LTE_MAX_UE + 1];

static uint32_t srv_ip(int p)
{
  return (172u << 24) | (17u << 16) | ((uint32_t) (p - 1) << 8) | 2;
}

static void frame(int side, const uint8_t *dst, const uint8_t *src, int et,
                  uint8_t *d, int len)
{
  uint8_t f[1520];
  memcpy(f, dst, 6);
  memcpy(f + 6, src, 6);
  put16(f + 12, et);
  memcpy(f + 14, d, len);
  lte_rx(side, f, len + 14);
}

static int ip_pkt(uint8_t *p, uint32_t src, uint32_t dst, int proto,
                  uint8_t *l4, int l4len)
{
  memset(p, 0, 20);
  p[0] = 0x45;
  put16(p + 2, 20 + l4len);
  put16(p + 4, (int) (rnd() & 0xffff));
  p[8] = 64;
  p[9] = (uint8_t) proto;
  put32(p + 12, src);
  put32(p + 16, dst);
  put16(p + 10, ip_csum(p, 20, 0));
  memcpy(p + 20, l4, l4len);
  return 20 + l4len;
}

static int icmp_echo(uint8_t *l4, int type, int id, int seq, int size)
{
  memset(l4, 0, 8 + size);
  l4[0] = (uint8_t) type;
  put16(l4 + 4, id);
  put16(l4 + 6, seq);
  put16(l4 + 2, ip_csum(l4, 8 + size, 0));
  return 8 + size;
}

/* the ipv6 of the tests: fd17::2 the server of pdn1 */
static const uint8_t g_srv6[16] = { 0xfd, 0x17, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                    0, 0, 0, 0, 2 };

static uint16_t t_csum6(uint8_t *ip, int plen)
{
  uint32_t sum = (uint32_t) plen + ip[6];
  int i;
  for (i = 8; i < 40; i += 2)
    sum += (ip[i] << 8) | ip[i + 1];
  return ip_csum(ip + 40, plen, sum);
}

/* an ipv6 packet of n bytes after its header, its checksum when icmpv6 or
   udp; its length */
static int ip6_pkt(uint8_t *ip, const uint8_t *src, const uint8_t *dst,
                   int nh, int n)
{
  int ck = (nh == 58) ? 2 : 6;
  memset(ip, 0, 40);
  ip[0] = 0x60;
  put16(ip + 4, n);
  ip[6] = (uint8_t) nh;
  ip[7] = 64;
  memcpy(ip + 8, src, 16);
  memcpy(ip + 24, dst, 16);
  if (nh == 17)
    put16(ip + 44, n);
  put16(ip + 40 + ck, 0);
  put16(ip + 40 + ck, t_csum6(ip, n));
  return 40 + n;
}

/* the server answers the neighbour solicitation of its address and the
   echo to it */
static void srv_rx6(int pn, uint8_t *d, int len)
{
  uint8_t p[1500], *ip = d + 14, *m = d + 54;
  int pl, n;
  if ((len < 62) || (ip[6] != 58))
    return;
  pl = get16(ip + 4);
  if ((m[0] == 135) && (pl >= 24) && (!memcmp(m + 8, g_srv6, 16)))
    {
    memset(p + 40, 0, 32);
    p[40] = 136;
    p[44] = 0x60;
    memcpy(p + 48, g_srv6, 16);
    p[64] = 2;
    p[65] = 1;
    memcpy(p + 66, g_srv_mac, 6);
    n = ip6_pkt(p, g_srv6, ip + 8, 58, 32);
    p[7] = 255;
    put16(p + 42, 0);
    put16(p + 42, t_csum6(p, 32));
    frame(side_of_pdn(pn), d + 6, g_srv_mac, 0x86dd, p, n);
    }
  else if ((m[0] == 128) && (!memcmp(ip + 24, g_srv6, 16)) &&
           (pl + 40 <= len - 14))
    {
    memcpy(p + 40, m, pl);
    p[40] = 129;
    n = ip6_pkt(p, g_srv6, ip + 8, 58, pl);
    frame(side_of_pdn(pn), d + 6, g_srv_mac, 0x86dd, p, n);
    }
}

/* the ping ip turned into its reply p */
static int echo_back(uint8_t *p, uint8_t *ip)
{
  int ihl = (ip[0] & 0x0f) * 4, tl = get16(ip + 2);
  memcpy(p, ip, tl);
  put32(p + 12, get32(ip + 16));
  put32(p + 16, get32(ip + 12));
  p[10] = p[11] = 0;
  put16(p + 10, ip_csum(p, ihl, 0));
  p[ihl] = 0;
  p[ihl + 2] = p[ihl + 3] = 0;
  put16(p + ihl + 2, ip_csum(p + ihl, tl - ihl, 0));
  return tl;
}

/* the server of a pdn lan: arp, ping, udp counted per ue port */
static void srv_rx(int pn, uint8_t *d, int len)
{
  uint8_t a[28], p[1500], *ip = d + 14;
  if (get16(d + 12) == 0x86dd)
    {
    srv_rx6(pn, d, len);
    return;
    }
  if ((get16(d + 12) == 0x0806) && (get16(d + 20) == 1) &&
      (get32(d + 38) == srv_ip(pn)))
    {
    put16(a, 1);
    put16(a + 2, 0x0800);
    a[4] = 6;
    a[5] = 4;
    put16(a + 6, 2);
    memcpy(a + 8, g_srv_mac, 6);
    put32(a + 14, srv_ip(pn));
    memcpy(a + 18, d + 22, 6);
    memcpy(a + 24, d + 28, 4);
    frame(side_of_pdn(pn), d + 6, g_srv_mac, 0x0806, a, 28);
    return;
    }
  if ((get16(d + 12) != 0x0800) || (len < 34))
    return;
  if ((ip[9] == 1) && (ip[(ip[0] & 0x0f) * 4] == 8) && g_srv_echo)
    frame(side_of_pdn(pn), d + 6, g_srv_mac, 0x0800, p, echo_back(p, ip));
}

/* the guest of a ue lan answers a ping of its address */
static void gst_rx(int u, uint8_t *d, int len)
{
  uint8_t p[1500], *ip = d + 14;
  if ((len < 42) || (get16(d + 12) != 0x0800) || (ip[9] != 1) ||
      (ip[(ip[0] & 0x0f) * 4] != 8) || (get32(ip + 16) != g_lte.ue[u].ip))
    return;
  frame(side_of_ue(u), d + 6, g_gst_mac, 0x0800, p, echo_back(p, ip));
}

static void voice_seen(uint8_t *d, int len);

static void hook(int side, uint8_t *d, int len)
{
  t_lan *l = &(g_lan[side]);
  int pn = side + 1;
  if ((side < g_lte.nb_pdn) && (len >= 14))
    srv_rx(pn, d, len);
  if (side >= g_lte.nb_pdn)
    gst_rx(side - g_lte.nb_pdn + 1, d, len);
  if ((side >= g_lte.nb_pdn) && (len >= 42) && (get16(d + 12) == 0x0800) &&
      (d[23] == 17))
    {
    g_udp_rx[side - g_lte.nb_pdn + 1] += 1;
    voice_seen(d, len);
    }
  if ((l->nb < LAN_Q) && (len <= 1520))
    {
    memcpy(l->d[l->nb], d, len);
    l->len[l->nb++] = len;
    }
}

static void lan_clear(void)
{
  memset(g_lan, 0, sizeof(g_lan));
}

/* the clock of the system forward by ms */
static void run(int ms)
{
  int i;
  for (i = 0; i < ms; i++)
    {
    g_clock += 1000;
    lte_tick(g_clock);
    ktrc_tell(0);
    kerr_read();
    }
}

/* nb_enb cells of the item, nb_gnb en-gnbs after them */
static void sys_start_endc(int nb_enb, int nb_gnb, int nb_pdn, int nb_ue)
{
  g_clock = 1000000;
  lte_init(nb_enb, nb_gnb, nb_pdn, nb_ue);
  g_item_tx_hook = hook;
  lan_clear();
  memset(g_udp_rx, 0, sizeof(g_udp_rx));
  g_srv_echo = 1;
  g_lte_lost = 0;
}

static void sys_start(int nb_enb, int nb_pdn, int nb_ue)
{
  sys_start_endc(nb_enb, 0, nb_pdn, nb_ue);
}

static void sys_stop(void)
{
  void *m;
  int c, u, l;
  for (c = 1; c <= g_lte.nb_enb; c++)
    {
    for (u = 1; u <= g_lte.nb_uex; u++)
      ctx_free(g_lte.enb[c].ctx[u]);
    for (u = 0; u < 8; u++)
      ctx_free(g_lte.enb[c].tctx[u]);
    }
  for (u = 1; u <= g_lte.nb_uex; u++)
    {
    for (l = 0; l < LTE_NB_LC; l++)
      rb_free(&(g_lte.ue[u].rb[l]));
    pq_flush(&(g_lte.ue[u].ulq));
    pq_flush(&(g_lte.emm[u].pagq));
    path_free(g_lte.ue[u].mv.path);
    g_lte.ue[u].mv.path = NULL;
    }
  for (c = 1; c <= g_lte.nb_pdn; c++)
    pq_flush(&(g_lte.pdn[c].pend));
  while ((m = dq_due(&(g_lte.s1q), ~0ULL)) != NULL)
    free(m);
  g_item_tx_hook = NULL;
}

static int registered(void)
{
  int u, n = 0;
  for (u = 1; u <= g_lte.nb_ue; u++)
    if ((g_lte.ue[u].emm == emm_reg) && (g_lte.emm[u].state == emm_reg) &&
        g_lte.ue[u].ip && (g_lte.ue[u].ip == g_lte.emm[u].ip))
      n += 1;
  return n;
}

static void ue_at_m(int u, double x, double y)
{
  g_lte.ue[u].mv.x = x;
  g_lte.ue[u].mv.y = y;
}

/* a ping of the guest of ue u to dst; ms until its reply, -1 none */
static int ping(int u, uint32_t dst, int size, int wait)
{
  uint8_t l4[1500], p[1500];
  t_lan *l = &(g_lan[side_of_ue(u)]);
  int n, i, k, id = 0x1234 + u, seq = (int) (rnd() & 0x7fff);
  n = icmp_echo(l4, 8, id, seq, size);
  n = ip_pkt(p, g_lte.ue[u].ip, dst, 1, l4, n);
  l->nb = 0;
  frame(side_of_ue(u), g_lte.ue[u].mac, g_gst_mac, 0x0800, p, n);
  for (i = 1; i <= wait; i++)
    {
    run(1);
    for (k = 0; k < l->nb; k++)
      if ((l->len[k] >= 42) && (get16(l->d[k] + 12) == 0x0800) &&
          (l->d[k][23] == 1) && (l->d[k][34] == 0) &&
          (get16(l->d[k] + 38) == id) && (get16(l->d[k] + 40) == seq) &&
          (get32(l->d[k] + 30) == g_lte.ue[u].ip))
        return i;
    }
  return -1;
}

/* nb udp packets of the guest of ue u, or of the server to the port pub of
   the nat; per_ms a ms, 0 all at once */
static void udp_send(int u, int down, int sport, int dport, int nb, int size,
                     int per_ms)
{
  uint8_t l4[1500], p[1500];
  t_ue *ue = &(g_lte.ue[u]);
  t_pdn *pdn = &(g_lte.pdn[ue->apn]);
  int n, i;
  memset(l4, 0, sizeof(l4));
  put16(l4, sport);
  put16(l4 + 2, dport);
  put16(l4 + 4, 8 + size);
  for (i = 0; i < nb; i++)
    {
    n = ip_pkt(p, down ? srv_ip(ue->apn) : ue->ip,
               down ? pdn->ip : srv_ip(ue->apn), 17, l4, 8 + size);
    if (down)
      frame(side_of_pdn(ue->apn), pdn->mac, g_srv_mac, 0x0800, p, n);
    else
      frame(side_of_ue(u), ue->mac, g_gst_mac, 0x0800, p, n);
    if (per_ms && (!((i + 1) % per_ms)))
      run(1);
    }
}

/* the port of the nat of the flow of ue u, 0 none */
static int pub_of(int u)
{
  t_pdn *pdn = &(g_lte.pdn[g_lte.ue[u].apn]);
  int k;
  for (k = 0; k < LTE_NAT_MAX; k++)
    if (pdn->nt[k].used && (pdn->nt[k].proto == 17) &&
        (pdn->nt[k].ue_ip == g_lte.ue[u].ip) &&
        (pdn->nt[k].ue_port == 5000 + u))
      return pdn->nt[k].pub;
  return 0;
}

/* udp of the server to the ue through the nat: a binding first */
static void udp_down(int u, int nb, int size, int per_ms)
{
  udp_send(u, 0, 5000 + u, 9, 1, 10, 0);
  run(100);
  udp_send(u, 1, 9, pub_of(u), nb, size, per_ms);
}

/* udp of the guest of ue u to the server, nb packets, per_ms a ms */
static void udp_up(int u, int nb, int size, int per_ms)
{
  udp_send(u, 0, 6000 + u, 9, nb, size, per_ms);
}

/* udp of the server to the binding of the ue, nothing from the ue */
static void udp_only(int u, int nb, int size)
{
  CHECK(pub_of(u), "a binding of ue%d", u);
  udp_send(u, 1, 9, pub_of(u), nb, size, 0);
}

/* a router solicitation of the station mac on the lan of ue u: the tap of
   that lan sends it when the netns keeps its ipv6 */
static void stranger_rs(int u, const uint8_t *mac)
{
  uint8_t ip[40 + 16];
  static const uint8_t all_routers[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0, 0,
                                           0, 0, 0, 0, 0, 0, 2 };
  uint8_t ll[16] = { 0xfe, 0x80 };
  int n;
  memcpy(ll + 10, mac, 6);
  memset(ip + 40, 0, 16);
  ip[40] = 133;
  n = ip6_pkt(ip, ll, all_routers, 58, 16);
  frame(side_of_ue(u), (uint8_t *) "\x33\x33\x00\x00\x00\x02", mac,
        0x86dd, ip, n);
}

/* an echo of the guest of ue u, the solicitation of mac on its lan while
   it is out: 1 when its reply went to the guest */
static int reply_to_host(int u, const uint8_t *mac)
{
  uint8_t l4[100], p[200];
  t_lan *l = &(g_lan[side_of_ue(u)]);
  int n, i, k;
  n = icmp_echo(l4, 8, 0x2345, 7, 56);
  n = ip_pkt(p, g_lte.ue[u].ip, srv_ip(1), 1, l4, n);
  l->nb = 0;
  frame(side_of_ue(u), g_lte.ue[u].mac, g_gst_mac, 0x0800, p, n);
  run(2);
  stranger_rs(u, mac);
  for (i = 0; i < 500; i++)
    {
    run(1);
    for (k = 0; k < l->nb; k++)
      if ((l->len[k] >= 42) && (get16(l->d[k] + 12) == 0x0800) &&
          (l->d[k][23] == 1) && (l->d[k][34] == 0) &&
          (get16(l->d[k] + 38) == 0x2345))
        return !memcmp(l->d[k], g_gst_mac, 6);
    }
  return 0;
}

static void ts_attach(void)
{
  uint8_t d[600], a[28];
  t_lan *l;
  int u, i, k, rtt, ok;
  uint64_t up;
  sys_start(1, 1, 3);
  run(3000);
  CHECK(registered() == 3, "3 ues attached: %d", registered());
  for (u = 1; u <= 3; u++)
    CHECK(g_lte.ue[u].ip == pool_ip(1, u), "ue%d address", u);
  l = &(g_lan[side_of_ue(1)]);
  l->nb = 0;
  put16(a, 1);
  put16(a + 2, 0x0800);
  a[4] = 6;
  a[5] = 4;
  put16(a + 6, 1);
  memcpy(a + 8, g_gst_mac, 6);
  put32(a + 14, g_lte.ue[1].ip);
  memset(a + 18, 0, 6);
  put32(a + 24, g_lte.ue[1].ip & 0xffffff00u);
  a[27] |= 1;
  frame(side_of_ue(1), (uint8_t *) "\xff\xff\xff\xff\xff\xff", g_gst_mac,
        0x0806, a, 28);
  CHECK((l->nb == 1) && (get16(l->d[0] + 20) == 2) &&
        (!memcmp(l->d[0] + 22, g_lte.ue[1].mac, 6)), "the modem answers "
        "the arp of its gateway");
  memset(d, 0, sizeof(d));
  d[0] = 0x45;
  put16(d + 2, 28 + 300);
  d[8] = 64;
  d[9] = 17;
  put32(d + 16, 0xffffffffu);
  put16(d + 10, ip_csum(d, 20, 0));
  put16(d + 20, 68);
  put16(d + 22, 67);
  put16(d + 24, 308);
  d[28] = 1;
  d[29] = 1;
  d[30] = 6;
  put32(d + 32, 0xabcdef01);
  memcpy(d + 56, g_gst_mac, 6);
  put32(d + 28 + 236, 0x63825363);
  d[28 + 240] = 53;
  d[28 + 241] = 1;
  d[28 + 242] = 1;
  d[28 + 243] = 255;
  l->nb = 0;
  frame(side_of_ue(1), (uint8_t *) "\xff\xff\xff\xff\xff\xff", g_gst_mac,
        0x0800, d, 328);
  CHECK((l->nb == 1) && (get32(l->d[0] + 14 + 28 + 16) == g_lte.ue[1].ip) &&
        (l->d[0][14 + 28 + 242] == 2), "dhcp offer of the address of ue1");
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK((rtt > 0) && (rtt < 100), "ping of the server: %d ms", rtt);
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK((rtt > 0) && (rtt < 60), "ping again: %d ms", rtt);
  rtt = ping(2, g_lte.ue[3].ip, 56, 500);
  CHECK((rtt > 0) && (rtt < 100), "ping of ue3 by ue2: %d ms", rtt);
  rtt = ping(1, g_lte.pdn[1].ip, 56, 500);
  CHECK((rtt > 0) && (rtt < 100), "ping of the gateway: %d ms", rtt);
  up = g_lte.ue[1].tx_pk;
  rtt = ping(1, (g_lte.ue[1].ip & 0xffffff00u) | 1, 56, 50);
  CHECK((rtt == 1) && (g_lte.ue[1].tx_pk == up), "ping of the gateway of "
        "the modem, on its lan: %d ms, %lu up", rtt, (g_lte.ue[1].tx_pk - up));
  rtt = ping(1, srv_ip(1), 1400, 500);
  CHECK((rtt > 0) && (rtt < 100), "ping of 1400 bytes: %d ms", rtt);
  CHECK(reply_to_host(1, (const uint8_t *) "\x0e\x91\x3c\x55\x10\x07"),
        "a solicitation of another station on the lan of ue1: the reply to "
        "its host");
  udp_down(1, 3000, 1400, 3);
  run(500);
  CHECK(g_udp_rx[1] > 2900, "udp down: %lu of 3000", g_udp_rx[1]);
  ok = 1;
  for (i = 1; i <= 3; i++)
    for (k = 0; k < LTE_NB_LC; k++)
      if (g_lte.ue[i].rb[k].on && g_lte.ue[i].rb[k].rlc.fail)
        ok = 0;
  CHECK(ok, "no rlc of a ue failed");
  /* the arp answer of no address a packet awaits */
  ping(1, srv_ip(1) + 7, 56, 50);
  put16(a + 6, 2);
  memset(a + 8, 0, 6);
  put32(a + 14, srv_ip(1) + 7);
  frame(side_of_pdn(1), g_lte.pdn[1].mac, g_srv_mac, 0x0806, a, 28);
  CHECK(g_lte.pdn[1].pend.nb == 1, "an arp answer of no address: %d waiting",
        g_lte.pdn[1].pend.nb);
  run(4000);
  warn_taken("no arp answer of a next hop");
  sys_stop();
}

static void ts_rate(void)
{
  int i;
  uint64_t before;
  sys_start(1, 1, 1);
  ue_at_m(1, 50, 0);
  run(2000);
  CHECK(registered() == 1, "attached");
  udp_down(1, 10, 1400, 1);
  run(200);
  before = g_udp_rx[1];
  for (i = 0; i < 3; i++)
    udp_down(1, 1000, 1400, 1);
  run(300);
  CHECK(g_udp_rx[1] - before >= 2400, "udp down at 11 Mbit/s: %lu of 3000",
        (g_udp_rx[1] - before));
  CHECK(g_lte.enb[1].dl_tb > 2000, "transport blocks %lu", g_lte.enb[1].dl_tb);
  SET("enb1 bw=20 tm=3");
  for (i = 0; (i < 50) && (ping(1, srv_ip(1), 56, 100) < 0); i++);
  CHECK(i < 50, "back on the cell of 20 MHz after %d00 ms", i);
  udp_down(1, 10, 1400, 1);
  run(200);
  before = g_udp_rx[1];
  for (i = 0; i < 500; i++)
    {
    udp_only(1, 14, 1400);
    run(1);
    }
  run(100);
  CHECK(g_udp_rx[1] - before >= 6000, "two layers of 20 MHz: %lu of 7000",
        (g_udp_rx[1] - before));
  warn_taken("an rlc queue is full");
  sys_stop();
}

/* a host up for 50 days: past 32 bits of ms */
static void ts_uptime(void)
{
  int rtt;
  sys_start(1, 1, 1);
  g_clock += 50 * 86400000000ULL;
  run(3000);
  CHECK(registered() == 1, "attached");
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "the first ping past the arp, after 50 days: %d ms", rtt);
  sys_stop();
}

static void ts_idle(void)
{
  uint64_t before;
  int rtt;
  sys_start(1, 1, 1);
  SET("inactivity=300");
  run(2500);
  CHECK(registered() == 1, "attached");
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "ping %d", rtt);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "idle after its inactivity: %d",
        g_lte.ue[1].rrc);
  rtt = ping(1, srv_ip(1), 56, 1000);
  CHECK((rtt > 0) && (rtt < 400), "a ping from idle, service request: %d ms",
        rtt);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "idle again");
  udp_down(1, 0, 100, 1);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "idle before the paging");
  before = g_udp_rx[1];
  udp_only(1, 5, 100);
  run(3000);
  CHECK(g_udp_rx[1] - before == 5, "5 packets after the paging: %lu",
        (g_udp_rx[1] - before));
  CHECK(g_lte.emm[1].paged >= 1, "paged %lu", g_lte.emm[1].paged);
  sys_stop();
}

static void dbg_show(const char *at)
{
  static char out[60000];
  if (!getenv("LTE_DEBUG"))
    return;
  lte_show(out, sizeof(out));
  printf("---- %s\n%s\n", at, out);
  ev_show(out, sizeof(out));
  printf("%s\n", out);
}

static void ts_handover(void)
{
  int rtt, i, lost = 0;
  sys_start(2, 1, 1);
  ue_at_m(1, 150, 0);
  run(2500);
  CHECK(registered() == 1, "attached");
  CHECK(g_lte.ue[1].cell == 1, "on enb1");
  SET("ue1 speed=200 heading=0");
  for (i = 0; i < 12; i++)
    {
    rtt = ping(1, srv_ip(1), 56, 500);
    if (rtt < 0)
      lost += 1;
    run(500);
    dbg_show("handover");
    }
  CHECK(g_lte.ue[1].cell == 2, "on enb2: %d", g_lte.ue[1].cell);
  CHECK(g_lte.ue[1].ho >= 1, "a handover: %lu", g_lte.ue[1].ho);
  CHECK(lost <= 1, "pings lost across the handover: %d", lost);
  CHECK(g_lte.enb[2].ho_in >= 1, "enb2 ho_in");
  SET("a3=6 ttt=1280");
  SET("ue1 heading=180");
  for (i = 0, lost = 0; i < 20; i++)
    {
    if (ping(1, srv_ip(1), 56, 500) < 0)
      lost += 1;
    run(500);
    }
  CHECK((g_lte.ue[1].cell == 1) && (g_lte.ue[1].ho == 2) && (!lost),
        "back on enb1 by a second handover: cell %d, %lu, %d lost",
        g_lte.ue[1].cell, g_lte.ue[1].ho, lost);
  sys_stop();
}

/* the first uplink of a handover lost at its target: done all the same,
   the ue served on its request; then a handover command that never
   reaches the ue: the ue released at the source and back by a service
   request, no warning, a radio event */
static void ts_ho_lost(void)
{
  t_ctx *x;
  int i, cut = 0, rtt;
  uint64_t rlf;
  sys_start(2, 1, 1);
  ue_at_m(1, 150, 0);
  run(2500);
  CHECK(registered() == 1, "attached");
  rlf = g_lte.ue[1].rlf;
  SET("ue1 speed=200 heading=0");
  for (i = 0; (i < 10000) && (!g_lte.enb[2].ho_in); i++)
    {
    x = g_lte.enb[2].ctx[1];
    if ((!cut) && x && (x->state == cx_ho_in) &&
        (g_lte.ue[1].ra == ra_msg3))
      {
      x->ul[x->msg3_harq].busy = 0;
      cut = 1;
      }
    run(1);
    }
  CHECK(cut && (g_lte.enb[2].ho_in == 1) && (g_lte.ue[1].cell == 2) &&
        (g_lte.ue[1].rlf == rlf), "its msg3 lost at enb2: ho_in %lu, cell "
        "%d, rlf %lu", g_lte.enb[2].ho_in, g_lte.ue[1].cell,
        (g_lte.ue[1].rlf - rlf));
  CHECK(ping(1, srv_ip(1), 56, 500) > 0, "a ping after it");
  SET("ue1 heading=180");
  for (i = 0, cut = 0; (i < 10000) && (!cut); i++)
    {
    if (g_lte.ue[1].ho_to)
      {
      g_lte.ue[1].ho_to = 0;
      cut = 1;
      }
    run(1);
    }
  run(1500);
  CHECK(cut && (g_lte.ue[1].rrc == rrc_idle) && (g_lte.ue[1].rlf == rlf) &&
        (!g_lte.enb[2].ctx[1]), "its handover command lost: rrc %d, rlf "
        "%lu, its context at enb2 %s", g_lte.ue[1].rrc,
        (g_lte.ue[1].rlf - rlf), g_lte.enb[2].ctx[1] ? "kept" : "gone");
  rtt = ping(1, srv_ip(1), 56, 1000);
  CHECK((rtt > 0) && (g_lte.ue[1].rrc == rrc_conn), "back by a service "
        "request: %d ms, rrc %d", rtt, g_lte.ue[1].rrc);
  sys_stop();
}

static int count_of(char *text, const char *part)
{
  int n = 0;
  char *p = text;
  while ((p = strstr(p, part)) != NULL)
    {
    n += 1;
    p += strlen(part);
    }
  return n;
}

/* the paging ends with the connection it brings, none at the next
   occasions; a ue switching off, idle, its detach sent: no paging
   answered, no packet of its lan sent */
static void ts_page_end(void)
{
  char out[20000];
  uint8_t pg[7];
  int n, ms, rtt;
  sys_start(1, 1, 1);
  SET("inactivity=300");
  run(2500);
  CHECK(registered() == 1, "attached");
  udp_down(1, 0, 100, 1);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "idle before the paging");
  udp_only(1, 1, 100);
  for (ms = 0; (ms < 3000) && (g_lte.ue[1].rrc != rrc_conn); ms++)
    run(1);
  run(50);
  CHECK(g_lte.ue[1].rrc == rrc_conn, "connected by its paging");
  CHECK(!g_lte.enb[1].page[1], "its paging ended by its connection");
  ev_show(out, sizeof(out));
  n = count_of(out, " connected ue1 ");
  run(3000);
  ev_show(out, sizeof(out));
  CHECK(count_of(out, " connected ue1 ") == n, "no paging at its next "
        "occasions: %d connections, %d before",
        count_of(out, " connected ue1 "), n);
  udp_only(1, 1, 100);
  for (ms = 0; (ms < 3000) && (g_lte.ue[1].rrc != rrc_conn); ms++)
    run(1);
  run(50);
  SET("ue1 power=off");
  for (ms = 0; (ms < 150) && (g_lte.ue[1].rrc != rrc_idle); ms++)
    run(1);
  CHECK((g_lte.ue[1].rrc == rrc_idle) && g_lte.ue[1].going_off &&
        (g_lte.emm[1].state == emm_dereg), "ue1 detached, switching off");
  pg[0] = rr_paging;
  pg[1] = 1;
  pg[2] = 0x1a;
  put32(pg + 3, g_lte.ue[1].mtmsi);
  ue_paging(1, pg, sizeof(pg));
  rtt = ping(1, srv_ip(1), 56, 40);
  CHECK((rtt < 0) && (g_lte.ue[1].rrc == rrc_idle), "switching off: its "
        "paging unanswered, its ping %d not sent, rrc %d", rtt,
        g_lte.ue[1].rrc);
  run(300);
  CHECK(g_lte.ue[1].rrc == rrc_off, "off");
  sys_stop();
}

static void ts_power(void)
{
  char out[20000];
  int rtt, n;
  sys_start(2, 1, 2);
  run(2500);
  CHECK(registered() == 2, "attached %d", registered());
  SET("ue1 power=off");
  run(500);
  CHECK((g_lte.ue[1].rrc == rrc_off) && (g_lte.emm[1].state == emm_dereg),
        "ue1 off and detached");
  SET("ue1 power=on");
  run(3000);
  CHECK(registered() == 2, "ue1 attached again");
  SET("ue1 power=off");
  SET("ue1 power=on");
  CHECK(g_lte.ue[1].going_off, "ue1 on at once: its detach first");
  run(1000);
  CHECK(g_lte.ue[1].power && (registered() == 2),
        "ue1 on at once attached in a second, %d attached", registered());
  SET("ue1 power=off");
  SET("ue1 power=on");
  SET("ue1 power=off");
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_off, "ue1 off, on, off: off");
  SET("ue1 power=on");
  run(1000);
  SET("enb2 power=off");
  run(3000);
  CHECK(g_lte.ue[2].cell == 1, "ue2 on enb1 after enb2 off: %d",
        g_lte.ue[2].cell);
  rtt = ping(2, srv_ip(1), 56, 2000);
  CHECK(rtt > 0, "ue2 pings through enb1: %d", rtt);
  SET("inactivity=300");
  run(1000);
  CHECK(g_lte.ue[2].rrc == rrc_idle, "ue2 idle %d", g_lte.ue[2].rrc);
  ev_show(out, sizeof(out));
  n = count_of(out, " connected ue2 ");
  SET("ue2 power=off");
  run(500);
  ev_show(out, sizeof(out));
  CHECK((g_lte.ue[2].rrc == rrc_off) && (g_lte.emm[2].state == emm_dereg) &&
        (count_of(out, " connected ue2 ") == n + 1),
        "ue2 off from idle: its detach over a connection");
  sys_stop();
}

/* its cell set again at each ms of its registration: up 1 s later at most;
   off then on over a long backhaul: the release of its first connection
   does not end the second */
static void cut_while_registering(void (*start)(int c, int d, int u),
                                  const char *cell, const char *backhaul)
{
  int ms, late = 0, never = 0;
  char line[40];
  for (ms = 1; ms < 160; ms += 3)
    {
    start(2, 1, 1);
    g_lte.ue[1].mv.x = 100;
    run(ms);
    SET(cell);
    run(1000);
    late += (registered() != 1);
    sys_stop();
    }
  CHECK(!late, "%s while it registers: %d of 53 not up after 1 s", cell, late);
  for (ms = 0; ms < 700; ms += 30)
    {
    start(2, 1, 1);
    g_lte.ue[1].mv.x = 100;
    run(1000);
    snprintf(line, sizeof(line), "%s=280", backhaul);
    SET(line);
    SET("ue1 power=off");
    for (late = 0; (late < 2000) && (g_lte.ue[1].rrc != rrc_off); late++)
      run(1);
    run(ms);
    SET("ue1 power=on");
    run(6000);
    never += (registered() != 1);
    sys_stop();
    }
  /* what reached the cell for its first connection, gone: no warning */
  CHECK(!never, "off then on over 280 ms: %d of 24 never up", never);
}

static void ts_cut(void)
{
  cut_while_registering(sys_start, "enb1 bw=20", "s1_ms");
}

/* a cell full of the phones of load=: the system information still sent,
   the ue back once it empties */
static void ts_load(void)
{
  int rtt;
  sys_start(1, 1, 1);
  run(2500);
  CHECK(registered() == 1, "attached");
  SET("enb1 load=100");
  run(1000);
  SET("enb1 load=0");
  rtt = ping(1, srv_ip(1), 56, 1000);
  CHECK((registered() == 1) && (rtt > 0), "a ping once the cell empties: %d",
        rtt);
  sys_stop();
}

/* the gains of a fading, made when a block asks for them: those of the
   head of its tti, moving with time, of the mean 1 of its links, one way
   apart from the other; none of a ue without fading */
static void ts_fading(void)
{
  double s, f, u, lo = 1e9, hi = -1e9, dl = 0, ul = 0;
  int i, same = 0, flat = 0, twin = 0;
  sys_start(1, 1, 2);
  SET("ue1 fading=eva70");
  ue_at_m(1, 3000, 0);
  run(3000);
  for (i = 0; i < 4000; i++)
    {
    run(1);
    s = dl_sinr(1, 1, 1);
    f = dl_sinr(1, 1, 0);
    u = ul_snr_re(1, 1, 10);
    same += (dl_sinr(1, 1, 1) == s) && (ul_snr_re(1, 1, 10) == u);
    flat += (dl_sinr(2, 1, 1) == dl_sinr(2, 1, 0));
    twin += (g_lte.ue[1].gdl[0] == g_lte.ue[1].gul[0]);
    lo = fmin(lo, s - f);
    hi = fmax(hi, s - f);
    dl += g_lte.ue[1].gdl[0] / 4000;
    ul += g_lte.ue[1].gul[0] / 4000;
    }
  CHECK((registered() == 2) && (same == 4000) && (flat == 4000) && !twin,
        "%d registered, in 4000 tti %d gains kept, %d flat, %d of both ways "
        "alike", registered(), same, flat, twin);
  CHECK((hi - lo > 5) && (hi - lo < 60) && (dl > 0.7) && (dl < 1.3) &&
        (ul > 0.7) && (ul < 1.3), "the fading from %.1f to %.1f dB, its "
        "mean %.2f down, %.2f up", lo, hi, dl, ul);
  sys_stop();
}

/* an uplink grant of ue u not yet sent, or a tb of it not yet acked */
static int harq_held(int u)
{
  int h, n = 0;
  for (h = 0; h < LTE_UL_HARQ; h++)
    n += g_lte.ue[u].ul[h].grant + g_lte.ue[u].ul[h].busy;
  return n;
}

/* a cell restarted by tm=, bw=, earfcn= at any moment of an uplink:
   its ue back through an rlf 5; its context lost under it: the harq given
   up, the random access of its c-rnti refused, back through an rlf 2; a
   random access of its c-rnti on its cell: no rlf */
static void ts_reset(void)
{
  static char *keys[] = { "enb1 tm=3", "enb1 bw=20", "enb1 tm=1",
                          "enb1 earfcn=1575", "enb1 bw=10" };
  int off, i, rtt, rnti;
  uint64_t rlf;
  sys_start(1, 1, 1);
  run(2500);
  CHECK(registered() == 1, "attached");
  for (off = 0; off < 20; off++)
    {
    rlf = g_lte.ue[1].rlf;
    ping(1, srv_ip(1), 1200, 1 + off);
    SET(keys[off % 5]);
    CHECK((g_lte.ue[1].rrc == rrc_idle) && (g_lte.ue[1].rlf == rlf + 1),
          "%s: ue1 idle by an rlf", keys[off % 5]);
    rtt = ping(1, srv_ip(1), 56, 1000);
    CHECK(rtt > 0, "%s %d ms into a ping: ue1 back %d", keys[off % 5],
          1 + off, rtt);
    }
  for (off = 0; off < 6; off++)
    {
    rlf = g_lte.ue[1].rlf;
    ping(1, srv_ip(1), 400 + 200 * off, 0);
    for (i = 0; (i < 100) && (!harq_held(1)); i++)
      run(1);
    CHECK(harq_held(1), "an uplink grant of ue1");
    ctx_free(g_lte.enb[1].ctx[1]);
    for (i = 0, rtt = -1; (i < 8) && (rtt < 0); i++)
      rtt = ping(1, srv_ip(1), 56, 1000);
    CHECK((rtt > 0) && (g_lte.ue[1].rlf == rlf + 1),
          "its context lost at a grant: ue1 back after %d s", i);
    }
  CHECK(warn_taken("a msg3 of a c-rnti the cell does not know") >= 1,
        "the c-rnti of a context lost refused");
  rlf = g_lte.ue[1].rlf;
  rnti = g_lte.ue[1].rnti;
  CHECK(g_lte.ue[1].rrc == rrc_conn, "ue1 connected");
  ue_ra_start(1, 0);
  rtt = ping(1, srv_ip(1), 56, 1000);
  CHECK((rtt > 0) && (g_lte.ue[1].ra == ra_none) &&
        (g_lte.ue[1].rnti == rnti) && (g_lte.ue[1].rlf == rlf),
        "a random access of its c-rnti: %d ms, ra %d", rtt, g_lte.ue[1].ra);
  sys_stop();
}

static void ts_auth(void)
{
  sys_start(1, 1, 1);
  SET("ue1 usim_k=00000000000000000000000000000001");
  run(2500);
  CHECK(registered() == 0, "no attach of a wrong key");
  CHECK(kerr_taken("authentication failed") >= 1, "kerr of the ue");
  CHECK(kerr_taken("the mme refuses it, an authentication reject: the ue "
                   "failed the authentication") >= 1, "kerr of the mme");
  sys_stop();
}

/* a usim that has seen later vectors than those of its network: the
   synchronisation failure, the network goes past it, the ue is in */
static void ts_resync(void)
{
  char out[60000];
  sys_start(1, 1, 1);
  g_lte.ue[1].sqn = 1000000;
  run(4000);
  CHECK(registered() == 1, "attached after a resynchronisation");
  CHECK((g_lte.ue[1].sqn > 1000000) && (g_lte.emm[1].sqn > 1000000), "past "
        "the sqn of its usim: %llu", (unsigned long long) g_lte.ue[1].sqn);
  ev_show(out, sizeof(out));
  CHECK(strstr(out, " auth_fail ue1 "), "its event: %.300s", out);
  CHECK(ping(1, srv_ip(1), 56, 500) > 0, "a ping then");
  sys_stop();
}

/* the udp of a pseudo header and of total bytes, 0 when it is right */
static int udp_sum(uint32_t src, uint32_t dst, uint8_t *l4, int total)
{
  return ip_csum(l4, total, (src >> 16) + (src & 0xffff) + (dst >> 16) +
                 (dst & 0xffff) + 17 + (uint32_t) total);
}

/* the fragments of an udp, from the byte off on */
static void frag_send(int side, uint8_t *mac, uint32_t src, uint32_t dst,
                      int id, uint8_t *l4, int total, int off)
{
  uint8_t p[1520];
  int n, k;
  for (; off < total; off += n)
    {
    n = (total - off > 1480) ? 1480 : total - off;
    k = ip_pkt(p, src, dst, 17, l4 + off, n);
    put16(p + 4, id);
    put16(p + 6, (off / 8) | ((off + n < total) ? 0x2000 : 0));
    p[10] = p[11] = 0;
    put16(p + 10, ip_csum(p, 20, 0));
    frame(side, mac, (side < g_lte.nb_pdn) ? g_srv_mac : g_gst_mac, 0x0800,
          p, k);
    }
}

/* those that came out on a lan put together: their bytes, the addresses of
   the last, -1 a bad ip checksum */
static int frag_seen(int side, uint8_t *l4, uint32_t *src, uint32_t *dst)
{
  t_lan *l = &(g_lan[side]);
  uint8_t *ip;
  int k, n, all = 0;
  for (k = 0; k < l->nb; k++)
    {
    ip = l->d[k] + 14;
    if ((get16(l->d[k] + 12) != 0x0800) || (ip[9] != 17))
      continue;
    if (ip_csum(ip, 20, 0))
      return -1;
    n = get16(ip + 2) - 20;
    memcpy(l4 + (get16(ip + 6) & 0x1fff) * 8, ip + 20, n);
    all += n;
    *src = get32(ip + 12);
    *dst = get32(ip + 16);
    }
  l->nb = 0;
  return all;
}

/* an udp of 3000 bytes of the guest of ue1 to the server through the nat, its
   answer: three fragments each way, their addresses those of the nat, the
   checksum of the whole right; a fragment with no first one dropped */
static void ts_frags(void)
{
  static uint8_t l4[3008], got[4000];
  uint32_t src = 0, dst = 0, lan;
  int i, n, pub;
  sys_start(1, 1, 1);
  run(2500);
  CHECK(registered() == 1, "attached");
  lan = g_lte.pdn[1].ip;
  for (i = 8; i < 3008; i++)
    l4[i] = (uint8_t) (i * 7);
  put16(l4, 5001);
  put16(l4 + 2, 9);
  put16(l4 + 4, 3008);
  put16(l4 + 6, udp_sum(g_lte.ue[1].ip, srv_ip(1), l4, 3008));
  lan_clear();
  frag_send(side_of_ue(1), g_lte.ue[1].mac, g_lte.ue[1].ip, srv_ip(1), 77,
            l4, 3008, 0);
  run(200);
  n = frag_seen(side_of_pdn(1), got, &src, &dst);
  pub = pub_of(1);
  CHECK((n == 3008) && (src == lan) && (dst == srv_ip(1)) && pub &&
        (get16(got) == pub) && !memcmp(got + 8, l4 + 8, 3000), "up: %d bytes, "
        "from %x, port %d of %d", n, src, get16(got), pub);
  CHECK(!udp_sum(src, dst, got, 3008), "its checksum on the lan");
  put16(got, 9);
  put16(got + 2, pub);
  put16(got + 6, 0);
  put16(got + 6, udp_sum(srv_ip(1), lan, got, 3008));
  memcpy(l4, got, 3008);
  frag_send(side_of_pdn(1), g_lte.pdn[1].mac, srv_ip(1), lan, 78, l4, 3008, 0);
  run(200);
  n = frag_seen(side_of_ue(1), got, &src, &dst);
  CHECK((n == 3008) && (src == srv_ip(1)) && (dst == g_lte.ue[1].ip) &&
        (get16(got + 2) == 5001) && !memcmp(got + 8, l4 + 8, 3000),
        "down: %d bytes, to %x, port %d", n, dst, get16(got + 2));
  CHECK(!udp_sum(src, dst, got, 3008), "its checksum at the guest");
  frag_send(side_of_ue(1), g_lte.ue[1].mac, g_lte.ue[1].ip, srv_ip(1), 79,
            l4, 3008, 2960);
  frag_send(side_of_pdn(1), g_lte.pdn[1].mac, srv_ip(1), lan, 80, l4, 3008,
            2960);
  run(200);
  n = frag_seen(side_of_ue(1), got, &src, &dst) +
      frag_seen(side_of_pdn(1), got, &src, &dst);
  CHECK((n == 0) && (warn_taken("a fragment of no first fragment") == 1),
        "a fragment alone goes nowhere: %d bytes", n);
  sys_stop();
}

/* an attach and a ping under each cipher of the lte or the nr, its
   integrity of the same family */
static void cipher_each(const char *word)
{
  char line[40];
  int alg, rtt;
  for (alg = 1; alg <= 3; alg++)
    {
    sys_start(1, 1, 1);
    snprintf(line, sizeof(line), "cipher=%s%d", word, alg);
    SET(line);
    run(2500);
    CHECK(registered() == 1, "attached under %s", line);
    rtt = ping(1, srv_ip(1), 200, 500);
    CHECK((rtt > 0) && g_lte.ue[1].rb[LTE_DRB].pdcp.cipher &&
          (g_lte.ue[1].rb[LTE_DRB].pdcp.ealg == alg) &&
          (g_lte.ue[1].rb[LTE_SRB1].pdcp.ialg == alg) &&
          (g_lte.emm[1].nsec.eia == alg), "a ping under %s: %d ms", line,
          rtt);
    sys_stop();
    }
}

static void ts_cipher(void)
{
  int rtt;
  sys_start(1, 1, 1);
  SET("cipher=eea2");
  run(2500);
  CHECK(registered() == 1, "attached under eea2");
  rtt = ping(1, srv_ip(1), 200, 500);
  CHECK(rtt > 0, "ping under eea2 %d", rtt);
  CHECK(g_lte.ue[1].rb[LTE_DRB].pdcp.cipher, "drb ciphered");
  sys_stop();
}

/* the loss of ue1 to cell 1 of gain 0, at x m on the ground, under a
   model and indoor= */
static double pl_at(const char *model, const char *indoor, double x)
{
  char cmd[100];
  snprintf(cmd, sizeof(cmd), "pathloss=%s", model);
  SET(cmd);
  snprintf(cmd, sizeof(cmd), "ue1 indoor=%s x=%g y=0", indoor, x);
  SET(cmd);
  run(30);
  return g_lte.ue[1].pl[1];
}

/* the UMa and the RMa of TR 38.901 at 2680 MHz, their LOS weighted by its
   probability, and the walls of 7.4.3: the values of the formulas, a
   python of their tables */
static void ts_pathloss(void)
{
  static const struct { const char *model, *indoor; double x, want; } t[] = {
    { "uma", "off", 100, 93.800 }, { "uma", "off", 500, 126.491 },
    { "uma", "off", 2000, 150.839 }, { "rma", "off", 500, 104.122 },
    { "rma", "off", 2000, 135.760 }, { "rma", "low", 500, 104.122 + 13.970 },
    { "uma", "high", 500, 126.491 + 28.771 } };
  char out[60000];
  double got;
  int i;
  sys_start(1, 1, 1);
  SET("enb1 gain=0");
  for (i = 0; i < (int) (sizeof(t) / sizeof(t[0])); i++)
    {
    got = pl_at(t[i].model, t[i].indoor, t[i].x);
    CHECK(fabs(got - t[i].want) < 0.01, "%s indoor=%s at %g m: %.3f dB, "
          "%.3f wanted", t[i].model, t[i].indoor, t[i].x, got, t[i].want);
    }
  lte_show(out, sizeof(out));
  CHECK(strstr(out, "pathloss=uma") && strstr(out, " indoor=high"),
        "pathloss=uma and indoor=high shown");
  CHECK(refused("pathloss=umb") &&
        refused("ue1 indoor=deep"),
        "umb and indoor=deep refused");
  sys_stop();
}

/* eea1, eea2 and eea3, after the capture so that it stays the same */
/* a cell behind a satellite, s1_ms of the hop: the attach, a ping, a
   handover and a paging all done, the waits of the cells and of the core
   counting the crossings of the backhaul */
static void backhaul(int s1)
{
  char line[40];
  int ms, rtt, i, lost = 0;
  uint64_t before, paged;
  sys_start(2, 1, 1);
  snprintf(line, sizeof(line), "s1_ms=%d", s1);
  SET(line);
  ue_at_m(1, 150, 0);
  for (ms = 0; (ms < 6 * s1 + 3000) && (registered() != 1); ms++)
    run(1);
  CHECK((registered() == 1) && (ms > 6 * s1) && (ms < 6 * s1 + 1500),
        "%s: attached in %d ms, six crossings at least", line, ms);
  rtt = ping(1, srv_ip(1), 56, 2 * s1 + 500);
  CHECK((rtt > 2 * s1) && (rtt < 2 * s1 + 100), "%s: a ping in %d ms", line,
        rtt);
  SET("ue1 speed=200 heading=0");
  for (i = 0; i < 12; i++)
    {
    if (ping(1, srv_ip(1), 56, 2 * s1 + 500) < 0)
      lost += 1;
    run(300);
    }
  CHECK((g_lte.ue[1].cell == 2) && (g_lte.ue[1].ho == 1) &&
        (!g_lte.ue[1].rlf) && (!g_lte.enb[1].ctx[1]) && (lost <= 1),
        "%s: a handover over the hop: cell %d, ho %lu, rlf %lu, its "
        "context at enb1 %s, %d lost", line, g_lte.ue[1].cell, g_lte.ue[1].ho,
        g_lte.ue[1].rlf, g_lte.enb[1].ctx[1] ? "kept" : "released", lost);
  SET("ue1 speed=0");
  SET("inactivity=3000");
  udp_down(1, 0, 100, 1);
  run(3000 + 4 * s1);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "%s: idle before the paging", line);
  before = g_udp_rx[1];
  paged = g_lte.emm[1].paged;
  for (i = 0; i < 12; i++)
    {
    udp_only(1, 1, 100);
    run(250);
    }
  run(2000 + 6 * s1);
  CHECK((g_udp_rx[1] - before == 12) && (g_lte.emm[1].paged == paged + 1),
        "%s: 12 packets, one each 250 ms, after one paging, none while the "
        "bearer comes: %lu packets, %lu pagings", line,
        (g_udp_rx[1] - before), (g_lte.emm[1].paged - paged));
  SET("ue1 power=off");
  run(1000 + 2 * s1);
  CHECK((g_lte.ue[1].rrc == rrc_off) && (g_lte.emm[1].state == emm_dereg),
        "%s: ue1 off, its detach over the hop", line);
  sys_stop();
}

static void ts_backhaul(void)
{
  backhaul(280);
  backhaul(600);
}

static void ts_ciphers(void)
{
  sys_start(1, 1, 1);
  CHECK(refused("cipher=eea4") &&
        refused("cipher=nea2"), "refused");
  sys_stop();
  cipher_each("eea");
}

static void ts_cnf(void)
{
  char out[60000], *p, *nl;
  sys_start(2, 2, 2);
  SET("sched=rr pathloss=rural shadow=4 ttt=320");
  SET("enb1 bw=20 tx=40 tm=2 cfi=2 load=10");
  CHECK(g_lte.enb[1].nprb == 100, "bw 20 is 100 prb");
  SET("pdn2 apn=ims.test ip=10.9.0.1/24 gw=10.9.0.254 nat=off "
      "bearer=5:tcp:8000-8100");
  SET("ue2 fading=eva70 loss=3 rlf=1000:100 apn=2 ip=10.20.0.7");
  SET("ue1 path=walk.txt\n0 0 0\n10 500 0\nloop\n");
  CHECK(refused("enb1 bw=7"), "bw 7 refused");
  CHECK(refused("pdn1 pool=10.45.0.0"),
        "a pool of no length refused");
  CHECK(refused("ue3 power=on"), "ue3 refused");
  CHECK(refused("ttt=333"), "ttt refused");
  CHECK(refused("sched=pf foo=1") &&
        (g_lte.sched == sch_rr), "a bad key refuses the whole line");
  CHECK(refused("ue1 path=x\n0 nan 0\n"),
        "a path of nan refused");
  CHECK(refused("ue1 path=x\n5 0 0\n4 1 1\n"),
        "a path going back refused");
  CHECK(refused("ue1 imsi=12345") &&
        (!strcmp(g_why, "imsi=12345: 15 digits")), "imsi refused: %s", g_why);
  CHECK(refused("ue1 apn=3") &&
        (!strcmp(g_why, "apn=3: a pdn 1..2")), "apn refused: %s", g_why);
  lte_show(out, sizeof(out));
  CHECK((!strncmp(out, "lte selftest enbs=2 ", 20)) &&
        strstr(out, "sched=rr") && strstr(out, "enb1 power=on") &&
        strstr(out, "pdn2 apn=ims.test") && strstr(out, "fading=eva70") &&
        strstr(out, "bearer=5:tcp:8000-8100") &&
        strstr(out, "path=walk.txt"), "show: %.200s", out);
  p = strstr(out, "\npdn2 ");
  if (p && (nl = strchr(p + 1, '\n')))
    *nl = 0;
  CHECK(p && strstr(p, " gw=10.9.0.254 ") && strstr(p, " dns=8.8.8.8 "),
        "pdn2 shows its gw and its dns apart: %.300s", p ? p + 1 : out);
  ev_show(out, sizeof(out));
  CHECK(!strncmp(out, "# events of lte selftest, ", 26), "show events");
  sys_stop();
}

/* udp of the guest of ue u to the server, of the server to the guest
   when down, nat off; its payload the ms it was sent */
static void udp_ports(int u, int down, int sport, int dport, int nb,
                      int size, int every)
{
  uint8_t l4[1500], p[1500];
  int n, i, pn = g_lte.ue[u].apn;
  memset(l4, 0, sizeof(l4));
  for (i = 0; i < nb; i++)
    {
    put16(l4, sport);
    put16(l4 + 2, dport);
    put16(l4 + 4, 8 + size);
    put32(l4 + 8, (uint32_t) (g_clock / 1000));
    if (down)
      {
      n = ip_pkt(p, srv_ip(pn), g_lte.ue[u].ip, 17, l4, 8 + size);
      frame(side_of_pdn(pn), g_lte.pdn[pn].mac, g_srv_mac, 0x0800, p, n);
      }
    else
      {
      n = ip_pkt(p, g_lte.ue[u].ip, srv_ip(pn), 17, l4, 8 + size);
      frame(side_of_ue(u), g_lte.ue[u].mac, g_gst_mac, 0x0800, p, n);
      }
    if (every)
      run(every);
    }
}

/* the delay of the voice reaching the guests: ports 10000 to 20000 */
static uint64_t g_voice_n;
static int g_voice_max;

static void voice_clear(void)
{
  g_voice_n = 0;
  g_voice_max = 0;
}

static void voice_seen(uint8_t *d, int len)
{
  int ihl, port, ms;
  if ((len < 14 + 20 + 12) || (get16(d + 12) != 0x0800) || (d[23] != 17))
    return;
  ihl = (d[14] & 0x0f) * 4;
  port = get16(d + 14 + ihl + 2);
  if ((port < 10000) || (port > 20000))
    return;
  ms = (int) (g_clock / 1000 - get32(d + 14 + ihl + 8));
  g_voice_n += 1;
  if (ms > g_voice_max)
    g_voice_max = ms;
}

static int ded_up(int u)
{
  t_ctx *x = g_lte.enb[g_lte.ue[u].cell].ctx[u];
  return (g_lte.emm[u].ded == 2) && g_lte.emm[u].teid_dl2 &&
         (g_lte.ue[u].tft.qci == 1) && g_lte.ue[u].rb[LTE_DRB2].on &&
         (g_lte.ue[u].rb[LTE_DRB2].rlc.mode == rlc_um) && x &&
         x->rb[LTE_DRB2].on && (x->rb[LTE_DRB2].rlc.mode == rlc_um);
}

/* a frame of ipv6 seen on lan side: icmpv6 of type, from src when given */
static int lan_icmp6(int side, int type, const uint8_t *src)
{
  t_lan *l = &(g_lan[side]);
  int k;
  for (k = 0; k < l->nb; k++)
    if ((l->len[k] >= 62) && (get16(l->d[k] + 12) == 0x86dd) &&
        (l->d[k][20] == 58) && (l->d[k][54] == type) &&
        ((!src) || (!memcmp(l->d[k] + 22, src, 16))))
      return k + 1;
  return 0;
}

/* the guest of ue u sends an icmpv6 of type, n bytes after its header */
static void gst_icmp6(int u, const uint8_t *src, const uint8_t *dst,
                      int type, int n, uint8_t *body)
{
  uint8_t p[1500];
  memset(p + 40, 0, n);
  if (body)
    memcpy(p + 40, body, n);
  p[40] = (uint8_t) type;
  frame(side_of_ue(u), g_lte.ue[u].mac, g_gst_mac, 0x86dd, p,
        ip6_pkt(p, src, dst, 58, n));
}

/* voice of the guest of ue u through the nat: up from its port 12000,
   down to the binding it opened */
static void voice_nat(int u, int nb, int size)
{
  uint8_t l4[1500], p[1500];
  int n, i, k, pub = 0, pn = g_lte.ue[u].apn;
  udp_ports(u, 0, 12000, 15000, nb, size, 20);
  run(50);
  for (k = 0; k < LTE_NAT_MAX; k++)
    if (g_lte.pdn[pn].nt[k].used && (g_lte.pdn[pn].nt[k].proto == 17) &&
        (g_lte.pdn[pn].nt[k].ue_ip == g_lte.ue[u].ip) &&
        (g_lte.pdn[pn].nt[k].ue_port == 12000))
      pub = g_lte.pdn[pn].nt[k].pub;
  CHECK(pub, "a binding of the voice of ue%d", u);
  memset(l4, 0, sizeof(l4));
  for (i = 0; i < nb; i++)
    {
    put16(l4, 15000);
    put16(l4 + 2, pub);
    put16(l4 + 4, 8 + size);
    put32(l4 + 8, (uint32_t) (g_clock / 1000));
    n = ip_pkt(p, srv_ip(pn), g_lte.pdn[pn].ip, 17, l4, 8 + size);
    frame(side_of_pdn(pn), g_lte.pdn[pn].mac, g_srv_mac, 0x0800, p, n);
    run(20);
    }
}

/* a capture read back: recs_next its next record, NULL at its end, g_rec_bad
   one that is not whole or not of a kind */
static FILE *g_rec_f;
static uint8_t g_rec[16 + 32 + 70000];
static uint32_t g_rec_len;
static int g_rec_bad;

static void recs_open(const char *path, int link)
{
  g_rec_bad = 0;
  g_rec_f = fopen(path, "r");
  CHECK(g_rec_f && (fread(g_rec, 24, 1, g_rec_f) == 1) &&
        (g_rec[20] == link), "pcap header of link %d", link);
}

static uint8_t *recs_next(void)
{
  uint32_t w[4];
  if (g_rec_f && (fread(w, 16, 1, g_rec_f) == 1))
    {
    g_rec_len = w[2];
    if ((w[2] >= 32) && (w[2] <= sizeof(g_rec) - 16) &&
        (fread(g_rec, w[2], 1, g_rec_f) == 1) && (g_rec[2] >= sk_dl) &&
        (g_rec[2] <= sk_gtpu))
      return g_rec;
    g_rec_bad = 1;
    }
  if (g_rec_f)
    fclose(g_rec_f);
  return NULL;
}

/* what the captures of an lte and of an nr play, ue1 and ue2 on two cells,
   the second narrow: a ping cut in rlc segments, the voice, a ping6, the
   voice in um pieces, the paging of an idle ue */
static void capture_play(void)
{
  uint8_t g6[16];
  uint64_t before;
  int rtt;
  run(2500);
  CHECK((registered() == 2) && (g_lte.ue[1].cell == 1) &&
        (g_lte.ue[2].cell == 2), "attached %d, cells %d %d", registered(),
        g_lte.ue[1].cell, g_lte.ue[2].cell);
  rtt = ping(2, srv_ip(1), 1400, 500);
  CHECK(rtt > 0, "ping of 1400 bytes on the narrow cell %d", rtt);
  before = g_lte.ue[1].b_rx;
  voice_nat(1, 10, 160);
  run(300);
  CHECK(ded_up(1) && (g_lte.ue[1].b_rx - before == 10) &&
        (g_lte.ue[1].b_tx >= 10), "voice of ue1 on its second flow both "
        "ways: %lu down, %lu up", g_lte.ue[1].b_rx - before,
        g_lte.ue[1].b_tx);
  ip6_prefix(1, 1, g6);
  g6[15] = 0x11;
  g_lan[side_of_ue(1)].nb = 0;
  gst_icmp6(1, g6, g_srv6, 128, 56, NULL);
  run(200);
  CHECK((g_lte.ue[1].ip6on == 2) && lan_icmp6(side_of_ue(1), 129, g_srv6),
        "a ping6 of the guest of ue1 to the server");
  before = g_lte.ue[2].b_rx;
  voice_nat(2, 4, 1200);
  run(300);
  CHECK(ded_up(2) && (g_lte.ue[2].b_rx - before == 4), "voice of 1200 "
        "bytes of ue2 cut in um pieces: %lu down",
        g_lte.ue[2].b_rx - before);
  udp_down(2, 0, 100, 1);
  run(1500);
  CHECK(g_lte.ue[2].rrc == rrc_idle, "ue2 idle %d", g_lte.ue[2].rrc);
  before = g_udp_rx[2];
  udp_only(2, 3, 100);
  run(2000);
  CHECK((g_udp_rx[2] - before == 3) && (g_lte.emm[2].paged >= 1),
        "paging: %lu packets, paged %lu", g_udp_rx[2] - before,
        g_lte.emm[2].paged);
}

/* then ue1 driven to the next cell, the voice across; every kind there */
static void capture_drive(void)
{
  int i;
  SET("ue1 speed=200 heading=0");
  for (i = 0; i < 12; i++)
    {
    ping(1, srv_ip(1), 56, 500);
    voice_nat(1, 2, 160);
    run(460);
    }
  CHECK((g_lte.ue[1].cell == 2) && (g_lte.ue[1].ho >= 1) && ded_up(1),
        "handover with the second flow: cell %d, %lu", g_lte.ue[1].cell,
        g_lte.ue[1].ho);
  sky_off();
}

static void capture_kinds(int n, int *kinds)
{
  CHECK((!g_rec_bad) && (n > 100) && kinds[sk_dl] && kinds[sk_ul] &&
        kinds[sk_prach] && kinds[sk_s1] && kinds[sk_gtpu] && kinds[sk_pucch],
        "records %d: dl %d ul %d prach %d s1 %d gtpu %d pucch %d", n,
        kinds[sk_dl], kinds[sk_ul], kinds[sk_prach], kinds[sk_s1],
        kinds[sk_gtpu], kinds[sk_pucch]);
}

/* the capture of two cells, the second narrow: the attach, a ping cut in
   rlc segments, the paging of an idle ue, eea2, a handover; every record
   whole, each kind there */
static void ts_capture(void)
{
  const char *path = g_keep;
  char tmp[100];
  uint8_t *r;
  int kinds[8] = { 0 }, x2 = 0, page = 0, ciph = 0, n, erab = 0, um = 0;
  snprintf(tmp, sizeof(tmp), "/tmp/lte_selftest_sky_%d", (int) getpid());
  sys_start(2, 1, 2);
  SET("inactivity=600");
  SET("pdn1 bearer=1:udp:10000-20000 ipv6=on");
  SET("enb2 bw=1.4");
  ue_at_m(1, 150, 0);
  sky_file(path ? path : tmp);
  capture_play();
  SET("cipher=eea2");
  capture_drive();
  recs_open(path ? path : tmp, 148);
  for (n = 0; (r = recs_next()) != NULL; n++)
    {
    g_rec_bad |= (r[0] != 0x4c);
    kinds[r[2]] += 1;
    x2 += (r[2] == sk_s1) && (r[13] >= x2_ho_req) && (r[13] <= x2_fwd);
    erab += (r[2] == sk_s1) && (r[13] == s1_erab_setup);
    um += ((r[2] == sk_dl) || (r[2] == sk_ul)) && (r[19] & 0x40);
    page += (r[2] == sk_dl) && (((r[13] >> 1) & 3) == rk_p);
    ciph += (r[19] & 0x0f) != 0;
    }
  if (!path)
    unlink(tmp);
  capture_kinds(n, kinds);
  CHECK(x2 && page && ciph && erab && um, "x2 %d paging %d ciphered %d "
        "e-rab %d um %d", x2, page, ciph, erab, um);
  sys_stop();
}

/* LTE_DEBUG: the radio and the rate of the downlink by the distance */
static void probe_distances(void)
{
  static const double d[] = { 100, 300, 500, 1000, 1500, 2000,
                              -100, -200, -250 };
  uint64_t before;
  unsigned int k;
  int i;
  for (k = 0; k < sizeof(d) / sizeof(d[0]); k++)
    {
    /* minus: two cells 500 m apart, the second at full load, no handover */
    sys_start((d[k] < 0) ? 2 : 1, 1, 1);
    if (d[k] < 0)
      {
      refused("ho=off");
      refused("enb2 load=100");
      }
    ue_at_m(1, fabs(d[k]), 0);
    run(2000);
    udp_down(1, 10, 1400, 1);
    run(200);
    before = g_udp_rx[1];
    for (i = 0; i < 1000; i++)
      {
      udp_only(1, 4, 1400);
      run(1);
      }
    printf("probe: %4.0f m%s rsrp %.1f dBm sinr %.1f dB cqi %d, %.1f "
           "Mbit/s of 44.8\n", fabs(d[k]), (d[k] < 0) ? " loaded neighbour" :
           "", g_lte.ue[1].rsrp[1], dl_sinr(1, 1, 0),
           g_lte.enb[1].ctx[1] ? g_lte.enb[1].ctx[1]->cqi : -1,
           (g_udp_rx[1] - before) * 1400 * 8 / 1e6);
    sys_stop();
    }
}

/* LTE_DEBUG: the rate of the downlink and the uplink near the cell, a
   measure, no check: its warnings taken */
static void ts_probe(void)
{
  uint64_t before;
  int i, rtt;
  if (!getenv("LTE_DEBUG"))
    return;
  sys_start(1, 1, 1);
  ue_at_m(1, 50, 0);
  run(2000);
  udp_down(1, 10, 1400, 1);
  run(200);
  before = g_udp_rx[1];
  for (i = 0; i < 1000; i++)
    {
    udp_only(1, 3, 1400);
    run(1);
    }
  printf("probe: offered 33.6 Mbit/s, delivered %.1f Mbit/s, cqi %d\n",
         (g_udp_rx[1] - before) * 1400 * 8 / 1e6,
         g_lte.enb[1].ctx[1] ? g_lte.enb[1].ctx[1]->cqi : -1);
  run(1000);
  for (i = 0; i < 5; i++)
    {
    rtt = ping(1, srv_ip(1), 56, 500);
    printf("probe: ping %d ms\n", rtt);
    }
  dbg_show("probe");
  sys_stop();
  probe_distances();
  {
  struct timespec a, b;
  int u;
  sys_start(3, 1, 28);
  for (u = 1; u <= 28; u++)
    {
    snprintf(g_why, sizeof(g_why), "ue%d fading=eva70", u);
    refused(g_why);
    }
  run(6000);
  for (u = 1; u <= 28; u++)
    udp_down(u, 10, 1400, 10);
  clock_gettime(CLOCK_MONOTONIC, &a);
  for (i = 0; i < 1000; i++)
    {
    for (u = 1; u <= 28; u++)
      udp_only(u, 1, 1400);
    run(1);
    }
  clock_gettime(CLOCK_MONOTONIC, &b);
  printf("probe: 28 ues faded, 1 s of 313 Mbit/s offered in %.3f s of cpu, "
         "%d registered\n", (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) /
         1e9, registered());
  dbg_show("probe28");
  warn_taken("");
  sys_stop();
  }
}

/* the dedicated bearer of qci 1: its activation, the voice up and down on
   it and the rest on the default one, a flood of the default one not
   delaying it, idle and the paging, the handover */
static void ts_voice(void)
{
  t_ue *ue = &(g_lte.ue[1]);
  uint64_t rx, tx, srv;
  char out[4000];
  int i;
  sys_start(2, 1, 2);
  SET("pdn1 bearer=1:udp:10000-20000 nat=off");
  CHECK(refused("pdn1 bearer=1:sctp:10000-20000")
        && strstr(g_why, "qci"), "a bad bearer refused: %s", g_why);
  CHECK(refused("pdn1 bearer=0:udp:1-2"),
        "a qci of 0 refused");
  CHECK(refused("pdn1 bearer=1:udp:20-10"),
        "a range backwards refused");
  g_lte.ue[1].mv.x = 150;
  ue_at_m(2, 140, 0);
  run(3000);
  CHECK(registered() == 2, "2 ues attached: %d", registered());
  CHECK(ded_up(1) && ded_up(2), "the dedicated bearers of qci 1 in um: "
        "%d %d", ded_up(1), ded_up(2));
  lte_show(out, sizeof(out));
  CHECK(strstr(out, "bearer=1:udp:10000-20000") &&
        strstr(out, "bearer=qci1 b_tx=0 b_rx=0 b_late=0"),
        "show the bearer: %s", out);
  voice_clear();
  rx = ue->b_rx;
  udp_ports(1, 1, 15000, 12000, 100, 160, 20);
  run(200);
  CHECK((ue->b_rx - rx == 100) && (g_voice_n == 100) && (g_voice_max < 20),
        "voice down on the dedicated bearer: %lu, %lu seen, %d ms",
        (ue->b_rx - rx), g_voice_n, g_voice_max);
  rx = ue->b_rx;
  srv = g_udp_rx[1];
  udp_ports(1, 1, 9, 5001, 100, 160, 1);
  run(200);
  CHECK((ue->b_rx == rx) && (g_udp_rx[1] - srv == 100), "other ports down "
        "on the default bearer: %lu dedicated, %lu seen", (ue->b_rx - rx),
        (g_udp_rx[1] - srv));
  tx = ue->b_tx;
  udp_ports(1, 0, 12000, 15000, 100, 160, 20);
  udp_ports(1, 0, 5001, 9, 50, 160, 1);
  run(200);
  CHECK(ue->b_tx - tx == 100, "voice up on the dedicated bearer, the rest "
        "on the default: %lu", (ue->b_tx - tx));
  voice_clear();
  for (i = 0; i < 50; i++)
    {
    udp_ports(1, 1, 9, 5001, 100, 1400, 0);
    udp_ports(1, 1, 15000, 12000, 1, 160, 20);
    }
  run(500);
  CHECK((g_voice_n == 50) && (g_voice_max < 20) && (!ue->b_late),
        "voice down beside a flood of its default bearer: %lu of 50, %d ms "
        "at most, %lu late", g_voice_n, g_voice_max, ue->b_late);
  CHECK(warn_taken("an rlc queue is full") > 0, "the flood past the rlc "
        "queue of its default bearer");
  SET("inactivity=300");
  run(3000);
  CHECK((ue->rrc == rrc_idle) && (!ue->rb[LTE_DRB2].on) &&
        (ue->tft.qci == 1) && (g_lte.emm[1].ded == 2), "idle, its bearer "
        "kept: rrc %d", ue->rrc);
  tx = ue->b_tx;
  udp_ports(1, 0, 12000, 15000, 10, 160, 20);
  run(200);
  CHECK(ded_up(1) && (ue->b_tx - tx == 10), "voice up from idle on the "
        "dedicated bearer of the service request: %lu", (ue->b_tx - tx));
  run(3000);
  CHECK(ue->rrc == rrc_idle, "idle again");
  voice_clear();
  rx = ue->b_rx;
  udp_ports(1, 1, 15000, 12000, 3, 160, 20);
  run(3000);
  CHECK((g_voice_n == 3) && (ue->b_rx - rx == 3) &&
        (g_lte.emm[1].paged >= 1), "voice down from idle on the dedicated "
        "bearer after the paging: %lu seen, %lu on it", g_voice_n,
        (ue->b_rx - rx));
  SET("inactivity=0");
  SET("ue1 speed=200 heading=0");
  voice_clear();
  rx = ue->b_rx;
  for (i = 0; i < 300; i++)
    {
    udp_ports(1, 1, 15000, 12000, 1, 160, 0);
    udp_ports(1, 0, 12000, 15000, 1, 160, 20);
    }
  run(500);
  CHECK((ue->cell == 2) && (ue->ho >= 1) && ded_up(1), "on enb2 by a "
        "handover, its dedicated bearer there: cell %d, %lu", ue->cell,
        ue->ho);
  CHECK((g_voice_n >= 295) && (ue->b_rx - rx >= 295), "voice down across "
        "the handover: %lu seen, %lu on the bearer", g_voice_n,
        (ue->b_rx - rx));
  sys_stop();
}

/* a pdn of ipv6: the interface identifier of the attach, the /64 of each
   ue by router advertisement, shared on its lan; the modem its router at
   fe80::1; pings to the server, to the pgw, from a ue to the other, of the
   server to a ue; a source not of its /64 refused; the voice in ipv6 on
   the dedicated bearer; nothing off the lan with no gw6 */
static void ts_ipv6(void)
{
  static const uint8_t ll1[16] = { 0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                   0, 0, 0, 0, 1 };
  static const uint8_t routers[16] = { 0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0,
                                       0, 0, 0, 0, 0, 2 };
  uint8_t gll[16] = { 0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0x00, 0x00, 0x00, 0xff,
                      0xfe, 0, 0, 0x11 };
  uint8_t g1[16], g2[16], pfx[16], pgw[16], off[16], p[300];
  char out[4000];
  t_lan *l1, *l2;
  int k, sp;
  sys_start(1, 1, 2);
  SET("pdn1 ipv6=on bearer=1:udp:10000-20000");
  CHECK(refused("pdn1 gw6=fd17::zz") &&
        strstr(g_why, "an ipv6 address or none"), "a bad gw6 refused: %s",
        g_why);
  l1 = &(g_lan[side_of_ue(1)]);
  l2 = &(g_lan[side_of_ue(2)]);
  run(3000);
  CHECK(registered() == 2, "2 ues attached: %d", registered());
  ip6_prefix(1, 1, pfx);
  CHECK(g_lte.emm[1].v6 && (g_lte.ue[1].ip6on == 2) &&
        (!memcmp(g_lte.ue[1].pfx6, pfx, 8)) && (g_lte.ue[1].iid[7] == 1),
        "ue1 of ipv4v6, its iid, its /64 by the ra of the pgw: %d",
        g_lte.ue[1].ip6on);
  k = lan_icmp6(side_of_ue(1), 134, ll1);
  CHECK(k && (!memcmp(l1->d[k - 1] + 54 + 16 + 8 + 16, pfx, 8)),
        "the modem tells its lan the /64 at once");
  lte_show(out, sizeof(out));
  CHECK(strstr(out, "ipv6=on ip6=fd17::1/64 pool6=fd16::/48 gw6=none") &&
        strstr(out, "ip6=fd16:0:0:1::/64") &&
        strstr(out, "ip6=fd16:0:0:2::/64"), "show of ipv6: %s", out);
  memcpy(g1, pfx, 8);
  g1[15] = 0x11;
  ip6_prefix(1, 2, g2);
  g2[15] = 0x11;
  l1->nb = 0;
  gst_icmp6(1, gll, routers, 133, 8, NULL);
  k = lan_icmp6(side_of_ue(1), 134, ll1);
  CHECK(k && (!memcmp(l1->d[k - 1], g_gst_mac, 6)),
        "the ra of the modem answers the rs of its guest");
  memset(p, 0, 24);
  memcpy(p + 8, ll1, 16);
  l1->nb = 0;
  gst_icmp6(1, gll, ll1, 135, 24, p);
  k = lan_icmp6(side_of_ue(1), 136, ll1);
  CHECK(k && (!memcmp(l1->d[k - 1] + 54 + 8, ll1, 16)) &&
        (!memcmp(l1->d[k - 1] + 54 + 26, g_lte.ue[1].mac, 6)),
        "the modem answers the ns of fe80::1");
  l1->nb = 0;
  gst_icmp6(1, gll, ll1, 128, 64, NULL);
  CHECK(lan_icmp6(side_of_ue(1), 129, ll1), "ping of fe80::1, the modem");
  l1->nb = 0;
  gst_icmp6(1, g1, g_srv6, 128, 56, NULL);
  run(200);
  CHECK(lan_icmp6(side_of_ue(1), 129, g_srv6), "ping of the server "
        "fd17::2 after the neighbour discovery of the pgw");
  memcpy(pgw, g_lte.pdn[1].ip6, 16);
  l1->nb = 0;
  gst_icmp6(1, g1, pgw, 128, 56, NULL);
  run(100);
  CHECK(lan_icmp6(side_of_ue(1), 129, pgw), "ping of the pgw fd17::1");
  gst_icmp6(2, gll, routers, 133, 8, NULL);
  l2->nb = 0;
  gst_icmp6(1, g1, g2, 128, 56, NULL);
  run(100);
  CHECK(lan_icmp6(side_of_ue(2), 128, g1), "a ping of ue1 to the lan of "
        "ue2, turned at the pgw");
  memset(p, 0, 64);
  p[40] = 128;
  l1->nb = 0;
  frame(side_of_pdn(1), g_lte.pdn[1].mac, g_srv_mac, 0x86dd, p,
        ip6_pkt(p, g_srv6, g1, 58, 56));
  run(100);
  CHECK(lan_icmp6(side_of_ue(1), 128, g_srv6), "the server reaches the "
        "guest of ue1 in its /64");
  sp = (int) g_lte.ue[1].spoof;
  gst_icmp6(1, g2, g_srv6, 128, 56, NULL);
  CHECK(g_lte.ue[1].spoof == (uint64_t) sp + 1, "a source not of its /64 "
        "refused");
  CHECK(warn_taken("not of its /64"), "the warning of that source");
  memset(p + 40, 0, 200);
  put16(p + 40, 12000);
  put16(p + 42, 15000);
  k = (int) g_lte.ue[1].b_tx;
  frame(side_of_ue(1), g_lte.ue[1].mac, g_gst_mac, 0x86dd, p,
        ip6_pkt(p, g1, g_srv6, 17, 168));
  run(100);
  CHECK(g_lte.ue[1].b_tx == (uint64_t) k + 1, "the voice in ipv6 on the "
        "dedicated bearer");
  memset(off, 0, 16);
  off[0] = 0x20;
  off[1] = 0x01;
  off[15] = 1;
  gst_icmp6(1, g1, off, 128, 56, NULL);
  run(100);
  CHECK(warn_taken("of no gw6"), "an address off the lan with no gw6 "
        "dropped and said");
  sys_stop();
}

/* a site of three sectors, az 0 120 240: the gap of rsrp of the pattern
   of TR 36.814, a handover between two sectors of the site */
static void ts_sectors(void)
{
  char out[4000], cmd[64];
  double gap, want;
  int rtt, a;
  sys_start(3, 1, 1);
  SET("enb1 x=0 y=0 az=0");
  SET("enb2 x=0 y=0 az=120");
  SET("enb3 x=0 y=0 az=240");
  CHECK(refused("enb3 az=360") &&
        strstr(g_why, "0 toward x"), "az=360 refused: %s", g_why);
  SET("ue1 x=259.81 y=150");
  run(3000);
  CHECK((registered() == 1) && (g_lte.ue[1].cell == 1), "attached on the "
        "sector of az 0: cell %d", g_lte.ue[1].cell);
  gap = rsrp_of(1, 1) - rsrp_of(1, 2);
  want = 12.0 * (90.0 / 70.0) * (90.0 / 70.0) - 12.0 * (30.0 / 70.0) *
         (30.0 / 70.0);
  CHECK(fabs(gap - want) < 0.2, "rsrp of az 0 over az 120 at 30 degrees: "
        "%.2f dB, %.2f by the pattern", gap, want);
  lte_show(out, sizeof(out));
  CHECK(strstr(out, " az=120"), "show of az: %s", out);
  for (a = 35; a <= 150; a += 5)
    {
    snprintf(cmd, sizeof(cmd), "ue1 x=%.2f y=%.2f",
             300.0 * cos(a * M_PI / 180.0), 300.0 * sin(a * M_PI / 180.0));
    SET(cmd);
    run(250);
    }
  run(1000);
  CHECK((g_lte.ue[1].cell == 2) && (g_lte.ue[1].ho >= 1) &&
        (!g_lte.ue[1].rlf), "a walk around the mast, a handover to the "
        "sector of az 120: cell %d, %lu, %lu rlf", g_lte.ue[1].cell,
        g_lte.ue[1].ho, g_lte.ue[1].rlf);
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "ping on the new sector: %d", rtt);
  sys_stop();
}

/* tilt=: the vertical pattern of TR 36.814, the antenna 23.5 m over the
   ue, its loss against the same cell untilted: none on the axis of the
   tilt, 20 dB under the mast, 25 dB at most with the horizontal one */
static double tilt_loss(const char *where, const char *with)
{
  char cmd[200];
  double r0;
  snprintf(cmd, sizeof(cmd), "ue1 %s", where);
  SET(cmd);
  SET("enb1 az=off tilt=off");
  run(100);
  r0 = rsrp_of(1, 1);
  snprintf(cmd, sizeof(cmd), "enb1 %s", with);
  SET(cmd);
  run(100);
  return r0 - rsrp_of(1, 1);
}

static void ts_tilt(void)
{
  char out[4000];
  double l, w;
  sys_start(1, 1, 1);
  run(2000);
  CHECK(registered() == 1, "attached: %d", registered());
  l = tilt_loss("x=167.2 y=0", "tilt=8");
  CHECK(fabs(l) < 0.05, "on the axis of a tilt of 8, 167 m: %.2f dB, 0 "
        "wanted", l);
  l = tilt_loss("x=300 y=0", "tilt=8");
  w = 12.0 * pow((atan2(23.5, 300) * 180 / M_PI - 8) / 10, 2);
  CHECK(fabs(l - w) < 0.05, "300 m under a tilt of 8: %.2f dB, %.2f by the "
        "pattern", l, w);
  l = tilt_loss("x=40 y=0", "tilt=8");
  CHECK(fabs(l - 20) < 0.05, "40 m from the mast, tilt=8: %.2f dB, 20 "
        "wanted", l);
  l = tilt_loss("x=0 y=40", "az=0 tilt=8");
  CHECK(fabs(l - 25) < 0.05, "40 m, 90 degrees off az=0, tilt=8: %.2f dB, "
        "25 wanted", l);
  lte_show(out, sizeof(out));
  CHECK(strstr(out, " az=0 tilt=8"), "show of tilt: %s", out);
  CHECK(refused("enb1 tilt=31") &&
        strstr(g_why, "0..30 down"), "tilt=31 refused: %s", g_why);
  run(1000);
  CHECK(ping(1, srv_ip(1), 56, 500) > 0, "a ping under the tilted cell");
  sys_stop();
}

/* the loss of ue1 to enb1 at x alt, cell az=off tilt=off, no shadowing:
   the path loss alone */
static double loss_at(const char *at)
{
  char cmd[200];
  snprintf(cmd, sizeof(cmd), "ue1 %s", at);
  SET(cmd);
  run(100);
  return g_lte.ue[1].pl[1] + g_lte.enb[1].gain;
}

/* each line a cnf of its own */
static void cnf_all(const char **lines)
{
  char cmd[200];
  for (; *lines; lines++)
    {
    snprintf(cmd, sizeof(cmd), "%s", *lines);
    SET(cmd);
    }
}

/* the cell of ue1 heard best */
static int best_of(void)
{
  int c, best = 1;
  for (c = 2; c <= g_lte.nb_enb; c++)
    if (rsrp_of(1, c) > rsrp_of(1, best))
      best = c;
  return best;
}

/* an ue in flight, TR 36.777: under 22.5 m urban the ground model, above
   it LOS and NLOS by their probability; rural above 10 m; free space the
   height counted; the lobe above a tilted antenna; three loaded cells
   heard better and interfering more from 120 m. Values of a python of
   the tables at 2680 MHz. */
static void ts_aerial(void)
{
  static const char *cells[] = { "shadow=0", "enb1 x=0 y=0 az=off tilt=off",
    "enb2 x=500 y=0", "enb3 x=1000 y=0", NULL };
  static const char *loaded[] = { "pathloss=urban", "enb1 tilt=off load=100",
    "enb2 load=100", "enb3 load=100", NULL };
  static const char *unloaded[] = { "enb1 load=0", "enb2 load=0",
    "enb3 load=0", "ue1 alt=0 climb=0", NULL };
  char out[8000];
  double l, g, r0, s0, r1, s1;
  int c;
  sys_start(3, 1, 1);
  run(2000);
  CHECK(registered() == 1, "attached: %d", registered());
  cnf_all(cells);
  l = loss_at("x=100 y=0 alt=0");
  g = loss_at("x=100 y=0 alt=20");
  CHECK((fabs(l - 93.221) < 0.05) && (l == g), "urban 100 m, at 0 and 20 m "
        "high: %.3f and %.3f dB, 93.221 the ground model", l, g);
  l = loss_at("x=100 y=0 alt=50");
  CHECK(fabs(l - 80.911) < 0.05, "urban 100 m, 50 m high: %.3f dB, 80.911 "
        "wanted", l);
  l = loss_at("x=1000 y=0 alt=150");
  CHECK(fabs(l - 102.637) < 0.05, "urban 1000 m, 150 m high, LOS sure: "
        "%.3f dB, 102.637 wanted", l);
  SET("pathloss=rural");
  l = loss_at("x=1000 y=0 alt=0");
  CHECK(fabs(l - 102.105) < 0.05, "rural 1000 m, on the ground: %.3f dB, "
        "102.105 wanted", l);
  l = loss_at("x=500 y=0 alt=30");
  CHECK(fabs(l - 98.401) < 0.05, "rural 500 m, 30 m high: %.3f dB, 98.401 "
        "wanted", l);
  l = loss_at("x=500 y=0 alt=60");
  CHECK(fabs(l - 96.883) < 0.05, "rural 500 m, 60 m high, LOS sure: %.3f "
        "dB, 96.883 wanted", l);
  SET("pathloss=free");
  l = loss_at("x=100 y=0 alt=0");
  g = loss_at("x=60 y=0 alt=80");
  CHECK((fabs(l - 81.013) < 0.05) && (fabs(l - g) < 0.001), "free space "
        "100 m on the ground and 100 m slant: %.3f and %.3f dB", l, g);
  g = loss_at("x=100 y=0 alt=60");
  SET("enb1 tilt=8");
  run(100);
  l = g_lte.ue[1].pl[1] + g_lte.enb[1].gain - g;
  CHECK(fabs(l - 20) < 0.05, "60 m high under a tilt of 8: %.2f dB, 20 "
        "wanted", l);
  cnf_all(loaded);
  loss_at("x=600 y=0 alt=0");
  c = best_of();
  r0 = rsrp_of(1, c);
  s0 = dl_sinr(1, c, 0);
  loss_at("x=600 y=0 alt=120");
  c = best_of();
  r1 = rsrp_of(1, c);
  s1 = dl_sinr(1, c, 0);
  CHECK((c == 2) && (r1 > r0 + 5) && (s1 < s0 - 8), "600 m out, three "
        "loaded cells, from the ground to 120 m: rsrp %.1f to %.1f dBm, sinr "
        "%.1f to %.1f dB, cell %d; up 5 dB and down 8 dB wanted", r0, r1, s0,
        s1, c);
  SET("ue1 alt=0 climb=10");
  run(2000);
  lte_show(out, sizeof(out));
  CHECK(strstr(out, " alt=20 climb=10 rsrp_cells="), "climbing 10 m/s for "
        "2 s: %s", strstr(out, "\nue1") ? strstr(out, "\nue1") : out);
  CHECK(refused("ue1 alt=15001") &&
        strstr(g_why, "0..15000 above the ground"), "alt=15001 refused: %s",
        g_why);
  CHECK(refused("ue1 climb=-101") &&
        strstr(g_why, "-100..100, up or down"), "climb=-101 refused: %s", g_why);
  cnf_all(unloaded);
  run(1000);
  lte_show(out, sizeof(out));
  CHECK(!strstr(out, "rsrp_cells="), "on the ground, no rsrp_cells: %s",
        strstr(out, "\nue1") ? strstr(out, "\nue1") : out);
  CHECK(ping(1, srv_ip(1), 56, 500) > 0, "a ping back on the ground");
  sys_stop();
}

/* the shadowing asked while ue1 stands still: there at once, the same as long
   as it does not move, near the same a metre further, another 200 m away, of
   8 dB over 300 places; none once it is 0 */
static void ts_shadow(void)
{
  char cmd[60];
  double was, sum = 0, sq = 0, *shd = &(g_lte.shd[1][1]);
  int i;
  sys_start(1, 1, 1);
  SET("ue1 x=300 y=0");
  run(100);
  CHECK(*shd == 0, "no shadowing: %g dB", *shd);
  SET("shadow=8");
  run(20);
  was = *shd;
  CHECK(was != 0, "shadow=8, ue1 still: %g dB", was);
  run(200);
  CHECK(*shd == was, "the same as it stands: %g then %g dB", was, *shd);
  SET("ue1 x=301");
  run(20);
  CHECK((*shd != was) && (fabs(*shd - was) < 8), "a metre further: %g then "
        "%g dB", was, *shd);
  for (i = 0; i < 300; i++)
    {
    snprintf(cmd, sizeof(cmd), "ue1 x=%d", 200 * (i % 2) + 100);
    SET(cmd);
    run(10);
    sum += *shd;
    sq += *shd * *shd;
    }
  sq = sqrt(sq / 300 - (sum / 300) * (sum / 300));
  CHECK((fabs(sum / 300) < 2) && (fabs(sq - 8) < 1.5), "300 places 200 m "
        "apart: a mean of %.2f dB, a deviation of %.2f, 0 and 8 wanted",
        sum / 300, sq);
  SET("shadow=0");
  run(20);
  CHECK(*shd == 0, "off: %g dB", *shd);
  sys_stop();
}

/* the show of the largest lte, every ue in flight: all its lines, within
   the answer of lte_main.c and the status a client decodes */
static void ts_show_max(void)
{
  static char out[60000];
  char cmd[100], ue[20];
  int u, len;
  sys_start(LTE_MAX_ENB, LTE_MAX_PDN, LTE_MAX_UE);
  run(2000);
  for (u = 1; u <= LTE_MAX_UE; u++)
    {
    snprintf(cmd, sizeof(cmd), "ue%d alt=150 climb=12.5", u);
    SET(cmd);
    }
  run(100);
  len = lte_show(out, sizeof(out));
  for (u = 1; u <= LTE_MAX_UE; u++)
    {
    snprintf(ue, sizeof(ue), "\nue%d ", u);
    CHECK(strstr(out, ue), "ue%d missing in the show of %d bytes", u, len);
    }
  CHECK(len < ITEM_RESP_LEN - 200, "show of %d bytes, %d at most", len,
        ITEM_RESP_LEN - 200);
  sys_stop();
}

static void ts_many(void)
{
  int u, ok = 0, rtt;
  sys_start(3, 1, 28);
  run(6000);
  CHECK(registered() == 28, "28 ues attached: %d", registered());
  dbg_show("many");
  for (u = 1; u <= 28; u += 3)
    {
    rtt = ping(u, srv_ip(1), 100, 1000);
    if (rtt > 0)
      ok += 1;
    }
  CHECK(ok == 10, "pings of 10 ues: %d", ok);
  warn_taken("random access responses wait");
  warn_taken("msg3 contexts wait");
  sys_stop();
}

/* a beat late by up to LTE_LATE_MAX ms runs every tti due, later the clock
   starts again from now, one warning */
static void ts_late(void)
{
  uint64_t t;
  sys_start(2, 1, 2);
  run(3000);
  CHECK(registered() == 2, "2 ues attached: %d", registered());
  t = g_lte.tti;
  g_clock += (LTE_LATE_MAX - 1) * 1000;
  lte_tick(g_clock);
  CHECK((g_lte.tti == t + LTE_LATE_MAX - 1) && (!g_lte.late),
        "a beat %d ms late: %lu tti run, late=%d", LTE_LATE_MAX - 1,
        (g_lte.tti - t), g_lte.late);
  CHECK(ping(1, srv_ip(1), 100, 1000) > 0, "a ping after the catch-up");
  t = g_lte.tti;
  g_clock += (LTE_LATE_MAX + 50) * 1000;
  lte_tick(g_clock);
  CHECK((g_lte.tti == t + 1) && (g_lte.late == 1),
        "a beat %d ms late: %lu tti run, late=%d", LTE_LATE_MAX + 50,
        (g_lte.tti - t), g_lte.late);
  CHECK(warn_taken("the ticks are") == 1, "one warning of the late ticks");
  CHECK(ping(2, srv_ip(1), 100, 1000) > 0, "a ping after the restart");
  sys_stop();
}

/* tdd: the cell 1 set by line, ue1 registered again on its pattern */
static void tdd_on(const char *line)
{
  SET(line);
  run(3000);
  CHECK(registered() == 1, "registered after %s", line);
}

/* tdd: the mean of 20 pings of ue1 */
static int tdd_ping(void)
{
  int i, r, sum = 0, n = 0;
  for (i = 0; i < 20; i++)
    {
    r = ping(1, srv_ip(1), 56, 500);
    if (r > 0)
      {
      sum += r;
      n += 1;
      }
    run(7);
    }
  return n ? sum / n : -1;
}

/* tdd: the bytes ue1 got of 2 s of udp down and the server of 2 s of udp
   up, both past what the air carries */
static void tdd_rates(uint64_t *up, uint64_t *down)
{
  uint64_t b;
  b = g_lte.ue[1].rx_bytes;
  udp_down(1, 28000, 1400, 14);
  run(300);
  *down = g_lte.ue[1].rx_bytes - b;
  b = g_lte.pdn[1].tx_bytes;
  udp_up(1, 4000, 1000, 2);
  run(300);
  *up = g_lte.pdn[1].tx_bytes - b;
  warn_taken("an rlc queue is full");
}

/* tdd: for each of nb lines, the cell set on its pattern, ue1 registered,
   20 pings captured, then the rates of each; every record of the capture
   in a slot of its kind, the pucch in the S of an nr only, and sib1 of
   sib_len bytes, of tdd, for each pattern; <path>.tdd kept for
   sub_webshark_lte.py and sub_webshark_nr.py */
static void tdd_measure(const char **line, int nb, int sib_len, int *rtt,
                        uint64_t *up, uint64_t *down)
{
  const char *path = g_keep;
  char tmp[100], pat[4][24], l;
  uint64_t from[4];
  uint8_t *r;
  uint32_t t;
  int i, k, n, bad = 0, ul = 0, prach = 0, pucch = 0, sib[4] = { 0 };
  int keep = (path != NULL);
  snprintf(tmp, sizeof(tmp), "/tmp/lte_selftest_tdd_%d", (int) getpid());
  if (keep)
    snprintf(tmp, sizeof(tmp), "%.90s.tdd", path);
  sky_file(tmp);
  for (i = 0; i < nb; i++)
    {
    from[i] = g_lte.tti;
    tdd_on(line[i]);
    snprintf(pat[i], sizeof(pat[i]), "%s", g_lte.enb[1].tdd);
    rtt[i] = tdd_ping();
    }
  sky_off();
  for (i = 0; i < nb; i++)
    {
    tdd_on(line[i]);
    tdd_rates(&up[i], &down[i]);
    }
  recs_open(tmp, g_rat->linktype);
  for (n = 0; (r = recs_next()) != NULL; n++)
    {
    t = get32(r + 28);
    for (k = nb - 1; (k > 0) && (t < from[k]); k--);
    l = pat[k][t % strlen(pat[k])];
    if ((r[0] != g_rat->magic) || ((r[2] == sk_dl) && (l == 'U')) ||
        (((r[2] == sk_ul) || (r[2] == sk_prach)) && (l != 'U')) ||
        ((r[2] == sk_pucch) && (l != 'U') &&
         ((l != 'S') || (!g_rat->s_pucch))))
      bad += 1;
    ul += (r[2] == sk_ul);
    prach += (r[2] == sk_prach);
    pucch += (r[2] == sk_pucch);
    sib[k] += (r[2] == sk_dl) && (g_rec_len == 32 + (uint32_t) sib_len) &&
              (r[32] == 1);
    }
  if (!keep)
    unlink(tmp);
  for (i = 0, k = 1; i < nb; i++)
    k = k && sib[i];
  CHECK((n > 1000) && (!bad) && (!g_rec_bad) && ul && prach && pucch && k,
        "records %d, %d in a slot not theirs: ul %d prach %d pucch %d, a "
        "sib1 of tdd for each pattern %d", n, bad, ul, prach, pucch, k);
}

/* tdd in band 40: the keys, a configuration kept in fdd, then the
   configurations 2, 5 and 0: the downlink and the uplink with their
   subframes, the ping longer with one U subframe in 10 */
/* the capture of en-dc, <path>.endc kept: the records of the lte, those of
   the air of the en-gnb nr records of gnb1 and ue1 in the slots of its
   tdd, each message of en-dc */
static void endc_sky_check(const char *path)
{
  uint8_t *r;
  int n, lte = 0, nr = 0, bad = 0, k, msg[s1_erab_mod_cfm + 1] = { 0 };
  int kinds[8] = { 0 };
  char l;
  recs_open(path, 148);
  for (n = 0; (r = recs_next()) != NULL; n++)
    {
    lte += (r[0] == 0x4c);
    nr += (r[0] == 0x4e);
    if (r[0] == 0x4e)
      {
      kinds[r[2]] += 1;
      l = "DDDSU"[get32(r + 28) % 5];
      if ((r[4] != 1) || ((r[5] != 1) && (r[2] != sk_dl)) ||
          ((r[2] == sk_dl) && (l == 'U')) ||
          (((r[2] == sk_ul) || (r[2] == sk_prach)) && (l != 'U')))
        bad += 1;
      }
    else if ((r[0] == 0x4c) && (r[2] == sk_s1) && (g_rec_len > 32) &&
             (r[32] <= s1_erab_mod_cfm))
      msg[r[32]] += 1;
    }
  bad += g_rec_bad + n - lte - nr;
  for (k = x2_sgnb_add; (k <= s1_erab_mod_cfm) && msg[k]; k++);
  CHECK((n > 1000) && (!bad) && lte && kinds[sk_dl] && kinds[sk_ul] &&
        kinds[sk_prach] && kinds[sk_pucch] && (k > s1_erab_mod_cfm),
        "records %d, %d bad: lte %d, nr %d, dl %d ul %d prach %d pucch %d, "
        "the messages of en-dc up to kind %d", n, bad, lte, nr, kinds[sk_dl],
        kinds[sk_ul], kinds[sk_prach], kinds[sk_pucch], k);
}

/* en-dc: an enb and an en-gnb on its site, n78 of 20 MHz at 15 kHz, the
   ue 100 m off: attached on the lte, event B1, the secondary node, the
   default bearer down the gnb, pings and a download through it; the gnb
   weakened, the secondary cell group lost, the bearer back on the enb,
   what the gnb held forwarded; strong again, added again; the gnb off,
   captured up to there; on again; the ue idle, served again, then off
   with its leg */
static void ts_endc(void)
{
  char out[40000], tmp[100];
  const char *path = g_keep;
  uint64_t dl0, ul0, before;
  int g = 2, l, rtt, i, lost;
  t_ctx *x;
  snprintf(tmp, sizeof(tmp), "/tmp/lte_selftest_endc_%d", (int) getpid());
  if (path)
    snprintf(tmp, sizeof(tmp), "%.90s.endc", path);
  sys_start_endc(1, 1, 1, 1);
  sky_file(tmp);
  l = g_lte.ue[1].leg;
  CHECK((l == 2) && (g_lte.ue[l].of == 1) && (g_lte.nb_uex == 2) &&
        g_lte.enb[g].nr && (g_lte.enb[g].band == 78), "gnb1 the cell 2 of "
        "n78, the leg of ue1 the ue 2");
  ue_at_m(1, 100, 0);
  run(3000);
  CHECK(registered() == 1, "attached on the lte");
  x = g_lte.enb[g].ctx[l];
  CHECK((g_lte.ue[1].scg == 2) && (g_lte.emm[1].scg == g) && x &&
        (x->state == cx_conn) && (g_lte.ue[l].rrc == rrc_conn),
        "the secondary node up at gnb1: ue %d, core %d, gnb %d",
        g_lte.ue[1].scg, g_lte.emm[1].scg, x ? x->state : -1);
  dl0 = g_lte.enb[g].dl_tb;
  ul0 = g_lte.enb[g].ul_tb;
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK((rtt > 0) && (rtt < 100), "a ping through the gnb: %d ms", rtt);
  CHECK((g_lte.enb[g].dl_tb > dl0) && (g_lte.enb[g].ul_tb > ul0),
        "its request and its reply on the air of gnb1");
  SET("gnb1 tx=0 gain=0");
  SET("ue1 x=300");
  for (i = 0, lost = 0; i < 12; i++)
    {
    if (ping(1, srv_ip(1), 56, 500) < 0)
      lost += 1;
    run(300);
    }
  CHECK((g_lte.ue[1].scg == 0) && (g_lte.emm[1].scg == 0) &&
        (g_lte.ue[1].scg_lost == 1) && (!g_lte.ue[l].power),
        "the secondary cell group lost, the bearer back on the enb");
  CHECK(lost <= 4, "pings lost across the loss of the gnb: %d", lost);
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "a ping through the enb: %d", rtt);
  SET("gnb1 tx=46 gain=15");
  SET("ue1 x=100");
  run(3000);
  CHECK((g_lte.ue[1].scg == 2) && (g_lte.ue[1].scg_add == 2) &&
        (g_lte.emm[1].scg == g), "added again: %d %lu", g_lte.ue[1].scg,
        g_lte.ue[1].scg_add);
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "a ping through the gnb again: %d", rtt);
  SET("gnb1 power=off");
  run(1500);
  CHECK((g_lte.ue[1].scg == 0) && (g_lte.emm[1].scg == 0) &&
        (!g_lte.enb[g].ctx[l]), "released with gnb1 off");
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "a ping through the enb: %d", rtt);
  sky_off();
  endc_sky_check(tmp);
  if (!path)
    unlink(tmp);
  SET("gnb1 power=on");
  SET("b1=-60");
  run(3000);
  CHECK(g_lte.ue[1].scg == 0, "no B1 under a threshold of -60 dBm: %.1f",
        g_lte.ue[1].rsrp[g]);
  SET("b1=-110");
  run(3000);
  CHECK(g_lte.ue[1].scg == 2, "on again at -110 dBm");
  udp_down(1, 10, 1400, 1);
  run(200);
  before = g_udp_rx[1];
  dl0 = g_lte.enb[1].dl_bytes;
  for (i = 0; i < 3; i++)
    udp_down(1, 1000, 1400, 1);
  run(300);
  CHECK(g_udp_rx[1] - before >= 2400, "udp down through the gnb: %lu of "
        "3000", (g_udp_rx[1] - before));
  CHECK(g_lte.enb[1].dl_bytes - dl0 < 100000, "not through the enb: %lu "
        "bytes", (g_lte.enb[1].dl_bytes - dl0));
  ev_show(out, sizeof(out));
  CHECK(count_of(out, " scg_add ue1 gnb1 ") == 3, "three additions told:\n%s",
        out);
  SET("inactivity=500");
  run(2000);
  CHECK((g_lte.ue[1].rrc == rrc_idle) && (!g_lte.ue[l].power) &&
        (!g_lte.enb[g].ctx[l]) && (g_lte.emm[1].scg == 0), "idle, its leg "
        "and its context at the gnb gone");
  SET("inactivity=30000");
  rtt = ping(1, srv_ip(1), 56, 2000);
  CHECK(rtt > 0, "a ping from idle: %d ms", rtt);
  run(2000);
  CHECK(g_lte.ue[1].scg == 2, "the secondary node again after the service "
        "request");
  SET("endc=off");
  run(500);
  CHECK((g_lte.ue[1].scg == 0) && (g_lte.emm[1].scg == 0), "endc=off "
        "releases it");
  SET("endc=on");
  SET("ue1 power=off");
  run(1000);
  CHECK((g_lte.ue[1].rrc == rrc_off) && (g_lte.emm[1].state == emm_dereg) &&
        (!g_lte.ue[l].power), "off, detached, its leg off");
  CHECK(refused("gnb2 tx=40") &&
        strstr(g_why, "no such"), "gnb2 refused: %s", g_why);
  CHECK(refused("gnb1 band=n258") &&
        strstr(g_why, "15 kHz"), "n258 refused: %s", g_why);
  lte_show(out, sizeof(out));
  CHECK(strstr(out, "lte selftest enbs=1 gnbs=1 endc=on b1=-110") &&
        strstr(out, "\ngnb1 power=on") && strstr(out, " endc=off ") &&
        strstr(out, " scg_add=4 scg_lost=1"), "show:\n%s", out);
  sys_stop();
}

/* the first transmissions of the uplink blocks of cell c lost, under pct
   percent: the mcs and the link adaptation aimed right, a thousand blocks
   at least */
static void ul_first_ok(int c, double pct)
{
  t_enb *e = &(g_lte.enb[c]);
  CHECK((e->ul_first >= 1000) &&
        (100.0 * e->ul_first_lost < pct * e->ul_first), "%lu of the %lu "
        "first uplink transmissions of cell %d lost, %.0f %% at most",
        e->ul_first_lost, e->ul_first, c, pct);
}

/* 1 s of udp down at 156 Mbit/s offered to ue1: the packets it got */
static uint64_t endc_saturate(void)
{
  uint64_t before;
  int i;
  udp_down(1, 10, 1400, 1);
  run(200);
  before = g_udp_rx[1];
  for (i = 0; i < 1000; i++)
    {
    udp_only(1, 14, 1400);
    run(1);
    }
  run(100);
  return g_udp_rx[1] - before;
}

/* the bearer on gnb1, 20 MHz of n78, carries more than enb1, 10 MHz of
   band 7: what 5g/nsa.py shows */
static void ts_endc_rate(void)
{
  uint64_t lte, nr;
  sys_start_endc(1, 1, 1, 1);
  ue_at_m(1, 100, 0);
  SET("endc=off");
  run(3000);
  CHECK((registered() == 1) && (g_lte.ue[1].scg == 0), "attached, the lte "
        "alone");
  lte = endc_saturate();
  SET("endc=on");
  run(1000);
  CHECK(g_lte.ue[1].scg == 2, "the secondary node added by endc=on");
  nr = endc_saturate();
  CHECK((lte > 3000) && (nr > lte * 3 / 2), "the gnb carries more: %lu "
        "packets of 1400 bytes in 1 s on the enb, %lu on the gnb", lte, nr);
  SET("endc=off");
  run(500);
  CHECK((g_lte.ue[1].scg == 0) && (!g_lte.ue[1].b1_on), "endc=off: the "
        "secondary node released, B1 removed at the ue");
  SET("endc=on b1=-100");
  run(1000);
  CHECK((g_lte.ue[1].scg == 2) && g_lte.ue[1].b1_on &&
        (fabs(g_lte.ue[1].b1_thr + 100.0) < 0.1), "on again at -100 dBm");
  warn_taken("an rlc queue is full");
  sys_stop();
}

static void ts_lte_tdd(void)
{
  static const char *line[3] = { "enb1 tdd=2", "enb1 tdd=5", "enb1 tdd=0" };
  int rtt[3];
  uint64_t up[3], down[3];
  sys_start(1, 1, 1);
  CHECK(!refused("enb1 tdd=5") &&
        (!g_lte.enb[1].tdd_n) && (g_lte.enb[1].tdd_cfg == 5) &&
        !refused("enb1 earfcn=38950") &&
        !strcmp(g_lte.enb[1].tdd, "DSUDDDDDDD") &&
        (fabs(earfcn_mhz(38950) - 2330.0) < 0.001),
        "a configuration kept in fdd, taken in band 40: %s", g_why);
  CHECK(refused("enb1 tdd=7") &&
        refused("enb1 tdd=off") &&
        refused("enb1 earfcn=39650") &&
        !refused("enb1 earfcn=3350") &&
        (!g_lte.enb[1].tdd_n) &&
        !refused("enb1 earfcn=38950 tdd=2") &&
        !strcmp(g_lte.enb[1].tdd, "DSUDDDSUDD"),
        "7, off and an earfcn past band 40 refused; fdd and back: %s", g_why);
  tdd_measure(line, 3, 16, rtt, up, down);
  CHECK((rtt[0] > 0) && (rtt[1] > rtt[0]) && (rtt[2] > 0),
        "the ping longer with one U subframe in 10: %d ms in 2, %d in 5",
        rtt[0], rtt[1]);
  CHECK((up[2] > 2 * up[0]) && (down[2] < 2 * down[0] / 3) &&
        (100 * down[1] > 108 * down[0]),
        "the rates with the subframes: up %lu %lu %lu, down %lu %lu "
        "%lu bytes in 2, 5, 0", up[0], up[1], up[2], down[0], down[1],
        down[2]);
  ul_first_ok(1, 10.0);
  sys_stop();
}

static void lte_checks(void)
{
  rnd_seed(7);
  RUN(ts_vectors);
  RUN(ts_tables);
  RUN(ts_rlc);
  RUN(ts_parts);
  RUN(ts_unwrap);
  RUN(ts_pdcp);
  RUN(ts_mac);
  RUN(ts_cnf);
  RUN(ts_attach);
  RUN(ts_uptime);
  RUN(ts_rate);
  RUN(ts_idle);
  RUN(ts_page_end);
  RUN(ts_handover);
  RUN(ts_ho_lost);
  RUN(ts_power);
  RUN(ts_cut);
  RUN(ts_load);
  RUN(ts_fading);
  RUN(ts_reset);
  RUN(ts_auth);
  RUN(ts_resync);
  RUN(ts_frags);
  RUN(ts_cipher);
  RUN(ts_voice);
  RUN(ts_ipv6);
  RUN(ts_sectors);
  RUN(ts_tilt);
  RUN(ts_aerial);
  RUN(ts_shadow);
  RUN(ts_show_max);
  RUN(ts_capture);
  RUN(ts_many);
  RUN(ts_late);
  RUN(ts_probe);
  RUN(ts_lte_tdd);
  RUN(ts_ciphers);
  RUN(ts_pathloss);
  RUN(ts_backhaul);
  RUN(ts_endc);
  RUN(ts_endc_rate);
}

/* the nr: its vectors, its tables, its layers, then its systems */

static void ts_nr_vectors(void)
{
  uint8_t ck[16], ik[16], sak[6], rand[16], res[8], k1[32], k2[32], k3[32];
  uint8_t r16[16], eph[33], msin[8], out[80], back[16];
  int i, n;
  for (i = 0; i < 16; i++)
    {
    ck[i] = (uint8_t) i;
    ik[i] = (uint8_t) (16 + i);
    rand[i] = (uint8_t) (0x20 + i);
    }
  for (i = 0; i < 6; i++)
    sak[i] = (uint8_t) (0xa0 + i);
  for (i = 0; i < 8; i++)
    res[i] = (uint8_t) (0x30 + i);
  g_lte.mcc = 1;
  g_lte.mnc = 1;
  nr_kausf(ck, ik, sak, k1);
  CHECK(hexeq(k1, "bd667c4c1ca3c01444eaa9f864795a1c20e7fcd18759ba76796991c4"
              "107f8524", 32), "KAUSF of A.2");
  nr_res_star(ck, ik, rand, res, r16);
  CHECK(hexeq(r16, "39c40e01bc648d86bbe77989362fc950", 16), "RES* of A.4");
  nr_hres_star(rand, r16, r16);
  CHECK(hexeq(r16, "3515b2ee3f1bfa3154b980deb7d485f8", 16), "HRES* of A.5");
  nr_kseaf(k1, k2);
  CHECK(hexeq(k2, "963256f4107481617a31827777294a3ccfff8b8a5eb5efa64e1a0c66"
              "b3ede42a", 32), "KSEAF of A.6");
  nr_kamf(k2, "001010000000001", k1);
  CHECK(hexeq(k1, "66eb80cca808fe3cfe72c5488f198593e8ceab9c324b992419b85424"
              "92ca01f0", 32), "KAMF of A.7");
  nr_key_alg(k1, 2, 2, r16);
  CHECK(hexeq(r16, "82495cf519a771a3f68deb3714adb9f0", 16), "KNASint of "
        "A.8");
  nr_kgnb_of(k1, 7, k3);
  CHECK(hexeq(k3, "8c2166afa7707a4c50a7b92b007f2f7280d04444833a36d123dbad94"
              "a20ae693", 32), "KgNB of A.9");
  nr_kgnb_star(k3, 1, 531000, k2);
  CHECK(hexeq(k2, "280c8ca76b53bb180dffb2ad27b652dae3af9579b8023877b7a3038b"
              "ae8ddcb8", 32), "KgNB* of A.11");
  hexin(msin, "00012080f6", 5);
  hexin(eph, "c80949f13ebe61af4ebdbd293ea4f942696b9e815d7e8f0096bbf6ed7de62"
        "256", 32);
  n = nr_suci_conceal(1, eph, msin, 5, out);
  CHECK((n == 45) && hexeq(out, "b2e92f836055a255837debf850b528997ce0201cb8"
        "2adfe4be1f587d07d8457d", 32) && hexeq(out + 32, "cb02352410", 5) &&
        hexeq(out + 37, "cddd9e730ef3fa87", 8), "the suci of profile a of "
        "C.4.3");
  CHECK((nr_suci_reveal(1, out, n, back) == 5) && (!memcmp(back, msin, 5)),
        "the udm opens the suci of profile a");
  out[40] ^= 1;
  CHECK(nr_suci_reveal(1, out, n, back) == -1, "a suci altered refused");
  hexin(eph, "99798858a1dc6a2c68637149a4b1dbfd1fdff5addd62a2142f06699ed760"
        "2529", 32);
  n = nr_suci_conceal(2, eph, msin, 5, out);
  CHECK((n == 46) && hexeq(out, "039aab8376597021e855679a9778ea0b67396e68c6"
        "6df32c0f41e9acca2da9b9d1", 33) && hexeq(out + 33, "46a33fc271", 5) &&
        hexeq(out + 38, "6ac7dae96aa30a4d", 8), "the suci of profile b of "
        "C.4.4");
  CHECK((nr_suci_reveal(2, out, n, back) == 5) && (!memcmp(back, msin, 5)),
        "the udm opens the suci of profile b");
}

/* the sizes of TS 38.214 5.1.3.2 against scratch/tbs.py, a second
   implementation */
static void ts_nr_tables(void)
{
  static const int v[11][5] = {
    { 0, 1, 132, 0, 24 }, { 5, 10, 132, 0, 2024 }, { 9, 24, 144, 0, 8192 },
    { 15, 51, 132, 0, 26120 }, { 20, 106, 132, 0, 73776 },
    { 27, 133, 144, 0, 143400 }, { 27, 51, 132, 0, 50184 },
    { 4, 3, 156, 1, 288 }, { 16, 25, 156, 1, 9992 },
    { 28, 133, 156, 1, 114776 }, { 10, 52, 156, 1, 10760 } };
  int i, t, mcs, last = -1, b[4] = { 0, 5000, 0, 70 }, r[4], lc, n;
  int rp[2] = { 7, 33 }, ta[2] = { 100, 3000 }, tc[2] = { 0x4601, 0x4602 };
  int s0, l0, m0, tcr;
  uint32_t gr[2], g;
  uint8_t d[16], pdu[32];
  for (i = 0; i < 11; i++)
    {
    t = nr_tb_bits(v[i][0], v[i][1], v[i][1] * v[i][2], v[i][3]);
    CHECK(t == v[i][4], "tbs of mcs %d, %d prb: %d, %d awaited", v[i][0],
          v[i][1], t, v[i][4]);
    }
  CHECK((nr_nprb_of_bw(20, 1) == 51) && (nr_nprb_of_bw(50, 1) == 133) &&
        (nr_nprb_of_bw(25, 0) == 133) && (!nr_nprb_of_bw(30, 0)) &&
        (!nr_nprb_of_bw(5, 1)) && (nr_nprb_of_bw(10, 1) == 24), "prbs of "
        "TS 38.101-1");
  CHECK((nr_rbg_size(24) == 2) && (nr_rbg_size(51) == 4) &&
        (nr_rbg_size(133) == 8), "rbg sizes");
  CHECK((nr_nb_cce(51, 1) == 8) && (nr_nb_cce(24, 1) == 4), "cces");
  CHECK((nr_band_arfcn(7) == 531000) &&
        (fabs(nr_arfcn_mhz(531000) - 2655.0) < 0.001), "nr-arfcn of n7");
  for (i = 0; i <= 15; i++)
    {
    mcs = nr_mcs_select(i, 51, 51 * 132, 0, &t);
    CHECK(mcs >= last, "mcs of cqi %d: %d after %d", i, mcs, last);
    last = mcs;
    }
  CHECK(last == 27, "mcs of cqi 15 %d", last);
  CHECK((nr_cqi_of_sinr(-10) == 0) && (nr_cqi_of_sinr(35) == 15), "cqi");
  n = nr_bsr_ce(b, d, &lc);
  nr_bsr_read(lc, d, n, r);
  CHECK((lc == LC_LBSR) && (n == 3) && (d[0] == 0x0a) && (r[0] == 0) &&
        (r[1] >= 5000) && (r[3] >= 70) && (r[3] < 80), "a long bsr");
  b[1] = 0;
  n = nr_bsr_ce(b, d, &lc);
  nr_bsr_read(lc, d, n, r);
  CHECK((lc == LC_SBSR) && (n == 1) && ((d[0] >> 5) == 3) && (r[3] >= 70),
        "a short bsr");
  g = nr_grant_of(51, 20, 3, 4);
  CHECK((!nr_grant_dec(51, g, &s0, &l0, &m0)) && (s0 == 20) && (l0 == 3) &&
        (m0 == 4), "the grant of a msg3");
  gr[0] = g;
  gr[1] = nr_grant_of(51, 40, 3, 4);
  n = nr_rar_put(pdu, 2, rp, ta, gr, tc);
  CHECK((n == 16) && nr_rar_get(pdu, n, 33, &g, &tcr) && (g == gr[1]) &&
        (tcr == 0x4602) && (!nr_rar_get(pdu, n, 8, &g, &tcr)),
        "a random access response of two preambles");
}

static void ts_nr_rlc(void)
{
  int got, lost, i, inorder = 1;
  rlc_run(rlc_am, 0.0, 0, 300, &got, &lost);
  CHECK((got == 300) && (!g_bad), "am clean: %d of 300, %d bad", got, g_bad);
  rlc_run(rlc_am, 0.2, 1, 500, &got, &lost);
  for (i = 0; i < got; i++)
    if (g_got[i] != i)
      inorder = 0;
  CHECK((got == 500) && inorder && (!g_bad), "am lossy and reordered: %d of "
        "500, in order %d, %d bad", got, inorder, g_bad);
  rlc_run(rlc_um, 0.0, 0, 300, &got, &lost);
  CHECK((got == 300) && got_in_order() && (!g_bad) && (!lost),
        "um clean: %d of 300, %d bad, %d lost", got, g_bad, lost);
  rlc_run(rlc_um, 0.0, 1, 300, &got, &lost);
  CHECK((got == 300) && (!g_bad) && (!lost), "um reordered, each up when "
        "whole: %d of 300, %d bad, %d lost", got, g_bad, lost);
  rlc_run(rlc_um, 0.2, 1, 500, &got, &lost);
  CHECK((got < 500) && (got > 150) && (!g_bad) && (got + lost <= 500),
        "um lossy and reordered: %d of 500, %d counted lost, %d bad", got,
        lost, g_bad);
}

static void nr_start(int nb_gnb, int nb_dn, int nb_ue)
{
  g_rat = &g_rat_nr;
  sys_start(nb_gnb, nb_dn, nb_ue);
}

static void ts_nr_register(void)
{
  int u, rtt, ok;
  nr_start(1, 1, 3);
  run(3000);
  CHECK(registered() == 3, "3 ues registered, their session up: %d",
        registered());
  for (u = 1, ok = 1; u <= 3; u++)
    if ((g_lte.ue[u].sess != 2) || (g_lte.emm[u].sess != 2) ||
        (g_lte.ue[u].ip != pool_ip(1, u)))
      ok = 0;
  CHECK(ok, "the sessions and their addresses");
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK((rtt > 0) && (rtt < 60), "ping of the server: %d ms", rtt);
  rtt = ping(2, g_lte.ue[3].ip, 56, 500);
  CHECK((rtt > 0) && (rtt < 60), "ping of ue3 by ue2: %d ms", rtt);
  rtt = ping(1, srv_ip(1), 1400, 500);
  CHECK((rtt > 0) && (rtt < 60), "ping of 1400 bytes: %d ms", rtt);
  udp_down(1, 3000, 1400, 3);
  run(500);
  CHECK(g_udp_rx[1] > 2900, "udp down: %lu of 3000", g_udp_rx[1]);
  sys_stop();
}

static void ts_nr_cut(void)
{
  cut_while_registering(nr_start, "gnb1 band=n78", "ng_ms");
}

/* the null scheme and profile b register too; a ue of the supi of the
   subscription of another refused, the udm finding the other; the home
   network in the suci, a ue of 00101 served by a network of 20893 */
static void ts_nr_suci(void)
{
  nr_start(1, 1, 3);
  SET("ue1 suci=null");
  SET("ue2 suci=b");
  SET("ue3 supi=001010000000001");
  run(3000);
  CHECK((g_lte.ue[1].sess == 2) && (g_lte.ue[2].sess == 2) &&
        (g_lte.ue[3].emm != emm_reg), "null and b up, a stranger out: %d %d "
        "%d", g_lte.ue[1].sess, g_lte.ue[2].sess, g_lte.ue[3].emm);
  CHECK(kerr_taken("its suci is not of the supi of its subscription") >= 1,
        "the refusal of the stranger said");
  CHECK(refused("ue1 suci=c") &&
        refused("ue1 imsi=001010000000001") &&
        refused("gnb1 earfcn=3350"),
        "keys of the lte refused");
  CHECK(!refused("mcc=208 mnc=93") &&
        !refused("ue2 power=off"), "%s", g_why);
  run(500);
  SET("ue2 power=on");
  run(2000);
  CHECK(g_lte.ue[2].sess == 2, "ue2 of 00101 up on a network of 20893: %d",
        g_lte.ue[2].sess);
  sys_stop();
}

static void ts_nr_idle(void)
{
  uint64_t before;
  int rtt;
  nr_start(1, 1, 1);
  SET("inactivity=300");
  run(2500);
  CHECK(registered() == 1, "registered");
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK(rtt > 0, "ping %d", rtt);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "idle after its inactivity: %d",
        g_lte.ue[1].rrc);
  rtt = ping(1, srv_ip(1), 56, 1000);
  CHECK((rtt > 0) && (rtt < 300), "a ping from idle, service request: %d ms",
        rtt);
  run(1000);
  udp_down(1, 0, 100, 1);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_idle, "idle before the paging");
  before = g_udp_rx[1];
  udp_only(1, 5, 100);
  run(3000);
  CHECK((g_udp_rx[1] - before == 5) && (g_lte.emm[1].paged >= 1),
        "5 packets after the paging: %lu, paged %lu", (g_udp_rx[1] - before),
        g_lte.emm[1].paged);
  CHECK(!refused("ng_ms=300") &&
        !refused("ue1 power=off"), "%s", g_why);
  run(1600);
  CHECK((g_lte.ue[1].rrc == rrc_off) && (g_lte.emm[1].state == emm_dereg),
        "ue1 off, its deregistration over a hop of 300 ms");
  sys_stop();
}

/* the latency of a slot: 15 kHz then 30 kHz, a ping of each */
static int nr_ping_avg(int scs)
{
  int i, rtt, sum = 0, n = 0;
  nr_start(1, 1, 1);
  snprintf(g_why, sizeof(g_why), "scs=%d", scs);
  SET(g_why);
  run(2500);
  CHECK(registered() == 1, "registered at %d kHz", scs);
  for (i = 0; i < 20; i++)
    {
    rtt = ping(1, srv_ip(1), 56, 500);
    if (rtt > 0)
      {
      sum += rtt;
      n += 1;
      }
    run(7);
    }
  sys_stop();
  return n ? sum / n : -1;
}

static void ts_nr_scs(void)
{
  int r15 = nr_ping_avg(15), r30 = nr_ping_avg(30);
  CHECK((r15 > 0) && (r30 > 0) && (r30 < r15), "the ping at 30 kHz shorter "
        "than at 15: %d %d ms", r30, r15);
  nr_start(1, 1, 1);
  run(2500);
  SET("gnb1 bw=50");
  CHECK(refused("gnb1 bw=40 band=n28") &&
        refused("gnb1 band=n28 bw=40") &&
        (g_lte.enb[1].band == 7) && (g_lte.enb[1].bw10 == 500),
        "a width wider than n28 refused, in either order, nothing taken");
  CHECK(!refused("gnb1 bw=20 band=n28") &&
        (g_lte.enb[1].band == 28) && (g_lte.enb[1].bw10 == 200) &&
        !refused("gnb1 band=n7 bw=50"), "%s",
        g_why);
  CHECK(refused("scs=15"), "50 MHz refused at "
        "15 kHz");
  CHECK(!refused("gnb1 bw=20") &&
        !refused("scs=15"), "%s", g_why);
  run(3000);
  CHECK((registered() == 1) && (g_lte.enb[1].nprb == 106) &&
        (ping(1, srv_ip(1), 56, 500) > 0), "back up at 15 kHz on 106 prbs");
  sys_stop();
}

/* a dn of slice 2 and its second flow beside one of slice 1, a ue
   asking a slice no dn serves refused at its registration */
static void ts_nr_slices(void)
{
  nr_start(1, 2, 3);
  CHECK(!refused("dn2 dnn=urllc sst=2 sd=000001") &&
        !refused("dn2 qos=1:udp:10000-20000"),
        "%s", g_why);
  SET("ue2 dn=2 sst=2");
  SET("ue3 sst=3");
  run(3000);
  CHECK((g_lte.ue[1].sess == 2) && (g_lte.ue[1].ip == pool_ip(1, 1)) &&
        (g_lte.ue[2].sess == 2) && (g_lte.ue[2].ip == pool_ip(2, 2)) &&
        (g_lte.emm[2].sst == 2), "slices 1 and 2 up, ue2 in dn2");
  CHECK((g_lte.ue[2].tft.qci == 1) && (!g_lte.ue[1].tft.qci),
        "the flow of 5qi 1 of dn2 to ue2 alone: %d %d", g_lte.ue[2].tft.qci,
        g_lte.ue[1].tft.qci);
  CHECK(g_lte.ue[3].emm != emm_reg, "a slice of no dn refused");
  CHECK(kerr_taken("no data network of the slice it asks") >= 1, "said");
  CHECK(ping(2, srv_ip(2), 56, 500) > 0, "ping of the server of dn2");
  sys_stop();
}

/* a registration and a ping under nea1, nea2 and nea3 */
static void ts_nr_cipher(void)
{
  g_rat = &g_rat_nr;
  cipher_each("nea");
}

/* the second flow of a session, 5qi 1 on a drb of rlc um, its packets
   both ways; ciphered by nea2 */
static void ts_nr_qos(void)
{
  uint64_t before;
  nr_start(1, 1, 1);
  SET("dn1 qos=1:udp:10000-20000");
  SET("cipher=nea2");
  run(2500);
  CHECK(registered() == 1, "registered");
  before = g_lte.ue[1].b_rx;
  voice_nat(1, 10, 160);
  run(300);
  CHECK(ded_up(1) && (g_lte.ue[1].b_rx - before == 10) &&
        (g_lte.ue[1].b_tx >= 10), "voice of ue1 on its second flow both "
        "ways: %lu down, %lu up", (g_lte.ue[1].b_rx - before),
        g_lte.ue[1].b_tx);
  CHECK(ping(1, srv_ip(1), 56, 500) > 0, "a ping on the default flow");
  sys_stop();
}

static void ts_nr_handover(void)
{
  int i, lost = 0;
  nr_start(2, 1, 1);
  ue_at_m(1, 150, 0);
  run(2500);
  CHECK((registered() == 1) && (g_lte.ue[1].cell == 1), "on gnb1");
  SET("ue1 speed=200 heading=0");
  for (i = 0; i < 12; i++)
    {
    if (ping(1, srv_ip(1), 56, 500) < 0)
      lost += 1;
    run(500);
    }
  CHECK((g_lte.ue[1].cell == 2) && (g_lte.ue[1].ho >= 1) && (lost <= 1),
        "on gnb2 by a handover over xn: cell %d, %lu, %d lost",
        g_lte.ue[1].cell, g_lte.ue[1].ho, lost);
  sys_stop();
}

/* the capture of an nr: link type 149, the header 0x4e, its kinds, the
   gtp-u of a pdu session container, a ue of each suci; under nea0 a ping
   cut in rlc pieces, the voice of the second flow, a ping6, a paging; ue3
   then the handover under nea2 */
static void ts_nr_capture(void)
{
  const char *path = g_keep;
  char tmp[100];
  uint8_t *r;
  int kinds[8] = { 0 }, n, ext = 0, pdu = 0, slot = 0, um = 0;
  snprintf(tmp, sizeof(tmp), "/tmp/nr_selftest_sky_%d", (int) getpid());
  nr_start(2, 1, 3);
  SET("inactivity=600");
  SET("dn1 qos=1:udp:10000-20000 ipv6=on");
  SET("gnb2 bw=10");
  SET("ue2 suci=null");
  SET("ue3 suci=b power=off");
  ue_at_m(1, 150, 0);
  sky_file(path ? path : tmp);
  capture_play();
  SET("cipher=nea2");
  SET("ue3 power=on");
  run(1500);
  CHECK(registered() == 3, "ue3 registered under nea2: %d", registered());
  CHECK(ping(3, srv_ip(1), 56, 500) > 0, "a ping of ue3 under nea2");
  capture_drive();
  recs_open(path ? path : tmp, 149);
  for (n = 0; (r = recs_next()) != NULL; n++)
    {
    g_rec_bad |= (r[0] != 0x4e);
    kinds[r[2]] += 1;
    ext += (r[2] == sk_gtpu) && (r[32] == 0x34) && (r[32 + 11] == 0x85);
    pdu += (r[2] == sk_s1) && (r[13] == s1_pdu_setup);
    slot += (r[18] >= 10) && (((r[3] >> 4) & 7) == 1);
    um += ((r[2] == sk_dl) || (r[2] == sk_ul)) && (r[19] & 0x40);
    }
  if (!path)
    unlink(tmp);
  capture_kinds(n, kinds);
  CHECK(ext && pdu && slot && um, "containers %d pdu setups %d slots past 9 "
        "%d um %d", ext, pdu, slot, um);
  sys_stop();
}

/* tdd on n78: the keys, a pattern kept in fdd, then DDDSU, DDDDDDDSUU and
   DSUUU, the downlink in the D and S slots only, the pusch and the prach
   in the U, the pucch in S and U; the ping longer with the period, the
   uplink with the U */
static void ts_nr_tdd(void)
{
  static const char *line[3] = { "gnb1 tdd=DDDSU", "gnb1 tdd=DDDDDDDSUU",
                                 "gnb1 tdd=DSUUU" };
  int rtt[3];
  uint64_t up[3], down[3];
  nr_start(1, 1, 1);
  CHECK(!refused("gnb1 band=n78") &&
        !strcmp(g_lte.enb[1].tdd, "DDDSU") && (g_lte.enb[1].tdd_n == 5) &&
        (g_lte.enb[1].earfcn == 636666) &&
        (fabs(nr_arfcn_mhz(636666) - 3549.99) < 0.001),
        "n78 of DDDSU by default, at 3549.99 MHz: %s", g_why);
  CHECK(!refused("gnb1 band=n7") &&
        (!g_lte.enb[1].tdd_n) &&
        !refused("gnb1 tdd=DSUUU") &&
        (!g_lte.enb[1].tdd_n) &&
        !refused("gnb1 band=n78") &&
        (g_lte.enb[1].tdd_n == 5) && !strcmp(g_lte.enb[1].tdd, "DSUUU"),
        "a pattern set in fdd, kept for n78");
  CHECK(refused("gnb1 tdd=off") &&
        refused("gnb1 band=n78 bw=5") &&
        refused("gnb1 tdd=DDSUD") &&
        refused("gnb1 tdd=DDDSUU") &&
        refused("gnb1 tdd=DSUUUUUUUUUUUUUUUUUU") &&
        !strcmp(g_lte.enb[1].tdd, "DSUUU") && (g_lte.enb[1].bw10 == 200),
        "off, n78 at 5 MHz, a pattern of no shape, of 3 ms, of 18 U refused");
  CHECK(!refused("gnb1 band=n7") &&
        !refused("gnb1 tdd=DDDDDDDSUU band=n78") &&
        !strcmp(g_lte.enb[1].tdd, "DDDDDDDSUU") &&
        (g_lte.enb[1].tdd_n == 10), "%s", g_why);
  CHECK(!refused("gnb1 tdd=DDDDDDDDDDDDDDDDDSUU") &&
        refused("scs=15") &&
        !refused("gnb1 band=n7") &&
        !refused("scs=15") &&
        refused("gnb1 band=n78") &&
        !refused("gnb1 band=n78 tdd=DDDSU") &&
        !refused("scs=30"),
        "a pattern of 20 slots, 10 ms at 30 kHz: no 15 kHz on n78, no n78 "
        "at 15 kHz but with a pattern of its own");
  tdd_measure(line, 3, 23, rtt, up, down);
  CHECK((rtt[0] > 0) && (rtt[1] > rtt[0]) && (rtt[2] > 0),
        "the ping longer with the period: %d ms on DDDSU, %d on DDDDDDDSUU",
        rtt[0], rtt[1]);
  CHECK((up[2] > 2 * up[0]) && (down[2] < 2 * down[0] / 3) &&
        (4 * up[1] > 3 * up[0]) && (4 * up[1] < 5 * up[0]) &&
        (4 * down[1] > 3 * down[0]) && (4 * down[1] < 5 * down[0]),
        "the rates with the slots: up %lu %lu %lu, down %lu %lu %lu "
        "bytes on DDDSU, DDDDDDDSUU, DSUUU", up[0], up[1], up[2], down[0],
        down[1], down[2]);
  ul_first_ok(1, 10.0);
  sys_stop();
}

/* the capture of a test: <g_keep>.<what> for sub_webshark_nr.py, else in
   /tmp and removed once read */
static int sky_named(char *tmp, int len, const char *what)
{
  const char *path = g_keep;
  if (path)
    snprintf(tmp, len, "%.80s.%s", path, what);
  else
    snprintf(tmp, len, "/tmp/lte_selftest_%s_%d", what, (int) getpid());
  sky_file(tmp);
  return path != NULL;
}

/* the mean of the first ping of 5 rounds from rest, ng_ms=20: idle with
   inactivity=300, or inactive with inactive=300 */
static int first_ping(const char *line)
{
  int i, rtt, sum = 0, n = 0;
  nr_start(1, 1, 1);
  SET(line);
  SET("ng_ms=20");
  run(3000);
  CHECK(registered() == 1, "registered with %s", line);
  for (i = 0; i < 5; i++)
    {
    run(1000);
    rtt = ping(1, srv_ip(1), 56, 1500);
    if (rtt > 0)
      {
      sum += rtt;
      n += 1;
      }
    }
  sys_stop();
  return n ? sum / n : -1;
}

/* RRC_INACTIVE: suspended after inactive=, the cell holding its context;
   a ping from there a resume, no core crossed, shorter than from idle;
   a packet of the server held at the cell, the paging of the ran, a
   resume, no paging of the core; camped on gnb2, a packet of the guest:
   idle there and a service request, its context of gnb1 released; then
   the ran pages it unanswered at gnb1, the core takes over */
static void ts_nr_inactive(void)
{
  char out[20000], tmp[100];
  uint64_t before, paged;
  int rtt, idle_ms, inact_ms, keep;
  idle_ms = first_ping("inactivity=300");
  inact_ms = first_ping("inactive=300");
  printf("    inactive: a first ping from inactive %d ms, from idle %d ms\n",
         inact_ms, idle_ms);
  CHECK((inact_ms > 0) && (idle_ms > 0) && (inact_ms + 30 < idle_ms),
        "a resume shorter than a service request by its 2 crossings of "
        "20 ms: %d against %d ms", inact_ms, idle_ms);
  nr_start(2, 1, 1);
  g_lte.ue[1].mv.x = 100;
  SET("inactive=300");
  run(3000);
  CHECK(registered() == 1, "registered");
  CHECK(ping(1, srv_ip(1), 56, 500) > 0, "a first ping");
  keep = sky_named(tmp, sizeof(tmp), "inactive");
  udp_down(1, 0, 100, 1);
  run(1000);
  CHECK((g_lte.ue[1].rrc == rrc_inactive) && g_lte.enb[1].ctx[1] &&
        (g_lte.enb[1].ctx[1]->state == cx_inactive) &&
        (g_lte.ue[1].irnti == g_lte.enb[1].ctx[1]->irnti),
        "inactive at the ue and the cell: rrc %d", g_lte.ue[1].rrc);
  rtt = ping(1, srv_ip(1), 56, 500);
  CHECK((rtt > 0) && (g_lte.ue[1].rrc == rrc_conn), "a ping resumes it: "
        "%d ms", rtt);
  for (rtt = 0; (rtt < 1000) && (g_lte.ue[1].rrc == rrc_conn); rtt++)
    run(1);
  CHECK(g_lte.enb[1].ctx[1] && (g_lte.enb[1].ctx[1]->state == cx_conn),
        "its release in, served 50 ms still at the cell");
  rtt = ping(1, srv_ip(1), 56, 500);
  ev_show(out, sizeof(out));
  CHECK((rtt > 0) && (!strstr(out, " service ue1 ")), "a ping at once behind "
        "its release: a resume, no service request: %d ms", rtt);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_inactive, "inactive again");
  before = g_udp_rx[1];
  paged = g_lte.emm[1].paged;
  udp_only(1, 5, 100);
  run(2000);
  ev_show(out, sizeof(out));
  CHECK((g_udp_rx[1] - before == 5) && (g_lte.emm[1].paged == paged) &&
        strstr(out, " ran_paging ue1 ") && strstr(out, " resume ue1 "),
        "5 packets after the paging of the ran, none of the core: %lu, "
        "paged %lu", (g_udp_rx[1] - before), (g_lte.emm[1].paged - paged));
  sky_off();
  if (!keep)
    unlink(tmp);
  run(1000);
  CHECK(g_lte.ue[1].rrc == rrc_inactive, "inactive before the move");
  g_lte.ue[1].mv.x = 480;
  run(1500);
  CHECK((g_lte.ue[1].cell == 2) && (!g_lte.enb[1].ctx[1]) &&
        g_lte.enb[2].ctx[1], "camped on gnb2, its rna update: a setup, a "
        "service request, gnb1 released: cell %d rrc %d", g_lte.ue[1].cell,
        g_lte.ue[1].rrc);
  rtt = ping(1, srv_ip(1), 56, 1500);
  CHECK(rtt > 0, "a ping from gnb2: %d ms", rtt);
  run(1000);
  CHECK((g_lte.ue[1].rrc == rrc_inactive) && (g_lte.ue[1].anchor == 2),
        "inactive at gnb2");
  SET("gnb2 bw=10");
  run(100);
  before = g_udp_rx[1];
  udp_only(1, 5, 100);
  run(4000);
  CHECK(g_udp_rx[1] - before == 5, "5 packets for an inactive ue of a gnb "
        "set off and on: %lu", (g_udp_rx[1] - before));
  run(1000);
  SET("ue1 loss=100");
  run(500);
  before = g_udp_rx[1];
  paged = g_lte.emm[1].paged;
  udp_only(1, 3, 100);
  run(3000);
  udp_only(1, 3, 100);
  run(500);
  SET("ue1 loss=0");
  run(6000);
  CHECK((g_lte.emm[1].paged > paged) && (g_udp_rx[1] - before == 3) &&
        (g_lte.emm[1].page_lost >= 3), "out of reach, the paging of the ran "
        "unanswered, its 3 packets lost, the core paging the next 3: "
        "paged %lu, %lu packets, page_lost %lu", (g_lte.emm[1].paged - paged),
        (g_udp_rx[1] - before), g_lte.emm[1].page_lost);
  sys_stop();
}

/* fr2: the bytes ue1 got of 1 s of udp down at mbps */
static uint64_t fr_down(int mbps)
{
  uint64_t b = g_lte.ue[1].rx_bytes;
  int per = mbps / 11;
  udp_down(1, per * 1000, 1400, per);
  run(300);
  warn_taken("an rlc queue is full");
  return g_lte.ue[1].rx_bytes - b;
}

/* FR2: n258 refused at 30 kHz; scs=120 takes the gnb to n258, 100 MHz,
   66 prbs, 64 beams, DDDSU of 0.625 ms, the ping shorter; at 200 MHz its
   rate past three times the 50 MHz of n78 at 30 kHz; scs=60 refused at
   200 MHz, taken at 100, 132 prbs; scs=30 back to its band of FR1 and its
   one beam */
static void ts_nr_fr2(void)
{
  uint64_t fr1, fr2;
  int rtt1, rtt2;
  nr_start(1, 1, 1);
  g_lte.ue[1].mv.x = 100;
  SET("pathloss=umi");
  tdd_on("gnb1 band=n78 bw=50");
  rtt1 = tdd_ping();
  fr1 = fr_down(400);
  CHECK(refused("gnb1 band=n258") &&
        strstr(g_why, "scs=120"), "n258 refused at 30 kHz: %s", g_why);
  tdd_on("scs=120");
  CHECK((g_lte.enb[1].band == 258) && (g_lte.enb[1].bw10 == 1000) &&
        (g_lte.enb[1].nprb == 66) && (g_lte.enb[1].earfcn == 2043749) &&
        (g_lte.enb[1].tdd_n == 5) && (g_lte.enb[1].beams == 64) &&
        (fabs(nr_arfcn_mhz(2043749) - 25875.0) < 0.001), "gnb1 on n258: "
        "band %d bw %d prb %d arfcn %d tdd %d", g_lte.enb[1].band,
        g_lte.enb[1].bw10 / 10, g_lte.enb[1].nprb, g_lte.enb[1].earfcn,
        g_lte.enb[1].tdd_n);
  rtt2 = tdd_ping();
  CHECK((rtt2 > 0) && (rtt2 < rtt1), "the ping at 120 kHz %d ms, %d at 30",
        rtt2, rtt1);
  tdd_on("gnb1 bw=200");
  fr2 = fr_down(1200);
  printf("    fr2: ping %d ms against %d, %lu bytes a second down against "
         "%lu\n", rtt2, rtt1, fr2, fr1);
  CHECK((g_lte.enb[1].nprb == 132) && (fr2 > 3 * fr1), "200 MHz at 120 "
        "kHz: %d prbs, %lu bytes against %lu", g_lte.enb[1].nprb, fr2, fr1);
  CHECK(refused("scs=60") &&
        refused("gnb1 bw=400") &&
        refused("gnb1 band=n78"),
        "scs=60 at 200 MHz, 400 MHz, a band of FR1 in FR2 refused");
  CHECK(!refused("gnb1 bw=100") &&
        !refused("scs=60") &&
        (g_lte.enb[1].nprb == 132), "%s", g_why);
  tdd_on("scs=30");
  CHECK((g_lte.enb[1].band == 78) && (g_lte.enb[1].bw10 == 500) &&
        (g_lte.enb[1].beams == 1) && (ping(1, srv_ip(1), 56, 500) > 0),
        "back on n78 50 MHz of one beam: band %d bw %d beams %d",
        g_lte.enb[1].band, g_lte.enb[1].bw10 / 10, g_lte.enb[1].beams);
  sys_stop();
}

/* the records of ue1 in a capture: its downlink of beam b + 1, its
   beam reports */
static void beam_records(const char *tmp, int keep, int *dl_beam,
                         int *reports)
{
  uint8_t *r;
  *dl_beam = *reports = 0;
  recs_open(tmp, 149);
  while ((r = recs_next()) != NULL)
    {
    *dl_beam += (r[2] == sk_dl) && (r[5] == 1) && r[24];
    *reports += (r[2] == sk_pucch) && (r[5] == 1) && (r[13] & 4);
    }
  if (!keep)
    unlink(tmp);
}

/* the ssb beams: 8 refused on n7, taken on n78; ue1 at the centre of beam
   0 of 8 all round, its rsrp 9 dB up, its sinr up against a loaded
   neighbour; driven north, its beam 0 then 1, a report, no ping lost;
   its downlink captured with its beam */
static void ts_nr_beams(void)
{
  char tmp[100];
  double r1, s1, r8, s8, lo, hi;
  int i, lost = 0, dlb, rep, keep;
  nr_start(2, 1, 1);
  ue_at_m(1, 300.0 * cos(22.5 * M_PI / 180.0), 300.0 * sin(22.5 * M_PI / 180.0));
  CHECK(refused("gnb1 beams=8"),
        "8 beams refused on n7");
  tdd_on("gnb1 band=n78");
  SET("gnb2 band=n78 load=100");
  run(500);
  r1 = rsrp_of(1, 1);
  s1 = dl_sinr(1, 1, 0);
  /* the interference of gnb2 the same through all slots of its tdd */
  for (i = 0, lo = hi = s1; i < 40; i++)
    {
    run(1);
    lo = fmin(lo, dl_sinr(1, 1, 0));
    hi = fmax(hi, dl_sinr(1, 1, 0));
    }
  CHECK(hi - lo < 1.0, "the sinr of ue1 from %.1f to %.1f dB across the "
        "slots, gnb2 at load=100 all along", lo, hi);
  tdd_on("gnb1 beams=8");
  run(500);
  r8 = rsrp_of(1, 1);
  s8 = dl_sinr(1, 1, 0);
  printf("    beams: rsrp %.1f against %.1f, sinr %.1f against %.1f, beam "
         "%d\n", r8, r1, s8, s1, g_lte.ue[1].beam);
  CHECK((fabs(r8 - r1 - 9.03) < 0.1) && (s8 > s1 + 5.0) &&
        (g_lte.ue[1].beam == 0), "beam 0 of 8: rsrp %.2f dB up, sinr %.2f "
        "up, beam %d", r8 - r1, s8 - s1, g_lte.ue[1].beam);
  keep = sky_named(tmp, sizeof(tmp), "beams");
  SET("ue1 speed=100 heading=90");
  for (i = 0; i < 25; i++)
    {
    if (ping(1, srv_ip(1), 56, 500) < 0)
      lost += 1;
    run(300);
    }
  sky_off();
  beam_records(tmp, keep, &dlb, &rep);
  CHECK((g_lte.ue[1].beam != 0) && (g_lte.ue[1].bsw >= 1) && (!lost) &&
        (dlb > 0) && (rep >= 1), "driven north: beam %d, %lu switches, %d "
        "lost, %d records of its beam, %d reports", g_lte.ue[1].beam,
        g_lte.ue[1].bsw, lost, dlb, rep);
  lte_show(g_why, sizeof(g_why));
  sys_stop();
}

static void nr_checks(void)
{
  rnd_seed(7);
  RUN(ts_nr_vectors);
  RUN(ts_nr_tables);
  RUN(ts_nr_rlc);
  RUN(ts_parts);
  RUN(ts_unwrap);
  RUN(ts_pdcp);
  RUN(ts_mac);
  RUN(ts_nr_register);
  RUN(ts_resync);
  RUN(ts_frags);
  RUN(ts_nr_cut);
  RUN(ts_nr_suci);
  RUN(ts_nr_idle);
  RUN(ts_nr_scs);
  RUN(ts_nr_slices);
  RUN(ts_nr_qos);
  RUN(ts_nr_handover);
  RUN(ts_nr_capture);
  RUN(ts_nr_cipher);
  RUN(ts_nr_tdd);
  RUN(ts_nr_fr2);
  RUN(ts_nr_beams);
  RUN(ts_nr_inactive);
  RUN(ts_show_max);
  RUN(ts_many);
}

int main(int argc, char **argv)
{
  int nr = (argc > 1) && (!strcmp(argv[1], "nr"));
  g_keep = argv[1 + nr];
  if (nr)
    g_rat = g_rat_item = &g_rat_nr;
  selftest_start();
  if (nr)
    nr_checks();
  else
    lte_checks();
  return selftest_end();
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The nr item: its defaults, its keys, its show and its events, the
   pdu session container of its gtp-u; the table of the functions it runs
   its own way, the others those of the lte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

/* gnb k: band n7 of fdd, 20 MHz, 51 prbs at 30 kHz; dn k of slice 1; ue k
   of profile a and slice 1 */
static void nr_defaults(void)
{
  int k;
  g_lte.mu = 1;
  for (k = 1; k <= g_lte.nb_enb; k++)
    {
    g_lte.enb[k].band = 7;
    snprintf(g_lte.enb[k].tdd, sizeof(g_lte.enb[k].tdd), "DDDSU");
    g_lte.enb[k].tdd_n = 0;
    g_lte.enb[k].earfcn = nr_band_arfcn(7);
    g_lte.enb[k].bw10 = 200;
    g_lte.enb[k].nprb = nr_nprb_of_bw(20, g_lte.mu);
    g_lte.enb[k].beams = 1;
    }
  for (k = 1; k <= g_lte.nb_pdn; k++)
    {
    g_lte.pdn[k].sst = 1;
    g_lte.pdn[k].sd = -1;
    }
  for (k = 1; k <= g_lte.nb_ue; k++)
    {
    g_lte.ue[k].suci = 1;
    g_lte.ue[k].sst = 1;
    }
}

static const char *nr_ev_word(int k)
{
  static const char *w[] = { "?", "register", "deregister", "connected",
                             "idle", "paging", "service", "handover", "rlf",
                             "reject", "auth_fail", "ra_fail", "session",
                             "inactive", "resume", "ran_paging" };
  return word_of(w, ev_ran_paging + 1, (k > 0) ? k : -1,
                 "an event of a kind not known, shown as ?");
}

/* TS 29.281 5.2 and TS 38.415: the extension header of a pdu session
   container, its pdu type, dl 0 ul 1, its qfi */
static int nr_gtpu_hdr(uint8_t *b, int up, int qfi, uint32_t teid, int len)
{
  b[0] = 0x34;
  b[1] = 0xff;
  put16(b + 2, len + 8);
  put32(b + 4, teid);
  put16(b + 8, 0);
  b[10] = 0;
  b[11] = 0x85;
  b[12] = 1;
  b[13] = (uint8_t) ((up ? 1 : 0) << 4);
  b[14] = (uint8_t) (qfi & 0x3f);
  b[15] = 0;
  return 16;
}

/* into FR2 a gnb of n258 at 100 MHz and 64 beams, its band of FR1 kept */
static void fr2_in(t_enb *e)
{
  e->back_band = e->band;
  e->back_bw10 = e->bw10;
  e->back_beams = e->beams;
  e->band = 258;
  e->bw10 = 1000;
  e->beams = 64;
}

static void fr2_out(t_enb *e)
{
  e->band = e->back_band ? e->back_band : 78;
  e->bw10 = e->back_bw10 ? e->back_bw10 : 200;
  e->beams = e->back_beams ? e->back_beams : 1;
}

/* a new numerology: crossing between FR1 and FR2 moves every gnb, a width
   or a pattern the spacing has not taken to 20 or 100 MHz and DDDSU
   (within FR1 or FR2 they were refused); the cells again on its slots,
   the clock of the same ms, the ues through a radio link failure */
static void scs_set(int mu)
{
  int c, u, fr2 = (mu >= 2), was = (g_lte.mu >= 2);
  t_enb *e;
  g_lte.tti = (g_lte.tti >> g_lte.mu) << mu;
  g_lte.mu = mu;
  for (c = 1; c <= g_lte.nb_enb; c++)
    {
    e = &(g_lte.enb[c]);
    if (fr2 != was)
      {
      if (fr2)
        fr2_in(e);
      else
        fr2_out(e);
      if (!nr_nprb_of_bw(e->bw10 / 10, mu))
        e->bw10 = fr2 ? 1000 : 200;
      if (nr_tdd_bad(e->tdd, mu))
        snprintf(e->tdd, sizeof(e->tdd), "DDDSU");
      if (!nr_band_beams_ok(e->band, e->beams))
        e->beams = nr_band_lmax(e->band);
      }
    e->earfcn = nr_band_arfcn(e->band);
    e->tdd_n = nr_band_tdd(e->band) ? (int) strlen(e->tdd) : 0;
    e->nprb = nr_nprb_of_bw(e->bw10 / 10, mu);
    if (e->power)
      enb_restart(c);
    }
  for (u = 1; u <= g_lte.nb_ue; u++)
    ue_mac_reset(u);
}

static const char *nr_scs(t_val *a)
{
  int c, mu = (int) a->d;
  /* within FR1 or FR2 a width or a pattern the spacing has not is refused;
     across, every gnb moves */
  for (c = 1; (c <= g_lte.nb_enb) && ((mu >= 2) == (g_lte.mu >= 2)); c++)
    {
    if (!nr_nprb_of_bw(g_lte.enb[c].bw10 / 10, mu))
      return "a spacing of no width of a gnb: at 15 kHz 5 to 25 MHz, at 30 "
             "kHz 10 to 50, at 60 kHz 50 or 100, at 120 kHz 50 to 200";
    if (g_lte.enb[c].tdd_n && nr_tdd_bad(g_lte.enb[c].tdd, mu))
      return "a spacing at which the tdd of a gnb has no period of TS "
             "38.213, 0.5, 0.625, 1, 1.25, 2, 2.5, 4, 5 or 10 ms";
    }
  if (a->apply && (mu != g_lte.mu))
    scs_set(mu);
  return NULL;
}

static const char *nr_s1_ms(t_val *a)
{
  return key_unknown(if_lte, 0, a->t->name, ", ng_ms its delay");
}

static const char *gnb_again(t_enb *e, int c)
{
  if (e->power)
    enb_restart(c);
  return NULL;
}

static const char *gnb_band(t_val *a)
{
  t_enb *e = &(g_lte.enb[a->i]);
  int b, n;
  if ((sscanf(a->v, "n%d%n", &b, &n) != 1) || a->v[n] || (!nr_band_arfcn(b)))
    return a->t->want;
  if (nr_band_fr2(b) && g_lte.nb_gnb)
    return "a band of FR1: an en-gnb of an lte is at 15 kHz";
  if (nr_band_fr2(b) != (g_lte.mu >= 2))
    return nr_band_fr2(b) ? "FR2 at 60 or 120 kHz: scs=120 of the nr takes "
           "every gnb to n258" : "a band of FR1 while the nr is in FR2: "
           "scs=30 of the nr takes every gnb back";
  if (!nr_band_bw_ok(b, cnf_peer("bw") ? atoi(cnf_peer("bw")) :
                     e->bw10 / 10))
    return "a band without the width of the gnb: n28 30 MHz at most, n78 10 "
           "at least, n258 50 at least";
  if (nr_band_tdd(b) && (!cnf_peer("tdd")) && nr_tdd_bad(e->tdd, g_lte.mu))
    return "a band of tdd and the pattern of the gnb of no period at this "
           "spacing: a tdd= of its own on the same line";
  if (!a->apply)
    return NULL;
  e->band = b;
  e->earfcn = nr_band_arfcn(b);
  e->tdd_n = nr_band_tdd(b) ? (int) strlen(e->tdd) : 0;
  if (!nr_band_beams_ok(b, e->beams))
    e->beams = nr_band_lmax(b);
  return gnb_again(e, a->i);
}

/* beams= and bw=, within the band of the line or of the gnb */
static const char *gnb_num(t_val *a)
{
  t_enb *e = &(g_lte.enb[a->i]);
  int b = e->band, v = (int) a->d, bw = !strcmp(a->t->name, "bw");
  if (cnf_peer("band"))
    sscanf(cnf_peer("band"), "n%d", &b);
  if (bw ? ((!nr_nprb_of_bw(v, g_lte.mu)) || (!nr_band_bw_ok(b, v))) :
           (!nr_band_beams_ok(b, v)))
    return a->t->want;
  if ((!a->apply) || ((!bw) && (v == e->beams)))
    return NULL;
  if (bw)
    {
    e->bw10 = v * 10;
    e->nprb = nr_nprb_of_bw(v, g_lte.mu);
    }
  else
    e->beams = v;
  return gnb_again(e, a->i);
}

/* the pattern of the gnb whenever its band is of tdd, kept in fdd */
static const char *gnb_tdd(t_val *a)
{
  t_enb *e = &(g_lte.enb[a->i]);
  if ((strlen(a->v) >= sizeof(e->tdd)) || nr_tdd_bad(a->v, g_lte.mu))
    return a->t->want;
  if ((!a->apply) || (!strcmp(a->v, e->tdd)))
    return NULL;
  strcpy(e->tdd, a->v);
  if (!e->tdd_n)
    return NULL;
  e->tdd_n = (int) strlen(a->v);
  return gnb_again(e, a->i);
}

static const char *dn_sd(t_val *a)
{
  unsigned int sd;
  int n = 0, none = !strcmp(a->v, "none");
  if ((!none) && ((strlen(a->v) != 6) ||
                  (sscanf(a->v, "%6x%n", &sd, &n) != 1) || a->v[n]))
    return a->t->want;
  if (a->apply)
    g_lte.pdn[a->i].sd = none ? -1 : (int) sd;
  return NULL;
}

#define AT(s, f) (int) offsetof(s, f)
static const t_key g_nr_item_keys[] = {
  { "scs", kt_word, 0, 0, -1, "15 or 30 kHz of FR1, 60 or 120 of FR2, n258",
    "15 30 60 120", nr_scs },
  { "inactive", kt_int, 0, 3600000, AT(t_lte, inactive), "ms 0..3600000 of no "
    "packet before RRC_INACTIVE, 0 never" },
  { "ng_ms", kt_num, 0, 1000, AT(t_lte, s1_ms), "ms 0..1000" },
  { "cipher", kt_word, 0, 0, AT(t_lte, eea), "nea0, nea1 of SNOW 3G, nea2 of "
    "AES or nea3 of ZUC", "nea0 nea1 nea2 nea3" },
  { "s1_ms", kt_own, 0, 0, -1, NULL, NULL, nr_s1_ms },
  { NULL } };

static const t_key g_nr_cell_keys[] = {
  { "band", kt_own, 0, 0, -1, "n1, n3, n7 or n28 of fdd, n78 of tdd, n258 of "
    "FR2", NULL, gnb_band },
  { "beams", kt_int, 1, 64, -1, "1, 4 below 3 GHz, 8 on n78, up to 64 on "
    "n258, a power of 2, the ssb beams of TS 38.213 4.1", NULL, gnb_num },
  { "tdd", kt_own, 0, 0, -1, "D slots, one S or none, U slots, at most 10 U, "
    "a period of 0.5, 0.625, 1, 1.25, 2, 2.5, 4, 5 or 10 ms at its spacing, "
    "DDDSU or DDDDDDDSUU; the band makes the duplex, n78 and n258 of tdd",
    NULL, gnb_tdd },
  { "bw", kt_int, 5, 200, -1, "MHz of TS 38.101-1 and -2 within its band: at "
    "15 kHz 5 to 25, at 30 kHz 10 to 50, n28 30 at most, n78 10 at least; at "
    "60 kHz 50 or 100, at 120 kHz 50, 100 or 200", NULL, gnb_num },
  { "coreset", kt_int, 1, 3, AT(t_enb, cfi_fix), "auto, 1, 2 or 3 symbols",
    "auto" },
  { NULL } };

static const t_key g_nr_net_keys[] = {
  { "dnn", kt_own, 0, 0, -1, "1 to 31 letters, digits, dots and dashes", NULL,
    pdn_apn },
  { "sst", kt_int, 1, 255, AT(t_pdn, sst), "1 to 255: 1 eMBB, 2 URLLC, 3 "
    "MIoT, 4 V2X" },
  { "sd", kt_own, 0, 0, -1, "none, or 6 hex digits", NULL, dn_sd },
  { "qos", kt_own, 0, 0, -1, "off, or <5qi 1-9>:<udp|tcp|any>:<port>-<port>",
    NULL, pdn_tft },
  { NULL } };

static const t_key g_nr_ue_keys[] = {
  { "suci", kt_word, 0, 0, AT(t_ue, suci), "null, a or b", "null a b" },
  { "sst", kt_int, 1, 255, AT(t_ue, sst), "1 to 255" },
  { "dn", kt_own, 0, 0, -1, NULL, NULL, ue_net },
  { "supi", kt_own, 0, 0, -1, "15 digits", NULL, ue_imsi },
  { NULL } };

const t_rat g_rat_nr = {
  .name = "nr", .cell = "gnb", .net = "dn", .ue_net = "dn", .ue_id = "supi",
  .linktype = 149, .magic = 0x4E, .nas_hdr = 7, .s_pucch = 1,
  .cqi_eff = g_nr_cqi_eff, .cqi_of_sinr = nr_cqi_of_sinr,
  .mcs_select = nr_mcs_select, .tb_bits = nr_tb_bits, .nre_dl = nr_nre_dl,
  .nre_ul = nr_nre_ul, .ul_nprb_ok = nr_ul_nprb_ok,
  .rbg_size = nr_rbg_size, .nb_cce = nr_nb_cce, .arfcn_mhz = nr_arfcn_mhz,
  .mac_pdu_build = nr_mac_pdu_build, .mac_pdu_parse = nr_mac_pdu_parse,
  .bsr_ce = nr_bsr_ce, .bsr_read = nr_bsr_read, .sib_put = nr_sib_put,
  .sky_hdr = nr_sky_hdr, .rar_put = nr_rar_put, .rar_get = nr_rar_get,
  .grant_of = nr_grant_of, .grant_dec = nr_grant_dec,
  .rlc_pending = nr_rlc_pending, .rlc_build = nr_rlc_build,
  .rlc_rx = nr_rlc_rx, .rlc_timers = nr_rlc_timers, .sn_mask = 4095, .pdcp_hdr = 2,
  .drb_bearer = 0,
  .key_alg = nr_key_alg, .kenb_of = nr_kgnb_of, .kenb_star = nr_kgnb_star,
  .nas_attach_req = nr_nas_reg_req, .nas_service_req = nr_nas_service_req,
  .nas_detach_req = nr_nas_dereg_req, .nas_ue_rx = nr_nas_ue_rx,
  .core_initial = amf_initial, .core_ul_nas = amf_ul_nas,
  .core_ctx_setup_resp = amf_ctx_setup_resp,
  .gtpu_hdr = nr_gtpu_hdr, .defaults = nr_defaults,
  .keys = { g_nr_item_keys, g_nr_cell_keys, g_nr_net_keys, g_nr_ue_keys },
  .ev_word = nr_ev_word };

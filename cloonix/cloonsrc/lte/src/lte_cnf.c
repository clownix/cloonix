/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The keys of an lte: [enb<k>|pdn<k>|ue<k>] key=value ..., a file after
   the first line for path=; the line checked whole, then applied. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <ctype.h>
#include <arpa/inet.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

#define KW 32
/* the words of the line under its check, for the keys bound to another, the
   file after it, its time; a refusal of no key=value: before it */
static char g_toks[KW][MAX_PATH_LEN];
static int g_nt;
static char *g_text;
static uint64_t g_now;
static char g_raw[MAX_PATH_LEN];

static int cnf_num(char *v, double lo, double hi, double *out)
{
  char *e = NULL;
  double d;
  if (!v[0])
    return -1;
  d = strtod(v, &e);
  if ((!e) || *e || isnan(d) || (d < lo) || (d > hi))
    return -1;
  *out = d;
  return 0;
}

/* the value of key k in the line under its check, NULL when not in it */
char *cnf_peer(const char *k)
{
  int i, n = strlen(k);
  for (i = 0; i < g_nt; i++)
    if ((!strncmp(g_toks[i], k, n)) && (g_toks[i][n] == '='))
      return g_toks[i] + n + 1;
  return NULL;
}

const char *key_unknown(int kind, int idx, const char *k, const char *more)
{
  char w[24];
  if (kind == if_lte)
    snprintf(w, sizeof(w), "the %s", g_rat->name);
  else if (kind == if_enb)
    cell_name(idx, w, sizeof(w));
  else
    snprintf(w, sizeof(w), "%s%d", (kind == if_pdn) ? g_rat->net : "ue", idx);
  snprintf(g_raw, sizeof(g_raw), "%s: no such key of %s%s", k, w, more);
  return g_raw;
}

/* n digits */
static const char *digits(t_val *a)
{
  int n = (int) a->t->lo;
  if (((int) strlen(a->v) != n) || ((int) strspn(a->v, "0123456789") != n))
    return a->t->want;
  if (a->apply)
    *(int *) a->at = atoi(a->v);
  return NULL;
}

static const char *lte_seed(t_val *a)
{
  if (a->apply)
    {
    g_lte.seed = (uint32_t) a->d;
    rnd_seed(g_lte.seed);
    }
  return NULL;
}

static const char *lte_ttt(t_val *a)
{
  static const int ok[] = { 0, 40, 64, 80, 100, 128, 160, 256, 320, 480, 512,
                            640, 1024, 1280, 2560, 5120 };
  unsigned int i;
  for (i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
    if (ok[i] == (int) a->d)
      return NULL;
  return a->t->want;
}

/* endc= and b1= of an lte with en-gnbs */
static const char *lte_endc(t_val *a)
{
  int on = !strcmp(a->v, "on");
  double d;
  if (!g_lte.nb_gnb)
    return key_unknown(if_lte, 0, a->t->name, "");
  if (!strcmp(a->t->name, "b1"))
    {
    if (cnf_num(a->v, -140, -44, &d))
      return a->t->want;
    if (a->apply && (!cnf_peer("endc")))
      endc_set(g_lte.endc, d);
    }
  else if ((!on) && strcmp(a->v, "off"))
    return a->t->want;
  else if (a->apply)
    endc_set(on, cnf_peer("b1") ? atof(cnf_peer("b1")) : g_lte.b1);
  return NULL;
}

static const char *enb_on(t_val *a)
{
  if (a->apply)
    enb_power(a->i, (int) a->d);
  return NULL;
}

/* the settings a cell starts again for */
static const char *enb_set(t_val *a)
{
  t_enb *e = &(g_lte.enb[a->i]);
  int v = (int) a->d, bw = (int) lround(a->d * 10), again = 1;
  char k = a->t->name[0];
  if (((k == 'b') && (!nprb_of_bw(bw))) ||
      ((k == 'e') && (earfcn_mhz(v) <= 0)))
    return a->t->want;
  if (!a->apply)
    return NULL;
  if (k == 'b')
    {
    e->bw10 = bw;
    e->nprb = nprb_of_bw(bw);
    }
  else if (k == 'e')
    {
    e->earfcn = v;
    enb_tdd_set(e);
    }
  else if (!strcmp(a->t->name, "tm"))
    e->tm = v;
  else if (v == e->tdd_cfg)
    again = 0;
  else
    {
    /* the configuration of the cell whenever its band is of tdd, kept in
       fdd */
    e->tdd_cfg = v;
    enb_tdd_set(e);
    again = (e->tdd_n != 0);
    }
  if (again && e->power)
    enb_restart(a->i);
  return NULL;
}

const char *pdn_apn(t_val *a)
{
  char *v = a->v;
  int i, n = strlen(v);
  if ((n < 1) || (n > 31) || (v[0] == '.') || (v[n - 1] == '.'))
    return a->t->want;
  for (i = 0; i < n; i++)
    if ((!isalnum((unsigned char) v[i])) && (v[i] != '.') && (v[i] != '-'))
      return a->t->want;
  if (a->apply)
    strcpy(g_lte.pdn[a->i].apn, v);
  return NULL;
}

const char *pdn_tft(t_val *a)
{
  t_tft f;
  if (tft_parse(a->v, &f))
    return a->t->want;
  if (a->apply)
    g_lte.pdn[a->i].bearer = f;
  return NULL;
}

/* its lan, or the pool of its ues: what it knew of both forgotten */
static const char *pdn_ip(t_val *a)
{
  t_pdn *p = &(g_lte.pdn[a->i]);
  uint32_t ip;
  int l;
  if (ip_parse(a->v, &ip, &l))
    return a->t->want;
  if (!a->apply)
    return NULL;
  if (a->t->name[0] == 'i')
    {
    p->ip = ip;
    p->plen = l;
    }
  else
    {
    p->pool = ip & (0xffffffffu << (32 - l));
    p->pool_len = l;
    }
  memset(p->arp, 0, sizeof(p->arp));
  memset(p->nt, 0, sizeof(p->nt));
  pq_flush(&(p->pend));
  return NULL;
}

/* an address, 0 for its word of none */
static const char *key_addr(t_val *a)
{
  const char *none = a->t->words;
  uint32_t ip = 0;
  if (((!none) || strcmp(a->v, none)) && ip_parse(a->v, &ip, NULL))
    return a->t->want;
  if (a->apply)
    *(uint32_t *) a->at = ip;
  return NULL;
}

static const char *pdn_gw6(t_val *a)
{
  uint8_t a6[16];
  memset(a6, 0, 16);
  if (strcmp(a->v, "none") && (inet_pton(AF_INET6, a->v, a6) != 1))
    return a->t->want;
  if (a->apply)
    memcpy(a->at, a6, 16);
  return NULL;
}

static const char *pdn_v6(t_val *a)
{
  if (a->apply)
    ip6_pdn_flush(&(g_lte.pdn[a->i]));
  return NULL;
}

static const char *pdn_nat(t_val *a)
{
  t_pdn *p = &(g_lte.pdn[a->i]);
  if (a->apply)
    memset(p->nt, 0, sizeof(p->nt));
  return NULL;
}

static const char *ue_on(t_val *a)
{
  if (a->apply)
    ue_power(a->i, (int) a->d);
  return NULL;
}

/* where its move took it, the new one from there */
static const char *ue_move(t_val *a)
{
  if (a->apply)
    move_rebase(&(g_lte.ue[a->i].mv), g_now);
  return NULL;
}

static const char *ue_height(t_val *a)
{
  t_move *m = &(g_lte.ue[a->i].mv);
  int alt = (a->t->name[0] == 'a');
  if (a->apply)
    move_alt_set(m, g_now, alt ? a->d : move_alt(m, g_now),
                 alt ? m->climb : a->d);
  return NULL;
}

static const char *ue_path(t_val *a)
{
  t_path *p;
  if (!strcmp(a->v, "off"))
    return ue_move(a);
  if (!g_text)
    return "its file did not come";
  p = path_parse(g_text, g_raw, sizeof(g_raw));
  if (!p)
    return g_raw;
  if (a->apply)
    move_path(&(g_lte.ue[a->i].mv), p, a->v, g_now);
  else
    path_free(p);
  return NULL;
}

static const char *ue_fading(t_val *a)
{
  if (a->apply)
    ue_fad_init(&(g_lte.ue[a->i]), (int) a->d);
  return NULL;
}

static const char *ue_rlf(t_val *a)
{
  t_ue *ue = &(g_lte.ue[a->i]);
  int on = 0, off = 0, i;
  if (strcmp(a->v, "off") &&
      ((sscanf(a->v, "%d:%d%n", &on, &off, &i) != 2) || a->v[i] ||
       (on < 1) || (off < 1) || (on > 3600000) || (off > 3600000)))
    return a->t->want;
  if (a->apply)
    {
    ue->rlf_on = on;
    ue->rlf_off = off;
    ue->rlf_t0 = g_now;
    }
  return NULL;
}

const char *ue_net(t_val *a)
{
  static char w[40];
  double d;
  snprintf(w, sizeof(w), "a %s 1..%d", g_rat->net, g_lte.nb_pdn);
  if (cnf_num(a->v, 1, g_lte.nb_pdn, &d) || (d != floor(d)))
    return w;
  if (a->apply)
    g_lte.ue[a->i].apn = (int) d;
  return NULL;
}

const char *ue_imsi(t_val *a)
{
  if ((strlen(a->v) != 15) || (strspn(a->v, "0123456789") != 15))
    return a->t->want;
  if (a->apply)
    strcpy(g_lte.ue[a->i].imsi, a->v);
  return NULL;
}

/* k, opc, usim_k */
static const char *ue_key(t_val *a)
{
  int i, usim = (a->t->name[0] == 'u');
  int same = usim && (!strcmp(a->v, "same"));
  uint8_t key[16];
  if ((!same) && ((strlen(a->v) != 32) ||
                  (strspn(a->v, "0123456789abcdefABCDEF") != 32)))
    return a->t->want;
  for (i = 0; (i < 16) && (!same); i++)
    sscanf(a->v + 2 * i, "%2hhx", &(key[i]));
  if (a->apply && usim)
    g_lte.ue[a->i].usim_k_set = !same;
  if (a->apply && (!same))
    memcpy(a->at, key, 16);
  return NULL;
}

#define TXT(x) TXT_OF(x)
#define TXT_OF(x) #x
#define AT(s, f) (int) offsetof(s, f)

/* the keys an lte and an nr have both */
static const t_key g_item_keys[] = {
  { "sched", kt_word, 0, 0, AT(t_lte, sched), "pf or rr", "pf rr" },
  { "pf", kt_num, 0, 2, AT(t_lte, pf), "a number 0..2" },
  { "seed", kt_int, 0, 4294967295.0, -1, "a whole number 0..4294967295",
    NULL, lte_seed },
  { "pathloss", kt_word, 0, 0, AT(t_lte, pathloss), "urban, rural or free of "
    "TR 36.942, uma, rma or umi of TR 38.901", "urban rural free uma rma umi" },
  { "shadow", kt_num, 0, 20, AT(t_lte, shadow), "a number of dB 0..20" },
  { "inactivity", kt_int, 0, 3600000, AT(t_lte, inactivity),
    "a whole number of ms 0..3600000, 0 never" },
  { "ho", kt_word, 0, 0, AT(t_lte, ho), "on or off", "off on" },
  { "a3", kt_num, -15, 15, AT(t_lte, a3), "a number of dB -15..15" },
  { "hyst", kt_num, 0, 15, AT(t_lte, hyst), "a number of dB 0..15" },
  { "ttt", kt_int, 0, 5120, AT(t_lte, ttt), "ms of TS 36.331: 0 40 64 80 100 "
    "128 160 256 320 480 512 640 1024 1280 2560 5120", NULL, lte_ttt },
  { "mcc", kt_own, 3, 0, AT(t_lte, mcc), "3 digits", NULL, digits },
  { "mnc", kt_own, 2, 0, AT(t_lte, mnc), "2 digits", NULL, digits },
  { "tac", kt_int, 0, 65535, AT(t_lte, tac), "a whole number 0..65535" },
  { NULL } };

static const t_key g_cell_keys[] = {
  { "power", kt_word, 0, 0, -1, "on or off", "off on", enb_on },
  { "x", kt_num, -100000, 100000, AT(t_enb, x),
    "a number of m -100000..100000" },
  { "y", kt_num, -100000, 100000, AT(t_enb, y),
    "a number of m -100000..100000" },
  { "tx", kt_num, 0, 60, AT(t_enb, tx_dbm), "a number of dBm 0..60" },
  { "gain", kt_num, 0, 30, AT(t_enb, gain), "a number of dBi 0..30" },
  { "az", kt_num, 0, 359.99, AT(t_enb, az),
    "off, or degrees 0..359, 0 toward x", "off" },
  { "tilt", kt_num, 0, 30, AT(t_enb, tilt), "off, or degrees 0..30 down",
    "off" },
  { "load", kt_int, 0, 100, AT(t_enb, load), "a whole number of % 0..100" },
  { NULL } };

static const t_key g_net_keys[] = {
  { "ip", kt_own, 0, 0, -1, "an address/length", NULL, pdn_ip },
  { "pool", kt_own, 0, 0, -1, "an address/length", NULL, pdn_ip },
  { "gw", kt_own, 0, 0, AT(t_pdn, gw), "an address or none", "none",
    key_addr },
  { "dns", kt_own, 0, 0, AT(t_pdn, dns), "an address", NULL, key_addr },
  { "ipv6", kt_word, 0, 0, AT(t_pdn, v6), "on or off", "off on", pdn_v6 },
  { "gw6", kt_own, 0, 0, AT(t_pdn, gw6), "an ipv6 address or none", NULL,
    pdn_gw6 },
  { "nat", kt_word, 0, 0, AT(t_pdn, nat), "on or off", "off on", pdn_nat },
  { NULL } };

static const t_key g_ue_keys[] = {
  { "power", kt_word, 0, 0, -1, "on or off", "off on", ue_on },
  { "x", kt_num, -100000, 100000, AT(t_ue, mv.x),
    "a number of m -100000..100000", NULL, ue_move },
  { "y", kt_num, -100000, 100000, AT(t_ue, mv.y),
    "a number of m -100000..100000", NULL, ue_move },
  { "speed", kt_num, 0, 500, AT(t_ue, mv.speed), "a number of km/h 0..500",
    NULL, ue_move },
  { "heading", kt_num, 0, 360, AT(t_ue, mv.heading),
    "a number of degrees 0..360", NULL, ue_move },
  { "alt", kt_num, 0, MAP_MAX_ALT, -1, "a number of m 0.." TXT(MAP_MAX_ALT)
    " above the ground", NULL, ue_height },
  { "climb", kt_num, -MAP_MAX_CLIMB, MAP_MAX_CLIMB, -1, "a number of m/s -"
    TXT(MAP_MAX_CLIMB) ".." TXT(MAP_MAX_CLIMB) ", up or down", NULL,
    ue_height },
  { "path", kt_own, 0, 0, -1, NULL, NULL, ue_path },
  { "loss", kt_num, 0, 100, AT(t_ue, loss), "a number of % 0..100" },
  { "indoor", kt_word, 0, 0, AT(t_ue, indoor),
    "off, or low or high, the walls of TR 38.901 7.4.3", "off low high" },
  { "fading", kt_word, 0, 0, AT(t_ue, fading), "off, epa5, eva70 or etu300",
    "off epa5 eva70 etu300", ue_fading },
  { "rlf", kt_own, 0, 0, -1, "off or <on ms>:<off ms>, each 1..3600000", NULL,
    ue_rlf },
  { "ip", kt_own, 0, 0, AT(t_ue, ip_static), "dynamic or an address",
    "dynamic", key_addr },
  { "k", kt_own, 0, 0, AT(t_ue, k), "32 hex digits", NULL, ue_key },
  { "opc", kt_own, 0, 0, AT(t_ue, opc), "32 hex digits", NULL, ue_key },
  { "usim_k", kt_own, 0, 0, AT(t_ue, usim_k), "same or 32 hex digits", NULL,
    ue_key },
  { NULL } };

/* those of an lte alone */
const t_key g_lte_item_keys[] = {
  { "s1_ms", kt_num, 0, 1000, AT(t_lte, s1_ms), "a number of ms 0..1000" },
  { "cipher", kt_word, 0, 0, AT(t_lte, eea), "eea0, eea1 of SNOW 3G, eea2 of "
    "AES or eea3 of ZUC", "eea0 eea1 eea2 eea3" },
  { "endc", kt_own, 0, 0, -1, "on or off", NULL, lte_endc },
  { "b1", kt_own, 0, 0, -1, "dBm -140..-44, the rsrp of an en-gnb that event "
    "B1 reports", NULL, lte_endc },
  { NULL } };

const t_key g_lte_cell_keys[] = {
  { "bw", kt_num, 1.4, 20, -1, "1.4, 3, 5, 10, 15 or 20 MHz", NULL, enb_set },
  { "earfcn", kt_int, 0, 65535, -1, "a downlink earfcn of band 1, 3, 7, 8, 20 "
    "or 28 of fdd, 40 of tdd", NULL, enb_set },
  { "tdd", kt_int, 0, 6, -1, "a configuration 0 to 6 of TS 36.211; the earfcn "
    "makes the duplex, band 40 of tdd", NULL, enb_set },
  { "tm", kt_int, 1, 3, -1, "1, 2 or 3", NULL, enb_set },
  { "cfi", kt_int, 1, 3, AT(t_enb, cfi_fix), "auto, 1, 2 or 3", "auto" },
  { NULL } };

const t_key g_lte_net_keys[] = {
  { "apn", kt_own, 0, 0, -1, "1 to 31 letters, digits, dots and dashes", NULL,
    pdn_apn },
  { "bearer", kt_own, 0, 0, -1, "off, or <qci 1-9>:<udp|tcp|any>:<port>-"
    "<port>", NULL, pdn_tft },
  { NULL } };

const t_key g_lte_ue_keys[] = {
  { "apn", kt_own, 0, 0, -1, NULL, NULL, ue_net },
  { "imsi", kt_own, 0, 0, -1, "15 digits", NULL, ue_imsi },
  { NULL } };

/* the place of a word in words, -1 none */
static int word_at(const char *words, const char *v)
{
  int i, n, l = strlen(v);
  for (i = 0; *words; i++, words += n + strspn(words + n, " "))
    {
    n = strcspn(words, " ");
    if ((n == l) && (!strncmp(words, v, n)))
      return i;
    }
  return -1;
}

/* a value checked, or stored in its place: what is wrong, NULL nothing */
static const char *key_value(const t_key *t, int kind, int idx, char *v,
                             int apply)
{
  char *base = (kind == if_lte) ? (char *) &g_lte :
               (kind == if_enb) ? (char *) &(g_lte.enb[idx]) :
               (kind == if_pdn) ? (char *) &(g_lte.pdn[idx]) :
                                  (char *) &(g_lte.ue[idx]);
  t_val a = { t, idx, v, 0, base + t->at, apply };
  const char *bad;
  int wrong = 0;
  if (t->type == kt_word)
    {
    a.d = word_at(t->words, v);
    wrong = (a.d < 0);
    }
  else if ((t->type != kt_own) && t->words && (!strcmp(v, t->words)))
    a.d = (t->type == kt_num) ? -1 : 0;
  else if (t->type != kt_own)
    wrong = cnf_num(v, t->lo, t->hi, &(a.d)) ||
            ((t->type == kt_int) && (a.d != floor(a.d)));
  if (wrong)
    return t->want;
  if (t->fct && ((bad = t->fct(&a)) != NULL))
    return bad;
  if (apply && (t->at >= 0) && (t->type == kt_num))
    *(double *) a.at = a.d;
  else if (apply && (t->at >= 0) && (t->type != kt_own))
    *(int *) a.at = (int) a.d;
  return NULL;
}

/* the key k in the table of its rat, then in the one of both */
static int key_do(int kind, int idx, char *k, char *v, int apply, char *why,
                  int len)
{
  static const t_key *both[] = { g_item_keys, g_cell_keys, g_net_keys,
                                 g_ue_keys };
  const t_key *t = g_rat->keys[kind];
  const char *bad;
  while (t->name && strcmp(t->name, k))
    t++;
  if (!t->name)
    for (t = both[kind]; t->name && strcmp(t->name, k); t++);
  bad = t->name ? key_value(t, kind, idx, v, apply) :
                  key_unknown(kind, idx, k, "");
  if (bad == g_raw)
    snprintf(why, len, "%s", bad);
  else if (bad)
    snprintf(why, len, "%s=%s: %s", k, v, bad);
  return bad ? -1 : 0;
}

/* enb<k>, gnb<k> of an nr or of the en-gnbs of an lte, pdn<k> or dn<k>,
   ue<k>: the part and its index, cell nb_lte + k of en-gnb k */
static int iface_of(char *w, int *kind, int *idx, char *why, int len)
{
  int n = 0, k = 0, nb_lte = g_lte.nb_enb - g_lte.nb_gnb;
  int lc = strlen(g_rat->cell), ln = strlen(g_rat->net);
  if ((!strncmp(w, g_rat->cell, lc)) &&
      (sscanf(w + lc, "%d%n", &k, &n) == 1) && (!w[lc + n]) && (k >= 1) &&
      (k <= nb_lte))
    *kind = if_enb;
  else if (g_lte.nb_gnb && (!strncmp(w, "gnb", 3)) &&
           (sscanf(w + 3, "%d%n", &k, &n) == 1) && (!w[3 + n]) &&
           (k >= 1) && (k <= g_lte.nb_gnb))
    {
    *kind = if_enb;
    k += nb_lte;
    }
  else if ((!strncmp(w, g_rat->net, ln)) &&
           (sscanf(w + ln, "%d%n", &k, &n) == 1) && (!w[ln + n]) &&
           (k >= 1) && (k <= g_lte.nb_pdn))
    *kind = if_pdn;
  else if ((sscanf(w, "ue%d%n", &k, &n) == 1) && (!w[n]) && (k >= 1) &&
           (k <= g_lte.nb_ue))
    *kind = if_ue;
  else
    return ko(why, len, "%s: no such %s%s, %s or ue of the %s", w,
              g_rat->cell, g_lte.nb_gnb ? ", gnb" : "", g_rat->net,
              g_rat->name);
  *idx = k;
  return 0;
}

/* 0 taken, -1 refused with why */
int lte_cnf(char *line, char *why, int len, uint64_t now)
{
  char first[MAX_PATH_LEN], *w, *eq, *save;
  int kind = if_lte, idx = 0, i, apply, r, start = 0, files = 0;
  char *nl = strchr(line, '\n');
  g_nt = 0;
  g_text = nl ? nl + 1 : NULL;
  g_now = now;
  if (nl)
    {
    if (nl - line >= MAX_PATH_LEN)
      return ko(why, len, "a first line too long");
    memcpy(first, line, nl - line);
    first[nl - line] = 0;
    }
  else
    snprintf(first, sizeof(first), "%s", line);
  save = NULL;
  for (w = strtok_r(first, " ", &save); w; w = strtok_r(NULL, " ", &save))
    {
    if (g_nt == KW)
      return ko(why, len, "more than 32 words");
    snprintf(g_toks[g_nt++], MAX_PATH_LEN, "%s", w);
    }
  if (!g_nt)
    return ko(why, len, "no key");
  if (!strchr(g_toks[0], '='))
    {
    if (iface_of(g_toks[0], &kind, &idx, why, len))
      return -1;
    start = 1;
    }
  if (start == g_nt)
    return ko(why, len, "no key after %s", g_toks[0]);
  for (i = start; i < g_nt; i++)
    if (!strncmp(g_toks[i], "path=", 5) && strcmp(g_toks[i], "path=off"))
      files += 1;
  if ((files > 1) || (g_text && (files != 1)) || ((files == 1) && !g_text))
    return ko(why, len, "path= takes a file, one in a line");
  for (apply = 0; apply < 2; apply++)
    for (i = start; i < g_nt; i++)
      {
      eq = strchr(g_toks[i], '=');
      if ((!eq) || (eq == g_toks[i]) || (!eq[1]))
        return ko(why, len, "%s: not key=value", g_toks[i]);
      *eq = 0;
      if (kind == if_enb)
        rat_cell(idx);
      r = key_do(kind, idx, g_toks[i], eq + 1, apply, why, len);
      rat_item();
      *eq = '=';
      if (r)
        {
        if (apply)
          KERR("ERROR %s %s: a key checked then refused: %s", get_item_kind(),
               get_item_name(), why);
        return -1;
        }
      }
  return 0;
}

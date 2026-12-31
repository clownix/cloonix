/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cnf of a sat: [gw<k>|st<k>] key=value ..., or one key=<file> then its
   text on the next lines; all keys are checked before any is applied. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>

#include "io_clownix.h"
#include "sat.h"

enum { sc_glob = 1, sc_spot = 2, sc_term = 4, sc_node = 6 };
enum { ty_num = 1, ty_int, ty_word, ty_fade, ty_delay, ty_ids, ty_mincn, ty_pcp,
       ty_fifo, ty_acc, ty_grp, ty_vcm, ty_simu, ty_table, ty_aloha };

typedef struct t_key
{
  const char *name;
  int scope;
  int type;
  double lo;
  double hi;
  /* its place in the sat, the gateway or the terminal, -1 one set apart */
  int at;
  const char *words;
} t_key;

#define AT(s, f) (int) offsetof(s, f)

static const t_key g_keys[] = {
  {"topology", sc_glob, ty_word, 0, 0, AT(t_sat, mesh), "star mesh"},
  {"fwd_ms", sc_glob, ty_num, 1, 100, AT(t_sat, fwd_ms)},
  {"rtn_ms", sc_glob, ty_num, 5, 100, AT(t_sat, rtn_ms)},
  {"sync", sc_glob, ty_int, 100, 10000, AT(t_sat, sync_ms)},
  {"fwd_margin", sc_glob, ty_num, 0, 10, AT(t_sat, fwd_margin)},
  {"rtn_margin", sc_glob, ty_num, 0, 10, AT(t_sat, rtn_margin)},
  {"isl_delay", sc_glob, ty_delay, 0, 1000, -1},
  {"rle_crc", sc_glob, ty_word, 0, 0, AT(t_sat, rle_crc), "off on"},
  {"modcods", sc_glob, ty_table, 0, 0, -1},
  {"waveforms", sc_glob, ty_table, 1, 0, -1},
  {"up", sc_node, ty_num, -20, 60, -1},
  {"down", sc_node, ty_num, -20, 60, -1},
  {"fade_up", sc_node, ty_fade, 0, 60, -1},
  {"fade_down", sc_node, ty_fade, 0, 60, -1},
  {"delay", sc_node, ty_delay, 0, 1000, -1},
  {"min_cn", sc_node, ty_mincn, -10, 40, -1},
  {"pcp_map", sc_node, ty_pcp, 0, 0, -1, "nm ef sig af be"},
  {"default_pcp", sc_node, ty_int, 0, 7, -1},
  {"dscp", sc_node, ty_word, 0, 0, -1, "off on"},
  {"fifo", sc_node, ty_fifo, 1, 100000, -1},
  {"fwd_mode", sc_spot, ty_word, 0, 0, AT(t_spot, fwd_mode),
   "transparent bbframe ip"},
  {"rtn_mode", sc_spot, ty_word, 0, 0, AT(t_spot, rtn_mode),
   "transparent bbframe ip"},
  {"fwd_bw", sc_spot, ty_num, 1000, 500000, AT(t_spot, fwd_bw)},
  {"fwd_ro", sc_spot, ty_num, 0.05, 0.35, AT(t_spot, fwd_ro)},
  {"rtn_bw", sc_spot, ty_num, 100, 500000, AT(t_spot, rtn_bw)},
  {"rtn_ro", sc_spot, ty_num, 0.05, 0.35, AT(t_spot, rtn_ro)},
  {"burst", sc_spot, ty_word, 0, 0, -1, "536 1616"},
  {"fca", sc_spot, ty_int, 0, 1000000, AT(t_spot, fca)},
  {"fwd_mc", sc_spot, ty_ids, 1, SAT_NB_MC - 1, AT(t_spot, fwd_mc_ok)},
  {"rtn_wf", sc_spot, ty_ids, 3, SAT_NB_WF - 1, AT(t_spot, rtn_wf_ok)},
  {"vcm", sc_spot, ty_vcm, 1, 100, -1},
  {"fwd_groups", sc_spot, ty_grp, 0, 100, AT(t_spot, fwd_grp)},
  {"rtn_groups", sc_spot, ty_grp, 0, 100, AT(t_spot, rtn_grp)},
  {"dama_simu", sc_spot, ty_simu, 0, 0, -1},
  {"aloha_bw", sc_spot, ty_num, 0, 500000, AT(t_spot, aloha_bw)},
  {"aloha", sc_spot, ty_word, 0, 0, AT(t_spot, aloha_dsa), "crdsa dsa"},
  {"aloha_simu", sc_spot, ty_aloha, 0, 1000, -1},
  {"sa_frame", sc_spot, ty_int, 1, 10, AT(t_spot, sa_frame)},
  {"isl", sc_spot, ty_word, 0, 0, AT(t_spot, isl), "off on"},
  {"spot", sc_term, ty_int, 1, SAT_MAX_GW, -1},
  {"access", sc_term, ty_word, 0, 0, -1, "dama aloha scpc"},
  {"group", sc_term, ty_int, 1, SAT_NB_GRP, AT(t_st, group)},
  {"power", sc_term, ty_word, 0, 0, -1, "off on"},
  {"cra", sc_term, ty_int, 0, 1000000, AT(t_st, cra)},
  {"rbdc", sc_term, ty_int, 0, 1000000, AT(t_st, rbdc_max)},
  {"vbdc", sc_term, ty_int, 0, 1000000, AT(t_st, vbdc_max)},
  {"rbdc_inject", sc_term, ty_int, 0, 1000000, -1},
  {"fifo_access", sc_term, ty_acc, 0, 0, AT(t_st, fifo_acc),
   "rbdc vbdc cra aloha"},
  {"msl", sc_term, ty_int, 1, 1000, AT(t_st, msl)},
  {"scpc_bw", sc_term, ty_num, 100, 100000, AT(t_st, scpc_bw)},
  {"scpc_ms", sc_term, ty_int, 1, 100, AT(t_st, scpc_ms)},
  {"replicas", sc_term, ty_int, 1, 3, AT(t_st, replicas)},
  {"sa_max", sc_term, ty_int, 1, 64, AT(t_st, sa_max)},
  {"sa_timeout", sc_term, ty_int, 1, 100, AT(t_st, sa_timeout)},
  {"sa_retry", sc_term, ty_int, 0, 20, AT(t_st, sa_retry)},
  {"backoff", sc_term, ty_word, 0, 0, AT(t_st, boff), "beb eied mimd"},
  {"cw_max", sc_term, ty_int, 1, 1024, AT(t_st, cw_max)},
  {"cw_mult", sc_term, ty_int, 2, 16, AT(t_st, cw_mult)},
  {NULL},
};

#define MAX_KV 32
/* a day */
#define MAX_FADE_MS 86400000ULL

typedef struct t_kv
{
  const t_key *k;
  char val[MAX_SAT_VAL_LEN];
  double num;
  int word;
  int list[8];
  int nb;
  int vmc[SAT_NB_VCM];
  int vpct[SAT_NB_VCM];
  int vqos[SAT_NB_VCM];
  uint8_t ids[SAT_NB_MC];
  t_fade fade;
  t_ser *ser;
  char *text;
} t_kv;

static const t_key *key_find(char *name)
{
  int i;
  for (i = 0; g_keys[i].name; i++)
    if (!strcmp(g_keys[i].name, name))
      return &(g_keys[i]);
  return NULL;
}

/* the index of val among the words, -1 when none */
static int word_index(const char *words, char *val)
{
  char buf[200], *w, *save = NULL;
  int i = 0;
  snprintf(buf, sizeof(buf), "%s", words);
  for (w = strtok_r(buf, " ", &save); w; w = strtok_r(NULL, " ", &save), i++)
    if (!strcmp(w, val))
      return i;
  return -1;
}

static int num_of(char *val, double *d)
{
  char *end;
  *d = strtod(val, &end);
  return ((end != val) && (*end == 0) && isfinite(*d)) ? 0 : -1;
}

/* a,b,c: each a number lo..hi, or a word of words; nb of them */
static int list_of(char *val, int max, double lo, double hi,
                   const char *words, int *out, int *nb)
{
  char buf[MAX_SAT_VAL_LEN], *w, *save = NULL;
  double d;
  *nb = 0;
  snprintf(buf, sizeof(buf), "%s", val);
  for (w = strtok_r(buf, ",", &save); w; w = strtok_r(NULL, ",", &save))
    {
    if (*nb == max)
      return -1;
    if (words)
      out[*nb] = word_index(words, w);
    else if (num_of(w, &d) || (d < lo) || (d > hi) || (d != floor(d)))
      return -1;
    else
      out[*nb] = (int) d;
    if (out[*nb] < 0)
      return -1;
    *nb += 1;
    }
  return *nb ? 0 : -1;
}

static int parse_fade(t_kv *kv, char *text, uint64_t now, char *why, int len)
{
  char *v = kv->val, err[200];
  unsigned long long on, off, per;
  double db;
  int n = 0;
  memset(&(kv->fade), 0, sizeof(t_fade));
  kv->fade.t0 = now;
  if (text)
    {
    memset(err, 0, sizeof(err));
    kv->fade.ser = ser_parse(text, 0, 60, err, sizeof(err) - 1);
    if (!kv->fade.ser)
      return ko(why, len, "%s=%s: %s", kv->k->name, v, err);
    kv->fade.kind = fade_file;
    snprintf(kv->fade.file, sizeof(kv->fade.file), "%s", v);
    return 0;
    }
  if ((sscanf(v, "onoff:%llu:%llu:%lf%n", &on, &off, &db, &n) == 3) &&
      (!v[n]) && on && (on <= MAX_FADE_MS) && off && (off <= MAX_FADE_MS) &&
      (db >= 0) && (db <= 60))
    {
    kv->fade.kind = fade_onoff;
    kv->fade.on = on * 1000;
    kv->fade.off = off * 1000;
    kv->fade.db = db;
    return 0;
    }
  if ((sscanf(v, "tri:%llu:%lf%n", &per, &db, &n) == 2) && (!v[n]) && per &&
      (per <= MAX_FADE_MS) && (db >= 0) && (db <= 60))
    {
    kv->fade.kind = fade_tri;
    kv->fade.per = per * 1000;
    kv->fade.db = db;
    return 0;
    }
  if ((!num_of(v, &db)) && (db >= 0) && (db <= 60))
    {
    kv->fade.kind = db ? fade_const : fade_none;
    kv->fade.db = db;
    return 0;
    }
  snprintf(why, len, "%s=%s: a fade is <dB> 0..60, onoff:<on_ms>:<off_ms>:"
           "<dB>, tri:<period_ms>:<dB>, each 1..%llu ms, or a file of "
           "<seconds> <dB> lines", kv->k->name, v, MAX_FADE_MS);
  return -1;
}

/* <mc>:<percent>:<class>,... up to 4, off for none */
static int parse_vcm(t_kv *kv, char *why, int len)
{
  char buf[MAX_SAT_VAL_LEN], cls[8], *w, *save = NULL;
  int mc, pct, q, n, i, sum = 0;
  kv->nb = 0;
  if (!strcmp(kv->val, "off"))
    return 0;
  snprintf(buf, sizeof(buf), "%s", kv->val);
  for (w = strtok_r(buf, ",", &save); w; w = strtok_r(NULL, ",", &save))
    {
    n = 0;
    if ((kv->nb == SAT_NB_VCM) ||
        (sscanf(w, "%d:%d:%7[a-z]%n", &mc, &pct, cls, &n) != 3) || w[n] ||
        (mc < 1) || (mc >= SAT_NB_MC) || (pct < 1) || (pct > 100) ||
        ((q = word_index("nm ef sig af be", cls)) < 0))
      return ko(why, len, "vcm=%s: off, or up to %d <modcod 1..%d>:<percent "
                "of the carrier>:<nm|ef|sig|af|be>, comma separated",
                kv->val, SAT_NB_VCM, SAT_NB_MC - 1);
    for (i = 0; i < kv->nb; i++)
      if (kv->vqos[i] == q)
        return ko(why, len, "vcm=%s: the class %s twice", kv->val, cls);
    kv->vmc[kv->nb] = mc;
    kv->vpct[kv->nb] = pct;
    kv->vqos[kv->nb] = q;
    kv->nb += 1;
    sum += pct;
    }
  if (sum > 100)
    return ko(why, len, "vcm=%s: %d%% of the carrier, 100 at most", kv->val,
              sum);
  return 0;
}

static int parse_kv(t_kv *kv, char *text, uint64_t now, char *why, int len)
{
  const t_key *k = kv->k;
  char err[200], *dup;
  int i, sum, n = 0;
  memset(err, 0, sizeof(err));
  if (text && (k->type != ty_fade) && (k->type != ty_delay) &&
      (k->type != ty_simu) && (k->type != ty_table))
    return ko(why, len, "%s takes no file", k->name);
  switch (k->type)
    {
    case ty_fade:
      return parse_fade(kv, text, now, why, len);
    case ty_delay:
      if (!text)
        break;
      kv->ser = ser_parse(text, k->lo, k->hi, err, sizeof(err) - 1);
      if (!kv->ser)
        return ko(why, len, "%s=%s: %s", k->name, kv->val, err);
      return 0;
    case ty_simu:
      if (sim_check(kv->val, text, why, len))
        return -1;
      kv->text = text;
      return 0;
    case ty_table:
      if ((!text) && strcmp(kv->val, "default"))
        return ko(why, len, "%s=%s: a file of <id> <efficiency> <threshold> "
                  "lines, or default", k->name, kv->val);
      if (text)
        {
        dup = item_dup(text);
        n = table_parse(dup, (int) k->lo, 0, err, sizeof(err) - 1);
        free(dup);
        if (n)
          return ko(why, len, "%s=%s: %s", k->name, kv->val, err);
        }
      kv->text = text;
      return 0;
    case ty_word:
      kv->word = word_index(k->words, kv->val);
      if (kv->word < 0)
        return ko(why, len, "%s=%s: one of %s", k->name, kv->val, k->words);
      return 0;
    case ty_ids:
      if (ids_parse(kv->val, (int) k->lo, (int) k->hi, kv->ids))
        return ko(why, len, "%s=%s: ids %d..%d as %d-%d or %d,%d,%d-%d",
                  k->name, kv->val, (int) k->lo, (int) k->hi, (int) k->lo,
                  (int) k->lo + 9, (int) k->lo, (int) k->lo + 2,
                  (int) k->lo + 4, (int) k->lo + 6);
      return 0;
    case ty_mincn:
      if (!strcmp(kv->val, "acm"))
        {
        kv->word = 0;
        return 0;
        }
      kv->word = 1;
      break;
    case ty_pcp:
      if (list_of(kv->val, 8, 0, 0, k->words, kv->list, &(kv->nb)) ||
          (kv->nb != 8))
        return ko(why, len, "pcp_map=%s: 8 classes for pcp 0 to 7, each of "
                  "nm ef sig af be, as be,be,af,af,af,ef,sig,nm", kv->val);
      return 0;
    case ty_fifo:
      if (list_of(kv->val, 5, k->lo, k->hi, NULL, kv->list, &(kv->nb)) ||
          (kv->nb != 5))
        return ko(why, len, "fifo=%s: 5 sizes %g..%g in frames, for nm ef sig "
                  "af be", kv->val, k->lo, k->hi);
      return 0;
    case ty_acc:
      if (list_of(kv->val, 5, 0, 0, k->words, kv->list, &(kv->nb)) ||
          (kv->nb != 5))
        return ko(why, len, "fifo_access=%s: 5 of %s, for nm ef sig af be",
                  kv->val, k->words);
      return 0;
    case ty_grp:
      if (list_of(kv->val, SAT_NB_GRP, 0, 100, NULL, kv->list, &(kv->nb)))
        sum = -1;
      else
        for (sum = 0, i = 0; i < kv->nb; i++)
          sum += kv->list[i];
      if ((sum < 1) || (sum > 100))
        return ko(why, len, "%s=%s: the percents of groups 1 to %d, 100 at "
                  "most in all, as 60,40", k->name, kv->val, SAT_NB_GRP);
      while (kv->nb < SAT_NB_GRP)
        kv->list[kv->nb++] = 0;
      return 0;
    case ty_vcm:
      return parse_vcm(kv, why, len);
    case ty_aloha:
      kv->list[1] = 2;
      if (((sscanf(kv->val, "%d%n", &(kv->list[0]), &n) == 1) &&
           (!kv->val[n])) ||
          ((sscanf(kv->val, "%d:%d%n", &(kv->list[0]), &(kv->list[1]),
                   &n) == 2) && (!kv->val[n])))
        if ((kv->list[0] >= 0) && (kv->list[0] <= k->hi) &&
            (kv->list[1] >= 1) && (kv->list[1] <= 3))
          return 0;
      snprintf(why, len, "aloha_simu=%s: <packets 0..%g a frame>[:<replicas "
               "1..3>]", kv->val, k->hi);
      return -1;
    case ty_num:
    case ty_int:
      break;
    }
  if (num_of(kv->val, &(kv->num)) || (kv->num < k->lo) || (kv->num > k->hi) ||
      ((k->type == ty_int) && (kv->num != floor(kv->num))))
    return ko(why, len, "%s=%s: %sa %snumber %g..%g", k->name, kv->val,
              (k->type == ty_mincn) ? "acm or " : "",
              (k->type == ty_int) ? "whole " : "", k->lo, k->hi);
  return 0;
}

/* a value stored in its place of the sat, the gateway or the terminal; 0
   for a key set apart */
static int stored(t_kv *kv, void *base)
{
  char *p = (char *) base + kv->k->at;
  if (kv->k->at < 0)
    return 0;
  if (kv->k->type == ty_num)
    *(double *) p = kv->num;
  else if (kv->k->type == ty_int)
    *(int *) p = (int) kv->num;
  else if (kv->k->type == ty_word)
    *(int *) p = kv->word;
  else if (kv->k->type == ty_ids)
    memcpy(p, kv->ids, (int) kv->k->hi + 1);
  else
    memcpy(p, kv->list, kv->nb * sizeof(int));
  return 1;
}

static void node_set(t_node *n, t_qos *q, t_kv *kv, uint64_t now)
{
  const char *k = kv->k->name;
  t_fade *f;
  if (!strcmp(k, "up"))
    n->up = kv->num;
  else if (!strcmp(k, "down"))
    n->down = kv->num;
  else if (!strcmp(k, "delay"))
    {
    ser_free(n->dser);
    n->dser = NULL;
    memset(n->dfile, 0, sizeof(n->dfile));
    if (kv->ser)
      {
      n->dser = ser_copy(kv->ser);
      n->dt0 = now;
      snprintf(n->dfile, sizeof(n->dfile), "%s", kv->val);
      }
    else
      n->delay_ms = kv->num;
    }
  else if (!strcmp(k, "min_cn"))
    {
    n->min_cn_on = kv->word;
    n->min_cn = kv->num;
    }
  else if (!strcmp(k, "pcp_map"))
    memcpy(q->map, kv->list, sizeof(q->map));
  else if (!strcmp(k, "default_pcp"))
    q->dflt = (int) kv->num;
  else if (!strcmp(k, "dscp"))
    q->dscp = kv->word;
  else if (!strcmp(k, "fifo"))
    memcpy(q->size, kv->list, sizeof(q->size));
  else if (strcmp(k, "fade_up") && strcmp(k, "fade_down"))
    KERR("ERROR sat %s: %s is in the keys of a station, not set",
         get_item_name(), k);
  else
    {
    f = strcmp(k, "fade_up") ? &(n->fdown) : &(n->fup);
    ser_free(f->ser);
    *f = kv->fade;
    if (kv->fade.ser)
      f->ser = ser_copy(kv->fade.ser);
    }
}

static void vcm_set(t_spot *p, t_kv *kv)
{
  int v, q;
  for (v = 0; v < SAT_NB_VCM; v++)
    {
    for (q = 0; q < SAT_NB_QOS; q++)
      pq_flush(&(p->vcm[v].q[q]));
    fsch_free(&(p->vcm[v].fsch));
    p->vcm[v].c_bbf = 0;
    }
  p->nb_vcm = kv->nb;
  for (v = 0; v < kv->nb; v++)
    {
    p->vcm[v].mc = kv->vmc[v];
    p->vcm[v].pct = kv->vpct[v];
    p->vcm[v].qos = kv->vqos[v];
    }
}

static void spot_set(t_spot *p, t_kv *kv)
{
  const char *k = kv->k->name;
  if (stored(kv, p))
    return;
  if (!strcmp(k, "burst"))
    p->burst = kv->word ? 1616 : 536;
  else if (!strcmp(k, "vcm"))
    vcm_set(p, kv);
  else if (!strcmp(k, "dama_simu"))
    sim_set(p, kv->val, kv->text);
  else if (!strcmp(k, "aloha_simu"))
    {
    p->aloha_simu = kv->list[0];
    p->aloha_simu_rep = kv->list[1];
    }
  else
    KERR("ERROR sat %s: %s is in the keys of a gateway, not set",
         get_item_name(), k);
}

static void term_set(t_st *s, t_kv *kv)
{
  const char *k = kv->k->name;
  int *old = strcmp(k, "spot") ? &(s->access) : &(s->spot);
  int v = strcmp(k, "spot") ? kv->word : (int) kv->num;
  if (stored(kv, s))
    return;
  if ((!strcmp(k, "spot")) || (!strcmp(k, "access")))
    {
    if (*old != v)
      {
      *old = v;
      sat_reset_st(s);
      }
    }
  else if (!strcmp(k, "power"))
    sat_power(s, kv->word);
  else if (!strcmp(k, "rbdc_inject"))
    {
    /* a request held 100 superframes or to its next SAC, an event of the
       dama as a request of the terminal */
    s->rbdc_req = (int) kv->num;
    s->rbdc_expire = g_sat.spot[s->spot].sf + 100;
    ev_add(&(g_sat.spot[s->spot]), ev_cr, s->tal, (int) kv->num, 1, 0);
    }
  else
    KERR("ERROR sat %s: %s is in the keys of a terminal, not set",
         get_item_name(), k);
}

static void glob_set(t_kv *kv, uint64_t now)
{
  const char *k = kv->k->name;
  char err[200], *dup;
  if (stored(kv, &g_sat))
    return;
  if (!strcmp(k, "isl_delay"))
    {
    ser_free(g_sat.isl_ser);
    g_sat.isl_ser = NULL;
    memset(g_sat.isl_file, 0, sizeof(g_sat.isl_file));
    if (kv->ser)
      {
      g_sat.isl_ser = ser_copy(kv->ser);
      g_sat.isl_t0 = now;
      snprintf(g_sat.isl_file, sizeof(g_sat.isl_file), "%s", kv->val);
      }
    else
      g_sat.isl_ms = kv->num;
    }
  else if ((!strcmp(k, "modcods")) || (!strcmp(k, "waveforms")))
    {
    char *f = kv->k->lo ? g_sat.wf_file : g_sat.mc_file;
    memset(f, 0, sizeof(g_sat.mc_file));
    if (!kv->text)
      table_default((int) kv->k->lo);
    else
      {
      dup = item_dup(kv->text);
      if (table_parse(dup, (int) kv->k->lo, 1, err, sizeof(err)))
        KERR("ERROR sat %s: %s checked then refused: %s", get_item_name(), k,
             err);
      free(dup);
      snprintf(f, sizeof(g_sat.mc_file), "%s", kv->val);
      }
    }
  else
    KERR("ERROR sat %s: %s is in the keys of the sat, not set",
         get_item_name(), k);
}

/* the interface: gw<k> or st<k>, the scope it gives */
static int iface_of(char *w, int *gw, int *st)
{
  int k, n = 0;
  *gw = *st = 0;
  if ((sscanf(w, "gw%d%n", &k, &n) == 1) && (!w[n]) && (k >= 1) &&
      (k <= g_sat.nb_gw))
    *gw = k;
  else if ((sscanf(w, "st%d%n", &k, &n) == 1) && (!w[n]) && (k >= 1) &&
           (k <= g_sat.nb_st))
    *st = k;
  else
    return -1;
  return 0;
}

/* the keys that move a pdu in progress from a receiver to another: a pdu
   put back wrong after them is a loss, not a fault */
static int moves(const char *k)
{
  char w[MAX_NAME_LEN + 2];
  snprintf(w, sizeof(w), " %s ", k);
  return strstr(" topology rle_crc fwd_mode rtn_mode vcm isl aloha_bw burst "
                "fifo_access ", w) != NULL;
}

static void apply(t_kv *kv, int gw, int st, uint64_t now)
{
  int sc = kv->k->scope, i;
  if (moves(kv->k->name))
    sat_lost();
  if (sc == sc_glob)
    glob_set(kv, now);
  for (i = 1; i <= g_sat.nb_gw; i++)
    if ((sc & sc_spot) && ((gw == i) || ((!gw) && (!st))))
      {
      if (sc == sc_node)
        {
        node_set(&(g_sat.spot[i].rf), &(g_sat.spot[i].qos), kv, now);
        spot_groups(&(g_sat.spot[i]));
        }
      else
        spot_set(&(g_sat.spot[i]), kv);
      }
  for (i = 1; i <= g_sat.nb_st; i++)
    if ((sc & sc_term) && ((st == i) || ((!gw) && (!st))))
      {
      if (sc == sc_node)
        {
        node_set(&(g_sat.st[i].rf), &(g_sat.st[i].qos), kv, now);
        pq_resize(g_sat.st[i].q, g_sat.st[i].qos.size);
        }
      else
        term_set(&(g_sat.st[i]), kv);
      }
}

static t_kv *kv_of(t_kv *kv, int nb, const char *name)
{
  int i;
  for (i = 0; i < nb; i++)
    if (!strcmp(kv[i].k->name, name))
      return &(kv[i]);
  return NULL;
}

/* what one key checks against the others and the state: the aloha band
   in the return band, a spot that exists, a waveform of the burst, a share
   for the group of a terminal */
static int check_mix(t_kv *kv, int nb, int gw, int st, char *why, int len)
{
  t_kv *a = kv_of(kv, nb, "aloha_bw"), *r = kv_of(kv, nb, "rtn_bw");
  t_kv *sp = kv_of(kv, nb, "spot"), *wf = kv_of(kv, nb, "rtn_wf");
  t_kv *bu = kv_of(kv, nb, "burst"), *gr = kv_of(kv, nb, "group");
  t_kv *fg = kv_of(kv, nb, "fwd_groups"), *rg = kv_of(kv, nb, "rtn_groups");
  t_spot *p;
  uint8_t *ok;
  int i, j, lo, any, s0, s1;
  if (sp && (sp->num > g_sat.nb_gw))
    return ko(why, len, "spot=%g: spots 1..%d, one per gateway", sp->num,
              g_sat.nb_gw);
  for (i = 1; i <= g_sat.nb_gw; i++)
    {
    if (gw && (gw != i))
      continue;
    if (st)
      continue;
    p = &(g_sat.spot[i]);
    if ((a || r) && ((a ? a->num : p->aloha_bw) >= (r ? r->num : p->rtn_bw))
        && ((a ? a->num : p->aloha_bw) > 0))
      return ko(why, len, "aloha_bw is a part of rtn_bw, less than it");
    if (wf || bu)
      {
      ok = wf ? wf->ids : p->rtn_wf_ok;
      lo = ((bu ? (bu->word ? 1616 : 536) : p->burst) == 1616) ? 13 : 3;
      for (any = 0, j = lo; j < lo + 10; j++)
        any |= ok[j];
      if (!any)
        return ko(why, len, "rtn_wf: no waveform of a burst of %d symbols, "
                  "%d to %d", (lo == 13) ? 1616 : 536, lo, lo + 9);
      }
    }
  for (i = 1; gr && (i <= g_sat.nb_st); i++)
    {
    if ((st && (st != i)) || gw)
      continue;
    p = &(g_sat.spot[sp ? (int) sp->num : g_sat.st[i].spot]);
    s0 = fg ? fg->list[(int) gr->num - 1] : p->fwd_grp[(int) gr->num - 1];
    s1 = rg ? rg->list[(int) gr->num - 1] : p->rtn_grp[(int) gr->num - 1];
    if ((!s0) || (!s1))
      return ko(why, len, "group=%g: its gateway gives group %g no %s share, "
                "fwd_groups= and rtn_groups= of the gateway first", gr->num,
                gr->num, (!s0) ? "forward" : "return");
    }
  return 0;
}

/* the keys of a line, their number in nb: 0 when all are taken */
static int line_do(char *line, t_kv *kv, int *nb, char *why, int len,
                   uint64_t now)
{
  static const char *scope_word[7] = { "", "the whole sat", "a gateway", "",
                          "a terminal", "", "a gateway or a terminal" };
  char *text = strchr(line, '\n'), *w, *eq, *save = NULL;
  int gw = 0, st = 0, i, first = 1;
  t_kv *k;
  if (text)
    *text++ = 0;
  for (w = strtok_r(line, " ", &save); w; w = strtok_r(NULL, " ", &save))
    {
    eq = strchr(w, '=');
    if (first && (!eq) && iface_of(w, &gw, &st))
      return ko(why, len, "%s: not gw1..gw%d or st1..st%d", w, g_sat.nb_gw,
                g_sat.nb_st);
    if ((!first) && (!eq))
      return ko(why, len, "%s: not a key=value", w);
    first = 0;
    if (!eq)
      continue;
    *eq++ = 0;
    if (*nb == MAX_KV)
      return ko(why, len, "more than %d settings in one cnf", MAX_KV);
    k = &(kv[*nb]);
    k->k = key_find(w);
    if (!k->k)
      return ko(why, len, "%s: not a setting of a sat", w);
    if (strlen(eq) >= sizeof(k->val))
      return ko(why, len, "%s: a value of %d characters at most", w,
                (int) sizeof(k->val) - 1);
    strcpy(k->val, eq);
    if ((gw && !(k->k->scope & sc_spot)) || (st && !(k->k->scope & sc_term)))
      return ko(why, len, "%s is a setting of %s", w,
                scope_word[k->k->scope]);
    *nb += 1;
    }
  if (!*nb)
    return ko(why, len, "no key=value");
  if (text && (*nb != 1))
    return ko(why, len, "a file comes with its key alone");
  for (i = 0; i < *nb; i++)
    if (parse_kv(&(kv[i]), text, now, why, len))
      return -1;
  if (check_mix(kv, *nb, gw, st, why, len))
    return -1;
  for (i = 0; i < *nb; i++)
    apply(&(kv[i]), gw, st, now);
  return 0;
}

int sat_cnf(char *line, char *why, int len, uint64_t now)
{
  t_kv kv[MAX_KV];
  int nb = 0, res;
  memset(kv, 0, sizeof(kv));
  res = line_do(line, kv, &nb, why, len, now);
  while (nb--)
    {
    ser_free(kv[nb].ser);
    ser_free(kv[nb].fade.ser);
    }
  return res;
}

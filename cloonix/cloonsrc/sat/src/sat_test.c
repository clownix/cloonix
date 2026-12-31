/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-sat-selftest [capture]: the bytes, the tables, the schedulers and one
   system run on a clock of its own; 0 when all hold. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include <fcntl.h>

#include "io_clownix.h"
#include "sat.h"
#include "radio_check.h"

/* the capture kept there */
static const char *g_keep;

static void ts_crc(void)
{
  uint8_t v[] = "123456789";
  CHECK(crc32_mpeg(0xFFFFFFFF, v, 9) == 0x0376E6E7, "crc32 %08x",
        crc32_mpeg(0xFFFFFFFF, v, 9));
  CHECK(crc8_s2(v, 9) == 0xBC, "crc8 %02x", crc8_s2(v, 9));
}

static void ts_tables(void)
{
  uint8_t s2[SAT_NB_MC], s2x[SAT_NB_MC], q[SAT_NB_MC], wf[SAT_NB_WF];
  char w[100], err[100];
  char t1[] = "28 4.5 15.0\n# a comment\n27 4.4 14.0\n", t2[] = "70 1 1\n";
  char t3[] = "4 0.9 x\n";
  memset(s2, 0, sizeof(s2));
  memset(s2 + 1, 1, 28);
  memset(s2x, 0, sizeof(s2x));
  memset(s2x + 1, 1, 66);
  memset(wf, 0, sizeof(wf));
  memset(wf + 3, 1, 20);
  CHECK(mc_required(s2, 16.99) == 28, "mc 16.99 %d", mc_required(s2, 16.99));
  CHECK(mc_required(s2, 5.3) == 9, "mc 5.3 %d", mc_required(s2, 5.3));
  CHECK(mc_required(s2, 5.6) == 12, "mc 5.6 %d", mc_required(s2, 5.6));
  CHECK(mc_required(s2, 6.3) == 12, "mc 6.3 %d", mc_required(s2, 6.3));
  CHECK(mc_required(s2, -5) == 1, "mc -5 %d", mc_required(s2, -5));
  CHECK(mc_required(s2x, 19.6) == 66, "mc s2x 19.6 %d", mc_required(s2x, 19.6));
  CHECK(mc_required(s2, 19.6) == 28, "mc s2 19.6 %d", mc_required(s2, 19.6));
  CHECK(!ids_parse("4-7,12", 1, 66, q) && (mc_required(q, 16.99) == 12) &&
        (mc_required(q, -5) == 4), "mc of 4-7,12: %d %d",
        mc_required(q, 16.99), mc_required(q, -5));
  CHECK(ids_word(q, 1, 66, w, sizeof(w)) && (!strcmp(w, "4-7,12")),
        "ids word %s", w);
  CHECK(ids_parse("0-3", 1, 66, q) && ids_parse("5-4", 1, 66, q) &&
        ids_parse("x", 1, 66, q) && ids_parse("", 1, 66, q), "ids refused");
  CHECK(wf_required(wf, 536, 16.99) == 12, "wf %d", wf_required(wf, 536, 16.99));
  CHECK(wf_required(wf, 536, 0) == 3, "wf 0 %d", wf_required(wf, 536, 0));
  CHECK(wf_required(wf, 1616, 0) == 13, "wf 1616 %d", wf_required(wf, 1616, 0));
  CHECK(!ids_parse("3-7", 3, 22, wf) && (wf_required(wf, 536, 16.99) == 7),
        "wf of 3-7 %d", wf_required(wf, 536, 16.99));
  CHECK((!table_parse(t1, 0, 1, err, sizeof(err))) &&
        (mc_get(28)->esn0 == 15.0) && (mc_required(s2, 15.2) == 28),
        "modcods file %s", err);
  CHECK(table_parse(t2, 0, 0, err, sizeof(err)) &&
        table_parse(t3, 0, 0, err, sizeof(err)), "modcods files refused");
  table_default(0);
  CHECK(mc_get(28)->esn0 == 16.05, "modcods default");
  CHECK(wf_payload(3) == 37, "payload 3 %d", wf_payload(3));
  CHECK(wf_payload(12) == 192, "payload 12 %d", wf_payload(12));
  CHECK(mc_bbf_data(1) == 1991, "data 1 %d", mc_bbf_data(1));
  CHECK(mc_bbf_data(28) == 7264, "data 28 %d", mc_bbf_data(28));
  CHECK(fabs(cn_total(20, 20) - 16.9897) < 0.001, "cn %f", cn_total(20, 20));
  CHECK(fabs(carrier_symrate(54000, 0.35) - 40e6) < 1, "symrate");
}

typedef struct t_cmp
{
  int nb;
  int bad;
  int len[4096];
  uint8_t seed[4096];
} t_cmp;

static void fill(uint8_t *d, int len, uint8_t seed)
{
  int i;
  for (i = 0; i < len; i++)
    d[i] = (uint8_t) (seed + i * 7);
}

static int same(uint8_t *d, int len, uint8_t seed)
{
  int i;
  for (i = 0; i < len; i++)
    if (d[i] != (uint8_t) (seed + i * 7))
      return 0;
  return 1;
}

static void pdu_cb(int src, uint8_t *pdu, int len, void *ctx)
{
  t_cmp *c = (t_cmp *) ctx;
  if ((len != c->len[c->nb]) || (!same(pdu, len, c->seed[c->nb])) ||
      (src != 0))
    c->bad += 1;
  c->nb += 1;
}

static void ts_gse(void)
{
  static t_cmp c;
  uint8_t d[SAT_BBF_MAX], *f;
  t_gse_tx tx;
  t_gse_rx rx;
  t_pk *pk = NULL, *cont;
  int mcs[3] = { 1, 7, 28 }, m, k, n, done, frag = 0, room, off, sent;
  uint8_t exp[10] = { 0xC0, 0x44, 0x65, 0x58, 0x00, 0x03, 0x04, 0, 0, 0 };
  fill(d, 60, 1);
  pk = pk_for(d, 60, 0, 3, 4);
  memset(&tx, 0, sizeof(tx));
  f = (uint8_t *) malloc(SAT_BBF_MAX);
  n = gse_put(&tx, f, 1000, pk, &frag, &done);
  CHECK((n == 70) && done && (!memcmp(f, exp, 10)), "gse full packet bytes");
  free(pk);
  for (m = 0; m < 3; m++)
    {
    memset(&c, 0, sizeof(c));
    memset(&tx, 0, sizeof(tx));
    memset(&rx, 0, sizeof(rx));
    srand48(m + 1);
    for (k = 0, sent = 0; sent < 300; k++)
      {
      room = mc_bbf_data(mcs[m]);
      if (k % 3 == 1)
        room = 20 + (int) (drand48() * 200);
      off = 0;
      while (off < room)
        {
        if (!tx.pk)
          {
          if (sent == 300)
            break;
          c.len[sent] = 14 + (int) (drand48() * 1500);
          c.seed[sent] = (uint8_t) sent;
          fill(d, c.len[sent], c.seed[sent]);
          pk = pk_for(d, c.len[sent], 0, 5, 1);
          sent += 1;
          }
        else
          pk = NULL;
        cont = tx.pk;
        n = gse_put(&tx, f + off, room - off, pk, &frag, &done);
        if (n == 0)
          {
          if (pk)
            {
            sent -= 1;
            free(pk);
            }
          break;
          }
        off += n;
        if (done)
          free(pk ? pk : cont);
        }
      gse_rx_frame(&rx, f, off, 5, pdu_cb, &c);
      }
    while (tx.pk)
      {
      pk = tx.pk;
      n = gse_put(&tx, f, mc_bbf_data(mcs[m]), NULL, &frag, &done);
      gse_rx_frame(&rx, f, n, 5, pdu_cb, &c);
      if (done)
        free(pk);
      }
    CHECK((c.nb == 300) && (!c.bad), "gse mc %d: %d of 300, %d bad",
          mcs[m], c.nb, c.bad);
    gse_rx_flush(&rx);
    }
  free(f);
}

static void ts_rle(void)
{
  static t_cmp c;
  uint8_t d[2000], burst[640];
  int pay[4] = { 37, 59, 192, 597 }, m, n, done, off, sent;
  t_rle_tx tx;
  t_rle_rx rx;
  t_pk *pk, *cont;
  fill(d, 60, 1);
  pk = pk_for(d, 60, 1, 0, 0);
  memset(&tx, 0, sizeof(tx));
  n = rle_put(&tx, 0, burst, 200, pk, 0, &done);
  CHECK((n == 64) && done && (burst[0] == 0xC1) && (burst[1] == 0xF4) &&
        (burst[2] == 0x65) && (burst[3] == 0x58), "rle full ppdu bytes");
  memset(&tx, 0, sizeof(tx));
  n = rle_put(&tx, 3, burst, 30, pk, 1, &done);
  CHECK((n == 30) && (!done) && (burst[0] == 0x80) && (burst[1] == 0xD3) &&
        (burst[2] == 0x04) && (burst[3] == 0x29), "rle start ppdu bytes %02x "
        "%02x %02x %02x", burst[0], burst[1], burst[2], burst[3]);
  free(pk);
  for (m = 0; m < 8; m++)
    {
    memset(&c, 0, sizeof(c));
    memset(&tx, 0, sizeof(tx));
    memset(&rx, 0, sizeof(rx));
    srand48(m + 10);
    sent = 0;
    while ((sent < 200) || tx.pk)
      {
      memset(burst, 0, sizeof(burst));
      off = SAT_LABEL;
      while (off < pay[m % 4])
        {
        pk = NULL;
        if (!tx.pk)
          {
          if (sent == 200)
            break;
          c.len[sent] = 14 + (int) (drand48() * 1500);
          c.seed[sent] = (uint8_t) (sent * 3);
          fill(d, c.len[sent], c.seed[sent]);
          pk = pk_for(d, c.len[sent], 1, 0, 2);
          sent += 1;
          }
        cont = tx.pk;
        n = rle_put(&tx, 2, burst + off, pay[m % 4] - off, pk, m / 4, &done);
        if (n == 0)
          {
          if (pk)
            {
            sent -= 1;
            free(pk);
            }
          break;
          }
        off += n;
        if (done)
          free(pk ? pk : cont);
        }
      rle_rx_burst(&rx, burst, pay[m % 4], pdu_cb, &c);
      }
    CHECK((c.nb == 200) && (!c.bad), "rle payload %d crc %d: %d of 200, "
          "%d bad", pay[m % 4], m / 4, c.nb, c.bad);
    rle_rx_flush(&rx);
    }
  /* rle_crc changed in the middle of a cut alpdu */
  for (m = 0; m < 2; m++)
    {
    memset(&c, 0, sizeof(c));
    memset(&tx, 0, sizeof(tx));
    memset(&rx, 0, sizeof(rx));
    c.len[0] = 100;
    c.seed[0] = 7;
    fill(d, 100, 7);
    pk = pk_for(d, 100, 1, 0, 2);
    for (n = 0, done = 0; (!done) && (n < 10); n++)
      {
      memset(burst, 0, sizeof(burst));
      rle_put(&tx, 2, burst + SAT_LABEL, pay[0] - SAT_LABEL, n ? NULL : pk,
              n ? 1 - m : m, &done);
      rle_rx_burst(&rx, burst, pay[0], pdu_cb, &c);
      }
    free(pk);
    CHECK((c.nb == 1) && (!c.bad), "rle crc %d to %d in a cut alpdu: %d of 1",
          m, 1 - m, c.nb);
    rle_rx_flush(&rx);
    }
}

static void ts_bbhdr(void)
{
  t_bbf f;
  int dfl;
  f.len = SAT_BBHDR + 100;
  bbf_header(&f, 2);
  CHECK((f.d[0] == 0x62) && (f.d[4] == 0x03) && (f.d[5] == 0x20) &&
        (!bbf_check(f.d, f.len, &dfl)) && (dfl == 100), "bbheader");
  f.d[3] ^= 1;
  CHECK(bbf_check(f.d, f.len, &dfl), "bbheader crc");
}

static int g_frames;

static int mc1(int dst, void *ctx)
{
  (void) dst;
  (void) ctx;
  return 1;
}

static int mc2(int dst, void *ctx)
{
  (void) dst;
  (void) ctx;
  return 2;
}

static void count_emit(t_bbf *f, void *ctx)
{
  (void) ctx;
  g_frames += 1;
  free(f);
}

static void ts_fsch(void)
{
  t_pq q[SAT_NB_QOS];
  t_fsch s;
  uint8_t d[1514];
  char l[] = "2 0.1 -9", err[200] = "";
  int i, k, size[SAT_NB_QOS] = { 1000, 3000, 1000, 2000, 60000 };
  pq_init(q, size);
  fsch_init(&s, q);
  memset(d, 0, sizeof(d));
  g_frames = 0;
  for (k = 0; k < 100; k++)
    {
    for (i = 0; i < 400; i++)
      pq_put(&(q[qos_be]), pk_for(d, 1514, 0, 1, qos_be));
    fsch_run(&s, carrier_symrate(54000, 0.35) * 10 / 1000.0, mc1, NULL,
             count_emit, 0);
    }
  CHECK((g_frames >= 1223) && (g_frames <= 1225), "fsch frames %d", g_frames);
  fsch_free(&s);
  for (i = 0; i < SAT_NB_QOS; i++)
    pq_flush(&(q[i]));
  /* a narrow carrier, a modcod whose frame is longer than QPSK-1/4 */
  CHECK(!table_parse(l, 0, 1, err, sizeof(err)), "a table of 0.1 %s", err);
  g_frames = 0;
  pq_put(&(q[qos_be]), pk_for(d, 1514, 0, 1, qos_be));
  for (k = 0; k < 300; k++)
    fsch_run(&s, 740, mc2, NULL, count_emit, 0);
  CHECK(g_frames == 1, "the frame of a narrow carrier leaves, %d", g_frames);
  table_default(0);
  fsch_free(&s);
}

/* a packet sent before sa_frame= made the frames longer is sent again */
static void ts_sa_frame(void)
{
  t_st *s;
  sat_init(1, 1);
  s = &(g_sat.st[1]);
  s->sa[0].used = 1;
  s->sa[0].sent_frame = 1000;
  sa_agent_tick(s, 100);
  CHECK(s->sa[0].used && (s->sa[0].sent_frame < 0) && (s->c_sa_coll == 1),
        "an aloha packet of a frame to come");
}

static void ts_dama(void)
{
  t_st *s;
  int i, r, v;
  sat_init(1, 3);
  for (i = 1; i <= 3; i++)
    {
    s = &(g_sat.st[i]);
    s->gw_logged = 1;
    s->rtn_cn = 17;
    s->rtn_cn_known = 1;
    s->rbdc_max = 100000;
    s->rbdc_req = 50000;
    s->rbdc_expire = 100;
    }
  CHECK(rtn_slots(&g_sat, 1) == 1977, "slots %d", rtn_slots(&g_sat, 1));
  g_sat.st[3].spot = 2;
  dama_ctrl(&g_sat, 1);
  CHECK((g_sat.st[1].alloc_slots == 52 + 811) &&
        (g_sat.st[2].alloc_slots == 52 + 811), "dama two %d %d",
        g_sat.st[1].alloc_slots, g_sat.st[2].alloc_slots);
  g_sat.st[3].spot = 1;
  dama_ctrl(&g_sat, 1);
  CHECK((g_sat.st[1].alloc_slots == 52 + 607) &&
        (g_sat.st[2].alloc_slots == 52 + 607) &&
        (g_sat.st[3].alloc_slots == 52 + 607), "dama three %d %d %d",
        g_sat.st[1].alloc_slots, g_sat.st[2].alloc_slots,
        g_sat.st[3].alloc_slots);
  s = &(g_sat.st[1]);
  s->rbdc_max = 100000;
  s->q[qos_be].bytes = 62500;
  s->q[qos_be].arrived_bits = 1000000;
  g_sat.rtn_ms = 26.5;
  g_sat.sync_ms = 1000;
  dama_agent_sac(&g_sat, s, &r, &v);
  CHECK(r == 1821, "rbdc %d", r);
  s->rbdc_max = 500;
  s->q[qos_be].arrived_bits = 1000000;
  dama_agent_sac(&g_sat, s, &r, &v);
  CHECK(r == 500, "rbdc max %d", r);
  s->q[qos_be].bytes = 0;
}

static void ts_crdsa(void)
{
  t_sa_rx rx[8];
  int ok[8], n;
  int sl[8] = { 0, 1, 1, 2, 2, 3, 3, 4 };
  int i;
  memset(rx, 0, sizeof(rx));
  for (i = 0; i < 8; i++)
    {
    rx[i].st = 1;
    rx[i].id = i / 2;
    rx[i].slot = sl[i];
    }
  n = sa_resolve(rx, 8, 0, 0, 2, 5, ok);
  CHECK(n == 4, "crdsa %d", n);
  n = sa_resolve(rx, 8, 1, 0, 2, 5, ok);
  CHECK(n == 2, "dsa %d", n);
}

static void ts_fade(void)
{
  t_fade f;
  char txt[] = "0 0\n10 6\n";
  char txt2[] = "0 0\n10 6\nloop\n";
  char err[100];
  memset(&f, 0, sizeof(f));
  f.kind = fade_onoff;
  f.on = 1000000;
  f.off = 2000000;
  f.db = 5;
  CHECK((fade_db(&f, 500000) == 0) && (fade_db(&f, 2500000) == 5), "onoff");
  f.kind = fade_tri;
  f.per = 10000000;
  f.db = 4;
  CHECK((fabs(fade_db(&f, 2500000) - 2) < 1e-9) &&
        (fabs(fade_db(&f, 5000000) - 4) < 1e-9) &&
        (fabs(fade_db(&f, 7500000) - 2) < 1e-9), "tri");
  f.kind = fade_file;
  f.ser = ser_parse(txt, 0, 60, err, sizeof(err));
  CHECK(f.ser && (fabs(fade_db(&f, 5000000) - 3) < 1e-9) &&
        (fabs(fade_db(&f, 20000000) - 6) < 1e-9), "file");
  ser_free(f.ser);
  f.ser = ser_parse(txt2, 0, 60, err, sizeof(err));
  CHECK(f.ser && (fabs(fade_db(&f, 15000000) - 3) < 1e-9), "file loop");
  ser_free(f.ser);
}

static void ts_dq(void)
{
  t_dq q;
  t_it *a = it_new(it_ctl, 1, 1), *b = it_new(it_ctl, 1, 1);
  memset(&q, 0, sizeof(q));
  dq_put(&q, a, 100);
  dq_put(&q, b, 60);
  CHECK((a->due == 100) && (b->due == 100) && (dq_due(&q, 99) == NULL) &&
        (dq_due(&q, 100) == a) && (dq_due(&q, 100) == b), "dq order");
  it_free(a);
  it_free(b);
}

static void ts_cnf(void)
{
  char why[300];
  char l1[] = "st1 cra=500 rbdc=2000", l2[] = "fwd_bw=36000",
       l3[] = "st1 fwd_bw=1", l4[] = "gw1 cra=1", l5[] = "bogus=1",
       l6[] = "fwd_mode=regen", l7[] = "st3 cra=1",
       l8[] = "fade_down=onoff:1000:2000:5", l9[] = "fade_down=tri:0:3",
       l10[] = "st2 fade_down=rain\n0 0\n5 3\n", l11[] = "fwd_mode=bbframe rtn_mode=ip fwd_mc=1-66";
  sat_init(1, 2);
  CHECK(!sat_cnf(l1, why, 300, 0) && (g_sat.st[1].cra == 500) &&
        (g_sat.st[1].rbdc_max == 2000), "cnf st1");
  CHECK(!sat_cnf(l2, why, 300, 0) && (g_sat.spot[1].fwd_bw == 36000),
        "cnf fwd_bw");
  CHECK(sat_cnf(l3, why, 300, 0), "cnf st fwd_bw");
  CHECK(sat_cnf(l4, why, 300, 0), "cnf gw cra");
  CHECK(sat_cnf(l5, why, 300, 0), "cnf bogus");
  CHECK(sat_cnf(l6, why, 300, 0), "cnf mode");
  CHECK(sat_cnf(l7, why, 300, 0), "cnf st3");
  CHECK(!sat_cnf(l8, why, 300, 0) &&
        (g_sat.st[2].rf.fdown.kind == fade_onoff) &&
        (g_sat.spot[1].rf.fdown.kind == fade_onoff), "cnf onoff");
  CHECK(sat_cnf(l9, why, 300, 0), "cnf tri 0");
  CHECK(!sat_cnf(l10, why, 300, 0) &&
        (g_sat.st[2].rf.fdown.kind == fade_file) &&
        (g_sat.st[1].rf.fdown.kind == fade_onoff), "cnf file %s", why);
  CHECK(!sat_cnf(l11, why, 300, 0) && (g_sat.spot[1].fwd_mode == md_bbframe) &&
        (g_sat.spot[1].rtn_mode == md_ip) && g_sat.spot[1].fwd_mc_ok[66],
        "cnf modes");
}

/* one system on its own clock: gateway lan side 0, terminals sides 1, 2 */
static uint64_t g_seen[3];
static int g_nb_seen[3];

static void hook(int side, uint8_t *d, int len)
{
  (void) d;
  (void) len;
  if ((side >= 0) && (side < 3))
    {
    g_seen[side] = g_sat.now;
    g_nb_seen[side] += 1;
    }
}

static void run(uint64_t *now, uint64_t until)
{
  for (; *now < until; *now += 1000)
    sat_tick(*now);
}

static void ts_system(void)
{
  uint8_t f[100];
  char l[] = "st2 fade_down=30";
  char why[300];
  uint64_t now = 1000000, t;
  memset(f, 0, sizeof(f));
  g_item_tx_hook = hook;
  sat_init(1, 2);
  run(&now, 2000000);
  CHECK((g_sat.st[1].state == st_on) && (g_sat.st[2].state == st_on),
        "logon %d %d", g_sat.st[1].state, g_sat.st[2].state);
  memset(f, 0xFF, 6);
  f[6] = 2; f[11] = 1;
  f[12] = 0x08; f[13] = 0x00;
  t = now;
  sat_rx(1, f, 100, now);
  run(&now, 3000000);
  CHECK(g_nb_seen[0] == 1, "st1 to gw %d", g_nb_seen[0]);
  CHECK((g_seen[0] >= t + 250000) && (g_seen[0] <= t + 250000 + 60000),
        "st1 to gw in %lu us", (g_seen[0] - t));
  CHECK((g_nb_seen[2] == 1) && (g_nb_seen[1] == 0),
        "star: st1 for all, back to st2 %d, not to st1 %d", g_nb_seen[2],
        g_nb_seen[1]);
  CHECK((g_seen[2] >= t + 500000) && (g_seen[2] <= t + 500000 + 70000),
        "star: st1 to st2 in %lu us", (g_seen[2] - t));
  memset(f, 0, 12);
  f[0] = 2; f[5] = 1;
  f[6] = 2; f[11] = 9;
  t = now;
  sat_rx(0, f, 100, now);
  run(&now, 4000000);
  CHECK((g_nb_seen[1] == 1) && (g_nb_seen[2] == 1), "gw to st1 %d %d",
        g_nb_seen[1], g_nb_seen[2]);
  CHECK((g_seen[1] >= t + 250000) && (g_seen[1] <= t + 250000 + 12000),
        "gw to st1 in %lu us", (g_seen[1] - t));
  CHECK(!sat_cnf(l, why, 300, now), "fade st2");
  memset(f, 0xFF, 6);
  sat_rx(0, f, 100, now);
  run(&now, 5000000);
  CHECK((g_nb_seen[1] == 2) && (g_nb_seen[2] == 1) &&
        (g_sat.st[2].c_fwd_lost > 0), "broadcast st1 %d st2 %d lost %lu",
        g_nb_seen[1], g_nb_seen[2], g_sat.st[2].c_fwd_lost);
  g_item_tx_hook = NULL;
}

static uint64_t g_bytes[3];

static void hook_rate(int side, uint8_t *d, int len)
{
  (void) d;
  if ((side >= 0) && (side < 3))
    g_bytes[side] += len;
}

/* the return at its cra, the forward at its modcod, then a fade */
static int fq_room(int spot)
{
  int q;
  for (q = 0; q < SAT_NB_QOS; q++)
    if (g_sat.spot[spot].fq[0][q].nb >= g_sat.spot[spot].fq[0][q].max)
      return 0;
  return 1;
}

static int fq_drops(int spot)
{
  int q, nb = 0;
  for (q = 0; q < SAT_NB_QOS; q++)
    nb += (int) g_sat.spot[spot].fq[0][q].drops;
  return nb;
}

static void ts_rate(void)
{
  uint8_t f[1500];
  char l[] = "st1 fade_down=7";
  char why[300];
  uint64_t now = 1000000, b0;
  int i, k;
  g_item_tx_hook = hook_rate;
  sat_init(1, 1);
  memset(f, 0, sizeof(f));
  f[0] = 2; f[5] = 9; f[6] = 2; f[11] = 1;
  run(&now, 2000000);
  for (i = 0; i < 2000; i++)
    sat_rx(1, f, 1000, now);
  run(&now, 3000000);
  b0 = g_bytes[0];
  run(&now, 5000000);
  CHECK((g_bytes[0] - b0 > 700000) && (g_bytes[0] - b0 < 800000),
        "return at cra 3000 kb/s: %lu bytes in 2 s", (g_bytes[0] - b0));
  CHECK(g_sat.st[1].fwd_mc == 28, "forward modcod %d", g_sat.st[1].fwd_mc);
  f[0] = 2; f[5] = 1; f[6] = 2; f[11] = 9;
  for (k = 0; k < 2000; k++, now += 1000)
    {
    for (i = 0; (i < 25) && fq_room(1); i++)
      sat_rx(0, f, 1500, now);
    sat_tick(now);
    if (k == 999)
      b0 = g_bytes[1];
    }
  CHECK((g_bytes[1] - b0 > 21000000) && (g_bytes[1] - b0 < 22300000),
        "forward at 32APSK-9/10: %lu bytes in 1 s", (g_bytes[1] - b0));
  CHECK(!sat_cnf(l, why, 300, now), "fade st1");
  for (k = 0; k < 4000; k++, now += 1000)
    {
    for (i = 0; (i < 25) && fq_room(1); i++)
      sat_rx(0, f, 1500, now);
    sat_tick(now);
    if (k == 2999)
      b0 = g_bytes[1];
    }
  CHECK(g_sat.st[1].fwd_mc == 21, "faded modcod %d", g_sat.st[1].fwd_mc);
  CHECK(g_sat.st[1].c_fwd_lost > 0, "frames lost before acm");
  CHECK((g_bytes[1] - b0 > 15800000) && (g_bytes[1] - b0 < 16800000),
        "forward at 16APSK-5/6: %lu bytes in 1 s", (g_bytes[1] - b0));
  CHECK(!fq_drops(1), "gateway fifo drops %d", fq_drops(1));
  g_item_tx_hook = NULL;
}

static int g_cnt[4];
static uint64_t g_last[4];

static void hook_cnt(int side, uint8_t *d, int len)
{
  (void) d;
  (void) len;
  if ((side >= 0) && (side < 4))
    {
    g_cnt[side] += 1;
    g_last[side] = g_sat.now;
    }
}

static int cnf(const char *line, uint64_t now)
{
  char l[300], why[300];
  snprintf(l, sizeof(l), "%s", line);
  if (sat_cnf(l, why, sizeof(why), now))
    {
    printf("cnf %s: %s\n", line, why);
    return -1;
    }
  return 0;
}

/* a cnf that must be refused: 1 when it is */
static int no(const char *line, uint64_t now)
{
  char l[300], why[300];
  snprintf(l, sizeof(l), "%s", line);
  return sat_cnf(l, why, sizeof(why), now) ? 1 : 0;
}

/* aloha, scpc, regenerative, a second spot behind an inter satellite link */
static void ts_modes(void)
{
  uint8_t f[1000];
  uint64_t now = 1000000, t;
  int i;
  g_item_tx_hook = hook_cnt;
  memset(f, 0, sizeof(f));
  f[0] = 2; f[5] = 9; f[6] = 2; f[11] = 1;
  sat_init(1, 1);
  CHECK(!cnf("gw1 aloha_bw=4000", now) && !cnf("st1 access=aloha", now),
        "aloha cnf");
  run(&now, 2000000);
  memset(g_cnt, 0, sizeof(g_cnt));
  for (i = 0; i < 20; i++)
    sat_rx(1, f, 100, now);
  run(&now, 8000000);
  CHECK((g_cnt[0] == 20) && (g_sat.st[1].c_sa_ok > 0), "aloha %d of 20, %lu acks",
        g_cnt[0], g_sat.st[1].c_sa_ok);
  sat_init(1, 1);
  now = 1000000;
  CHECK(!cnf("st1 access=scpc scpc_bw=2000", now), "scpc cnf");
  run(&now, 2000000);
  memset(g_cnt, 0, sizeof(g_cnt));
  for (i = 0; i < 500; i++)
    sat_rx(1, f, 1000, now);
  run(&now, 6000000);
  CHECK((g_cnt[0] == 500) && (g_sat.st[1].scpc_mc == 28), "scpc %d of 500, %d",
        g_cnt[0], g_sat.st[1].scpc_mc);
  sat_init(1, 1);
  now = 1000000;
  CHECK(!cnf("st1 access=scpc scpc_bw=500", now), "scpc narrow cnf");
  run(&now, 2000000);
  memset(g_cnt, 0, sizeof(g_cnt));
  sat_rx(1, f, 100, now);
  run(&now, 2400000);
  CHECK(g_cnt[0] == 1, "a carrier narrower than a robust frame %d",
        g_cnt[0]);
  sat_init(1, 1);
  now = 1000000;
  CHECK(!cnf("fwd_mode=bbframe rtn_mode=bbframe", now), "regen cnf");
  run(&now, 2000000);
  memset(g_cnt, 0, sizeof(g_cnt));
  sat_rx(1, f, 100, now);
  run(&now, 3000000);
  CHECK(g_cnt[0] == 1, "regen clear %d", g_cnt[0]);
  CHECK(!cnf("st1 fade_up=30", now), "regen fade cnf");
  run(&now, 4000000);
  sat_rx(1, f, 100, now);
  run(&now, 5000000);
  CHECK((g_cnt[0] == 1) && (g_sat.st[1].c_rtn_lost > 0), "regen faded %d %lu",
        g_cnt[0], g_sat.st[1].c_rtn_lost);
  sat_init(2, 2);
  now = 1000000;
  CHECK(!cnf("st2 spot=2", now) && !cnf("gw2 isl=on", now) &&
        !cnf("isl_delay=20", now), "isl cnf");
  run(&now, 2500000);
  CHECK(g_sat.st[2].state == st_on, "st2 logged on spot 2");
  memset(g_cnt, 0, sizeof(g_cnt));
  t = now;
  f[11] = 7;
  sat_rx(3, f, 100, now);
  run(&now, 3500000);
  CHECK((g_cnt[1] == 1) && (g_cnt[0] == 0) &&
        (g_last[1] >= t + 270000) && (g_last[1] <= t + 270000 + 60000),
        "st2 to gw2 %d %d in %lu us", g_cnt[1], g_cnt[0], (g_last[1] - t));
  g_item_tx_hook = NULL;
}

/* a frame of mac 02::<src> to mac 02::<dst>, 0 for all */
static void eth(uint8_t *f, int dst, int src)
{
  memset(f, 0, 100);
  if (dst)
    {
    f[0] = 2;
    f[5] = (uint8_t) dst;
    }
  else
    memset(f, 0xFF, 6);
  f[6] = 2;
  f[11] = (uint8_t) src;
  f[12] = 0x08;
  f[13] = 0x00;
}

/* two vehicles: through the base (star), then straight (mesh) */
static void ts_topology(void)
{
  uint8_t f[100];
  uint64_t now = 1000000, t;
  g_item_tx_hook = hook_cnt;
  sat_init(1, 2);
  run(&now, 2000000);
  eth(f, 0, 2);
  sat_rx(2, f, 100, now);
  run(&now, 3000000);
  memset(g_cnt, 0, sizeof(g_cnt));
  t = now;
  eth(f, 2, 1);
  sat_rx(1, f, 100, now);
  run(&now, 4000000);
  CHECK((g_cnt[2] == 1) && (g_cnt[0] == 0) && (g_cnt[1] == 0) &&
        (g_last[2] >= t + 500000) && (g_last[2] <= t + 500000 + 70000),
        "star: st1 to st2 %d %d %d in %lu us", g_cnt[0], g_cnt[1], g_cnt[2],
        (g_last[2] - t));
  memset(g_cnt, 0, sizeof(g_cnt));
  eth(f, 7, 1);
  sat_rx(1, f, 100, now);
  run(&now, 5000000);
  CHECK((g_cnt[0] == 1) && (g_cnt[2] == 1) && (g_cnt[1] == 0),
        "star: a mac nobody knows, flooded %d %d %d", g_cnt[0], g_cnt[1],
        g_cnt[2]);
  eth(f, 2, 1);
  CHECK(!cnf("topology=mesh", now) && g_sat.mesh, "mesh cnf");
  memset(g_cnt, 0, sizeof(g_cnt));
  t = now;
  sat_rx(1, f, 100, now);
  run(&now, 6000000);
  CHECK((g_cnt[2] == 1) && (g_cnt[0] == 0) && (g_cnt[1] == 0) &&
        (g_last[2] >= t + 250000) && (g_last[2] <= t + 250000 + 60000),
        "mesh: st1 to st2 %d %d %d in %lu us", g_cnt[0], g_cnt[1], g_cnt[2],
        (g_last[2] - t));
  memset(g_cnt, 0, sizeof(g_cnt));
  eth(f, 0, 9);
  sat_rx(0, f, 100, now);
  run(&now, 7000000);
  CHECK((g_cnt[1] == 1) && (g_cnt[2] == 1) && (g_cnt[0] == 0),
        "gateway for all %d %d %d", g_cnt[0], g_cnt[1], g_cnt[2]);
  memset(g_cnt, 0, sizeof(g_cnt));
  eth(f, 0, 1);
  sat_rx(1, f, 100, now);
  eth(f, 7, 1);
  sat_rx(1, f, 100, now);
  eth(f, 9, 1);
  sat_rx(1, f, 100, now);
  eth(f, 1, 1);
  sat_rx(1, f, 100, now);
  run(&now, 8000000);
  CHECK((g_cnt[0] == 3) && (g_cnt[2] == 2) && (g_cnt[1] == 0),
        "mesh: for all, unknown, for the gateway lan, its own lan %d %d %d",
        g_cnt[0], g_cnt[1], g_cnt[2]);
  CHECK(!cnf("st2 fade_down=30", now), "mesh fade cnf");
  memset(g_cnt, 0, sizeof(g_cnt));
  eth(f, 2, 1);
  sat_rx(1, f, 100, now);
  run(&now, 9000000);
  CHECK((g_cnt[2] == 0) && (g_sat.st[2].c_mesh_lost > 0) &&
        (g_sat.st[2].c_mesh_ok > 0), "mesh: faded st2 %d, %lu lost", g_cnt[2],
        g_sat.st[2].c_mesh_lost);
  g_item_tx_hook = NULL;
}


/* the new functions: a hook for every side, frames of any length and pcp */
static int g_n[SAT_MAX_SIDE];
static uint64_t g_t[SAT_MAX_SIDE];
static uint64_t g_b[SAT_MAX_SIDE];

static void hook_all(int side, uint8_t *d, int len)
{
  (void) d;
  if ((side >= 0) && (side < SAT_MAX_SIDE))
    {
    g_n[side] += 1;
    g_t[side] = g_sat.now;
    g_b[side] += len;
    }
}

static void zero(void)
{
  memset(g_n, 0, sizeof(g_n));
  memset(g_t, 0, sizeof(g_t));
  memset(g_b, 0, sizeof(g_b));
}

static void csum(uint8_t *d, int len, uint8_t *out)
{
  uint32_t sum = 0;
  int i;
  for (i = 0; i + 1 < len; i += 2)
    sum += (uint32_t) ((d[i] << 8) | d[i + 1]);
  if (len & 1)
    sum += (uint32_t) (d[len - 1] << 8);
  while (sum >> 16)
    sum = (sum & 0xFFFF) + (sum >> 16);
  out[0] = (uint8_t) ((~sum) >> 8);
  out[1] = (uint8_t) ~sum;
}

/* mac 02::<src> to 02::<dst> (0 for all), a tag of pcp when pcp >= 0, an
   icmp echo of 10.0.0.<src> to 10.0.0.<dst> in ipv4 of dscp when
   dscp >= 0: the capture shows it whole once put back */
static void mk(uint8_t *f, int len, int dst, int src, int pcp, int dscp)
{
  static int seq;
  uint8_t *ip;
  int o = 12, tot, i;
  memset(f, 0, len);
  if (dst)
    {
    f[0] = 2;
    f[5] = (uint8_t) dst;
    }
  else
    memset(f, 0xFF, 6);
  f[6] = 2;
  f[11] = (uint8_t) src;
  if (pcp >= 0)
    {
    f[12] = 0x81;
    f[13] = 0x00;
    f[14] = (uint8_t) (pcp << 5);
    o = 16;
    }
  f[o] = 0x08;
  f[o + 1] = 0x00;
  ip = f + o + 2;
  tot = len - o - 2;
  ip[0] = 0x45;
  if (dscp >= 0)
    ip[1] = (uint8_t) (dscp << 2);
  if (tot < 28)
    return;
  ip[2] = (uint8_t) (tot >> 8);
  ip[3] = (uint8_t) tot;
  ip[8] = 64;
  ip[9] = 1;
  ip[12] = 10;
  ip[15] = (uint8_t) src;
  ip[16] = 10;
  ip[19] = dst ? (uint8_t) dst : 255;
  csum(ip, 20, ip + 10);
  ip[20] = 8;
  ip[24] = (uint8_t) src;
  seq += 1;
  ip[26] = (uint8_t) (seq >> 8);
  ip[27] = (uint8_t) seq;
  for (i = 28; i < tot; i++)
    ip[i] = (uint8_t) i;
  csum(ip + 20, tot - 20, ip + 22);
}

static int side_st(int k)
{
  return side_of_st(k);
}

/* a terminal of each side learned by a broadcast of its lan */
static void learn(uint64_t *now, int nb_gw, int nb_st)
{
  uint8_t f[100];
  int i;
  for (i = 0; i < nb_gw; i++)
    {
    mk(f, 100, 0, 100 + i, -1, -1);
    sat_rx(i, f, 100, *now);
    }
  for (i = 1; i <= nb_st; i++)
    {
    mk(f, 100, 0, i, -1, -1);
    sat_rx(side_st(i), f, 100, *now);
    }
  run(now, *now + 1500000);
}

static void ts_qos(void)
{
  t_qos q;
  uint8_t f[100];
  qos_defaults(&q);
  mk(f, 100, 1, 2, 5, -1);
  CHECK(qos_of_frame(&q, f, 100) == qos_ef, "pcp 5 ef");
  mk(f, 100, 1, 2, -1, 46);
  CHECK(qos_of_frame(&q, f, 100) == qos_be, "dscp ignored by default");
  q.dscp = 1;
  CHECK(qos_of_frame(&q, f, 100) == qos_ef, "dscp 46 ef");
  mk(f, 100, 1, 2, -1, 48);
  CHECK(qos_of_frame(&q, f, 100) == qos_sig, "dscp 48 sig");
  mk(f, 100, 1, 2, -1, 26);
  CHECK(qos_of_frame(&q, f, 100) == qos_af, "dscp 26 af");
  mk(f, 100, 1, 2, -1, 0);
  q.dflt = 6;
  CHECK(qos_of_frame(&q, f, 100) == qos_sig, "default pcp 6");
  q.map[5] = qos_nm;
  mk(f, 100, 1, 2, 5, 0);
  CHECK(qos_of_frame(&q, f, 100) == qos_nm, "pcp map 5 nm");
}

/* rtn_mode=ip: a terminal to a terminal in two hops, to the lan of the
   gateway by the feeder, for all to both */
static void ts_ip_return(void)
{
  uint8_t f[100];
  uint64_t now = 1000000, t;
  g_item_tx_hook = hook_all;
  sat_init(1, 2);
  CHECK(!cnf("rtn_mode=ip", now), "rtn_mode=ip cnf");
  run(&now, 2000000);
  learn(&now, 1, 2);
  zero();
  t = now;
  mk(f, 100, 2, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[side_st(2)] == 1) && (g_n[0] == 0) && (g_n[side_st(1)] == 0) &&
        (g_t[side_st(2)] >= t + 250000) && (g_t[side_st(2)] <= t + 330000),
        "ip: st1 to st2 on board %d %d %d in %lu us", g_n[0], g_n[side_st(1)],
        g_n[side_st(2)], (g_t[side_st(2)] - t));
  CHECK((g_sat.spot[1].c_obp_bbf > 0) && (g_sat.spot[1].c_obp_pk > 0),
        "ip: on board counters %lu %lu", g_sat.spot[1].c_obp_bbf,
        g_sat.spot[1].c_obp_pk);
  zero();
  t = now;
  mk(f, 100, 100, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[0] == 1) && (g_n[side_st(2)] == 0) &&
        (g_t[0] >= t + 250000) && (g_t[0] <= t + 330000) &&
        (g_sat.spot[1].c_fdr_ok > 0), "ip: st1 to gw1 by the feeder %d %d "
        "in %lu us", g_n[0], g_n[side_st(2)], (g_t[0] - t));
  zero();
  mk(f, 100, 0, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[0] == 1) && (g_n[side_st(2)] == 1) && (g_n[side_st(1)] == 0),
        "ip: for all %d %d %d", g_n[0], g_n[side_st(1)], g_n[side_st(2)]);
  CHECK(!cnf("st1 fade_up=30", now), "ip fade cnf");
  zero();
  mk(f, 100, 2, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[side_st(2)] == 0) && (g_sat.st[1].c_rtn_lost > 0),
        "ip: lost on the uplink %d %lu", g_n[side_st(2)],
        g_sat.st[1].c_rtn_lost);
  g_item_tx_hook = NULL;
}

/* fwd_mode=ip: the gateway uplink at the modcod of its own c/n */
static void ts_ip_forward(void)
{
  uint8_t f[100];
  uint64_t now = 1000000, t;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("fwd_mode=ip", now), "fwd_mode=ip cnf");
  run(&now, 2000000);
  learn(&now, 1, 1);
  run(&now, now + 2000000);
  CHECK(g_sat.spot[1].up_mc == 28, "ip: uplink modcod %d",
        g_sat.spot[1].up_mc);
  zero();
  t = now;
  mk(f, 100, 1, 100, -1, -1);
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[side_st(1)] == 1) && (g_t[side_st(1)] >= t + 250000) &&
        (g_t[side_st(1)] <= t + 275000), "ip: gw1 to st1 %d in %lu us",
        g_n[side_st(1)], (g_t[side_st(1)] - t));
  CHECK(!cnf("gw1 up=8", now), "ip gw up cnf");
  sat_rx(0, f, 100, now);
  run(&now, now + 3000000);
  CHECK(g_sat.spot[1].up_mc == 14, "ip: uplink modcod at 8 dB %d",
        g_sat.spot[1].up_mc);
  CHECK(!cnf("gw1 up=-10", now), "ip gw up cnf");
  zero();
  run(&now, now + 2000000);
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[side_st(1)] == 0) && (g_sat.spot[1].c_fwd_drop > 0),
        "ip: lost on the gateway uplink %d %lu", g_n[side_st(1)],
        g_sat.spot[1].c_fwd_drop);
  g_item_tx_hook = NULL;
}

/* ip: a terminal of spot 1 to a terminal of spot 2, switched on board */
static void ts_ip_spots(void)
{
  uint8_t f[100];
  uint64_t now = 1000000, t;
  g_item_tx_hook = hook_all;
  sat_init(2, 2);
  CHECK(!cnf("st2 spot=2", now) && !cnf("rtn_mode=ip", now), "spots cnf");
  run(&now, 2500000);
  learn(&now, 2, 2);
  zero();
  t = now;
  mk(f, 100, 2, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[side_st(2)] == 1) && (g_n[0] == 0) && (g_n[1] == 0) &&
        (g_t[side_st(2)] >= t + 250000) && (g_t[side_st(2)] <= t + 330000),
        "ip: spot 1 to spot 2 %d %d %d in %lu us", g_n[0], g_n[1],
        g_n[side_st(2)], (g_t[side_st(2)] - t));
  g_item_tx_hook = NULL;
}

/* gw1 and gw2 on one lan: what one gives its lan the other takes, 1000
   frames at most should a loop come back */
static void hook_shared(int side, uint8_t *d, int len)
{
  hook_all(side, d, len);
  if (((side == 0) || (side == 1)) && (g_n[0] + g_n[1] < 1000))
    sat_rx(1 - side, d, len, g_sat.now);
}

/* each way st1 to st2 of spot 2: through gw1, the lan and gw2 when
   transparent; switched on board at ip level, nothing on the lan */
static void shared_way(uint64_t *now, int ip, int a, int b)
{
  uint8_t f[100];
  uint64_t t = *now;
  int lo = ip ? 250000 : 500000, hi = ip ? 330000 : 580000;
  zero();
  mk(f, 100, b, a, -1, -1);
  sat_rx(side_st(a), f, 100, *now);
  run(now, *now + 2000000);
  CHECK((g_n[side_st(b)] == 1) && (g_n[side_st(a)] == 0) &&
        (g_n[0] + g_n[1] == (ip ? 0 : 1)) &&
        (g_t[side_st(b)] >= t + lo) && (g_t[side_st(b)] <= t + hi),
        "one lan, %s: st%d to st%d %d, lans %d %d, in %lu us",
        ip ? "ip" : "transparent", a, b, g_n[side_st(b)], g_n[0], g_n[1],
        (g_t[side_st(b)] - t));
}

static void ts_ip_shared(void)
{
  uint8_t f[100];
  uint64_t now = 1000000;
  int ip;
  for (ip = 0; ip <= 1; ip++)
    {
    g_item_tx_hook = hook_shared;
    sat_init(2, 2);
    CHECK(!cnf("st2 spot=2", now), "one lan cnf");
    if (ip)
      CHECK(!cnf("fwd_mode=ip rtn_mode=ip", now), "one lan ip cnf");
    run(&now, now + 2500000);
    mk(f, 100, 0, 100, -1, -1);
    sat_rx(0, f, 100, now);
    sat_rx(1, f, 100, now);
    mk(f, 100, 0, 1, -1, -1);
    sat_rx(side_st(1), f, 100, now);
    mk(f, 100, 0, 2, -1, -1);
    sat_rx(side_st(2), f, 100, now);
    run(&now, now + 2000000);
    shared_way(&now, ip, 1, 2);
    shared_way(&now, ip, 2, 1);
    }
  g_item_tx_hook = NULL;
}

/* vcm: the ef class at a modcod of its own, whatever the c/n */
static void ts_vcm(void)
{
  uint8_t f[200];
  uint64_t now = 1000000;
  int i;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("gw1 vcm=4:50:ef", now), "vcm cnf");
  CHECK(no("gw1 vcm=4:60:ef,7:50:be", now) && no("gw1 vcm=99:10:ef", now)
        && no("gw1 vcm=4:10:ef,5:10:ef", now), "vcm refused");
  CHECK(!cnf("st1 fade_down=19.5", now), "vcm fade cnf");
  run(&now, 2000000);
  learn(&now, 1, 1);
  run(&now, now + 2000000);
  CHECK(g_sat.st[1].fwd_mc == 3, "vcm: acm modcod of st1 %d",
        g_sat.st[1].fwd_mc);
  zero();
  for (i = 0; i < 10; i++)
    {
    mk(f, 200, 1, 100, -1, -1);
    sat_rx(0, f, 200, now);
    }
  run(&now, now + 1000000);
  CHECK(g_n[side_st(1)] == 10, "vcm: be at acm %d of 10", g_n[side_st(1)]);
  zero();
  for (i = 0; i < 10; i++)
    {
    mk(f, 200, 1, 100, 5, -1);
    sat_rx(0, f, 200, now);
    }
  run(&now, now + 1000000);
  CHECK((g_n[side_st(1)] == 0) && (g_sat.spot[1].vcm[0].c_bbf > 0),
        "vcm: ef at QPSK-1/2 under its threshold %d, %lu bbframes",
        g_n[side_st(1)], g_sat.spot[1].vcm[0].c_bbf);
  CHECK(!cnf("st1 fade_down=0", now), "vcm fade 0 cnf");
  run(&now, now + 2000000);
  zero();
  for (i = 0; i < 10; i++)
    sat_rx(0, f, 200, now);
  run(&now, now + 1000000);
  CHECK(g_n[side_st(1)] == 10, "vcm: ef again %d of 10", g_n[side_st(1)]);
  g_item_tx_hook = NULL;
}

/* a terminal hearing the acm carrier and a vcm carrier, both cutting
   frames in GSE fragments over ticks, a BBFrame of each every 2 or 3
   ticks of a narrow carrier: each frame put back whole */
static void ts_frag(void)
{
  uint8_t f[1000];
  uint64_t now = 1000000;
  int i;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("gw1 fwd_bw=4000 vcm=1:40:ef", now) &&
        !cnf("st1 fade_down=21", now), "frag cnf");
  run(&now, 2000000);
  learn(&now, 1, 1);
  run(&now, now + 2000000);
  zero();
  for (i = 0; i < 12; i++)
    {
    mk(f, 1000, 1, 100, (i & 1) ? 5 : -1, -1);
    sat_rx(0, f, 1000, now);
    }
  run(&now, now + 1000000);
  CHECK((g_n[side_st(1)] == 12) && (g_sat.spot[1].vcm[0].c_bbf > 1),
        "frag: %d of 12 frames from the acm and the vcm carriers, %lu vcm "
        "bbframes", g_n[side_st(1)], g_sat.spot[1].vcm[0].c_bbf);
  g_item_tx_hook = NULL;
}

/* groups: the slots and the forward symbols shared by their percents */
static void ts_groups(void)
{
  uint8_t f[1500];
  uint64_t now = 1000000, b1 = 0, b2 = 0;
  int i, k, n;
  g_item_tx_hook = hook_all;
  sat_init(1, 2);
  CHECK(no("st2 group=2", now), "group of no share refused");
  CHECK(!cnf("gw1 fwd_groups=75,25 rtn_groups=50,50", now) &&
        !cnf("st2 group=2", now), "groups cnf");
  CHECK(no("gw1 fwd_groups=80,40", now), "groups over 100 refused");
  CHECK(!cnf("rbdc=100000 cra=0", now), "groups rbdc cnf");
  run(&now, 2000000);
  learn(&now, 1, 2);
  for (k = 0; k < 8000; k++, now += 1000)
    {
    for (n = 0; n < 12; n++)
      for (i = 1; i <= 2; i++)
        {
        mk(f, 1500, 100, i, -1, -1);
        sat_rx(side_st(i), f, 1500, now);
        if (g_sat.spot[1].fq[i - 1][qos_be].nb < 5000)
          {
          mk(f, 1500, i, 100, -1, -1);
          sat_rx(0, f, 1500, now);
          }
        }
    sat_tick(now);
    if (k == 6999)
      {
      b1 = g_b[side_st(1)];
      b2 = g_b[side_st(2)];
      }
    }
  CHECK((g_sat.st[1].alloc_slots <= 988) && (g_sat.st[2].alloc_slots <= 988)
        && (g_sat.st[1].alloc_slots > 900) && (g_sat.st[2].alloc_slots > 900),
        "groups: return slots %d %d of 1977 at 50,50",
        g_sat.st[1].alloc_slots, g_sat.st[2].alloc_slots);
  b1 = g_b[side_st(1)] - b1;
  b2 = g_b[side_st(2)] - b2;
  CHECK((b2 > 0) && (b1 > 2.7 * b2) && (b1 < 3.3 * b2),
        "groups: forward bytes %lu %lu at 75,25", b1, b2);
  CHECK(warn_taken("a terminal fifo is full") > 0, "groups: the terminals "
        "loaded beyond their fifo");
  g_item_tx_hook = NULL;
}

/* simulated terminals: a random load, a trace, the events shown */
static void ts_sim(void)
{
  uint8_t f[1500];
  uint64_t now = 1000000;
  static char out[20000], rp[20100];
  char why[300];
  char tr[] = "gw1 dama_simu=load.txt\nSF0 LOGON st100 rt=1000 rbdc=2000 "
              "vbdc=0\nSF10 CR st100 cr=2000 type=1\nSF40 LOGOFF st100\n";
  char bad[] = "gw1 dama_simu=bad.txt\nSF0 LOGON st1 rt=1\n";
  int i, k, alone, loaded;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("st1 rbdc=100000", now), "sim rbdc cnf");
  run(&now, 2000000);
  learn(&now, 1, 1);
  for (k = 0; k < 8000; k++, now += 1000)
    {
    for (i = 0; i < 12; i++)
      {
      mk(f, 1500, 100, 1, -1, -1);
      sat_rx(side_st(1), f, 1500, now);
      }
    sat_tick(now);
    }
  alone = g_sat.st[1].alloc_slots;
  CHECK(!cnf("gw1 dama_simu=20:0:4000:0:4000:0", now) &&
        (g_sat.spot[1].nb_sim == 20), "sim random %d",
        g_sat.spot[1].nb_sim);
  for (k = 0; k < 4000; k++, now += 1000)
    {
    for (i = 0; i < 12; i++)
      sat_rx(side_st(1), f, 1500, now);
    sat_tick(now);
    }
  loaded = g_sat.st[1].alloc_slots;
  CHECK((alone > 1000) && (loaded < alone / 2) && (loaded > 100),
        "sim: st1 slots %d alone, %d beside 20 simulated", alone, loaded);
  CHECK(warn_taken("a terminal fifo is full") > 0, "sim: st1 loaded beyond "
        "its fifo");
  CHECK(no("gw1 dama_simu=1:2", now) && no("gw1 dama_simu=2000:1:1:1:1:1",
        now) && no(bad, now), "sim refused");
  CHECK(!cnf(tr, now) && (g_sat.spot[1].nb_sim == 0), "sim trace cnf");
  run(&now, now + 5 * 26500);
  CHECK((g_sat.spot[1].nb_sim == 1) && (g_sat.spot[1].sim[0].id == 100),
        "sim trace logon %d", g_sat.spot[1].nb_sim);
  run(&now, now + 40 * 26500);
  CHECK(g_sat.spot[1].nb_sim == 0, "sim trace logoff %d",
        g_sat.spot[1].nb_sim);
  ev_show(out, sizeof(out));
  CHECK(strstr(out, "LOGON st1 rt=3000 rbdc=100000 vbdc=0") &&
        strstr(out, "CR st100 cr=2000 type=1") && strstr(out, "LOGOFF st100"),
        "sim events:\n%s", out);
  CHECK(!sim_check("events", out, why, sizeof(why)),
        "sim: the events read back as a trace: %s", why);
  snprintf(rp, sizeof(rp), "gw1 dama_simu=events.txt\n%s\n", out);
  CHECK(!sat_cnf(rp, why, sizeof(why), now), "sim: the events replayed %s",
        why);
  for (k = 0; (k < 2000) && g_sat.spot[1].sim_text[g_sat.spot[1].sim_line];
       k++)
    run(&now, now + 26500);
  CHECK(k < 2000, "sim: the events replayed to their end");
  CHECK(!cnf("gw1 dama_simu=off", now) && (g_sat.spot[1].nb_sim == 0),
        "sim off");
  g_item_tx_hook = NULL;
}

/* power: off a logoff the gateway takes, nothing in or out; on again */
static void ts_power(void)
{
  uint8_t f[100];
  uint64_t now = 1000000;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  run(&now, 2000000);
  learn(&now, 1, 1);
  CHECK(!cnf("st1 power=off", now) && (g_sat.st[1].state == st_off),
        "power off");
  run(&now, now + 400000);
  CHECK(!g_sat.st[1].gw_logged, "power off: the gateway took the logoff");
  zero();
  mk(f, 100, 100, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  mk(f, 100, 1, 100, -1, -1);
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[0] == 0) && (g_n[side_st(1)] == 0), "power off: %d %d",
        g_n[0], g_n[side_st(1)]);
  CHECK(!cnf("st1 power=on", now), "power on");
  run(&now, now + 1000000);
  CHECK((g_sat.st[1].state == st_on) && g_sat.st[1].gw_logged,
        "power on: logged %d %d", g_sat.st[1].state, g_sat.st[1].gw_logged);
  g_item_tx_hook = NULL;
}

/* min_cn: a constant threshold in place of the one of the modcod */
static void ts_mincn(void)
{
  uint8_t f[100];
  uint64_t now = 1000000;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("gw1 fwd_mc=28", now) && !cnf("st1 fade_down=7", now),
        "mincn cnf");
  run(&now, 2000000);
  learn(&now, 1, 1);
  mk(f, 100, 1, 100, -1, -1);
  zero();
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK(g_n[side_st(1)] == 0, "mincn: 12.2 dB under 32APSK-9/10 %d",
        g_n[side_st(1)]);
  CHECK(!cnf("st1 min_cn=5", now), "mincn 5 cnf");
  zero();
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK(g_n[side_st(1)] == 1, "mincn: 12.2 dB over 5 %d", g_n[side_st(1)]);
  CHECK(!cnf("st1 min_cn=acm", now) && no("st1 min_cn=50", now),
        "mincn acm");
  zero();
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK(g_n[side_st(1)] == 0, "mincn acm again %d", g_n[side_st(1)]);
  g_item_tx_hook = NULL;
}

/* the access of each fifo: cra and vbdc requests, a fifo on aloha */
static void ts_access(void)
{
  uint8_t f[1000];
  uint64_t now = 1000000;
  t_st *s;
  int r, v, i;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  s = &(g_sat.st[1]);
  s->rbdc_max = 100000;
  s->vbdc_max = 400;
  s->q[qos_be].bytes = 62500;
  s->q[qos_be].arrived_bits = 1000000;
  s->fifo_acc[qos_be] = fa_cra;
  dama_agent_sac(&g_sat, s, &r, &v);
  CHECK((r == 0) && (v == 0), "cra fifo: rbdc %d vbdc %d", r, v);
  s->fifo_acc[qos_be] = fa_vbdc;
  dama_agent_sac(&g_sat, s, &r, &v);
  CHECK((r == 0) && (v == 400), "vbdc fifo: rbdc %d vbdc %d", r, v);
  s->q[qos_be].bytes = 0;
  sat_init(1, 1);
  CHECK(!cnf("gw1 aloha_bw=4000", now) &&
        !cnf("st1 fifo_access=rbdc,rbdc,aloha,rbdc,rbdc", now), "access cnf");
  CHECK(no("st1 fifo_access=rbdc,rbdc", now), "access refused");
  run(&now, 2000000);
  learn(&now, 1, 1);
  zero();
  for (i = 0; i < 10; i++)
    {
    mk(f, 200, 100, 1, 6, -1);
    sat_rx(side_st(1), f, 200, now);
    mk(f, 200, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 200, now);
    }
  run(&now, now + 6000000);
  CHECK((g_n[0] == 20) && (g_sat.st[1].c_sa_ok >= 10), "access: sig on "
        "aloha, be on dama %d of 20, %lu acks", g_n[0], g_sat.st[1].c_sa_ok);
  g_item_tx_hook = NULL;
}

/* 4 gateways and 28 terminals at their defaults: all logged on, the cra of
   the 28 held by the carrier of spot 1, kept by the dama of the other
   spots, no warning */
static void ts_full(void)
{
  uint64_t now = 1000000;
  int i, n = 0, sum = 0;
  sat_init(4, 28);
  run(&now, 5000000);
  for (i = 1; i <= 28; i++)
    {
    n += (g_sat.st[i].state == st_on) && g_sat.st[i].gw_logged;
    sum += g_sat.st[i].alloc_slots;
    }
  CHECK(n == 28, "full: %d of 28 logged on", n);
  CHECK((sum == 28 * 52) && (sum <= rtn_slots(&g_sat, 1)), "full: %d slots "
        "of %d, the cra of each at waveform 12", sum, rtn_slots(&g_sat, 1));
}

/* rbdc_inject: an rbdc request given to the dama for a terminal */
static void ts_inject(void)
{
  static char out[20000];
  uint64_t now = 1000000;
  sat_init(1, 1);
  run(&now, 2600000);
  CHECK(g_sat.st[1].alloc_slots == 52, "inject: cra alone at waveform 12 %d",
        g_sat.st[1].alloc_slots);
  CHECK(!cnf("st1 rbdc=100000 rbdc_inject=20000", now), "inject cnf");
  run(&now, now + 60000);
  CHECK(g_sat.st[1].alloc_slots == 52 + 294, "inject: %d slots",
        g_sat.st[1].alloc_slots);
  ev_show(out, sizeof(out));
  CHECK(strstr(out, "CR st1 cr=20000 type=1") != NULL, "inject: no event in\n%s",
        out);
}

/* isl_delay of a file: the delay it has at its time */
static void ts_isl_file(void)
{
  uint8_t f[100];
  char l[] = "isl_delay=leo.txt\n0 10\n10 50\n";
  uint64_t now = 1000000, t;
  g_item_tx_hook = hook_all;
  sat_init(2, 1);
  CHECK(!cnf("st1 spot=2", now) && !cnf("gw2 isl=on", now) && !cnf(l, now),
        "isl file cnf");
  run(&now, 3000000);
  learn(&now, 2, 1);
  run(&now, 6000000);
  zero();
  t = now;
  mk(f, 100, 101, 1, -1, -1);
  sat_rx(side_st(1), f, 100, now);
  run(&now, now + 1000000);
  CHECK((g_n[1] == 1) && (g_t[1] >= t + 250000 + 30000) &&
        (g_t[1] <= t + 250000 + 30000 + 40000), "isl file: st1 to gw2 in "
        "%lu us at 5 s", (g_t[1] - t));
  g_item_tx_hook = NULL;
}

static uint8_t g_pcap[4 * 1024 * 1024];

/* the sky: a run of every kind of transmission in a capture, read back */
static void ts_sky(void)
{
  char path[300];
  uint8_t f[1000], *h;
  uint64_t now = 1000000;
  int kinds[8], verd[8], links[8], i, n, ok = 1, nb = 0;
  uint32_t len;
  FILE *fp;
  snprintf(path, sizeof(path), "/tmp/sat_selftest_sky_%d.pcap", getpid());
  if (g_keep)
    snprintf(path, sizeof(path), "%s", g_keep);
  g_item_tx_hook = hook_all;
  sat_init(1, 3);
  g_sat.now = now;
  sky_file(path);
  CHECK(!cnf("gw1 aloha_bw=4000 aloha_simu=300:2", now) &&
        !cnf("st3 access=aloha", now), "sky cnf");
  run(&now, 2500000);
  learn(&now, 1, 3);
  for (i = 0; i < 5; i++)
    {
    mk(f, 1000, 1, 100, -1, -1);
    sat_rx(0, f, 1000, now);
    mk(f, 300, 2, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    mk(f, 200, 100, 3, -1, -1);
    sat_rx(side_st(3), f, 200, now);
    run(&now, now + 200000);
    }
  /* ef on a vcm carrier of QPSK-1/4: three frames of 1000 bytes cut in
     GSE fragments across its BBFrames */
  CHECK(!cnf("gw1 vcm=1:20:ef", now), "sky vcm");
  for (i = 0; i < 3; i++)
    {
    mk(f, 1000, 1, 100, 5, -1);
    sat_rx(0, f, 1000, now);
    }
  run(&now, now + 1000000);
  CHECK((g_sat.spot[1].vcm[0].c_bbf >= 2) && !cnf("gw1 vcm=off", now),
        "sky vcm: %lu bbframes", g_sat.spot[1].vcm[0].c_bbf);
  CHECK(!cnf("st2 fade_down=30", now), "sky fade");
  mk(f, 100, 0, 100, -1, -1);
  sat_rx(0, f, 100, now);
  run(&now, now + 1000000);
  CHECK(!cnf("st2 fade_down=0", now) && !cnf("topology=mesh", now) &&
        !cnf("st2 access=scpc", now), "sky mesh scpc");
  run(&now, now + 2000000);
  mk(f, 300, 1, 2, -1, -1);
  sat_rx(side_st(2), f, 300, now);
  mk(f, 300, 2, 1, -1, -1);
  sat_rx(side_st(1), f, 300, now);
  run(&now, now + 1000000);
  CHECK(!cnf("topology=star rtn_mode=ip", now), "sky ip");
  run(&now, now + 1000000);
  sat_rx(side_st(1), f, 300, now);
  mk(f, 300, 100, 1, -1, -1);
  sat_rx(side_st(1), f, 300, now);
  run(&now, now + 1000000);
  CHECK(!cnf("rtn_mode=bbframe", now) && !cnf("st1 fade_up=40", now),
        "sky uplink loss");
  sat_rx(side_st(1), f, 300, now);
  run(&now, now + 1000000);
  sky_off();
  g_item_tx_hook = NULL;
  memset(kinds, 0, sizeof(kinds));
  memset(verd, 0, sizeof(verd));
  memset(links, 0, sizeof(links));
  fp = fopen(path, "r");
  n = fp ? (int) fread(g_pcap, 1, sizeof(g_pcap), fp) : 0;
  if (fp)
    fclose(fp);
  CHECK((n > 24) && (g_pcap[20] == 147), "sky: a pcap of link 147, %d bytes",
        n);
  for (i = 24; i + 16 <= n; i += 16 + len, nb++)
    {
    memcpy(&len, g_pcap + i + 8, 4);
    h = g_pcap + i + 16;
    if ((i + 16 + (int) len > n) || (len < 32) || (h[0] != 0xC5) ||
        (h[1] != 1) || (h[2] < 1) || (h[2] > 5) || (h[3] < 1) || (h[3] > 6) ||
        (h[4] > 3))
      {
      ok = 0;
      break;
      }
    kinds[h[2]] += 1;
    links[h[3]] += 1;
    verd[h[4]] += 1;
    }
  CHECK(ok && (i == n), "sky: record %d not whole at %d of %d", nb, i, n);
  CHECK(kinds[sk_bbf] && kinds[sk_burst] && kinds[sk_sa] && kinds[sk_scpc] &&
        kinds[sk_ctl], "sky kinds: bbf %d burst %d sa %d scpc %d ctl %d",
        kinds[sk_bbf], kinds[sk_burst], kinds[sk_sa], kinds[sk_scpc],
        kinds[sk_ctl]);
  CHECK(links[lk_fwd] && links[lk_rtn] && links[lk_mesh] && links[lk_obp] &&
        links[lk_feeder] && links[lk_up], "sky links: fwd %d rtn %d mesh %d "
        "obp %d feeder %d up %d", links[lk_fwd], links[lk_rtn], links[lk_mesh],
        links[lk_obp], links[lk_feeder], links[lk_up]);
  CHECK(verd[vd_ok] && verd[vd_lost] && verd[vd_uplink] && verd[vd_coll],
        "sky verdicts: ok %d lost %d uplink %d collided %d", verd[vd_ok],
        verd[vd_lost], verd[vd_uplink], verd[vd_coll]);
  if (g_keep)
    printf("sky: %d records, %d bytes in %s\n", nb, n, path);
  else
    unlink(path);
}

/* the faults of a reassembly told apart from the losses of the emulation */
static int g_got;

static void got_pdu(int src, uint8_t *pdu, int len, void *ctx)
{
  (void) src; (void) pdu; (void) len; (void) ctx;
  g_got += 1;
}

/* a pdu of len bytes for st1 in gse packets of room bytes, f[k] of fl[k] */
static int gse_cut(uint8_t f[][600], int *fl, int len, int room)
{
  static int frag;
  t_gse_tx tx;
  uint8_t d[2000];
  t_pk *pk;
  int nb = 0, done = 0;
  memset(&tx, 0, sizeof(tx));
  fill(d, len, (uint8_t) len);
  pk = pk_for(d, len, 0, 1, 1);
  fl[nb] = gse_put(&tx, f[nb], room, pk, &frag, &done);
  for (nb = 1; !done; nb++)
    fl[nb] = gse_put(&tx, f[nb], room, NULL, &frag, &done);
  free(pk);
  return nb;
}

/* the packets of the list, -1 a loss of the emulation between two */
static void gse_feed(t_gse_rx *rx, uint8_t f[][600], int *fl, const int *seq)
{
  for (; *seq != -2; seq++)
    if (*seq == -1)
      sat_lost();
    else
      gse_rx_frame(rx, f[*seq], fl[*seq], 1, got_pdu, NULL);
}

/* the ppdus of a pdu in bursts of room bytes after their label */
static int rle_cut(t_rle_tx *tx, uint8_t b[][600], int *bl, int len,
                   int room, int crc)
{
  uint8_t d[2000];
  t_pk *pk;
  int nb = 0, done = 0;
  fill(d, len, (uint8_t) len);
  pk = pk_for(d, len, 1, 0, 1);
  memset(b[0], 0, SAT_LABEL);
  bl[0] = SAT_LABEL + rle_put(tx, 5, b[0] + SAT_LABEL, room, pk, crc, &done);
  for (nb = 1; !done; nb++)
    {
    memset(b[nb], 0, SAT_LABEL);
    bl[nb] = SAT_LABEL + rle_put(tx, 5, b[nb] + SAT_LABEL, room, NULL, crc,
                                 &done);
    }
  free(pk);
  return nb;
}

static void rle_feed(t_rle_rx *rx, uint8_t b[][600], int *bl, const int *seq)
{
  for (; *seq != -2; seq++)
    if (*seq == -1)
      sat_lost();
    else
      rle_rx_burst(rx, b[*seq], bl[*seq], got_pdu, NULL);
}

static void ts_faults(void)
{
  static uint8_t f[8][600], b[8][600];
  int fl[8], bl[8], nb, i, n;
  const int twice[] = { 0, 0, 1, 2, -2 }, lost2[] = { 0, -1, 0, 1, 2, -2 };
  const int all[] = { 0, 1, 2, -2 }, lost3[] = { 0, 1, -1, 2, -2 };
  const int dup[] = { 0, 1, 1, 2, -2 }, one[] = { 0, -2 };
  t_gse_rx grx;
  t_rle_rx rrx;
  t_rle_tx tx;
  memset(&grx, 0, sizeof(grx));
  grx.who = 1;
  nb = gse_cut(f, fl, 1000, 400);
  CHECK(nb == 3, "gse fragments %d", nb);
  g_got = 0;
  gse_feed(&grx, f, fl, all);
  CHECK((g_got == 1) && !warn_taken(""), "gse whole");
  g_got = 0;
  gse_feed(&grx, f, fl, twice);
  CHECK((g_got == 1) && (warn_taken("a gse frag id started again") == 1),
        "gse started twice, a fault: %d", g_got);
  g_got = 0;
  gse_feed(&grx, f, fl, lost2);
  CHECK((g_got == 1) && !warn_taken(""), "gse started twice after a loss");
  f[2][fl[2] - 6] ^= 1;
  g_got = 0;
  gse_feed(&grx, f, fl, all);
  CHECK((g_got == 0) && (warn_taken("a gse pdu put back wrong") == 1),
        "gse crc wrong, a fault");
  gse_feed(&grx, f, fl, lost3);
  CHECK((g_got == 0) && !warn_taken(""), "gse crc wrong after a loss");
  f[2][fl[2] - 6] ^= 1;
  gse_feed(&grx, f, fl, dup);
  CHECK((g_got == 0) && (warn_taken("a gse fragment past the length") == 1),
        "gse fragment twice, a fault");
  f[0][3] = 0;
  f[0][4] = 16;
  gse_feed(&grx, f, fl, one);
  CHECK(warn_taken("a gse first fragment of a pdu it holds whole") == 1,
        "gse first fragment too short");
  f[0][0] = 0xC0;
  f[0][1] = 100;
  gse_rx_frame(&grx, f[0], 20, 1, got_pdu, NULL);
  f[0][0] = 0x40;
  f[0][1] = 3;
  gse_rx_frame(&grx, f[0], 20, 1, got_pdu, NULL);
  CHECK(warn_taken("a gse packet it cannot read") == 2, "gse unreadable");
  gse_rx_flush(&grx);

  /* each step an alpdu of its own, its sequence number the next */
  for (i = 0; i < 2; i++)
    {
    memset(&rrx, 0, sizeof(rrx));
    memset(&tx, 0, sizeof(tx));
    rrx.who = 1;
    nb = rle_cut(&tx, b, bl, 1000, 400, i);
    CHECK(nb == 3, "rle ppdus %d", nb);
    g_got = 0;
    rle_feed(&rrx, b, bl, all);
    rle_cut(&tx, b, bl, 1000, 400, i);
    rle_feed(&rrx, b, bl, twice);
    n = warn_taken("an rle frag id started again");
    CHECK((g_got == 2) && (n == 1), "rle crc %d started twice, a fault: %d "
          "pdus, %d warnings", i, g_got, n);
    rle_cut(&tx, b, bl, 1000, 400, i);
    rle_feed(&rrx, b, bl, lost2);
    n = warn_taken("");
    CHECK((g_got == 3) && !n, "rle crc %d started twice after a loss: %d "
          "pdus, %d warnings", i, g_got, n);
    rle_cut(&tx, b, bl, 1000, 400, i);
    rle_feed(&rrx, b, bl, dup);
    n = warn_taken("an rle ppdu past the length");
    CHECK((g_got == 3) && (n == 1), "rle crc %d ppdu twice, a fault: %d "
          "pdus, %d warnings", i, g_got, n);
    rle_rx_flush(&rrx);
    }
  /* crc: a byte wrong; sequence: an alpdu missing, wrong unless lost */
  nb = rle_cut(&tx, b, bl, 1000, 400, 1);
  b[1][SAT_LABEL + 10] ^= 1;
  g_got = 0;
  rle_feed(&rrx, b, bl, all);
  CHECK((g_got == 0) && (warn_taken("an rle alpdu put back wrong") == 1),
        "rle crc wrong, a fault");
  rle_feed(&rrx, b, bl, lost3);
  CHECK((g_got == 0) && !warn_taken(""), "rle crc wrong after a loss");
  rle_rx_flush(&rrx);
  memset(&tx, 0, sizeof(tx));
  rle_cut(&tx, b, bl, 1000, 400, 0);
  rle_feed(&rrx, b, bl, all);
  rle_cut(&tx, b, bl, 1000, 400, 0);
  rle_cut(&tx, b, bl, 1000, 400, 0);
  g_got = 0;
  rle_feed(&rrx, b, bl, all);
  CHECK((g_got == 0) && (warn_taken("an rle alpdu put back wrong") == 1),
        "rle an alpdu missing, a fault");
  rle_cut(&tx, b, bl, 1000, 400, 0);
  rle_cut(&tx, b, bl, 1000, 400, 0);
  rle_feed(&rrx, b, bl, lost3);
  CHECK((g_got == 0) && !warn_taken(""), "rle an alpdu missing, lost");
  rle_cut(&tx, b, bl, 1000, 400, 0);
  rle_feed(&rrx, b, bl, all);
  CHECK(g_got == 1, "rle its sequence back: %d", g_got);
  b[0][SAT_LABEL + 2] = 0;
  b[0][SAT_LABEL + 3] = 0x20;
  rle_feed(&rrx, b, bl, one);
  CHECK(warn_taken("an rle first ppdu longer than its alpdu") == 1,
        "rle first ppdu longer than its alpdu");
  b[0][SAT_LABEL] = 0xC0;
  b[0][SAT_LABEL + 1] = 0x10;
  rle_rx_burst(&rrx, b[0], SAT_LABEL + 6, got_pdu, NULL);
  b[0][SAT_LABEL] = 0x7F;
  rle_rx_burst(&rrx, b[0], SAT_LABEL + 6, got_pdu, NULL);
  CHECK(warn_taken("an rle ppdu it cannot read") == 2, "rle unreadable");
  rle_rx_flush(&rrx);
}

/* every key at a scope it takes, then the state shown */
#define KEY(line, c) CHECK(!cnf(line, now) && (c), "key %s", line)

static void ts_keys(void)
{
  uint64_t now = 1000000;
  static char out[20000];
  char mc[] = "modcods=m.txt\n28 4.5 15.0\n27 4.4 14.0\n";
  char wf[] = "waveforms=w.txt\n3 0.9 1.0\n4 1.0 2.0\n";
  char fa[] = "st1 fade_up=f.txt\n0 1\n10 2\n";
  char de[] = "gw1 delay=d.txt\n0 5\n10 6\n";
  char is[] = "isl_delay=i.txt\n0 5\n10 6\n";
  char why[300];
  int n;
  g_item_tx_hook = hook_all;
  sat_init(2, 2);
  KEY("topology=mesh", g_sat.mesh == 1);
  KEY("fwd_ms=20", g_sat.fwd_ms == 20);
  KEY("rtn_ms=30", g_sat.rtn_ms == 30);
  KEY("sync=500", g_sat.sync_ms == 500);
  KEY("fwd_margin=1.5", g_sat.fwd_margin == 1.5);
  KEY("rtn_margin=2", g_sat.rtn_margin == 2);
  KEY("isl_delay=12", g_sat.isl_ms == 12);
  KEY("rle_crc=on", g_sat.rle_crc == 1);
  CHECK(!sat_cnf(mc, why, sizeof(why), now) &&
        !strcmp(g_sat.mc_file, "m.txt") && (mc_get(28)->esn0 == 15.0),
        "key modcods file %s", why);
  CHECK(!sat_cnf(wf, why, sizeof(why), now) &&
        !strcmp(g_sat.wf_file, "w.txt"), "key waveforms file %s", why);
  CHECK(!sat_cnf(fa, why, sizeof(why), now) &&
        (g_sat.st[1].rf.fup.kind == fade_file), "key fade file %s", why);
  CHECK(!sat_cnf(de, why, sizeof(why), now) && g_sat.spot[1].rf.dser,
        "key delay file %s", why);
  CHECK(!sat_cnf(is, why, sizeof(why), now) && g_sat.isl_ser,
        "key isl_delay file %s", why);
  KEY("gw1 up=10 down=12", (g_sat.spot[1].rf.up == 10) &&
      (g_sat.spot[1].rf.down == 12));
  KEY("gw1 fade_up=onoff:100:200:3", g_sat.spot[1].rf.fup.kind == fade_onoff);
  KEY("gw1 fade_down=tri:1000:4", g_sat.spot[1].rf.fdown.kind == fade_tri);
  KEY("st2 fade_up=2", g_sat.st[2].rf.fup.kind == fade_const);
  KEY("st2 fade_down=0", g_sat.st[2].rf.fdown.kind == fade_none);
  KEY("st1 min_cn=3", g_sat.st[1].rf.min_cn_on && (g_sat.st[1].rf.min_cn == 3));
  KEY("st2 min_cn=acm", !g_sat.st[2].rf.min_cn_on);
  KEY("st1 pcp_map=nm,nm,nm,nm,nm,nm,nm,be", g_sat.st[1].qos.map[7] == qos_be);
  KEY("st1 default_pcp=3", g_sat.st[1].qos.dflt == 3);
  KEY("st1 dscp=on", g_sat.st[1].qos.dscp == 1);
  KEY("st1 fifo=10,20,30,40,50", g_sat.st[1].qos.size[4] == 50);
  KEY("gw1 fwd_mode=bbframe rtn_mode=ip", (g_sat.spot[1].fwd_mode == md_bbframe)
      && (g_sat.spot[1].rtn_mode == md_ip));
  KEY("gw1 fwd_bw=20000 fwd_ro=0.2", (g_sat.spot[1].fwd_bw == 20000) &&
      (g_sat.spot[1].fwd_ro == 0.2));
  KEY("gw1 rtn_bw=8000 rtn_ro=0.25", (g_sat.spot[1].rtn_bw == 8000) &&
      (g_sat.spot[1].rtn_ro == 0.25));
  KEY("gw2 burst=1616", g_sat.spot[2].burst == 1616);
  KEY("gw1 fca=100", g_sat.spot[1].fca == 100);
  KEY("gw1 fwd_mc=1-20", g_sat.spot[1].fwd_mc_ok[20] &&
      !g_sat.spot[1].fwd_mc_ok[21]);
  KEY("gw1 rtn_wf=3-10", !g_sat.spot[1].rtn_wf_ok[11]);
  KEY("gw1 vcm=4:30:ef", g_sat.spot[1].nb_vcm == 1);
  KEY("gw1 fwd_groups=60,40 rtn_groups=50,50", g_sat.spot[1].fwd_grp[1] == 40);
  KEY("gw1 aloha_bw=1000", g_sat.spot[1].aloha_bw == 1000);
  KEY("gw1 aloha=dsa", g_sat.spot[1].aloha_dsa == 1);
  KEY("gw1 aloha_simu=4", (g_sat.spot[1].aloha_simu == 4) &&
      (g_sat.spot[1].aloha_simu_rep == 2));
  KEY("gw1 aloha_simu=3:3", g_sat.spot[1].aloha_simu_rep == 3);
  KEY("gw1 sa_frame=4", g_sat.spot[1].sa_frame == 4);
  KEY("gw1 isl=on", g_sat.spot[1].isl == 1);
  KEY("gw1 dama_simu=5:1:2:3:4:2", (g_sat.spot[1].sim_mode == sim_random) &&
      (g_sat.spot[1].nb_sim == 5));
  KEY("st2 spot=2", g_sat.st[2].spot == 2);
  KEY("st1 access=scpc", g_sat.st[1].access == acc_scpc);
  KEY("st2 access=aloha", g_sat.st[2].access == acc_aloha);
  KEY("st1 group=2", g_sat.st[1].group == 2);
  KEY("st2 power=off", g_sat.st[2].power == 0);
  KEY("cra=1000 rbdc=2000 vbdc=3000", g_sat.st[2].vbdc_max == 3000);
  KEY("st1 rbdc_inject=100", 1);
  KEY("st1 fifo_access=rbdc,vbdc,cra,aloha,rbdc",
      g_sat.st[1].fifo_acc[3] == fa_aloha);
  KEY("st1 msl=50", g_sat.st[1].msl == 50);
  KEY("st1 scpc_bw=2000", g_sat.st[1].scpc_bw == 2000);
  KEY("st1 scpc_ms=10", g_sat.st[1].scpc_ms == 10);
  KEY("st1 replicas=3", g_sat.st[1].replicas == 3);
  KEY("st1 sa_max=10", g_sat.st[1].sa_max == 10);
  KEY("st1 sa_timeout=20", g_sat.st[1].sa_timeout == 20);
  KEY("st1 sa_retry=5", g_sat.st[1].sa_retry == 5);
  KEY("st1 backoff=mimd", g_sat.st[1].boff == 2);
  KEY("st1 cw_max=100", g_sat.st[1].cw_max == 100);
  KEY("st1 cw_mult=4", g_sat.st[1].cw_mult == 4);
  run(&now, now + 200000);
  n = sat_show(out, sizeof(out));
  CHECK((n < (int) sizeof(out)) && strstr(out, "topology=mesh") &&
        strstr(out, "isl_delay=i.txt") && strstr(out, "modcods=m.txt") &&
        strstr(out, "waveforms=w.txt") && strstr(out, "rle_crc=on") &&
        strstr(out, "fade_up=onoff:100:200:3") &&
        strstr(out, "fade_down=tri:1000:4") && strstr(out, "fade_up=2") &&
        strstr(out, "fade_up=f.txt") && strstr(out, "delay_file=d.txt") &&
        strstr(out, "min_cn=3") && strstr(out, "default_pcp=3") &&
        strstr(out, "pcp_map=nm,nm,nm,nm,nm,nm,nm,be") &&
        strstr(out, "dscp=on") && strstr(out, "fifo=10,20,30,40,50") &&
        strstr(out, "fwd_groups=60,40,0,0 rtn_groups=50,50,0,0") &&
        strstr(out, "vcm=4:30:ef") && strstr(out, "up_modcod=") &&
        strstr(out, "dama_simu=5:1:2:3:4:2 simulated=5") &&
        strstr(out, "aloha_simu=3:3") && strstr(out, "fwd_mc=1-20") &&
        strstr(out, "rtn_wf=3-10") && strstr(out, "burst=1616") &&
        strstr(out, "st1 spot=1 access=scpc") && strstr(out, "group=2") &&
        strstr(out, "scpc_modcod=") && strstr(out, "st2 spot=2 access=aloha "
        "off") && strstr(out, "sa_ok=") && strstr(out, "mesh_ok=") &&
        strstr(out, "fifo_access=rbdc,vbdc,cra,aloha,rbdc"), "show:\n%s",
        out);
  n = sat_show(out, 100);
  CHECK((n >= 100) && (kerr_taken("show cut at 100 bytes") == 1),
        "show cut %d", n);
  n = ev_show(out, 60);
  CHECK((n >= 60) && (kerr_taken("show events cut at 60 bytes") == 1),
        "show events cut %d", n);
  KEY("modcods=default waveforms=default", !g_sat.mc_file[0] &&
      !g_sat.wf_file[0] && (mc_get(28)->esn0 == 16.05));
  KEY("gw1 delay=5 vcm=off dama_simu=off", !g_sat.spot[1].rf.dser &&
      !g_sat.spot[1].nb_vcm && !g_sat.spot[1].nb_sim);
  KEY("isl_delay=3", !g_sat.isl_ser);
  KEY("st2 power=on", g_sat.st[2].power);
  KEY("topology=star", !g_sat.mesh);
  warn_taken("");
  g_item_tx_hook = NULL;
}

/* what a cnf refuses, each with its reason */
static void ts_refusals(void)
{
  static const char *bad[] = {
    "gw9 cra=1", "st1 cra", "foo=1", "gw1 cra=1", "st1 fwd_bw=1000",
    "st1 topology=mesh", "", "st1", "cra=x.txt\n1 1\n",
    "cra=1 rbdc=2\n0 1\n", "st1 fade_up=f.txt\nbad\n",
    "st1 fade_up=f.txt\n5 1\n1 1\n", "st1 fade_up=f.txt\n0 99\n",
    "st1 fade_up=f.txt\n# none\n", "fade_up=onoff:0:1:3",
    "fade_up=tri:0:3", "fade_up=70", "gw1 delay=d.txt\nbad\n",
    "modcods=m.txt\n70 1 1\n", "modcods=m.txt\n# none\n", "modcods=nofile",
    "waveforms=w.txt\n13 5.0 1.0\n", "topology=ring", "gw1 fwd_mc=0-3",
    "gw1 rtn_wf=1-2", "st1 pcp_map=be,be", "st1 pcp_map=be,be,be,be,be,be,be,x",
    "st1 fifo=1,2,3", "st1 fifo=0,1,1,1,1", "st1 fifo_access=rbdc",
    "gw1 fwd_groups=0", "gw1 fwd_groups=x", "gw1 fwd_groups=50,60",
    "gw1 vcm=0:10:ef", "gw1 vcm=4:10:xx", "gw1 vcm=4:10:ef,5:10:ef",
    "gw1 vcm=4:60:ef,5:60:be", "gw1 vcm=1:1:nm,2:1:ef,3:1:sig,4:1:af,5:1:be",
    "gw1 aloha_simu=x", "gw1 aloha_simu=3:4", "gw1 aloha_simu=2000",
    "st1 min_cn=x", "st1 cra=-1", "fwd_ms=inf", "fwd_ms=200", "st2 spot=3",
    "gw1 aloha_bw=48000", "gw1 burst=1616 rtn_wf=3-12", "st1 group=2",
    "gw1 dama_simu=1:2", "gw1 dama_simu=t.txt\nSF0 BAD\n",
    "gw1 dama_simu=t.txt\nSF5 LOGOFF st1\nSF1 LOGOFF st1\n",
    "isl_delay=i.txt\n0 2000\n", "st1 cra=1.5", "gw1 delay=d.txt\n0 nan\n",
    "gw1 delay=d.txt\n0 10,5\n", "waveforms=w.txt\n3 nan 1\n",
    "waveforms=w.txt\n3 0.1 1\n", "fade_up=tri:2305843009213693952:3",
    "fade_up=onoff:2305843009213693952:2305843009213693952:3",
    "gw1 dama_simu=t.txt\nSF0 LOGON st40 rt=2000000000 rbdc=0 vbdc=0\n",
    NULL };
  char l[400];
  uint64_t now = 1000000;
  int i;
  sat_init(2, 2);
  for (i = 0; bad[i]; i++)
    CHECK(no(bad[i], now), "refused: %s", bad[i]);
  memset(l, 0, sizeof(l));
  for (i = 0; i < 33; i++)
    strcat(l, "cra=1 ");
  CHECK(no(l, now), "refused: 33 settings");
  memset(l, 'x', 200);
  memcpy(l, "fwd_ms=", 7);
  l[200] = 0;
  CHECK(no(l, now), "refused: a value too long");
}

/* the lines of the control link and their answers */
static void ts_diag(void)
{
  static char resp[49000];
  char l[200];
  uint64_t now = 1000000;
  sat_init(1, 1);
  snprintf(l, sizeof(l), "a2b_suidroot");
  CHECK(!item_diag(l, resp, sizeof(resp)) &&
        !strcmp(resp, "a2b_suidroot_ok selftest"), "diag suidroot %s", resp);
  snprintf(l, sizeof(l), "a2b_param_config 3 4 sat1 sat show");
  CHECK(!item_diag(l, resp, sizeof(resp)) &&
        !strncmp(resp, "a2b_param_config_ok 3 4 sat1 sat selftest", 41),
        "diag show %.80s", resp);
  run(&now, now + 2000000);
  snprintf(l, sizeof(l), "a2b_param_config 3 4 sat1 sat show events");
  CHECK(!item_diag(l, resp, sizeof(resp)) &&
        strstr(resp, "# events of the dama of sat selftest") &&
        strstr(resp, "LOGON st1"), "diag events %.200s", resp);
  snprintf(l, sizeof(l), "a2b_param_config 3 4 sat1 sat cra=10");
  CHECK(!item_diag(l, resp, sizeof(resp)) &&
        !strcmp(resp, "a2b_param_config_ok 3 4 sat1"), "diag cnf %s", resp);
  snprintf(l, sizeof(l), "a2b_param_config 3 4 sat1 sat foo=1");
  CHECK(!item_diag(l, resp, sizeof(resp)) &&
        !strncmp(resp, "a2b_param_config_ko 3 4 sat1 foo: not a setting", 47)
        && (kerr_taken("cnf refused, foo: not a setting") == 1),
        "diag cnf refused %s", resp);
  snprintf(l, sizeof(l), "sat_sky_on /proc/version");
  CHECK(!item_diag(l, resp, sizeof(resp)) &&
        !strncmp(resp, "sat_sky_ko selftest", 19) &&
        (kerr_taken("its capture did not start, /proc/version is no socket") == 1),
        "diag sky ko %s", resp);
  snprintf(l, sizeof(l), "sat_sky_off");
  CHECK(!item_diag(l, resp, sizeof(resp)) && !strcmp(resp, "sat_sky_ok selftest on=0"),
        "diag sky off %s", resp);
  snprintf(l, sizeof(l), "sat_bogus");
  CHECK(item_diag(l, resp, sizeof(resp)) &&
        (kerr_taken("a sigdiag it does not know: sat_bogus") == 1),
        "diag unknown");
}

/* the bounds: each crossed gives its warning */
static void ts_bounds(void)
{
  uint8_t f[1600];
  uint64_t now = 1000000;
  char *tr = (char *) malloc(60000), why[300];
  int i, n;
  g_item_tx_hook = hook_all;
  sat_init(1, 2);
  run(&now, 2000000);
  for (i = 0; i < 260; i++)
    {
    mk(f, 100, 0, 1, -1, -1);
    f[10] = (uint8_t) (i >> 8);
    f[11] = (uint8_t) i;
    sat_rx(0, f, 100, now);
    }
  CHECK(warn_taken("its mac table of 256 is full") == 4, "mac table full");
  learn(&now, 1, 2);
  CHECK(!cnf("gw1 fifo=1,1,1,1,1", now), "gw fifo cnf");
  for (i = 0; i < 6; i++)
    {
    mk(f, 1000, 1, 100, -1, -1);
    sat_rx(0, f, 1000, now);
    }
  CHECK(warn_taken("a gateway fifo is full") >= 4, "gw fifo full");
  CHECK(!cnf("gw1 fwd_groups=50,50 rtn_groups=50,50", now) &&
        !cnf("st2 group=2", now) && !cnf("gw1 fwd_groups=100", now),
        "groups cnf");
  mk(f, 1000, 2, 100, -1, -1);
  sat_rx(0, f, 1000, now);
  CHECK(warn_taken("a frame for a group of no forward share") == 1,
        "group of no share");
  CHECK(!cnf("gw1 fwd_groups=50,50 fifo=1000,1000,1000,1000,1000", now),
        "groups back");
  mk(f, 10, 1, 100, -1, -1);
  sat_rx(0, f, 10, now);
  sat_rx(side_st(1), f, SAT_ETH_MAX + 1, now);
  CHECK(warn_taken("a frame of a length no ethernet frame has") == 2,
        "lengths");
  CHECK(!cnf("st1 cra=1000000", now), "cra cnf");
  run(&now, now + 200000);
  CHECK(warn_taken("the cra of its terminals is more than the carrier") >= 1,
        "cra over the carrier");
  CHECK(!cnf("st1 cra=0 access=aloha", now), "aloha of no band cnf");
  run(&now, now + 3000000);
  mk(f, 500, 100, 1, -1, -1);
  sat_rx(side_st(1), f, 500, now);
  run(&now, now + 200000);
  CHECK(warn_taken("an aloha terminal on a spot of no aloha_bw") >= 1,
        "aloha of no band");
  CHECK(!cnf("st1 access=dama", now), "dama back");
  /* a trace: unknown terminals, volumes capped, 1000 simulated at most */
  CHECK(!cnf("gw1 dama_simu=t.txt\nSF0 LOGOFF st5\n", now), "trace logoff");
  run(&now, now + 100000);
  CHECK(warn_taken("a logoff of its trace for a terminal not logged on") == 1,
        "trace logoff of none");
  CHECK(!cnf("gw1 dama_simu=t.txt\nSF0 CR st6 cr=10 type=0\n", now),
        "trace cr");
  run(&now, now + 100000);
  CHECK(warn_taken("a request of its trace for a terminal not logged on") == 1,
        "trace cr of none");
  CHECK(!cnf("gw1 dama_simu=t.txt\nSF0 LOGON st7 rt=1 rbdc=1 vbdc=100\n"
             "SF1 CR st7 cr=5000 type=0\n", now), "trace vbdc");
  run(&now, now + 200000);
  CHECK((g_sat.spot[1].nb_sim == 1) && (g_sat.spot[1].sim[0].vbdc_vol <= 1000),
        "trace vbdc capped %g", g_sat.spot[1].sim[0].vbdc_vol);
  for (i = 0, n = snprintf(tr, 60000, "gw1 dama_simu=t.txt\n"); i < 1001; i++)
    n += snprintf(tr + n, 60000 - n, "SF0 LOGON st%d rt=1 rbdc=1 vbdc=1\n",
                  i + 1);
  CHECK(!sat_cnf(tr, why, sizeof(why), now), "trace 1001 %s", why);
  run(&now, now + 100000);
  CHECK((g_sat.spot[1].nb_sim == SAT_SIM_MAX) &&
        (warn_taken("its simulated terminals are 1000") == 1) &&
        (g_sat.spot[1].nb_ev == SAT_EVT_MAX), "simulated 1000: %d, events %d",
        g_sat.spot[1].nb_sim, g_sat.spot[1].nb_ev);
  CHECK(!cnf("gw1 dama_simu=off", now), "trace off");
  free(tr);
  /* the warning as it is logged, once in its 10 s */
  for (i = 0; i < 514; i++)
    __real_warn_bound("a warning of the selftest, logged once a station", i);
  __real_warn_bound("a warning of the selftest, logged once a station", 0);
  CHECK(kerr_taken("a warning of the selftest, logged once a station, 1 so "
                   "far") == 10, "warnings logged, 10 by the gate of the "
        "site in 10 s");
  /* the 505 held by the gate told in the log of the selftest, not at exit */
  kerr_gate_exit();
  CHECK(kerr_taken("505 line(s) of this site not logged") == 1,
        "the lines the gate held, told once");
  warn_taken("");
  g_item_tx_hook = NULL;
}

/* the capture on its socket, nobody there; what it refuses. Its receivers
   are in pcap_fan_check.c of debug */
static void ts_skysock(void)
{
  char path[100], why[200];
  uint64_t now = 1000000;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  g_sat.now = now;
  msg_mngt_init("selftest", IO_MAX_BUF_LEN);
  snprintf(path, sizeof(path), "/tmp/sat_selftest_sock_%d", getpid());
  CHECK(!sky_on(path, why, sizeof(why)) && sky_is_on() &&
        !sky_on(path, why, sizeof(why)) && !access(path, F_OK),
        "capture on %s", why);
  run(&now, 2500000);
  learn(&now, 1, 1);
  sky_off();
  CHECK((access(path, F_OK) != 0) && !sky_is_on(), "capture off, removed");
  CHECK(sky_on("/nonexistent/sat_sock", why, sizeof(why)) &&
        strstr(why, "No such file"), "socket of no directory: %s", why);
  g_item_tx_hook = NULL;
}

/* decoded on board: the isl, aloha, scpc, its fifos; losses of each link;
   periods late */
static void ts_regen(void)
{
  uint8_t f[1500];
  uint64_t now = 1000000;
  int i, k, n0, n1;
  g_item_tx_hook = hook_all;
  sat_init(1, 2);
  CHECK(!cnf("gw1 fwd_mode=ip rtn_mode=ip isl=on aloha_bw=4000", now) &&
        !cnf("st2 access=aloha", now), "regen cnf");
  run(&now, 3000000);
  learn(&now, 1, 2);
  zero();
  for (k = 0; k < 20; k++)
    {
    mk(f, 500, 1, 100, -1, -1);
    sat_rx(0, f, 500, now);
    mk(f, 300, 100, 2, -1, -1);
    sat_rx(side_st(2), f, 300, now);
    run(&now, now + 50000);
    }
  run(&now, now + 1000000);
  CHECK((g_n[side_st(1)] >= 20) && (g_n[0] > 0) && g_sat.st[2].c_sa_ok,
        "regen: %d to st1 behind the isl, %d of aloha to gw1",
        g_n[side_st(1)], g_n[0]);
  CHECK(!cnf("st1 access=scpc", now), "regen scpc cnf");
  run(&now, now + 3000000);
  n0 = g_n[0];
  for (k = 0; k < 20; k++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 20000);
    }
  run(&now, now + 1000000);
  CHECK(g_n[0] - n0 >= 20, "regen: %d of scpc to gw1", g_n[0] - n0);
  CHECK(!cnf("st1 access=dama", now) && !cnf("gw1 fifo=1,1,1,1,1", now),
        "regen fifos of one");
  run(&now, now + 3000000);
  for (i = 0; i < 200; i++)
    {
    mk(f, 1000, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 1000, now);
    }
  run(&now, now + 2000000);
  CHECK(warn_taken("an on board fifo is full") > 0, "regen: on board fifo "
        "full");
  CHECK(!cnf("gw1 fifo=1000,1000,1000,1000,1000 fade_down=60", now),
        "regen feeder faded");
  for (i = 0; i < 20; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 20000);
    }
  CHECK(g_sat.spot[1].c_fdr_lost > 0, "regen: feeder lost");
  CHECK(!cnf("gw1 fade_down=0 fwd_mode=transparent rtn_mode=transparent "
             "isl=off", now) && !cnf("st1 fade_up=40", now), "rtn faded");
  run(&now, now + 1000000);
  for (i = 0; i < 20; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 20000);
    }
  CHECK(g_sat.st[1].c_rtn_lost > 0, "rtn lost");
  CHECK(!cnf("st1 fade_up=0", now) && !cnf("topology=mesh", now) &&
        !cnf("st2 access=dama fade_down=40", now), "mesh faded");
  run(&now, now + 3000000);
  n1 = (int) g_sat.st[2].c_mesh_lost;
  for (i = 0; i < 20; i++)
    {
    mk(f, 300, 2, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 20000);
    }
  CHECK((int) g_sat.st[2].c_mesh_lost > n1, "mesh lost");
  now += 10000000;
  sat_tick(now);
  CHECK(warn_taken("late by 20 periods") >= 2, "periods late");
  g_item_tx_hook = NULL;
}

/* frames of st1 after bursts lost on board: the first alpdu cut thrown
   away by its sequence number, TS 103 179 7.2, none by its crc */
static void seq_gap(int crc)
{
  uint8_t f[100];
  uint64_t now = 1000000, r0;
  int i, k;
  sat_init(1, 1);
  /* waveform 3 alone: a frame of 98 bytes always in pieces */
  CHECK(!cnf(crc ? "rle_crc=on" : "rle_crc=off", now) &&
        !cnf("gw1 rtn_wf=3", now), "seq gap crc");
  run(&now, 2000000);
  learn(&now, 1, 1);
  CHECK(!cnf("fwd_mode=bbframe rtn_mode=bbframe", now) &&
        !cnf("st1 fade_up=30", now), "seq gap faded");
  for (k = 0; k < 2; k++)
    {
    zero();
    r0 = g_reasm_drop;
    for (i = 0; i < 5; i++)
      {
      mk(f, 98, 100, 1, -1, -1);
      sat_rx(side_st(1), f, 98, now);
      run(&now, now + (k ? 50000 : 200000));
      }
    run(&now, now + 1000000);
    if (!k)
      CHECK(!cnf("st1 fade_up=0", now) &&
            !cnf("fwd_mode=transparent rtn_mode=transparent", now),
            "seq gap back");
    run(&now, now + 2000000);
    }
  CHECK((g_n[0] == 4 + crc) && (g_reasm_drop - r0 == (uint64_t) (1 - crc)),
        "seq gap rle_crc=%d: %d of 5 after, %lu thrown away", crc, g_n[0],
        (g_reasm_drop - r0));
}

/* mesh, frames of 1000 to st2 on a cra of 100 kb/s: after st1 restarted in
   the middle of an alpdu, and after rle_crc on a while, none lost */
static void seq_restart(void)
{
  uint8_t f[1000];
  uint64_t now = 1000000, r0;
  int i, k;
  sat_init(1, 2);
  CHECK(!cnf("topology=mesh", now) && !cnf("st1 cra=100 rbdc=0", now),
        "seq restart cnf");
  run(&now, 3000000);
  learn(&now, 1, 2);
  for (k = 0; k < 4; k++)
    {
    if (k == 1)
      {
      mk(f, 1000, 2, 1, -1, -1);
      sat_rx(side_st(1), f, 1000, now);
      run(&now, now + 60000);
      CHECK(g_sat.st[1].rle[qos_be].pk != NULL,
            "seq restart: no alpdu in progress");
      CHECK(!cnf("st1 power=off", now), "seq restart off");
      run(&now, now + 500000);
      CHECK(!cnf("st1 power=on", now), "seq restart on");
      run(&now, now + 2000000);
      }
    else if (k)
      CHECK(!cnf(k == 2 ? "rle_crc=on" : "rle_crc=off", now),
            "seq restart crc");
    zero();
    r0 = g_reasm_drop;
    for (i = 0; i < 5; i++)
      {
      mk(f, 1000, 2, 1, -1, -1);
      sat_rx(side_st(1), f, 1000, now);
      run(&now, now + 300000);
      }
    run(&now, now + 2000000);
    CHECK((g_n[side_st(2)] == 5) && (g_reasm_drop == r0),
          "seq restart %d: %d of 5, %lu thrown away", k, g_n[side_st(2)],
          (g_reasm_drop - r0));
    }
}

static void ts_seq(void)
{
  g_item_tx_hook = hook_all;
  seq_gap(0);
  seq_gap(1);
  seq_restart();
  g_item_tx_hook = NULL;
}

/* aloha under load: replicas collided, packets and holes given up, each
   backoff; replicas at a carrier gone */
static void ts_holes(void)
{
  static const char *boff[] = { "eied", "mimd", "beb" };
  uint8_t f[300];
  uint64_t now = 1000000;
  char l[100];
  int i, k, n;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("gw1 aloha_bw=4000 aloha_simu=150:2", now) &&
        !cnf("st1 access=aloha sa_retry=0 sa_max=20", now), "holes cnf");
  run(&now, 3000000);
  learn(&now, 1, 1);
  for (k = 0; k < 3; k++)
    {
    snprintf(l, sizeof(l), "st1 backoff=%s", boff[k]);
    CHECK(!cnf(l, now), "holes %s", l);
    for (i = 0; i < 20; i++)
      {
      mk(f, 300, 100, 1, -1, -1);
      sat_rx(side_st(1), f, 300, now);
      run(&now, now + 50000);
      }
    run(&now, now + 2000000);
    }
  CHECK(g_sat.st[1].c_sa_coll && g_sat.st[1].c_sa_drop && g_sat.st[1].c_sa_ok,
        "holes: %lu collided, %lu given up, %lu acked", g_sat.st[1].c_sa_coll,
        g_sat.st[1].c_sa_drop, g_sat.st[1].c_sa_ok);
  CHECK(!cnf("st1 sa_timeout=1", now), "holes timeout short");
  for (i = 0; i < 5; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    }
  run(&now, now + 2000000);
  CHECK(warn_taken("an aloha ack of a packet given up") >= 1,
        "holes: acks after their timeout");
  CHECK(!cnf("gw1 aloha_simu=0", now) && !cnf("st1 sa_timeout=10", now),
        "holes no load");
  run(&now, now + 3000000);
  n = g_n[0];
  for (i = 0; i < 20; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 100000);
    }
  run(&now, now + 3000000);
  CHECK(g_n[0] - n == 20, "holes: after the packets given up, %d of 20 "
        "put back", g_n[0] - n);
  for (i = 0; i < 20; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    }
  run(&now, now + 300000);
  CHECK(!cnf("gw1 aloha_bw=0", now), "holes carrier gone");
  run(&now, now + 1000000);
  CHECK(warn_taken("aloha replicas for a carrier of no slot now") >= 1,
        "holes: replicas at a carrier gone");
  warn_taken("an aloha terminal on a spot of no aloha_bw");
  g_item_tx_hook = NULL;
}

/* a hole waits as long as its terminal retries, backoffs included: none
   given up, none lost */
static void ts_hole_wait(void)
{
  uint8_t f[300];
  uint64_t now = 1000000;
  int i, n;
  g_item_tx_hook = hook_all;
  sat_init(1, 1);
  CHECK(!cnf("gw1 aloha_bw=4000", now) &&
        !cnf("st1 access=aloha sa_retry=20 sa_max=20 cw_max=200", now),
        "hole wait cnf");
  run(&now, 3000000);
  learn(&now, 1, 1);
  CHECK(!cnf("gw1 aloha_simu=300:2", now), "hole wait load");
  n = g_n[0];
  for (i = 0; i < 40; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 50000);
    }
  run(&now, now + 2000000);
  CHECK(!cnf("gw1 aloha_simu=0", now), "hole wait no load");
  run(&now, now + 600000000);
  CHECK(g_sat.st[1].c_sa_coll && !g_sat.st[1].c_sa_drop && (g_n[0] - n == 40),
        "hole wait: %lu collided, %lu given up, %d of 40 put back",
        g_sat.st[1].c_sa_coll, g_sat.st[1].c_sa_drop, g_n[0] - n);
  /* packets on their way at a reset: lost with it, the ids afresh */
  for (i = 0; i < 10; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    }
  run(&now, now + 100000);
  CHECK(!cnf("st1 access=dama", now) && !cnf("st1 access=aloha", now),
        "hole wait reset");
  run(&now, now + 5000000);
  n = g_n[0];
  for (i = 0; i < 10; i++)
    {
    mk(f, 300, 100, 1, -1, -1);
    sat_rx(side_st(1), f, 300, now);
    run(&now, now + 100000);
    }
  run(&now, now + 3000000);
  CHECK(g_n[0] - n == 10, "hole wait: after a reset, %d of 10 put back",
        g_n[0] - n);
  g_item_tx_hook = NULL;
}

int main(int argc, char **argv)
{
  (void) argc;
  g_keep = argv[1];
  selftest_start();
  RUN(ts_faults);
  RUN(ts_keys);
  RUN(ts_refusals);
  RUN(ts_diag);
  RUN(ts_bounds);
  RUN(ts_skysock);
  RUN(ts_regen);
  RUN(ts_seq);
  RUN(ts_holes);
  RUN(ts_hole_wait);
  RUN(ts_crc);
  RUN(ts_tables);
  RUN(ts_gse);
  RUN(ts_rle);
  RUN(ts_bbhdr);
  RUN(ts_fsch);
  RUN(ts_sa_frame);
  RUN(ts_dama);
  RUN(ts_crdsa);
  RUN(ts_fade);
  RUN(ts_dq);
  RUN(ts_cnf);
  RUN(ts_system);
  RUN(ts_rate);
  RUN(ts_modes);
  RUN(ts_topology);
  RUN(ts_qos);
  RUN(ts_ip_return);
  RUN(ts_ip_forward);
  RUN(ts_ip_spots);
  RUN(ts_ip_shared);
  RUN(ts_vcm);
  RUN(ts_frag);
  RUN(ts_groups);
  RUN(ts_sim);
  RUN(ts_power);
  RUN(ts_mincn);
  RUN(ts_access);
  RUN(ts_inject);
  RUN(ts_full);
  RUN(ts_isl_file);
  RUN(ts_sky);
  return selftest_end();
}

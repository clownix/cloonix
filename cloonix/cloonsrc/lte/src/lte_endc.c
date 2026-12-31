/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* EN-DC of TS 37.340, option 3a: an lte the master node, one of its
   en-gnbs the secondary node over X2. Event B1 of TS 36.331 5.5.4.7 in
   the measurements of each ue; on its report the enb asks the gnb (SgNB
   Addition of TS 36.423 8.7.4) and gives the ue its cell, rnti and
   preamble in a reconfiguration; the leg of the ue, its side of the nr,
   reaches the gnb by a random access on that preamble; the default
   bearer goes down through the gnb by an E-RAB modification of TS 36.413
   8.2.4, under the keys of S-KgNB of TS 33.401 E.2.4. The leg lost, the
   failure of the secondary cell group of TS 36.331 5.6.13, the bearer
   back on the enb, what the gnb held forwarded to it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

#define ADD_US 1000000ULL
#define B1_EVERY_MS 1024
#define DL_KOS_MAX 100

const t_rat *g_rat_item = &g_rat_lte;

int cell_gnb(int c)
{
  return (c > g_lte.nb_enb - g_lte.nb_gnb) && (c <= g_lte.nb_enb);
}

/* the number of a cell among its kind: gnb1 the first en-gnb */
int gnb_k(int c)
{
  return cell_gnb(c) ? c - (g_lte.nb_enb - g_lte.nb_gnb) : c;
}

const char *cell_name(int c, char *s, int len)
{
  snprintf(s, len, "%s%d", cell_gnb(c) ? "gnb" : g_rat_item->cell,
           gnb_k(c));
  return s;
}

/* the ue of a leg, u itself else */
int ue_main(int u)
{
  return ((u > g_lte.nb_ue) && (u <= g_lte.nb_uex)) ? g_lte.ue[u].of : u;
}

/* the index cell c serves ue u under: its leg at a gnb */
int ue_at(int c, int u)
{
  return (cell_gnb(c) && (u >= 1) && (u <= g_lte.nb_ue)) ?
         g_lte.ue[u].leg : u;
}

void rat_cell(int c)
{
  g_rat = cell_gnb(c) ? &g_rat_nr : g_rat_item;
}

void rat_ue(int u)
{
  g_rat = (u > g_lte.nb_ue) ? &g_rat_nr : g_rat_item;
}

void rat_item(void)
{
  g_rat = g_rat_item;
}

static void leg_clear(int l)
{
  t_ue *lg = &(g_lte.ue[l]);
  int k;
  for (k = 0; k < LTE_NB_LC; k++)
    rb_free(&(lg->rb[k]));
  pq_flush(&(lg->ulq));
  memset(lg, 0, sizeof(t_ue));
}

/* the en-gnbs: n78 of tdd, DDDSU, 20 MHz at 15 kHz, on the site of the
   enb of their number; the leg of each ue, off */
void endc_init(void)
{
  int c, u, l, nb_lte = g_lte.nb_enb - g_lte.nb_gnb;
  t_enb *e, *site;
  g_lte.endc = (g_lte.nb_gnb > 0);
  g_lte.b1 = -110.0;
  g_lte.nb_uex = g_lte.nb_ue;
  for (c = nb_lte + 1; c <= g_lte.nb_enb; c++)
    {
    e = &(g_lte.enb[c]);
    site = &(g_lte.enb[1 + (c - nb_lte - 1) % nb_lte]);
    e->nr = 1;
    e->x = site->x;
    e->y = site->y;
    e->band = 78;
    e->earfcn = nr_band_arfcn(78);
    snprintf(e->tdd, sizeof(e->tdd), "DDDSU");
    e->tdd_n = 5;
    e->bw10 = 200;
    e->nprb = nr_nprb_of_bw(20, 0);
    e->beams = 1;
    }
  if (!g_lte.nb_gnb)
    return;
  g_lte.nb_uex = 2 * g_lte.nb_ue;
  for (u = 1; u <= g_lte.nb_ue; u++)
    {
    l = g_lte.nb_ue + u;
    leg_clear(l);
    g_lte.ue[l].id = l;
    g_lte.ue[l].of = u;
    g_lte.ue[l].beam = -1;
    g_lte.ue[l].rrc = rrc_off;
    g_lte.ue[u].leg = l;
    }
}

/* each 10 ms, after the losses of the ues: those of a leg its ue's, its
   beam its own */
void leg_radio(int l)
{
  t_ue *lg = &(g_lte.ue[l]), *ue = &(g_lte.ue[lg->of]);
  memcpy(lg->pl, ue->pl, sizeof(lg->pl));
  memcpy(lg->gbest, ue->gbest, sizeof(lg->gbest));
  memcpy(lg->bbest, ue->bbest, sizeof(lg->bbest));
}

static void leg_off(int l)
{
  t_ue *lg = &(g_lte.ue[l]);
  int k;
  for (k = 0; k < LTE_NB_LC; k++)
    rb_free(&(lg->rb[k]));
  ue_mac_reset(l);
  lg->power = 0;
  lg->rrc = rrc_off;
  lg->cell = 0;
  lg->rnti = 0;
  lg->tc_rnti = 0;
  lg->t310 = 0;
  lg->qout_ms = 0;
  lg->qin_ms = 0;
}

/* the secondary cell group gone: what waited on the drb of the leg to
   the queue of its ue, for the drb of the lte; the leg off */
static void scg_gone(int u, int why)
{
  t_ue *ue = &(g_lte.ue[u]);
  int l = ue->leg;
  t_pq q;
  t_pk *pk;
  ev_add(ev_scg_release, u, ue->scg_cell, why);
  ue->scg = 0;
  ue->scg_cell = 0;
  ue->b1_cell = 0;
  ue->b1_sent = 0;
  memset(&q, 0, sizeof(q));
  q.max = LTE_RLC_Q + 8;
  g_rat = &g_rat_nr;
  rb_unwrap(&(g_lte.ue[l].rb[LTE_DRB]), LTE_DRB, &q);
  leg_off(l);
  rat_item();
  while ((pk = pq_get(&q)) != NULL)
    if (pq_put(&(ue->ulq), pk))
      {
      free(pk);
      warn_bound("the packets of a ue waiting for its connection are at "
                 "their most, one is dropped", u);
      lte_lost();
      }
}

/* the failure of the secondary cell group, the enb told by an
   SCGFailureInformationNR when connected */
void leg_fail(int l, int why)
{
  t_ue *lg = &(g_lte.ue[l]);
  int u = lg->of, g = lg->cell;
  uint8_t m[2];
  if (!lg->power)
    return;
  KTRC("%s %s: ue%d lost its secondary cell group at gnb%d, cause %d",
       get_item_kind(), get_item_name(), u, gnb_k(g), why);
  g_lte.ue[u].scg_lost += 1;
  scg_gone(u, why);
  if (g_lte.ue[u].rrc == rrc_conn)
    {
    m[0] = (uint8_t) gnb_k(g);
    m[1] = (uint8_t) why;
    ue_dcch(u, rr_scg_fail, m, 2);
    }
}

/* the secondary cell group released by the enb, or with the connection */
void ue_scg_release(int u, int why)
{
  t_ue *ue = &(g_lte.ue[u]);
  if ((!ue->leg) || (!g_lte.ue[ue->leg].power))
    return;
  scg_gone(u, why);
}

int ue_scg_up(int u)
{
  t_ue *ue = &(g_lte.ue[u]), *lg;
  if ((ue->scg != 2) || (!ue->leg))
    return 0;
  lg = &(g_lte.ue[ue->leg]);
  return lg->power && (lg->rrc == rrc_conn) && (lg->ra == ra_none) &&
         lg->rb[LTE_DRB].on;
}

/* a packet of the default bearer up the leg */
void ue_scg_ip(int u, uint8_t *ip, int len)
{
  t_ue *lg = &(g_lte.ue[g_lte.ue[u].leg]);
  g_rat = &g_rat_nr;
  rb_send(&(lg->rb[LTE_DRB]), LTE_DRB, ip, len, g_lte.now);
  rat_item();
}

/* event B1: an en-gnb above the threshold and its hysteresis for the time
   to trigger, its report again each B1_EVERY_MS while no group comes */
void ue_b1(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t m[3];
  double best = -1000;
  int c, n = 0;
  if ((!ue->b1_on) || ue->scg || (!ue->leg))
    return;
  for (c = 1; c <= g_lte.nb_enb; c++)
    if (cell_gnb(c) && g_lte.enb[c].power &&
        (ue->rsrp[c] > ue->b1_thr + g_lte.hyst) && (ue->rsrp[c] > best))
      {
      best = ue->rsrp[c];
      n = c;
      }
  if (!n)
    {
    ue->b1_cell = 0;
    ue->b1_sent = 0;
    return;
    }
  if (n != ue->b1_cell)
    {
    ue->b1_cell = n;
    ue->b1_t = g_lte.now;
    ue->b1_sent = 0;
    }
  if (g_lte.now < ue->b1_t + (uint64_t) (ue->b1_sent ? B1_EVERY_MS :
                                          g_lte.ttt) * 1000)
    return;
  m[0] = (uint8_t) gnb_k(n);
  put16(m + 1, (int) lround(best * 10.0) & 0xffff);
  ue_dcch(u, rr_meas_nr, m, 3);
  ue->b1_sent = 1;
  ue->b1_t = g_lte.now;
}

/* the secondary cell group of a reconfiguration: gnb<k>, rnti, preamble
   and the counter of S-KgNB; the leg on its drb, its random access */
void ue_scg_add(int u, uint8_t *p, int len)
{
  t_ue *ue = &(g_lte.ue[u]), *lg;
  int l = ue->leg, g = (len >= 1) ? g_lte.nb_enb - g_lte.nb_gnb + p[0] : 0;
  if ((len < 5) || (!l) || (!cell_gnb(g)))
    {
    warn_bound("a secondary cell group of a bad length or cell, ignored", u);
    return;
    }
  lg = &(g_lte.ue[l]);
  if (lg->power)
    ue_scg_release(u, 0);
  ue->scg_count = p[4];
  skgnb_of(ue->kenb, ue->scg_count, ue->skgnb);
  lg->power = 1;
  lg->cell = g;
  lg->rnti = get16(p + 1);
  lg->rrc = rrc_ho;
  lg->rrc_t = g_lte.now;
  lg->fading = ue->fading;
  lg->rlf_on = ue->rlf_on;
  lg->rlf_off = ue->rlf_off;
  lg->rlf_t0 = ue->rlf_t0;
  ue_fad_init(lg, lg->fading);
  g_rat = &g_rat_nr;
  ue_mac_reset(l);
  rb_init(&(lg->rb[LTE_DRB]), LTE_DRB, 0, l, ue_deliver, lg);
  pdcp_keys(&(lg->rb[LTE_DRB].pdcp), ue->skgnb, g_lte.eea, 0);
  lg->rb[LTE_DRB].pdcp.nosdap = 1;
  ue_ra_start(l, p[3]);
  rat_item();
  ue->scg = 1;
  ue->scg_cell = g;
}

/* each tti of a leg: its random access done, the secondary cell group
   up; then its radio link, t310 on its sinr, its rlc */
void leg_tti(int l)
{
  t_ue *lg = &(g_lte.ue[l]), *ue = &(g_lte.ue[lg->of]);
  t_pk *pk;
  if (!lg->power)
    return;
  if (lg->rrc == rrc_ho)
    {
    if (g_lte.now > lg->rrc_t + ADD_US)
      leg_fail(l, 3);
    return;
    }
  if (lg->rrc != rrc_conn)
    return;
  if (ue->scg == 1)
    {
    ue->scg = 2;
    ue->scg_add += 1;
    ev_add(ev_scg_add, lg->of, lg->cell, 0);
    KTRC("%s %s: ue%d at gnb%d, its secondary cell group up",
         get_item_kind(), get_item_name(), lg->of, gnb_k(lg->cell));
    while (ue_scg_up(lg->of) && ((pk = pq_get(&(ue->ulq))) != NULL))
      {
      ue_scg_ip(lg->of, pk->d, pk->len);
      free(pk);
      }
    }
  if (lg->rb[LTE_DRB].on && lg->rb[LTE_DRB].rlc.fail)
    {
    leg_fail(l, 4);
    return;
    }
  if (radio_link_lost(l))
    leg_fail(l, 1);
}

/* the enb */

/* a report of B1 of gnb<k>: the gnb asked, S-KgNB of its counter, the
   uplink teid of the default bearer */
void enb_meas_nr(int c, t_ctx *x, uint8_t *p, int len)
{
  uint8_t key[32];
  int g;
  if ((len < 3) || (!g_lte.endc) || (x->state != cx_conn) || x->sn ||
      x->ho_pending || x->rlf_t || (x->step != 5) || (!x->teid_ul))
    return;
  g = g_lte.nb_enb - g_lte.nb_gnb + p[0];
  if ((!cell_gnb(g)) || (!g_lte.enb[g].power))
    return;
  x->sn = 1;
  x->sn_cell = g;
  x->sn_count = (x->sn_count + 1) & 0xff;
  skgnb_of(x->kenb, x->sn_count, key);
  s1_send(x2_sgnb_add, c, g, x->ue, x->sn_count, 0, x->teid_ul, key, 32);
}

/* the gnb took the ue: its cell, rnti and preamble to the ue */
static void enb_sn_ack(int c, int g, int u, int rnti, int pre,
                       uint32_t teid)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  uint8_t m[6];
  if ((!x) || (x->state != cx_conn) || (x->sn != 1) || (x->sn_cell != g))
    {
    KTRC("%s %s: ue%d, an addition at gnb%d no longer awaited, released",
         get_item_kind(), get_item_name(), u, gnb_k(g));
    s1_send(x2_sgnb_release, c, g, u, 0, 0, 0, NULL, 0);
    return;
    }
  x->sn = 2;
  x->sn_teid = teid;
  m[0] = 32;
  m[1] = (uint8_t) gnb_k(g);
  put16(m + 2, rnti);
  m[4] = (uint8_t) pre;
  m[5] = (uint8_t) x->sn_count;
  enb_dcch(x, rr_reconf, m, 6);
}

/* the reconfiguration of the ue complete: the gnb told, the default bearer
   down through it */
void enb_sn_done(int c, t_ctx *x)
{
  x->sn = 3;
  s1_send(x2_sgnb_reconf, c, x->sn_cell, x->ue, 0, 0, 0, NULL, 0);
  s1_send(s1_erab_mod, c, 0, x->ue, x->sn_cell, 0, x->sn_teid, NULL, 0);
}

/* the secondary node released: the gnb told, the bearer back down the
   enb, the ue told unless it said it itself */
void enb_sn_release(int c, t_ctx *x, int tell_ue)
{
  uint8_t m = 64;
  int was = x->sn;
  if (!was)
    return;
  x->sn = 0;
  s1_send(x2_sgnb_release, c, x->sn_cell, x->ue, 0, 0, 0, NULL, 0);
  if (was == 3)
    s1_send(s1_erab_mod, c, 0, x->ue, 0, 0, x->teid_dl, NULL, 0);
  if (tell_ue && (x->state == cx_conn))
    enb_dcch(x, rr_reconf, &m, 1);
  x->sn_cell = 0;
}

/* an SCGFailureInformationNR of the ue */
void enb_scg_fail(int c, t_ctx *x, uint8_t *p, int len)
{
  if (!x->sn)
    return;
  KTRC("%s %s: ue%d says its secondary cell group failed at gnb%d, cause "
       "%d", get_item_kind(), get_item_name(), x->ue,
       gnb_k(x->sn_cell), (len >= 2) ? p[1] : 0);
  enb_sn_release(c, x, 0);
}

/* the gnb */

/* an SgNB Addition Request: a context of S-KgNB on the leg, its drb on the
   uplink teid of the enb's, its own teid down, a dedicated preamble */
static void gnb_sn_add(int g, int c, int u, uint8_t *key, int len,
                       uint32_t teid_ul)
{
  t_ctx *x;
  int l = g_lte.ue[u].leg;
  if ((len < 32) || (!l) || (!g_lte.enb[g].power))
    {
    s1_send(x2_sgnb_release_req, g, c, u, 1, 0, 0, NULL, 0);
    return;
    }
  x = ctx_new(g, l, rnti_alloc(g));
  x->state = cx_ho_in;
  x->state_t = g_lte.now;
  x->ho_peer = c;
  memcpy(x->kenb, key, 32);
  x->teid_ul = teid_ul;
  rb_init(&(x->rb[LTE_DRB]), LTE_DRB, 1, l, ctx_deliver, x);
  pdcp_keys(&(x->rb[LTE_DRB].pdcp), x->kenb, g_lte.eea, 0);
  x->rb[LTE_DRB].pdcp.nosdap = 1;
  x->step = 5;
  x->teid_dl = g_lte.teid_next++;
  s1_send(x2_sgnb_add_ack, g, c, u, x->rnti, 52 + (l % 12), x->teid_dl,
          NULL, 0);
}

/* the first uplink of the leg decoded: connected at the gnb */
void gnb_ue_connected(int g, t_ctx *x)
{
  x->state = cx_conn;
  x->state_t = g_lte.now;
  x->act_t = g_lte.now;
  KTRC("%s %s: ue%d reached gnb%d", get_item_kind(), get_item_name(),
       ue_main(x->ue), gnb_k(g));
}

/* the release: what the drb held to the enb, the context forwarding what
   is still on its way, then freed */
static void gnb_sn_release(int g, int u)
{
  t_ctx *x;
  t_pq q;
  t_pk *pk;
  int l = g_lte.ue[u].leg;
  if ((!l) || ((x = g_lte.enb[g].ctx[l]) == NULL) ||
      (x->state == cx_ho_out))
    return;
  memset(&q, 0, sizeof(q));
  q.max = LTE_RLC_Q + 8;
  rb_unwrap(&(x->rb[LTE_DRB]), LTE_DRB, &q);
  while ((pk = pq_get(&q)) != NULL)
    {
    s1_send(x2_fwd, g, x->ho_peer, u, 0, 0, 0, pk->d, pk->len);
    free(pk);
    }
  x->state = cx_ho_out;
  x->state_t = g_lte.now;
}

/* each tti of a gnb: an addition never reached, a leg lost as the cell
   sees it, the release toward the enb; a forwarding context freed */
void gnb_tti(int g)
{
  t_enb *e = &(g_lte.enb[g]);
  t_ctx *x;
  int u;
  for (u = 1; u <= g_lte.nb_uex; u++)
    {
    if ((x = e->ctx[u]) == NULL)
      continue;
    if ((x->state == cx_gone) && (g_lte.now >= x->gone_t))
      ctx_free(x);
    else if ((x->state == cx_ho_out) &&
             (g_lte.now > x->state_t + S1_US(4) + 20000))
      ctx_free(x);
    else if ((x->state == cx_ho_in) &&
             (g_lte.now > x->state_t + 2 * ADD_US))
      {
      KTRC("%s %s: ue%d never reached gnb%d, its addition dropped",
           get_item_kind(), get_item_name(), ue_main(u), gnb_k(g));
      s1_send(x2_sgnb_release_req, g, x->ho_peer, ue_main(u), 2, 0, 0, NULL,
              0);
      gnb_sn_release(g, ue_main(u));
      }
    else if ((x->state == cx_conn) && (!x->rlf_t))
      {
      if ((x->dl_kos >= DL_KOS_MAX) || rb_failed(x->rb))
        {
        x->rlf_t = 1;
        s1_send(x2_sgnb_release_req, g, x->ho_peer, ue_main(u), 3, 0, 0,
                NULL, 0);
        }
      }
    }
}

/* endc= and b1= of the item: off, every secondary node released; the
   threshold to each connected ue in a reconfiguration */
void endc_set(int on, double b1)
{
  t_ctx *x;
  uint8_t m[2];
  int c, u;
  g_lte.endc = on;
  g_lte.b1 = b1;
  for (c = 1; c <= g_lte.nb_enb; c++)
    for (u = 1; (u <= g_lte.nb_ue) && (!cell_gnb(c)); u++)
      if (((x = g_lte.enb[c].ctx[u]) != NULL) && (x->state == cx_conn) &&
          (x->step == 5))
        {
        if (!on)
          enb_sn_release(c, x, 1);
        if ((x->sn == 0) || (x->sn == 3))
          {
          m[0] = 128;
          m[1] = (uint8_t) (int) lround(b1 + 156.0);
          enb_dcch(x, rr_reconf, m, on ? 2 : 1);
          }
        }
}

/* the core */

/* an E-RAB Modification Indication: the default bearer down the gnb of
   cell, or back down the enb */
static void mme_erab_mod(int c, int u, int cell, uint32_t teid)
{
  t_emm *m = &(g_lte.emm[u]);
  if ((u < 1) || (u > g_lte.nb_ue) || (m->state != emm_reg) || (!m->s1) ||
      (m->dl_enb != c))
    {
    warn_bound("an e-rab modification of a ue its enb does not serve, "
               "ignored", u);
    return;
    }
  m->scg = cell;
  m->teid_scg = cell ? teid : 0;
  s1_send(s1_erab_mod_cfm, c, 0, u, cell, 0, 0, NULL, 0);
}

/* the messages of en-dc, at their cell or the core, under its rat */
void endc_s1_rx(t_s1 *m)
{
  t_ctx *x;
  switch (m->kind)
    {
    case x2_sgnb_add:
      rat_cell(m->peer);
      gnb_sn_add(m->peer, m->enb, m->ue, m->d, m->len, m->teid);
      break;
    case x2_sgnb_add_ack:
      rat_cell(m->peer);
      enb_sn_ack(m->peer, m->enb, m->ue, m->v1, m->v2, m->teid);
      break;
    case x2_sgnb_reconf:
      break;
    case x2_sgnb_release:
      rat_cell(m->peer);
      gnb_sn_release(m->peer, m->ue);
      break;
    case x2_sgnb_release_req:
      rat_cell(m->peer);
      x = g_lte.enb[m->peer].ctx[m->ue];
      if (x && x->sn && (x->sn_cell == m->enb))
        enb_sn_release(m->peer, x, 1);
      break;
    case s1_erab_mod:
      rat_item();
      mme_erab_mod(m->enb, m->ue, m->v1, m->teid);
      break;
    case s1_erab_mod_cfm:
      break;
    default:
      KERR("ERROR %s %s: an en-dc message of kind %d", get_item_kind(),
           get_item_name(), m->kind);
    }
  rat_item();
}

/* what a ue of an lte with en-gnbs shows of its nr side */
int endc_show_ue(int u, char *out, int n, int len)
{
  static const char *w[] = { "off", "adding", "up" };
  t_ue *ue = &(g_lte.ue[u]), *lg = &(g_lte.ue[ue->leg]);
  n += snprintf(out + n, len - n, " endc=%s", w[(ue->scg >= 0) &&
                (ue->scg <= 2) ? ue->scg : 0]);
  if (ue->scg)
    n += snprintf(out + n, len - n, " gnb=%d nr_rnti=0x%x nr_rsrp=%.1f "
                  "nr_sinr=%.1f", gnb_k(ue->scg_cell), lg->rnti,
                  ue->rsrp[ue->scg_cell],
                  lg->power ? dl_sinr(ue->leg, ue->scg_cell, 0) : -100.0);
  n += snprintf(out + n, len - n, " scg_add=%lu scg_lost=%lu", ue->scg_add,
                ue->scg_lost);
  return n;
}

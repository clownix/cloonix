/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The system: gateways (one per spot) and terminals, the satellite between,
   the hops with their delays, the c/n of each frame at its receiver; per
   spot and direction the satellite is transparent, regenerates BBFrames, or
   regenerates at ip level, switching frames on board. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "sat.h"

t_sat g_sat;

static int side_of_gw(int spot)
{
  return spot - 1;
}

int side_of_st(int tal)
{
  return g_sat.nb_gw + tal - 1;
}

/* the station of a side as warn_bound names it */
static int side_who(int side)
{
  return (side < g_sat.nb_gw) ? -(side + 1) : side - g_sat.nb_gw + 1;
}

static int fwd_regen(int spot)
{
  return g_sat.spot[spot].fwd_mode != md_transparent;
}

static int rtn_regen(int spot)
{
  return g_sat.spot[spot].rtn_mode != md_transparent;
}

static int spot_robust(int spot)
{
  return mc_required(g_sat.spot[spot].fwd_mc_ok, -1000.0);
}

static void node_defaults(t_node *n)
{
  memset(n, 0, sizeof(t_node));
  n->up = 20.0;
  n->down = 20.0;
  n->delay_ms = 125.0;
}

static void st_defaults(t_st *s, int tal)
{
  int i;
  memset(s, 0, sizeof(t_st));
  s->tal = tal;
  s->gse_rx.who = tal;
  s->rle_rx.who = tal;
  s->scpc_rx.who = tal;
  s->sa_rle_rx.who = tal;
  s->obp_rle.who = tal;
  s->obp_scpc.who = tal;
  for (i = 0; i <= SAT_MAX_ST; i++)
    s->mesh_rx[i].who = i;
  s->spot = 1;
  s->access = acc_dama;
  s->group = 1;
  s->power = 1;
  node_defaults(&(s->rf));
  qos_defaults(&(s->qos));
  s->cra = 3000;
  s->msl = 23;
  s->scpc_bw = 2000;
  s->scpc_ms = 5;
  s->replicas = 2;
  s->sa_max = 3;
  s->sa_timeout = 10;
  s->sa_retry = 5;
  s->boff = boff_beb;
  s->cw_max = 64;
  s->cw_mult = 2;
  s->cw = 1;
  s->fwd_mc = spot_robust(1);
  s->scpc_mc = s->fwd_mc;
  s->rtn_wf = 3;
  pq_init(s->q, s->qos.size);
  fsch_init(&(s->scpc), s->q);
}

/* the shares of the groups and of the vcm parts; the fifos of the spot
   of its fifo= sizes, those on board too */
void spot_groups(t_spot *p)
{
  int g, v;
  pq_resize(p->obq, p->qos.size);
  pq_resize(p->fdq, p->qos.size);
  for (g = 0; g < SAT_NB_GRP; g++)
    {
    pq_resize(p->fq[g], p->qos.size);
    p->fsch[g].q = p->fq[g];
    }
  for (v = 0; v < SAT_NB_VCM; v++)
    {
    pq_resize(p->vcm[v].q, p->qos.size);
    p->vcm[v].fsch.q = p->vcm[v].q;
    }
}

static void spot_defaults(t_spot *p)
{
  int g, v;
  memset(p, 0, sizeof(t_spot));
  node_defaults(&(p->rf));
  qos_defaults(&(p->qos));
  p->fwd_mode = md_transparent;
  p->rtn_mode = md_transparent;
  p->fwd_bw = 54000;
  p->fwd_ro = 0.35;
  p->rtn_bw = 48000;
  p->rtn_ro = 0.20;
  p->burst = 536;
  p->sa_frame = 3;
  p->aloha_simu_rep = 2;
  memset(p->fwd_mc_ok + 1, 1, 28);
  memset(p->rtn_wf_ok + 3, 1, 20);
  p->fwd_grp[0] = 100;
  p->rtn_grp[0] = 100;
  for (g = 0; g < SAT_NB_GRP; g++)
    {
    pq_init(p->fq[g], p->qos.size);
    fsch_init(&(p->fsch[g]), p->fq[g]);
    }
  for (v = 0; v < SAT_NB_VCM; v++)
    {
    pq_init(p->vcm[v].q, p->qos.size);
    fsch_init(&(p->vcm[v].fsch), p->vcm[v].q);
    }
  pq_init(p->obq, p->qos.size);
  fsch_init(&(p->obp), p->obq);
  pq_init(p->fdq, p->qos.size);
  fsch_init(&(p->fdr), p->fdq);
  p->obp_rx.who = -(int) (p - g_sat.spot);
  p->fdr_rx.who = p->obp_rx.who;
  /* a terminal hears its group, the vcm parts and the satellite: one
     count of GSE frag ids for them */
  for (g = 0; g < SAT_NB_GRP; g++)
    p->fsch[g].fragp = &(p->frag_next);
  for (v = 0; v < SAT_NB_VCM; v++)
    p->vcm[v].fsch.fragp = &(p->frag_next);
  p->obp.fragp = &(p->frag_next);
  p->up_mc = mc_robust();
  p->fdr_mc = mc_robust();
}

/* the terminal starts again: what it sent and what is on its way is lost,
   its rle afresh at every receiver of its bursts */
void sat_reset_st(t_st *s)
{
  int i;
  sat_lost();
  for (i = 0; i < SAT_NB_QOS; i++)
    {
    free(s->rle[i].pk);
    memset(&(s->rle[i]), 0, sizeof(t_rle_tx));
    }
  fsch_free(&(s->scpc));
  gse_rx_flush(&(s->gse_rx));
  gse_rx_flush(&(s->scpc_rx));
  gse_rx_flush(&(s->obp_scpc));
  rle_rx_flush(&(s->rle_rx));
  rle_rx_flush(&(s->sa_rle_rx));
  rle_rx_flush(&(s->obp_rle));
  for (i = 0; i <= SAT_MAX_ST; i++)
    rle_rx_flush(&(s->mesh_rx[i]));
  for (i = 1; i <= g_sat.nb_st; i++)
    rle_rx_flush(&(g_sat.st[i].mesh_rx[s->tal]));
  for (i = 0; i < 64; i++)
    {
    s->sa[i].used = 0;
    buf_unref(s->sa_hold[i]);
    s->sa_hold[i] = NULL;
    }
  s->sa_next = 0;
  s->sa_gone = 0;
  s->sa_id = 0;
  s->reset_t = g_sat.now;
  s->state = s->power ? st_logon_sent : st_off;
  s->logon_t = 0;
  s->gw_logged = 0;
  s->alloc_slots = 0;
  s->ttp_new = 0;
  s->rbdc_nprev = 0;
  s->rbdc_req = 0;
  s->vbdc_vol = 0;
  s->fwd_mc = spot_robust(s->spot);
  s->scpc_mc = s->fwd_mc;
}

void sat_init(int nb_gw, int nb_st)
{
  static int again;
  int i;
  /* zeros at its start: not written, a terminal not there takes no memory */
  if (again++)
    memset(&g_sat, 0, sizeof(t_sat));
  table_default(0);
  table_default(1);
  g_sat.nb_gw = nb_gw;
  g_sat.nb_st = nb_st;
  g_sat.fwd_ms = 10;
  g_sat.rtn_ms = 26.5;
  g_sat.sync_ms = 1000;
  for (i = 1; i <= nb_gw; i++)
    spot_defaults(&(g_sat.spot[i]));
  for (i = 1; i <= nb_st; i++)
    {
    st_defaults(&(g_sat.st[i]), i);
    g_sat.st[i].state = st_logon_sent;
    }
}

static void hop_put(t_dq *q, t_it *it, uint64_t delay, const char *what,
                    int who)
{
  if (dq_put(q, it, g_sat.now + delay))
    {
    warn_bound(what, who);
    sat_lost();
    it_free(it);
    }
}

static uint64_t isl_delay(void)
{
  double ms = g_sat.isl_ms;
  if (g_sat.isl_ser)
    ms = ser_at(g_sat.isl_ser, (double) ((g_sat.now > g_sat.isl_t0) ?
                g_sat.now - g_sat.isl_t0 : 0) / 1000000.0);
  return (uint64_t) (ms * 1000.0);
}

static void hop_st_up(t_st *s, t_it *it)
{
  hop_put(&(s->rf.q_up), it, node_delay(&(s->rf), g_sat.now),
          "a terminal uplink holds its most, a transmission is lost", s->tal);
}

static void hop_st_down(t_st *s, t_it *it)
{
  hop_put(&(s->rf.q_down), it, node_delay(&(s->rf), g_sat.now),
          "a terminal downlink holds its most, a transmission is lost",
          s->tal);
}

static void hop_gw_up(t_spot *p, int spot, t_it *it)
{
  hop_put(&(p->rf.q_up), it, node_delay(&(p->rf), g_sat.now),
          "a gateway uplink holds its most, a transmission is lost", -spot);
}

static void hop_gw_down(t_spot *p, int spot, t_it *it)
{
  hop_put(&(p->rf.q_down), it, node_delay(&(p->rf), g_sat.now),
          "a gateway downlink holds its most, a transmission is lost", -spot);
}

/* down to a gateway, behind the inter satellite link when it is */
static void hop_sat_gw(t_spot *p, int spot, t_it *it)
{
  if (p->isl)
    hop_put(&(p->q_isl_rtn), it, isl_delay(),
            "an inter satellite link holds its most, a frame is lost", -spot);
  else
    hop_gw_down(p, spot, it);
}

static t_it *ctl_new(t_st *s, int ctl, int v1, int v2, double x)
{
  t_it *it = it_new(it_ctl, s->spot, s->tal);
  it->ctl = ctl;
  it->v1 = v1;
  it->v2 = v2;
  it->x = x;
  return it;
}

static void ctl_to_gw(t_st *s, int ctl, int v1, int v2, double x)
{
  hop_st_up(s, ctl_new(s, ctl, v1, v2, x));
}

static void ctl_to_st(t_st *s, int ctl, int v1, int v2, int v3, double x)
{
  t_it *it = ctl_new(s, ctl, v1, v2, x);
  it->v3 = v3;
  hop_gw_up(&(g_sat.spot[s->spot]), s->spot, it);
}

/* from the on board processor straight down */
static void ctl_sat_to_st(t_st *s, int ctl, int v1)
{
  t_it *it = ctl_new(s, ctl, v1, 0, 0);
  it->obp = 1;
  hop_st_down(s, it);
}

static double mc_thr(t_it *it)
{
  if ((it->kind == it_burst) || (it->kind == it_sa))
    return wf_get(it->mc)->esn0;
  return mc_get(it->mc)->esn0;
}

/* the least c/n a receiver decodes: the threshold of the modcod, or its
   own constant */
static double rx_thr(t_node *n, t_it *it)
{
  return n->min_cn_on ? n->min_cn : mc_thr(it);
}

/* the data field of a BBFrame to its receiver; bad: a header it cannot
   read */
static void bbf_rx(t_it *it, t_gse_rx *rx, int me, t_pdu_cb *cb, void *ctx,
                   const char *bad)
{
  int len;
  if (bbf_check(it->buf->d, it->buf->len, &len))
    warn_bound(bad, rx->who);
  else
    gse_rx_frame(rx, it->buf->d + SAT_BBHDR, len, me, cb, ctx);
}

/* 1 when its receiver at this c/n decodes it; counted, captured, a replica
   of an aloha once its frame is resolved */
static int heard(t_it *it, int kind, int link, int who, double cn, double thr,
                 uint64_t *ok, uint64_t *lost)
{
  int hit = !(cn < thr);
  *(hit ? ok : lost) += 1;
  if (!hit)
    sat_lost();
  if ((!hit) || (kind != sk_sa))
    sky_rx(it, kind, link, hit ? vd_ok : vd_lost, who, cn, thr);
  return hit;
}

/* a BBFrame of a terminal is of its scpc carrier */
static int sky_kind(t_it *it)
{
  if (it->kind == it_burst)
    return sk_burst;
  if (it->kind == it_sa)
    return sk_sa;
  if (it->kind == it_ctl)
    return sk_ctl;
  return it->st ? sk_scpc : sk_bbf;
}

/* the forward link: one BBFrame to every terminal of the spot */
static void fanout(t_it *it)
{
  t_st *s;
  int i;
  if (it->kind == it_ctl)
    {
    hop_st_down(&(g_sat.st[it->st]), it);
    return;
    }
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    s = &(g_sat.st[i]);
    if (s->spot == it->spot)
      hop_st_down(s, it_copy(it));
    }
  it_free(it);
}

/* the station a mac of a spot is behind, NULL when none is known */
static t_mac *mac_find(t_spot *p, uint8_t *mac)
{
  int i;
  if (mac[0] & 1)
    return NULL;
  for (i = 0; i < SAT_NB_MAC; i++)
    if (p->mac[i].used && (!memcmp(p->mac[i].mac, mac, 6)))
      return &(p->mac[i]);
  return NULL;
}

/* the station of the spot a destination is behind, NULL for all, for a mac
   not known, or for a terminal gone to another spot */
static t_mac *mac_dst(int spot, uint8_t *mac)
{
  t_mac *m = mac_find(&(g_sat.spot[spot]), mac);
  if (m && (m->tal != SAT_GW_TAL) && (g_sat.st[m->tal].spot != spot))
    return NULL;
  return m;
}

/* the source of a frame from the lan of a station of the spot; the oldest
   goes when the table is full */
static void mac_learn(t_spot *p, int spot, uint8_t *mac, int tal)
{
  t_mac *m = mac_find(p, mac);
  int i, old = 0;
  if (mac[0] & 1)
    return;
  if (!m)
    {
    for (i = 0; i < SAT_NB_MAC; i++)
      {
      if (!p->mac[i].used)
        break;
      if (p->mac[i].t < p->mac[old].t)
        old = i;
      }
    if (i == SAT_NB_MAC)
      {
      warn_bound("its mac table of 256 is full, the oldest goes", -spot);
      i = old;
      }
    m = &(p->mac[i]);
    m->used = 1;
    memcpy(m->mac, mac, 6);
    }
  m->tal = tal;
  m->t = g_sat.now;
}

/* a frame for the gateway fifos: the vcm part of its class, else the
   fifo of the group of its terminal, group 1 for all */
static void gw_enqueue(t_spot *p, int spot, t_pk *pk)
{
  t_pq *q = NULL;
  int v, g = 0;
  for (v = 0; v < p->nb_vcm; v++)
    if (p->vcm[v].qos == pk->qos)
      q = &(p->vcm[v].q[pk->qos]);
  if (!q)
    {
    if ((pk->dst > 0) && (pk->dst <= g_sat.nb_st))
      g = g_sat.st[pk->dst].group - 1;
    if (!p->fwd_grp[g])
      {
      warn_bound("a frame for a group of no forward share, dropped", -spot);
      free(pk);
      return;
      }
    q = &(p->fq[g][pk->qos]);
    }
  if (pq_put(q, pk))
    {
    warn_bound("a gateway fifo is full, a frame is dropped", -spot);
    free(pk);
    }
}

/* on board: a frame for the downlink of a spot, to its terminals or its
   gateway */
static void obp_put(t_spot *p, int spot, t_pq *q, uint8_t *pdu, int len,
                    int src, int dst)
{
  int qos = qos_of_frame(&(p->qos), pdu, len);
  t_pk *pk = pk_for(pdu, len, src, dst, qos);
  if (pq_put(&(q[qos]), pk))
    {
    warn_bound("an on board fifo is full, a frame is dropped", -spot);
    free(pk);
    }
}

/* the spot and station a mac is behind, over all spots, 0 when none: a
   terminal first, then the gateway of spot, then any gateway; gateways on
   one lan learn each other's terminals behind themselves */
static int mac_any(int spot, uint8_t *mac, int *tal)
{
  t_mac *m;
  int k, gw = 0;
  for (k = 1; k <= g_sat.nb_gw; k++)
    if ((m = mac_dst(k, mac)) != NULL)
      {
      if (m->tal != SAT_GW_TAL)
        {
        *tal = m->tal;
        return k;
        }
      if ((!gw) || (k == spot))
        gw = k;
      }
  *tal = SAT_GW_TAL;
  return gw;
}

/* the switch on board, ip: a terminal of any spot, the lan of a gateway, or
   for all and not known the stations of the spot it comes from */
static void obp_switch(int spot, int src, uint8_t *pdu, int len)
{
  t_spot *from = &(g_sat.spot[spot]);
  int tal = 0, k;
  if (len < 14)
    {
    warn_bound("a frame put back on board shorter than an ethernet header, "
               "dropped", -spot);
    return;
    }
  from->c_obp_pk += 1;
  k = mac_any(spot, pdu, &tal);
  if (k && (tal != SAT_GW_TAL))
    {
    if (tal != src)
      obp_put(&(g_sat.spot[k]), k, g_sat.spot[k].obq, pdu, len, src, tal);
    }
  else if (k)
    {
    if ((src != SAT_GW_TAL) || (k != spot))
      obp_put(&(g_sat.spot[k]), k, g_sat.spot[k].fdq, pdu, len, src,
              SAT_GW_TAL);
    }
  else
    {
    if (src != SAT_GW_TAL)
      obp_put(from, spot, from->fdq, pdu, len, src, SAT_GW_TAL);
    obp_put(from, spot, from->obq, pdu, len, src, SAT_BCAST);
    }
}

typedef struct t_obpctx
{
  int spot;
  int src;
} t_obpctx;

static void obp_pdu(int src, uint8_t *pdu, int len, void *ctx)
{
  t_obpctx *c = (t_obpctx *) ctx;
  (void) src;
  obp_switch(c->spot, c->src, pdu, len);
}

/* fwd_mode=ip: a BBFrame of the gateway decoded on board, its frames put
   back whole and switched */
static void obp_gw_frame(t_spot *p, int spot, t_it *it)
{
  t_obpctx c = { spot, SAT_GW_TAL };
  sky_rx(it, sk_bbf, lk_up, vd_ok, SAT_OBP, it->cn_up, mc_thr(it));
  bbf_rx(it, &(p->obp_rx), -1, obp_pdu, &c,
         "a BBFrame with a bad header on board, skipped");
  it_free(it);
}

static void sa_collect(t_spot *p, int spot, t_it *it);

/* rtn_mode=ip: a burst, an scpc BBFrame or an aloha replica of a terminal
   decoded on board */
static void obp_st_frame(t_spot *p, int spot, t_st *s, t_it *it)
{
  t_obpctx c = { spot, s->tal };
  if (it->kind == it_sa)
    {
    sa_collect(p, spot, it);
    return;
    }
  sky_rx(it, sky_kind(it), lk_up, vd_ok, SAT_OBP, it->cn_up, mc_thr(it));
  if (it->kind == it_burst)
    rle_rx_burst(&(s->obp_rle), it->buf->d, it->buf->len, obp_pdu, &c);
  else
    bbf_rx(it, &(s->obp_scpc), -1, obp_pdu, &c,
           "an scpc BBFrame with a bad header on board, skipped");
}

/* at the satellite, from a gateway: lost on the uplink when regenerated
   under its threshold, switched on board at ip level, else sent down */
static void sat_fwd(t_it *it)
{
  t_spot *p = &(g_sat.spot[it->spot]);
  it->cn_up = node_cn_up(&(p->rf), g_sat.now);
  /* the c/n is measured, the frame decoded or not */
  if ((it->kind == it_bbf) && (p->fwd_mode == md_ip))
    {
    p->up_cn = it->cn_up;
    p->up_cn_known = 1;
    }
  if ((it->kind == it_bbf) && fwd_regen(it->spot) && (it->cn_up < mc_thr(it)))
    {
    p->c_fwd_drop += 1;
    sat_lost();
    sky_rx(it, sk_bbf, lk_up, vd_uplink, SAT_OBP, it->cn_up, mc_thr(it));
    it_free(it);
    return;
    }
  if (p->isl)
    hop_put(&(p->q_isl_fwd), it, isl_delay(),
            "an inter satellite link holds its most, a frame is lost",
            -it->spot);
  else if ((it->kind == it_bbf) && (p->fwd_mode == md_ip))
    obp_gw_frame(p, it->spot, it);
  else
    fanout(it);
}

/* mesh: a dama burst down to every other terminal of its spot */
static void mesh_fanout(t_it *it)
{
  t_st *s;
  int i;
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    s = &(g_sat.st[i]);
    if ((i != it->st) && (s->spot == it->spot))
      hop_st_down(s, it_copy(it));
    }
}

/* at the satellite, from a terminal */
static void sat_rtn(t_it *it)
{
  t_st *s = &(g_sat.st[it->st]);
  t_spot *p = &(g_sat.spot[it->spot]);
  it->cn_up = node_cn_up(&(s->rf), g_sat.now);
  if ((it->kind != it_ctl) && rtn_regen(it->spot) &&
      (it->cn_up < mc_thr(it)))
    {
    /* measured on board: the waveform follows the fade */
    s->rtn_cn = it->cn_up;
    s->rtn_cn_known = 1;
    s->c_rtn_lost += 1;
    sat_lost();
    sky_rx(it, sky_kind(it), lk_up, vd_uplink, SAT_OBP, it->cn_up,
           mc_thr(it));
    it_free(it);
    return;
    }
  if ((it->kind != it_ctl) && (p->rtn_mode == md_ip))
    {
    s->rtn_cn = it->cn_up;
    s->rtn_cn_known = 1;
    s->c_rtn_ok += 1;
    obp_st_frame(p, it->spot, s, it);
    it_free(it);
    return;
    }
  if (g_sat.mesh && (it->kind == it_burst))
    mesh_fanout(it);
  hop_sat_gw(p, it->spot, it);
}

static void st_lan(t_st *s, uint8_t *pdu, int len)
{
  item_tx(side_of_st(s->tal), pdu, len);
  s->c_rx_pk += 1;
  s->c_rx_bytes += len;
}

/* what a terminal sent comes back to it with all the others: dropped */
static void deliver_st(int src, uint8_t *pdu, int len, void *ctx)
{
  t_st *s = (t_st *) ctx;
  if (len < 14)
    warn_bound("a frame put back shorter than an ethernet header, dropped",
               s->tal);
  else if (src != s->tal)
    st_lan(s, pdu, len);
}

static void st_ctl(t_st *s, t_it *it)
{
  switch (it->ctl)
    {
    case ctl_logon_resp:
      if (s->state == st_logon_sent)
        {
        s->state = st_on;
        s->sac_t = g_sat.now;
        s->scpc_t = g_sat.now;
        }
      break;
    case ctl_ttp:
      s->ttp_slots = it->v1;
      s->ttp_wf = it->v2;
      s->ttp_new = 1;
      break;
    case ctl_sa_ack:
      sa_agent_ack(s, it->v1);
      break;
    case ctl_cni:
      if (!isnan(it->x))
        s->scpc_mc = mc_required(g_sat.spot[s->spot].fwd_mc_ok,
                                 it->x - g_sat.rtn_margin);
      break;
    default:
      KERR("ERROR sat %s st%d: a control %d it does not know",
           get_item_name(), s->tal, it->ctl);
    }
}

/* mesh: a frame of another terminal, for all, for a mac of this lan, or
   for a mac the spot does not know, as a switch floods it */
static void mesh_pdu(int src, uint8_t *pdu, int len, void *ctx)
{
  t_st *s = (t_st *) ctx;
  t_mac *m;
  (void) src;
  if (len < 14)
    {
    warn_bound("a frame of a mesh put back shorter than an ethernet header, "
               "dropped", s->tal);
    return;
    }
  m = mac_dst(s->spot, pdu);
  if ((!m) || (m->tal == s->tal))
    st_lan(s, pdu, len);
}

/* mesh: the burst of another terminal of the spot, at the c/n of its
   uplink and of this downlink */
static void st_mesh_rx(t_st *s, t_it *it)
{
  double cn = node_cn_down(&(s->rf), g_sat.now), thr = rx_thr(&(s->rf), it);
  if (!rtn_regen(it->spot))
    cn = node_cn_total(&(s->rf), it->cn_up, cn);
  if (heard(it, sk_burst, lk_mesh, s->tal, cn, thr, &(s->c_mesh_ok),
            &(s->c_mesh_lost)))
    {
    if (s->state == st_on)
      rle_rx_burst(&(s->mesh_rx[it->st]), it->buf->d, it->buf->len,
                   mesh_pdu, s);
    else
      sat_lost();
    }
  it_free(it);
}

/* the c/n of every reception of the gateway, control included, goes in the
   next SAC; a terminal off hears nothing */
static void st_rx(t_st *s, t_it *it)
{
  double cn = node_cn_down(&(s->rf), g_sat.now);
  int link = it->obp ? lk_obp : lk_fwd;
  if (!s->power)
    {
    sat_lost();
    it_free(it);
    return;
    }
  if (it->kind == it_burst)
    {
    st_mesh_rx(s, it);
    return;
    }
  if ((!it->obp) && (!fwd_regen(it->spot)))
    cn = node_cn_total(&(s->rf), it->cn_up, cn);
  s->fwd_cn_seen = cn;
  s->fwd_cn_known = 1;
  if (it->kind == it_ctl)
    {
    sky_rx(it, sk_ctl, link, vd_ok, s->tal, cn, 0);
    st_ctl(s, it);
    it_free(it);
    return;
    }
  /* a BBFrame with a packet for it or for all */
  if ((it->dmask & ((1u << s->tal) | (1u << SAT_BCAST))) &&
      heard(it, sk_bbf, link, s->tal, cn, rx_thr(&(s->rf), it),
            &(s->c_fwd_ok), &(s->c_fwd_lost)))
    {
    if (s->state == st_on)
      bbf_rx(it, &(s->gse_rx), s->tal, deliver_st, s,
             "a BBFrame with a bad header, skipped");
    else
      sat_lost();
    }
  it_free(it);
}

/* heard: a dama burst of a mesh, every terminal of the spot has it; obp:
   the frames go to the switch on board */
typedef struct t_gwctx
{
  t_spot *p;
  int spot;
  t_st *s;
  int heard;
  int obp;
} t_gwctx;

/* back to the terminals of the spot, from its source terminal */
static void gw_relay(t_gwctx *c, uint8_t *pdu, int len, int dst)
{
  gw_enqueue(c->p, c->spot, pk_for(pdu, len, c->s->tal, dst,
                                   qos_of_frame(&(c->p->qos), pdu, len)));
}

static void gw_lan(t_spot *p, int spot, uint8_t *pdu, int len)
{
  item_tx(side_of_gw(spot), pdu, len);
  p->c_rx_bytes += len;
}

/* at the gateway: for a mac behind a terminal, back to it (star) or
   nowhere (heard); for a mac of its lan, to its lan; for all or for a mac
   the spot does not know, to its lan and back to all (star) */
static void gw_pdu(int src, uint8_t *pdu, int len, void *ctx)
{
  t_gwctx *c = (t_gwctx *) ctx;
  t_mac *m;
  (void) src;
  if (len < 14)
    {
    warn_bound("a frame of a terminal put back shorter than an ethernet "
               "header, dropped", c->s->tal);
    return;
    }
  if (c->obp)
    {
    obp_switch(c->spot, c->s->tal, pdu, len);
    return;
    }
  m = mac_dst(c->spot, pdu);
  if (m && (m->tal != SAT_GW_TAL))
    {
    if ((!c->heard) && (m->tal != c->s->tal))
      gw_relay(c, pdu, len, m->tal);
    return;
    }
  gw_lan(c->p, c->spot, pdu, len);
  if ((!m) && (!c->heard))
    gw_relay(c, pdu, len, SAT_BCAST);
}

static void gw_ctl(t_spot *p, int spot, t_st *s, t_it *it)
{
  int sync_sf = (int) (g_sat.sync_ms / g_sat.rtn_ms);
  switch (it->ctl)
    {
    case ctl_logon_req:
      if (!s->gw_logged)
        {
        s->gw_logged = 1;
        s->fwd_mc = spot_robust(spot);
        s->rbdc_req = 0;
        s->vbdc_vol = 0;
        s->sync_t = g_sat.now;
        ev_add(p, ev_logon, s->tal, s->cra, s->rbdc_max, s->vbdc_max);
        }
      ctl_to_st(s, ctl_logon_resp, s->group, 0, 0, 0);
      break;
    case ctl_logoff:
      if (s->gw_logged)
        ev_add(p, ev_logoff, s->tal, 0, 0, 0);
      s->gw_logged = 0;
      s->alloc_slots = 0;
      s->rbdc_req = 0;
      s->vbdc_vol = 0;
      break;
    case ctl_sac:
      if (!s->gw_logged)
        break;
      if (!isnan(it->x))
        s->fwd_mc = mc_required(p->fwd_mc_ok, it->x - g_sat.fwd_margin);
      s->rbdc_req = it->v1;
      s->rbdc_expire = p->sf + sync_sf + 1;
      s->vbdc_vol += it->v2;
      if (s->vbdc_vol > 10.0 * s->vbdc_max)
        s->vbdc_vol = 10.0 * s->vbdc_max;
      if (s->access == acc_dama)
        ev_add(p, ev_cr, s->tal, it->v1, 1, 0);
      if (it->v2 > 0)
        ev_add(p, ev_cr, s->tal, it->v2, 0, 0);
      break;
    default:
      KERR("ERROR sat %s gw%d: a control %d it does not know",
           get_item_name(), spot, it->ctl);
    }
}

static void sa_process(t_spot *p, int spot);

static void sa_collect(t_spot *p, int spot, t_it *it)
{
  int frame = it->ctl;
  t_sa_rx *r;
  if (p->nb_sa_rx && (frame > p->sa_rx_frame))
    sa_process(p, spot);
  if (p->nb_sa_rx && (frame < p->sa_rx_frame))
    {
    g_sat.st[it->st].c_sa_coll += 1;
    return;
    }
  if (!p->nb_sa_rx)
    {
    p->sa_rx_frame = frame;
    p->sa_rx_due = g_sat.now + (uint64_t) (p->sa_frame * g_sat.rtn_ms * 1000);
    }
  if (p->nb_sa_rx >= 3 * SAT_SA_MAX_SLOTS)
    {
    warn_bound("an aloha frame holds its most replicas, one is lost", -spot);
    sat_lost();
    return;
    }
  if (!p->sa_rx)
    p->sa_rx = item_alloc(3 * SAT_SA_MAX_SLOTS * sizeof(t_sa_rx));
  r = &(p->sa_rx[p->nb_sa_rx]);
  r->st = it->st;
  r->id = it->v1;
  r->slot = it->v2;
  r->seq = it->seq;
  r->sent = it->sent;
  r->cn = it->cn_up;
  r->buf = buf_ref(it->buf);
  p->nb_sa_rx += 1;
}

static void gw_feeder_pdu(int src, uint8_t *pdu, int len, void *ctx)
{
  t_gwctx *c = (t_gwctx *) ctx;
  (void) src;
  if (len < 14)
    warn_bound("a frame of the feeder put back shorter than an ethernet "
               "header, dropped", -c->spot);
  else
    gw_lan(c->p, c->spot, pdu, len);
}

/* the feeder of an ip return: BBFrames of the satellite down to the
   gateway, decoded at the c/n of its downlink, for its lan */
static void gw_feeder_rx(t_spot *p, int spot, t_it *it)
{
  t_gwctx c = { p, spot, NULL, 0, 0 };
  p->fdr_cn = node_cn_down(&(p->rf), g_sat.now);
  p->fdr_cn_known = 1;
  if (heard(it, sk_bbf, lk_feeder, SAT_GW_TAL, p->fdr_cn,
            rx_thr(&(p->rf), it), &(p->c_fdr_ok), &(p->c_fdr_lost)))
    bbf_rx(it, &(p->fdr_rx), -1, gw_feeder_pdu, &c,
           "a feeder BBFrame with a bad header, skipped");
  it_free(it);
}

static void gw_rx(t_spot *p, int spot, t_it *it)
{
  t_st *s = &(g_sat.st[it->st]);
  t_gwctx c = { p, spot, s, g_sat.mesh && (it->kind == it_burst), 0 };
  double cn = node_cn_down(&(p->rf), g_sat.now);
  if (it->obp)
    {
    gw_feeder_rx(p, spot, it);
    return;
    }
  if (!rtn_regen(spot))
    cn = node_cn_total(&(p->rf), it->cn_up, cn);
  /* every burst measured, the logon and the SAC too */
  s->rtn_cn = rtn_regen(spot) ? it->cn_up : cn;
  s->rtn_cn_known = 1;
  if (it->kind == it_ctl)
    {
    sky_rx(it, sk_ctl, lk_rtn, vd_ok, SAT_GW_TAL, cn, 0);
    gw_ctl(p, spot, s, it);
    it_free(it);
    return;
    }
  if (heard(it, sky_kind(it), lk_rtn, SAT_GW_TAL, cn, rx_thr(&(p->rf), it),
            &(s->c_rtn_ok), &(s->c_rtn_lost)))
    {
    if (it->kind == it_sa)
      {
      it->cn_up = cn;
      sa_collect(p, spot, it);
      }
    else if (it->kind == it_burst)
      rle_rx_burst(&(s->rle_rx), it->buf->d, it->buf->len, gw_pdu, &c);
    else
      bbf_rx(it, &(s->scpc_rx), -1, gw_pdu, &c,
             "an scpc BBFrame with a bad header, skipped");
    }
  it_free(it);
}

/* the packets of a terminal put back in their order from sa_next: those
   held, the ids the terminal gave up skipped */
static void sa_advance(t_spot *p, int spot, t_st *s, int obp)
{
  t_gwctx c = { p, spot, s, 0, obp };
  uint64_t bit;
  t_buf *b;
  for (;;)
    {
    bit = 1ULL << (s->sa_next % 64);
    b = s->sa_hold[s->sa_next % 64];
    if (b)
      {
      s->sa_hold[s->sa_next % 64] = NULL;
      rle_rx_burst(&(s->sa_rle_rx), b->d + 9, b->len - 9, gw_pdu, &c);
      buf_unref(b);
      }
    else if (s->sa_gone & bit)
      {
      s->sa_gone &= ~bit;
      rle_rx_flush(&(s->sa_rle_rx));
      }
    else
      break;
    s->sa_next = (s->sa_next + 1) & 0xFFFF;
    }
}

/* a packet decoded: held until those before it are in or given up; the
   terminal keeps its ids out within the 64 of the window */
static void sa_in_order(t_spot *p, int spot, t_st *s, int id, t_buf *b,
                        int obp)
{
  int k = (id - s->sa_next) & 0xFFFF;
  /* behind: a copy of one put back already */
  if (k >= 0x8000)
    return;
  if (k >= 64)
    {
    warn_bound("an aloha packet beyond the window of its gateway, skipped",
               s->tal);
    sat_lost();
    return;
    }
  s->sa_gone &= ~(1ULL << (id % 64));
  if (!s->sa_hold[id % 64])
    s->sa_hold[id % 64] = buf_ref(b);
  sa_advance(p, spot, s, obp);
}

/* an id the terminal gave up, skipped at the gateway when its turn comes */
void sa_gw_gone(t_st *s, int id)
{
  int k = (id - s->sa_next) & 0xFFFF;
  if ((k < 64) && (!s->sa_hold[id % 64]))
    s->sa_gone |= 1ULL << (id % 64);
}

/* a Slotted Aloha frame resolved at the gateway, or on board at ip level:
   each replica in the capture, decoded or collided, the packets acked */
static void sa_process(t_spot *p, int spot)
{
  int *ok, i, j, n = p->nb_sa_rx, obp = (p->rtn_mode == md_ip);
  t_sa_rx *r;
  t_st *s;
  t_it rec;
  ok = item_alloc((n + 1) * sizeof(int));
  if (!sa_slots(&g_sat, spot))
    {
    warn_bound("aloha replicas for a carrier of no slot now, lost", -spot);
    sat_lost();
    }
  sa_resolve(p->sa_rx, n, p->aloha_dsa, p->aloha_simu, p->aloha_simu_rep,
             sa_slots(&g_sat, spot), ok);
  for (i = 0; i < n; i++)
    {
    r = &(p->sa_rx[i]);
    memset(&rec, 0, sizeof(rec));
    rec.kind = it_sa;
    rec.spot = spot;
    rec.st = r->st;
    rec.seq = r->seq;
    rec.sent = r->sent;
    rec.mc = wf_required(NULL, p->burst, -100.0);
    rec.v1 = r->id;
    rec.v2 = r->slot;
    rec.ctl = p->sa_rx_frame;
    rec.buf = r->buf;
    sky_rx(&rec, sk_sa, obp ? lk_up : lk_rtn, ok[i] ? vd_ok : vd_coll,
           obp ? SAT_OBP : SAT_GW_TAL, r->cn, mc_thr(&rec));
    for (j = 0; (j < i) && ((p->sa_rx[j].st != r->st) ||
                            (p->sa_rx[j].id != r->id)); j++);
    s = &(g_sat.st[r->st]);
    /* one sent before a reset of its terminal is lost with the reset */
    if (ok[i] && (j == i) && (r->sent > s->reset_t))
      {
      if (obp)
        ctl_sat_to_st(s, ctl_sa_ack, r->id);
      else
        ctl_to_st(s, ctl_sa_ack, r->id, 0, 0, 0);
      sa_in_order(p, spot, s, r->id, r->buf, obp);
      }
    }
  for (i = 0; i < n; i++)
    buf_unref(p->sa_rx[i].buf);
  p->nb_sa_rx = 0;
  free(ok);
}

/* the gateway modcod of a destination: its own, the lowest of the spot for
   all; at ip level the one of the uplink the satellite measures */
typedef struct t_mcctx
{
  int spot;
  int vcm;
} t_mcctx;

/* that of a terminal, the lowest of the spot for all */
static int mc_of_st(int dst, int spot)
{
  int i, mc = 0;
  t_st *s;
  if ((dst > 0) && (dst <= g_sat.nb_st) && g_sat.st[dst].gw_logged)
    return g_sat.st[dst].fwd_mc;
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    s = &(g_sat.st[i]);
    if ((s->spot == spot) && s->gw_logged &&
        ((!mc) || (mc_get(s->fwd_mc)->esn0 < mc_get(mc)->esn0)))
      mc = s->fwd_mc;
    }
  return mc ? mc : spot_robust(spot);
}

static int mc_of_spot(int dst, void *ctx)
{
  t_mcctx *c = (t_mcctx *) ctx;
  t_spot *p = &(g_sat.spot[c->spot]);
  if (c->vcm >= 0)
    return p->vcm[c->vcm].mc;
  return (p->fwd_mode == md_ip) ? p->up_mc : mc_of_st(dst, c->spot);
}

static t_it *bbf_it(t_bbf *f, int spot, int st)
{
  t_it *it = it_new(it_bbf, spot, st);
  it->mc = f->mc;
  it->dmask = f->dmask;
  it->buf = buf_new(f->len);
  memcpy(it->buf->d, f->d, f->len);
  free(f);
  return it;
}

static void emit_spot(t_bbf *f, void *ctx)
{
  t_mcctx *c = (t_mcctx *) ctx;
  t_spot *p = &(g_sat.spot[c->spot]);
  t_it *it = bbf_it(f, c->spot, 0);
  if (c->vcm >= 0)
    {
    it->vcm = 1;
    p->vcm[c->vcm].c_bbf += 1;
    }
  p->c_bbf += 1;
  hop_gw_up(p, c->spot, it);
}

static int mc_of_obp(int dst, void *ctx)
{
  return mc_of_st(dst, (int) (intptr_t) ctx);
}

static void emit_obp(t_bbf *f, void *ctx)
{
  int spot = (int) (intptr_t) ctx;
  t_it *it = bbf_it(f, spot, 0);
  it->obp = 1;
  g_sat.spot[spot].c_obp_bbf += 1;
  fanout(it);
}

static int mc_of_fdr(int dst, void *ctx)
{
  (void) dst;
  return g_sat.spot[(int) (intptr_t) ctx].fdr_mc;
}

static void emit_fdr(t_bbf *f, void *ctx)
{
  int spot = (int) (intptr_t) ctx;
  t_spot *p = &(g_sat.spot[spot]);
  t_it *it = bbf_it(f, spot, 0);
  it->obp = 1;
  p->c_fdr_bbf += 1;
  hop_sat_gw(p, spot, it);
}

static int mc_of_scpc(int dst, void *ctx)
{
  (void) dst;
  return ((t_st *) ctx)->scpc_mc;
}

static void emit_scpc(t_bbf *f, void *ctx)
{
  t_st *s = (t_st *) ctx;
  hop_st_up(s, bbf_it(f, s->spot, s->tal));
}

static void emit_burst(t_st *s, uint8_t *d, int len, int wf, int k)
{
  t_it *it = it_new(it_burst, s->spot, s->tal);
  it->mc = wf;
  it->v2 = k;
  it->v3 = g_sat.spot[s->spot].sf;
  it->buf = buf_new(len);
  memcpy(it->buf->d, d, len);
  hop_st_up(s, it);
}

static void emit_sa(t_st *s, int id, int slot, int frame, uint8_t *d, int len,
                    int replicas)
{
  t_it *it = it_new(it_sa, s->spot, s->tal);
  it->mc = wf_required(NULL, g_sat.spot[s->spot].burst, -100.0);
  it->v1 = id;
  it->v2 = slot;
  it->v3 = replicas;
  it->ctl = frame;
  it->buf = buf_new(len);
  memcpy(it->buf->d, d, len);
  hop_st_up(s, it);
}

static void superframe(t_spot *p, int spot)
{
  t_st *s;
  int i;
  sim_tick(p, spot);
  dama_ctrl(&g_sat, spot);
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    s = &(g_sat.st[i]);
    if ((s->spot == spot) && s->gw_logged && (s->access == acc_dama) &&
        s->alloc_slots)
      ctl_to_st(s, ctl_ttp, s->alloc_slots, s->rtn_wf, p->sf, 0);
    }
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    s = &(g_sat.st[i]);
    if ((s->spot != spot) || (s->state != st_on))
      continue;
    if ((s->access == acc_dama) && s->ttp_new)
      {
      rtn_bursts(&g_sat, s, s->ttp_slots, s->ttp_wf, emit_burst);
      s->ttp_new = 0;
      }
    if (st_uses_aloha(s) && ((p->sf % p->sa_frame) == 0))
      {
      sa_agent_frame(&g_sat, s, p->sf / p->sa_frame, emit_sa);
      sa_advance(p, spot, s, p->rtn_mode == md_ip);
      }
    }
}

/* the next beat of a period, from now when it is late */
static void next_at(uint64_t *t, uint64_t now, int ms)
{
  *t += (uint64_t) ms * 1000;
  if (*t <= now)
    *t = now + (uint64_t) ms * 1000;
}

static void st_timers(t_st *s, uint64_t now)
{
  t_spot *p = &(g_sat.spot[s->spot]);
  int rbdc = 0, vbdc = 0;
  if ((s->state == st_logon_sent) &&
      ((!s->logon_t) || (now - s->logon_t > 2000000 +
                         2 * node_delay(&(s->rf), now) +
                         2 * node_delay(&(p->rf), now))))
    {
    s->logon_t = now;
    ctl_to_gw(s, ctl_logon_req, 0, 0, 0);
    }
  if ((s->state == st_on) && (now >= s->sac_t))
    {
    next_at(&(s->sac_t), now, g_sat.sync_ms);
    if (s->access == acc_dama)
      dama_agent_sac(&g_sat, s, &rbdc, &vbdc);
    ctl_to_gw(s, ctl_sac, rbdc, vbdc, s->fwd_cn_known ? s->fwd_cn_seen : NAN);
    }
  if ((s->state == st_on) && (s->access == acc_scpc) && (now >= s->scpc_t))
    {
    next_at(&(s->scpc_t), now, s->scpc_ms);
    fsch_run(&(s->scpc), carrier_symrate(s->scpc_bw, p->rtn_ro) *
             s->scpc_ms / 1000.0, mc_of_scpc, s, emit_scpc,
             ro_bits(p->rtn_ro));
    }
  if (s->gw_logged && (s->access == acc_scpc) && (now >= s->sync_t))
    {
    s->sync_t = now + (uint64_t) g_sat.sync_ms * 1000;
    ctl_to_st(s, ctl_cni, 0, 0, 0, s->rtn_cn_known ? s->rtn_cn : NAN);
    }
}

/* a terminal off sends its logoff, forgets what it holds and hears
   nothing, the gateway keeping it until the logoff comes; on, it logs on
   again */
void sat_power(t_st *s, int on)
{
  int q, logged = s->gw_logged;
  if (on == s->power)
    return;
  if ((!on) && (s->state == st_on))
    ctl_to_gw(s, ctl_logoff, 0, 0, 0);
  s->power = on;
  for (q = 0; (!on) && (q < SAT_NB_QOS); q++)
    pq_flush(&(s->q[q]));
  sat_reset_st(s);
  if (!on)
    s->gw_logged = logged;
}

static int hops(uint64_t now)
{
  t_it *it;
  t_spot *p;
  t_st *s;
  int i, nb = 0;
  for (i = 1; i <= g_sat.nb_gw; i++)
    {
    p = &(g_sat.spot[i]);
    while ((it = dq_due(&(p->rf.q_up), now)) != NULL)
      {
      sat_fwd(it);
      nb++;
      }
    while ((it = dq_due(&(p->q_isl_fwd), now)) != NULL)
      {
      if ((it->kind == it_bbf) && (p->fwd_mode == md_ip))
        obp_gw_frame(p, i, it);
      else
        fanout(it);
      nb++;
      }
    }
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    s = &(g_sat.st[i]);
    while ((it = dq_due(&(s->rf.q_down), now)) != NULL)
      {
      st_rx(s, it);
      nb++;
      }
    while ((it = dq_due(&(s->rf.q_up), now)) != NULL)
      {
      sat_rtn(it);
      nb++;
      }
    }
  for (i = 1; i <= g_sat.nb_gw; i++)
    {
    p = &(g_sat.spot[i]);
    while ((it = dq_due(&(p->q_isl_rtn), now)) != NULL)
      {
      hop_gw_down(p, i, it);
      nb++;
      }
    while ((it = dq_due(&(p->rf.q_down), now)) != NULL)
      {
      gw_rx(p, i, it);
      nb++;
      }
    }
  return nb;
}

/* a tick late by more than 20 periods starts again from now; the first
   one is now */
static int periods(uint64_t *t, uint64_t now, double ms, const char *what,
                   int spot)
{
  int n = 0;
  if (*t == 0)
    *t = now;
  if (now < *t)
    return 0;
  while ((now >= *t) && (n < 20))
    {
    *t += (uint64_t) (ms * 1000.0);
    n++;
    }
  if (now >= *t)
    {
    warn_bound(what, -spot);
    *t = now + (uint64_t) (ms * 1000.0);
    }
  return n;
}

/* one forward tick of a spot: the vcm parts their share, the groups their
   share of the rest; on board the downlinks of an ip spot */
static void fwd_tick(t_spot *p, int spot)
{
  double cap = carrier_symrate(p->fwd_bw, p->fwd_ro) * g_sat.fwd_ms / 1000.0;
  double acm = cap;
  t_mcctx c;
  int g, v, ro = ro_bits(p->fwd_ro);
  c.spot = spot;
  for (v = 0; v < p->nb_vcm; v++)
    {
    c.vcm = v;
    fsch_run(&(p->vcm[v].fsch), cap * p->vcm[v].pct / 100.0, mc_of_spot, &c,
             emit_spot, ro);
    acm -= cap * p->vcm[v].pct / 100.0;
    }
  c.vcm = -1;
  for (g = 0; g < SAT_NB_GRP; g++)
    if (p->fwd_grp[g])
      fsch_run(&(p->fsch[g]), acm * p->fwd_grp[g] / 100.0, mc_of_spot, &c,
               emit_spot, ro);
  if (pq_nb(p->obq) || p->obp.nb_pend || p->obp.nb_order || p->obp.gse.pk)
    fsch_run(&(p->obp), cap, mc_of_obp, (void *) (intptr_t) spot, emit_obp,
             ro);
  if (pq_nb(p->fdq) || p->fdr.nb_pend || p->fdr.nb_order || p->fdr.gse.pk)
    fsch_run(&(p->fdr), carrier_symrate(p->rtn_bw, p->rtn_ro) *
             g_sat.fwd_ms / 1000.0, mc_of_fdr, (void *) (intptr_t) spot,
             emit_fdr, ro_bits(p->rtn_ro));
}

/* every sync, at ip level: the modcod of the gateway uplink from the c/n
   the satellite measures, that of the feeder from the c/n of the gateway */
static void acm_tick(t_spot *p, uint64_t now)
{
  if (now < p->acm_t)
    return;
  p->acm_t = now + (uint64_t) g_sat.sync_ms * 1000;
  p->up_mc = mc_required(p->fwd_mc_ok, p->up_cn_known ?
                         p->up_cn - g_sat.fwd_margin : -1000.0);
  p->fdr_mc = mc_required(p->fwd_mc_ok, p->fdr_cn_known ?
                          p->fdr_cn - g_sat.rtn_margin : -1000.0);
}

void sat_tick(uint64_t now)
{
  t_spot *p;
  int i, n, k;
  g_sat.now = now;
  for (i = 1; i <= g_sat.nb_gw; i++)
    {
    p = &(g_sat.spot[i]);
    part("forward");
    acm_tick(p, now);
    n = periods(&(p->fwd_t), now, g_sat.fwd_ms,
                "forward frames late by 20 periods, skipped", i);
    for (k = 0; k < n; k++)
      fwd_tick(p, i);
    n = periods(&(p->rtn_t), now, g_sat.rtn_ms,
                "superframes late by 20 periods, skipped", i);
    part("return");
    for (k = 0; k < n; k++)
      {
      p->sf += 1;
      superframe(p, i);
      }
    if (p->nb_sa_rx && (now >= p->sa_rx_due))
      sa_process(p, i);
    }
  part("terminals");
  for (i = 1; i <= g_sat.nb_st; i++)
    st_timers(&(g_sat.st[i]), now);
  part("hops");
  for (k = 0; (k < 8) && hops(now); k++);
  part("capture");
  sky_flush();
}

/* a frame from a lan: forward from a gateway, return from a terminal; a
   terminal off takes nothing */
void sat_rx(int side, uint8_t *d, int len, uint64_t now)
{
  t_spot *p;
  t_st *s;
  t_mac *m;
  t_pk *pk;
  int spot, tal, dst, qos;
  g_sat.now = now;
  if ((len < 14) || (len > SAT_ETH_MAX))
    {
    warn_bound("a frame of a length no ethernet frame has, dropped",
               side_who(side));
    return;
    }
  if (side < g_sat.nb_gw)
    {
    spot = side + 1;
    p = &(g_sat.spot[spot]);
    mac_learn(p, spot, d + 6, SAT_GW_TAL);
    m = mac_dst(spot, d);
    if (m && (m->tal == SAT_GW_TAL))
      return;
    p->c_tx_bytes += len;
    dst = m ? m->tal : SAT_BCAST;
    gw_enqueue(p, spot, pk_for(d, len, SAT_GW_TAL, dst,
                               qos_of_frame(&(p->qos), d, len)));
    }
  else if (side < g_sat.nb_gw + g_sat.nb_st)
    {
    tal = side - g_sat.nb_gw + 1;
    s = &(g_sat.st[tal]);
    if (!s->power)
      return;
    mac_learn(&(g_sat.spot[s->spot]), s->spot, d + 6, tal);
    m = mac_dst(s->spot, d);
    if (m && (m->tal == tal))
      return;
    qos = qos_of_frame(&(s->qos), d, len);
    pk = pk_for(d, len, tal, SAT_GW_TAL, qos);
    if (pq_put(&(s->q[qos]), pk))
      {
      warn_bound("a terminal fifo is full, a frame is dropped", tal);
      free(pk);
      }
    else
      s->c_tx_bytes += len;
    }
  else
    KERR("ERROR sat %s: a frame from side %d, %d sides", get_item_name(),
         side, g_sat.nb_gw + g_sat.nb_st);
}

static int fade_word(char *o, int len, const char *k, t_fade *f)
{
  switch (f->kind)
    {
    case fade_const:
      return snprintf(o, len, " %s=%g", k, f->db);
    case fade_onoff:
      return snprintf(o, len, " %s=onoff:%lu:%lu:%g", k, f->on / 1000,
                      f->off / 1000, f->db);
    case fade_tri:
      return snprintf(o, len, " %s=tri:%lu:%g", k, f->per / 1000, f->db);
    case fade_file:
      return snprintf(o, len, " %s=%s", k, f->file);
    case fade_none:
      return 0;
    default:
      KERR("ERROR sat %s: a fade of kind %d", get_item_name(), f->kind);
      return 0;
    }
}

#define APP(...) do { if (n < len) n += snprintf(out + n, len - n, __VA_ARGS__); } while (0)

static const char *g_qos_word[SAT_NB_QOS] = { "nm", "ef", "sig", "af", "be" };
static const char *g_mode_word[3] = { "transparent", "bbframe", "ip" };
static const char *g_acc_word[4] = { "rbdc", "vbdc", "cra", "aloha" };

/* what a station has that is not its default: radio and lan side */
static int node_show(char *out, int len, t_node *r, t_qos *q)
{
  t_qos d;
  int n = 0, i;
  qos_defaults(&d);
  if (n < len)
    n += fade_word(out + n, len - n, "fade_up", &(r->fup));
  if (n < len)
    n += fade_word(out + n, len - n, "fade_down", &(r->fdown));
  if (r->dser)
    APP(" delay_file=%s", r->dfile);
  if (r->min_cn_on)
    APP(" min_cn=%g", r->min_cn);
  if (memcmp(q->map, d.map, sizeof(d.map)))
    {
    APP(" pcp_map=");
    for (i = 0; i < 8; i++)
      APP("%s%s", i ? "," : "", g_qos_word[q->map[i]]);
    }
  if (q->dflt)
    APP(" default_pcp=%d", q->dflt);
  if (q->dscp)
    APP(" dscp=on");
  if (memcmp(q->size, d.size, sizeof(d.size)))
    APP(" fifo=%d,%d,%d,%d,%d", q->size[0], q->size[1], q->size[2],
        q->size[3], q->size[4]);
  return n;
}

static int gw_show(char *out, int len, int i)
{
  t_spot *p = &(g_sat.spot[i]);
  uint64_t now = g_sat.now;
  char w1[200], w2[200];
  uint64_t drops = 0;
  int n = 0, g, v, queued = 0;
  for (g = 0; g < SAT_NB_GRP; g++)
    {
    queued += pq_nb(p->fq[g]);
    drops += pq_drops(p->fq[g]);
    }
  ids_word(p->fwd_mc_ok, 1, SAT_NB_MC - 1, w1, sizeof(w1));
  ids_word(p->rtn_wf_ok, 3, SAT_NB_WF - 1, w2, sizeof(w2));
  APP("\ngw%d fwd_mode=%s rtn_mode=%s cn_up=%.2f cn_down=%.2f delay=%.1f "
      "fwd_bw=%g fwd_ro=%g rtn_bw=%g rtn_ro=%g burst=%d slots=%d "
      "aloha_slots=%d fca=%d isl=%s fwd_mc=%s rtn_wf=%s bbframes=%lu "
      "uplink_lost=%lu queued=%d drops=%lu tx_bytes=%lu rx_bytes=%lu", i,
      g_mode_word[p->fwd_mode], g_mode_word[p->rtn_mode],
      node_cn_up(&(p->rf), now), node_cn_down(&(p->rf), now),
      node_delay(&(p->rf), now) / 1000.0, p->fwd_bw, p->fwd_ro, p->rtn_bw,
      p->rtn_ro, p->burst, rtn_slots(&g_sat, i), sa_slots(&g_sat, i), p->fca,
      p->isl ? "on" : "off", w1, w2, p->c_bbf, p->c_fwd_drop,
      queued, drops, p->c_tx_bytes, p->c_rx_bytes);
  if ((p->fwd_grp[0] != 100) || (p->rtn_grp[0] != 100))
    {
    APP(" fwd_groups=%d", p->fwd_grp[0]);
    for (g = 1; g < SAT_NB_GRP; g++)
      APP(",%d", p->fwd_grp[g]);
    APP(" rtn_groups=%d", p->rtn_grp[0]);
    for (g = 1; g < SAT_NB_GRP; g++)
      APP(",%d", p->rtn_grp[g]);
    }
  for (v = 0; v < p->nb_vcm; v++)
    APP("%s%d:%d:%s", v ? "," : " vcm=", p->vcm[v].mc, p->vcm[v].pct,
        g_qos_word[p->vcm[v].qos]);
  for (v = 0; v < p->nb_vcm; v++)
    APP("%s%lu", v ? "," : " vcm_bbframes=", p->vcm[v].c_bbf);
  if ((p->fwd_mode == md_ip) || (p->rtn_mode == md_ip) ||
      p->c_obp_bbf || p->c_fdr_bbf)
    APP(" up_modcod=%s obp_bbframes=%lu feeder_modcod=%s "
        "feeder_bbframes=%lu feeder_ok=%lu feeder_lost=%lu "
        "obp_frames=%lu obp_queued=%d obp_drops=%lu", mc_get(p->up_mc)->name,
        p->c_obp_bbf, mc_get(p->fdr_mc)->name, p->c_fdr_bbf, p->c_fdr_ok,
        p->c_fdr_lost, p->c_obp_pk, pq_nb(p->obq) + pq_nb(p->fdq),
        (pq_drops(p->obq) + pq_drops(p->fdq)));
  if (p->sim_mode == sim_random)
    APP(" dama_simu=%d:%d:%d:%d:%d:%d", p->sim_par[0], p->sim_par[1],
        p->sim_par[2], p->sim_par[3], p->sim_par[4], p->sim_par[5]);
  else if (p->sim_mode == sim_file)
    APP(" dama_simu=%s", p->sim_file);
  if (p->sim_mode != sim_off)
    APP(" simulated=%d", p->nb_sim);
  if (p->aloha_simu)
    APP(" aloha_simu=%d:%d", p->aloha_simu, p->aloha_simu_rep);
  if (n < len)
    n += node_show(out + n, len - n, &(p->rf), &(p->qos));
  return n;
}

static int st_show(char *out, int len, int i)
{
  t_st *s = &(g_sat.st[i]);
  uint64_t now = g_sat.now;
  int n = 0, q, dflt = 1;
  APP("\nst%d spot=%d access=%s %s cn_up=%.2f cn_down=%.2f delay=%.1f",
      i, s->spot, (s->access == acc_dama) ? "dama" :
      (s->access == acc_aloha) ? "aloha" : "scpc",
      (s->state == st_on) ? "logged" : (s->state == st_off) ? "off" : "logon",
      node_cn_up(&(s->rf), now), node_cn_down(&(s->rf), now),
      node_delay(&(s->rf), now) / 1000.0);
  if (s->group != 1)
    APP(" group=%d", s->group);
  if (s->fwd_cn_known)
    APP(" fwd_cn=%.2f", s->fwd_cn_seen);
  APP(" modcod=%s", mc_get(s->fwd_mc)->name);
  if (s->rtn_cn_known)
    APP(" rtn_cn=%.2f", s->rtn_cn);
  if (s->access == acc_scpc)
    APP(" scpc_modcod=%s", mc_get(s->scpc_mc)->name);
  else if (s->access == acc_dama)
    APP(" wf=%d:%s slots=%d", s->rtn_wf, wf_get(s->rtn_wf)->name,
        s->alloc_slots);
  if (st_uses_aloha(s))
    APP(" sa_ok=%lu sa_coll=%lu sa_drop=%lu", s->c_sa_ok, s->c_sa_coll,
        s->c_sa_drop);
  APP(" fwd_ok=%lu fwd_lost=%lu rtn_ok=%lu rtn_lost=%lu tx=%lu "
      "rx=%lu queued=%d drops=%lu tx_bytes=%lu rx_bytes=%lu", s->c_fwd_ok,
      s->c_fwd_lost, s->c_rtn_ok, s->c_rtn_lost, s->c_tx_pk, s->c_rx_pk,
      pq_nb(s->q), pq_drops(s->q), s->c_tx_bytes, s->c_rx_bytes);
  if (g_sat.mesh)
    APP(" mesh_ok=%lu mesh_lost=%lu", s->c_mesh_ok, s->c_mesh_lost);
  for (q = 0; q < SAT_NB_QOS; q++)
    dflt &= (s->fifo_acc[q] == fa_rbdc);
  if (!dflt)
    APP(" fifo_access=%s,%s,%s,%s,%s", g_acc_word[s->fifo_acc[0]],
        g_acc_word[s->fifo_acc[1]], g_acc_word[s->fifo_acc[2]],
        g_acc_word[s->fifo_acc[3]], g_acc_word[s->fifo_acc[4]]);
  if (n < len)
    n += node_show(out + n, len - n, &(s->rf), &(s->qos));
  return n;
}

/* the frames of the air heard and lost by all, those that wait */
void sat_counts(char *buf, int len)
{
  uint64_t ok = 0, lost = 0, bbf = 0;
  int i, g, wait = 0;
  for (i = 1; i <= g_sat.nb_gw; i++)
    {
    bbf += g_sat.spot[i].c_bbf;
    for (g = 0; g < SAT_NB_GRP; g++)
      wait += pq_nb(g_sat.spot[i].fq[g]);
    }
  for (i = 1; i <= g_sat.nb_st; i++)
    {
    ok += g_sat.st[i].c_fwd_ok + g_sat.st[i].c_rtn_ok;
    lost += g_sat.st[i].c_fwd_lost + g_sat.st[i].c_rtn_lost;
    wait += pq_nb(g_sat.st[i].q);
    }
  snprintf(buf, len, "bbframes %lu heard %lu lost %lu waiting %d", bbf, ok,
           lost, wait);
}

/* the state, one line for the sat, one per gateway and terminal */
int sat_show(char *out, int len)
{
  int i, n = 0;
  APP("sat %s topology=%s fwd_ms=%g rtn_ms=%g sync=%d fwd_margin=%g "
      "rtn_margin=%g rle_crc=%s capture=%s reassembly_lost=%lu",
      get_item_name(), g_sat.mesh ? "mesh" : "star", g_sat.fwd_ms,
      g_sat.rtn_ms, g_sat.sync_ms, g_sat.fwd_margin, g_sat.rtn_margin,
      g_sat.rle_crc ? "on" : "off", sky_is_on() ? "on" : "off", g_reasm_drop);
  if (g_sat.isl_ser)
    APP(" isl_delay=%s isl_now=%.1f", g_sat.isl_file, isl_delay() / 1000.0);
  else
    APP(" isl_delay=%g", g_sat.isl_ms);
  if (g_sat.mc_file[0])
    APP(" modcods=%s", g_sat.mc_file);
  if (g_sat.wf_file[0])
    APP(" waveforms=%s", g_sat.wf_file);
  for (i = 1; i <= g_sat.nb_gw; i++)
    if (n < len)
      n += gw_show(out + n, len - n, i);
  for (i = 1; i <= g_sat.nb_st; i++)
    if (n < len)
      n += st_show(out + n, len - n, i);
  if (n >= len)
    KERR("WARNING sat %s: show cut at %d bytes", get_item_name(), len);
  return n;
}

/* the item radio_item.c runs */
char *get_item_kind(void)
{
  return "sat";
}

static uint32_t linktype(void)
{
  return 147;
}

static uint64_t now(void)
{
  return g_sat.now;
}

static int cnf(char *line, char *why, int len)
{
  return sat_cnf(line, why, len, cloonix_get_usec());
}

static void rx(int side, uint8_t *d, int len)
{
  sat_rx(side, d, len, cloonix_get_usec());
}

static void tick(void)
{
  sat_tick(cloonix_get_usec());
}

const t_radio_item g_radio_item = { "sat", TRAF_TAP_BUF_LEN, linktype, now,
                                    cnf, sat_show, ev_show, rx, tick,
                                    sat_counts };

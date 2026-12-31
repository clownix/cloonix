/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* RRC of TS 36.331 on both sides: cell selection, connection setup and
   release, the security mode of the access stratum, the reconfiguration
   of the drb, the measurement of event A3 and the handover over X2, the
   radio link failure, the paging; the cell side of S1 and X2; event B1
   and the secondary cell group of en-dc, their procedures in lte_endc.c.
   The messages carry the fields the procedures use, one byte of type
   first; the nas inside them is that of TS 24.301 byte for byte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

#define T300_US 2000000ULL
#define Q_RXLEV_MIN (-130.0)
#define Q_HYST 4.0
#define SETUP_US 1000000ULL
#define HO_US 1000000ULL
#define GONE_US 50000ULL
#define OFF_US 200000ULL
#define DL_KOS_MAX 100
#define NAS_TRY_MAX 5
/* behind T3411, the 15 s of an attach request without an answer */
#define NAS_ANSWER_US 5000000ULL
/* the cause of a radio link failure: the cell off, or on again */
#define RLF_CELL 5

/* the causes of TS 38.331 EstablishmentCause and ResumeCause */
enum { cause_mo_sig = 3, cause_mo_data = 4, cause_mt = 2, cause_rna = 8 };

static uint8_t g_tid;

/* a message on the dcch, srb2 for the nas once it is secured */
static void dcch(t_rb *rb, int nas, int type, uint8_t *p, int len)
{
  uint8_t m[LTE_RRC_MAX + 4];
  int l = (nas && rb[LTE_SRB2].on && rb[LTE_SRB2].pdcp.integ) ? LTE_SRB2 :
          LTE_SRB1;
  m[0] = (uint8_t) type;
  m[1] = g_tid++;
  if (len)
    memcpy(m + 2, p, len);
  rb_send(&(rb[l]), l, m, len + 2, g_lte.now);
}

/* the ue */

static void ue_rb_init(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int l;
  for (l = LTE_SRB0; l <= LTE_SRB2; l++)
    rb_init(&(ue->rb[l]), l, 0, u, ue_deliver, ue);
  rb_free(&(ue->rb[LTE_DRB]));
  rb_free(&(ue->rb[LTE_DRB2]));
}

static void ue_rb_free(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int l;
  for (l = 0; l < LTE_NB_LC; l++)
    rb_free(&(ue->rb[l]));
}

/* the best cell over its threshold, 0 none */
static int best_cell(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  double best = Q_RXLEV_MIN, r;
  int c, sel = 0;
  for (c = 1; c <= g_lte.nb_enb; c++)
    {
    if ((!g_lte.enb[c].power) || cell_gnb(c))
      continue;
    r = ue->meas_ok ? ue->rsrp[c] : rsrp_of(u, c);
    if (r > best)
      {
      best = r;
      sel = c;
      }
    }
  return sel;
}

void ue_dcch(int u, int type, uint8_t *p, int len)
{
  if (len + 2 > LTE_RRC_MAX)
    warn_bound("an rrc message of the ue past its bound, dropped", u);
  else
    dcch(g_lte.ue[u].rb, type == rr_ul_info, type, p, len);
}

static void ue_state(t_ue *ue, int rrc)
{
  ue->rrc = rrc;
  ue->rrc_t = g_lte.now;
}

/* out of the connection, idle or inactive: its mac, its rnti, its timers
   and measurements of a connected ue gone */
static void ue_leave_conn(int u, int rrc)
{
  t_ue *ue = &(g_lte.ue[u]);
  ue_mac_reset(u);
  ue_state(ue, rrc);
  ue->rnti = 0;
  ue->tc_rnti = 0;
  ue->t310 = 0;
  ue->qout_ms = 0;
  ue->qin_ms = 0;
  ue->meas_sent = 0;
  ue->a3_cell = 0;
  ue->ho_to = 0;
  ue->resuming = 0;
}

/* its registration, or the pdu session asked behind it, not at its end:
   from its start again */
static void ue_nas_cut(t_ue *ue)
{
  if ((ue->emm == emm_dereg) || ((ue->emm == emm_reg) && (ue->sess != 1)))
    return;
  ue->emm = emm_dereg;
  ue->sess = 0;
  ue->ip = 0;
}

/* idle: what the connection held goes, the cell camped stays */
static void ue_drop_to_idle(int u, int why)
{
  t_ue *ue = &(g_lte.ue[u]);
  if (ue->of)
    {
    leg_fail(u, why);
    return;
    }
  if ((ue->rrc == rrc_off) || (ue->rrc == rrc_idle))
    return;
  ue_scg_release(u, 0);
  if (why)
    {
    ue->rlf += 1;
    ev_add(ev_rlf, u, ue->cell, why);
    KTRC("%s %s: ue%d at %s%d, a radio link failure of cause %d",
         get_item_kind(), get_item_name(), u, g_rat->cell, ue->cell, why);
    }
  ue_rb_free(u);
  ue_leave_conn(u, rrc_idle);
  ue->irnti = 0;
  ue->anchor = 0;
  ue_nas_cut(ue);
  /* its cell set again under it: not to wait for the next try */
  if ((ue->emm == emm_dereg) && (why == RLF_CELL))
    {
    ue->nas_t = 0;
    ue->nas_try = 0;
    }
}

/* nr: the release with suspend, RRC_INACTIVE: its bearers and keys kept,
   their rlc re-established at its next tti, out of the delivery of the
   release, as TS 38.331 5.3.8.3 has; its rnti given back, the paging of
   the ran listened to */
static void ue_suspend(int u, uint32_t irnti)
{
  t_ue *ue = &(g_lte.ue[u]);
  ev_add(ev_inactive, u, ue->cell, 0);
  ue_leave_conn(u, rrc_inactive);
  ue->irnti = irnti;
  ue->anchor = ue->cell;
  ue->susp_reest = 1;
}

/* its request on the ccch, in the msg3 of a random access */
static void ue_ccch(int u, int type, int cause, int guti, uint32_t id)
{
  t_ue *ue = &(g_lte.ue[u]);
  int n = 0;
  PUT(ue->cr_id, n, type, (guti << 4) | cause, B32(id));
  ue_mac_reset(u);
  rb_send(&(ue->rb[LTE_SRB0]), LTE_SRB0, ue->cr_id, n, g_lte.now);
  ue_state(ue, rrc_ra);
  ue->cause = cause;
  ue_ra_start(u, 0);
}

/* the resume: its i-rnti and the cause */
static void ue_resume(int u, int cause)
{
  g_lte.ue[u].resuming = 1;
  ue_ccch(u, rr_resume_req, cause, 0, g_lte.ue[u].irnti);
}

/* the resume of the cell: KgNB* of its pci and arfcn, every bearer
   re-established under it, the srbs counting from 0, an am drb its counts
   kept and its sdus sent again; the complete */
static void ue_resumed(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_enb *e = &(g_lte.enb[ue->cell]);
  uint8_t kstar[32];
  int l;
  g_rat->kenb_star(ue->kenb, e->pci, e->earfcn, kstar);
  memcpy(ue->kenb, kstar, 32);
  for (l = LTE_SRB1; l < LTE_NB_LC; l++)
    if (ue->rb[l].on)
      rb_reestablish(&(ue->rb[l]), l, ue->kenb, g_lte.eea, 0, NULL);
  ue_state(ue, rrc_conn);
  ue->resuming = 0;
  ev_add(ev_resume, u, ue->cell, ue->cause);
  ue_dcch(u, rr_resume_complete, NULL, 0);
}

/* a resume answered by a setup, the cell holding no context of it: the
   drbs dropped, the srbs anew, a service request in the setup complete */
static void ue_resume_setup(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t nas[LTE_NAS_MAX];
  int l, n;
  ue->resuming = 0;
  ue->irnti = 0;
  ue->anchor = 0;
  rb_free(&(ue->rb[LTE_DRB]));
  rb_free(&(ue->rb[LTE_DRB2]));
  for (l = LTE_SRB1; l <= LTE_SRB2; l++)
    rb_init(&(ue->rb[l]), l, 0, u, ue_deliver, ue);
  ue_state(ue, rrc_conn);
  ev_add(ev_rrc_setup, u, ue->cell, ue->cause);
  n = g_rat->nas_service_req(u, nas);
  ue_dcch(u, rr_complete, nas, n);
}

/* a connection to its camped cell, its nas in the setup complete */
static void ue_establish(int u, int cause)
{
  t_ue *ue = &(g_lte.ue[u]);
  if ((ue->rrc != rrc_idle) || (ue->cell < 1))
    return;
  ue_rb_init(u);
  ue_ccch(u, rr_request, cause, ue->guti ? 1 : 0,
          ue->guti ? ue->mtmsi : rnd());
}

/* a nas message in the setup complete of a new connection */
static void ue_nas_new(int u, uint8_t *nas, int len, int cause)
{
  memcpy(g_lte.ue[u].nas, nas, len);
  g_lte.ue[u].nas_len = len;
  ue_establish(u, cause);
}

/* a nas message to send: on its connection, or by a new one */
void ue_nas_up(int u, uint8_t *nas, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  if ((len <= 0) || (len > LTE_NAS_MAX))
    {
    warn_bound("a nas message of the ue past its bound, dropped", u);
    return;
    }
  if (ue->rrc == rrc_conn)
    {
    ue_dcch(u, rr_ul_info, nas, len);
    return;
    }
  ue_nas_new(u, nas, len, (ue->emm == emm_reg) ? cause_mo_data :
                                                 cause_mo_sig);
}

/* what its network gave it */
static void ue_forget(t_ue *ue)
{
  ue->emm = emm_dereg;
  ue->guti = 0;
  ue->ip = 0;
  memset(&(ue->tft), 0, sizeof(t_tft));
  ue->ip6on = 0;
  ue->cell = 0;
  ue->going_off = 0;
  ue->on_again = 0;
}

/* the ue switched on or off: an attach, a detach */
void ue_power(int u, int on)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t nas[64];
  int n;
  if (on)
    {
    if (ue->going_off)
      {
      /* its detach first: the cell and the mme still have it */
      ue->on_again = 1;
      return;
      }
    if (ue->power)
      return;
    ue_forget(ue);
    ue->power = 1;
    ue->rrc = rrc_idle;
    ue->meas_ok = 0;
    ue->nas_try = 0;
    ue->nas_t = 0;
    ue->rlf_t0 = g_lte.now;
    ue_fad_init(ue, ue->fading);
    return;
    }
  ue->on_again = 0;
  if ((!ue->power) || ue->going_off)
    return;
  pq_flush(&(ue->ulq));
  if (ue->rrc == rrc_inactive)
    ue_drop_to_idle(u, 0);
  if (((ue->rrc == rrc_conn) || (ue->rrc == rrc_idle)) &&
      (ue->emm == emm_reg) && (ue->cell > 0))
    {
    n = g_rat->nas_detach_req(u, nas);
    if (ue->rrc == rrc_conn)
      ue_dcch(u, rr_ul_info, nas, n);
    else
      ue_nas_new(u, nas, n, cause_mo_sig);
    ue->going_off = 1;
    /* the detach in the core before the local one */
    ue->off_t = g_lte.now + OFF_US + S1_US(1);
    return;
    }
  ue->going_off = 1;
  ue->off_t = g_lte.now;
}

static void ue_off_now(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int on = ue->on_again;
  ue_drop_to_idle(u, 0);
  ue_forget(ue);
  ue->power = 0;
  ue->rrc = rrc_off;
  ue->nsec.on = 0;
  pq_flush(&(ue->ulq));
  if (g_lte.emm[u].state != emm_dereg)
    mme_detach_local(u);
  if (on)
    ue_power(u, 1);
}

void ue_ra_failed(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  if (ue->of)
    {
    leg_fail(u, 2);
    return;
    }
  ev_add(ev_ra_fail, u, ue->cell, ue->rrc);
  if (ue->rrc == rrc_ra)
    {
    ue_drop_to_idle(u, 0);
    ue->nas_t = g_lte.now + T3411_US;
    }
  else
    ue_drop_to_idle(u, 2);
}

/* the paging of its paging occasion: its s-tmsi, a service request; of
   an inactive ue, its i-rnti, a resume, or its s-tmsi, idle and a service
   request */
void ue_paging(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t nas[LTE_NAS_MAX];
  int i, n, k;
  if (((ue->rrc != rrc_idle) && (ue->rrc != rrc_inactive)) ||
      (ue->emm != emm_reg) || ue->going_off || (len < 2) ||
      (d[0] != rr_paging))
    return;
  for (i = 0; (i < d[1]) && (2 + 5 * i + 5 <= len); i++)
    {
    k = 2 + 5 * i;
    if ((d[k] == 0x1b) && (ue->rrc == rrc_inactive) &&
        (get32(d + k + 1) == ue->irnti))
      {
      ue_resume(u, cause_mt);
      return;
      }
    if ((d[k] != 0x1b) && (get32(d + k + 1) == ue->mtmsi))
      {
      if (ue->rrc == rrc_inactive)
        ue_drop_to_idle(u, 0);
      n = g_rat->nas_service_req(u, nas);
      ue_nas_new(u, nas, n, cause_mt);
      return;
      }
    }
}

/* the handover command of the last tti: the target cell, its rnti and
   preamble, the keys of KeNB*, the bearers re-established */
static void ue_ho(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_enb *e = &(g_lte.enb[ue->ho_to]);
  uint8_t kstar[32];
  int l;
  ue_scg_release(u, 0);
  g_rat->kenb_star(ue->kenb, e->pci, e->earfcn, kstar);
  memcpy(ue->kenb, kstar, 32);
  ue_mac_reset(u);
  for (l = LTE_SRB1; l < LTE_NB_LC; l++)
    rb_reestablish(&(ue->rb[l]), l, ue->kenb, g_lte.eea, 0, NULL);
  ue->cell = ue->ho_to;
  ue->rnti = ue->ho_rnti;
  ue->ho_to = 0;
  ue_state(ue, rrc_ho);
  ue->meas_sent = 0;
  ue->a3_cell = 0;
  ue->t310 = 0;
  ue->qout_ms = 0;
  ue_dcch(u, rr_reconf_complete, NULL, 0);
  ue_ra_start(u, ue->ho_pre);
}

/* flags: 1 the default drb, 2 the a3 of the measurements in 4 bytes, 4
   a handover command, 8 a nas message last, 16 the dedicated drb and its
   qci in a byte, 32 a secondary cell group of en-dc in 5 bytes, gnb<k>
   first, 64 its release, 128 the threshold of B1 in a byte, dBm plus
   156, none its measurement removed */
static void ue_reconf(int u, uint8_t *p, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  int flags, k = 1, qci;
  if (len < 1)
    {
    warn_bound("a reconfiguration of a bad length at the ue, ignored", u);
    return;
    }
  flags = p[0];
  if (flags & (32 | 64))
    {
    if (flags & 32)
      ue_scg_add(u, p + 1, len - 1);
    else
      ue_scg_release(u, 0);
    ue_dcch(u, rr_reconf_complete, NULL, 0);
    return;
    }
  if (flags & 4)
    {
    if ((len < 5) || (p[1] < 1) || (p[1] > g_lte.nb_enb) || cell_gnb(p[1]))
      {
      warn_bound("a handover command of a bad length or cell, ignored", u);
      return;
      }
    ue->ho_to = p[1];
    ue->ho_rnti = get16(p + 2);
    ue->ho_pre = p[4];
    return;
    }
  if ((flags & 1) && (!ue->rb[LTE_DRB].on))
    {
    rb_init(&(ue->rb[LTE_DRB]), LTE_DRB, 0, u, ue_deliver, ue);
    pdcp_keys(&(ue->rb[LTE_DRB].pdcp), ue->kenb, g_lte.eea, 0);
    }
  if (flags & 2)
    k += 4;
  if (flags & 16)
    {
    qci = (len > k) ? p[k] : 0;
    k += 1;
    if ((qci < 1) || (qci > 9))
      {
      warn_bound("a dedicated drb of a bad qci at the ue, ignored", u);
      return;
      }
    if (!ue->rb[LTE_DRB2].on)
      {
      rb_init_ded(&(ue->rb[LTE_DRB2]), qci, 0, u, ue_deliver, ue);
      pdcp_keys(&(ue->rb[LTE_DRB2].pdcp), ue->kenb, g_lte.eea, 0);
      }
    }
  if (flags & 128)
    {
    ue->b1_on = (len > k);
    ue->b1_thr = (len > k) ? p[k] - 156.0 : 0;
    ue->b1_cell = 0;
    ue->b1_sent = 0;
    k += 1;
    }
  if ((flags & 8) && (len > k))
    g_rat->nas_ue_rx(u, p + k, len - k);
  ue_dcch(u, rr_reconf_complete, NULL, 0);
}

/* the security mode of the access stratum: KeNB of its last uplink nas
   count, integrity at once, ciphering after its complete */
static void ue_as_smc(int u, uint8_t *p, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  int l;
  if (len < 2)
    {
    warn_bound("a security mode command of a bad length at the ue, "
               "ignored", u);
    return;
    }
  g_rat->kenb_of(ue->nsec.kasme, ue->nsec.ul - 1, ue->kenb);
  for (l = LTE_SRB1; l <= LTE_SRB2; l++)
    {
    pdcp_keys(&(ue->rb[l].pdcp), ue->kenb, p[0], 1);
    ue->rb[l].pdcp.cipher = 0;
    }
  ue_dcch(u, rr_smc_complete, NULL, 0);
  for (l = LTE_SRB1; l <= LTE_SRB2; l++)
    ue->rb[l].pdcp.cipher = (p[0] != 0);
}

/* an rrc message at the ue: ccch on srb0, dcch on srb1 and srb2 */
void ue_rrc_rx(int u, int lcid, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t cap = 4;
  if (len < 1)
    {
    warn_bound("an empty rrc message at the ue, ignored", u);
    return;
    }
  if (lcid == LTE_SRB0)
    {
    if ((d[0] == rr_resume) && (ue->rrc == rrc_ra) && ue->resuming)
      ue_resumed(u);
    else if ((d[0] == rr_setup) && (ue->rrc == rrc_ra) && ue->resuming)
      ue_resume_setup(u);
    else if ((d[0] == rr_setup) && (ue->rrc == rrc_ra))
      {
      ue_state(ue, rrc_conn);
      ev_add(ev_rrc_setup, u, ue->cell, ue->cause);
      ue_dcch(u, rr_complete, ue->nas, ue->nas_len);
      ue->nas_len = 0;
      }
    else
      warn_bound("a ccch message the ue does not await, ignored", u);
    return;
    }
  if (len < 2)
    {
    warn_bound("a dcch message shorter than its header at the ue, ignored",
               u);
    return;
    }
  switch (d[0])
    {
    case rr_dl_info:
      g_rat->nas_ue_rx(u, d + 2, len - 2);
      break;
    case rr_smc:
      ue_as_smc(u, d + 2, len - 2);
      break;
    case rr_cap_enq:
      ue_dcch(u, rr_cap_info, &cap, 1);
      break;
    case rr_reconf:
      ue_reconf(u, d + 2, len - 2);
      break;
    case rr_release:
      if (len >= 7)
        ue_suspend(u, get32(d + 3));
      else
        {
        ev_add(ev_release, u, ue->cell, 0);
        ue_drop_to_idle(u, 0);
        }
      break;
    default:
      warn_bound("a dcch message the ue does not know, ignored", u);
    }
}

/* event A3: a neighbour offset better than the serving cell for the time
   to trigger, one report each time it enters */
static void ue_a3(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t m[8];
  double ms = ue->rsrp[ue->cell], best = -1000;
  int c, n = 0;
  for (c = 1; c <= g_lte.nb_enb; c++)
    if ((c != ue->cell) && g_lte.enb[c].power && (!cell_gnb(c)) &&
        (ue->rsrp[c] > ms + g_lte.a3 + g_lte.hyst) && (ue->rsrp[c] > best))
      {
      best = ue->rsrp[c];
      n = c;
      }
  if (!n)
    {
    ue->a3_cell = 0;
    ue->meas_sent = 0;
    return;
    }
  if (n != ue->a3_cell)
    {
    ue->a3_cell = n;
    ue->a3_t = g_lte.now;
    ue->meas_sent = 0;
    }
  if (ue->meas_sent || (g_lte.now < ue->a3_t + (uint64_t) g_lte.ttt * 1000))
    return;
  put16(m, (int) lround(ms * 10.0) & 0xffff);
  m[2] = (uint8_t) n;
  put16(m + 3, (int) lround(best * 10.0) & 0xffff);
  ue_dcch(u, rr_meas, m, 5);
  ue->meas_sent = 1;
}

/* each tti of a ue: switch off, camping, the attach retried, t300, the
   radio link of t310, the measurements of event A3 */
void ue_rrc_tti(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int c, k;
  uint8_t nas[LTE_NAS_MAX];
  if (ue->going_off && (g_lte.now >= ue->off_t))
    {
    ue_off_now(u);
    return;
    }
  if (!ue->power)
    return;
  if (sf_first() && ((ms_now() % 40) == (uint64_t) (u % 40)))
    measure_tick(u);
  if ((ue->rrc == rrc_idle) || (ue->rrc == rrc_inactive))
    {
    c = best_cell(u);
    if ((ue->cell < 1) || (!g_lte.enb[ue->cell].power) ||
        (c && (ue->rsrp[c] > ue->rsrp[ue->cell] + Q_HYST)) ||
        (ue->rsrp[ue->cell] < Q_RXLEV_MIN))
      ue->cell = c;
    if (ue->cell < 1)
      return;
    /* inactive: a resume for its packets where it was suspended; camped
       on another cell, out of its notification area, that one cell, a
       resume of cause rna-Update there */
    if (ue->rrc == rrc_inactive)
      {
      if (ue->susp_reest)
        {
        ue->susp_reest = 0;
        for (k = LTE_SRB1; k < LTE_NB_LC; k++)
          if (ue->rb[k].on)
            rb_reestablish(&(ue->rb[k]), k, ue->kenb, g_lte.eea, 1, NULL);
        }
      if (ue->cell != ue->anchor)
        ue_resume(u, cause_rna);
      else if (ue->ulq.nb)
        ue_resume(u, cause_mo_data);
      return;
      }
    if ((ue->emm == emm_dereg) && (!ue->going_off) &&
        (g_lte.now >= ue->nas_t) && (ue->nas_try < NAS_TRY_MAX))
      {
      ue->nas_try += 1;
      ue->nas_t = g_lte.now + T3411_US;
      k = g_rat->nas_attach_req(u, nas);
      ue_nas_up(u, nas, k);
      }
    else if ((ue->emm == emm_reg) && ue->ulq.nb)
      {
      k = g_rat->nas_service_req(u, nas);
      ue_nas_up(u, nas, k);
      }
    return;
    }
  if (ue->rrc == rrc_ra)
    {
    if (g_lte.now > ue->rrc_t + T300_US)
      {
      ue_drop_to_idle(u, 0);
      ue->nas_t = g_lte.now + T3411_US;
      }
    return;
    }
  if (ue->rrc == rrc_ho)
    {
    if (g_lte.now > ue->rrc_t + HO_US)
      ue_drop_to_idle(u, 3);
    return;
    }
  if (ue->rrc != rrc_conn)
    return;
  /* T3410, T3510: the core has not answered, the connection given up */
  if ((!ue->of) && (!ue->going_off) &&
      ((ue->emm != emm_reg) || (ue->sess == 1)) &&
      (g_lte.now > ue->nas_t + NAS_ANSWER_US))
    {
    KTRC("%s %s: ue%d has no answer of the core for its registration, it "
         "starts again", get_item_kind(), get_item_name(), u);
    ue_drop_to_idle(u, 0);
    return;
    }
  if (ue->ho_to)
    {
    ue_ho(u);
    return;
    }
  if (rb_failed(ue->rb))
    {
    ue_drop_to_idle(u, 4);
    return;
    }
  if (radio_link_lost(u))
    {
    ue_drop_to_idle(u, 1);
    return;
    }
  if (ue->meas_ok && sf_first() && ((ms_now() % 40) == (uint64_t) (u % 40)))
    {
    if (g_lte.ho)
      ue_a3(u);
    ue_b1(u);
    }
}

/* the cell */

void enb_dcch(t_ctx *x, int type, uint8_t *p, int len)
{
  if (len + 2 > LTE_RRC_MAX)
    warn_bound("an rrc message of the cell past its bound, dropped", x->ue);
  else
    dcch(x->rb, type == rr_dl_info, type, p, len);
}

static void ctx_state(t_ctx *x, int state)
{
  x->state = state;
  x->state_t = g_lte.now;
}

/* the answer to a msg3, with its contention resolution */
static void enb_ccch(t_ctx *x, int type)
{
  uint8_t m[2] = { (uint8_t) type, g_tid++ };
  rb_send(&(x->rb[LTE_SRB0]), LTE_SRB0, m, 2, g_lte.now);
  x->msg4_due = 1;
}

/* a radio event: released as after a radio link failure */
static void ctx_lost(int c, t_ctx *x)
{
  x->state = cx_conn;
  x->rlf_t = 1;
  x->detach = 0;
  s1_send(s1_release_req, c, 0, x->ue, 1, x->conn, 0, NULL, 0);
}

/* the drbs of a context, made once: the default one of its teid, the
   dedicated one of its qci */
static void drbs_on(t_ctx *x)
{
  if (x->teid_ul && (!x->rb[LTE_DRB].on))
    {
    rb_init(&(x->rb[LTE_DRB]), LTE_DRB, 1, x->ue, ctx_deliver, x);
    pdcp_keys(&(x->rb[LTE_DRB].pdcp), x->kenb, g_lte.eea, 0);
    }
  if (x->qci2 && (!x->rb[LTE_DRB2].on))
    {
    rb_init_ded(&(x->rb[LTE_DRB2]), x->qci2, 1, x->ue, ctx_deliver, x);
    pdcp_keys(&(x->rb[LTE_DRB2].pdcp), x->kenb, g_lte.eea, 0);
    }
}

/* the reconfiguration after the security: the measurements, the drbs of
   its teid, none in an nr registration, the nas of the core */
static void enb_reconf(t_ctx *x)
{
  uint8_t m[LTE_NAS_MAX + 16];
  int k = 1;
  m[0] = x->teid_ul ? 1 | 2 : 2;
  m[1] = (uint8_t) (int) lround(g_lte.a3 * 2.0);
  m[2] = (uint8_t) (int) lround(g_lte.hyst * 2.0);
  put16(m + 3, g_lte.ttt);
  k += 4;
  if (x->qci2)
    {
    m[0] |= 16;
    m[k++] = (uint8_t) x->qci2;
    }
  if (g_lte.nb_gnb && g_lte.endc)
    {
    m[0] |= 128;
    m[k++] = (uint8_t) (int) lround(g_lte.b1 + 156.0);
    }
  if (x->nas_len)
    {
    m[0] |= 8;
    memcpy(m + k, x->nas, x->nas_len);
    k += x->nas_len;
    x->nas_len = 0;
    }
  drbs_on(x);
  x->step = 4;
  enb_dcch(x, rr_reconf, m, k);
}

/* the handover decision on a report of A3: the request to the target */
static void enb_meas(int c, t_ctx *x, uint8_t *p, int len)
{
  uint8_t kstar[32];
  t_enb *e;
  int n;
  if ((len < 5) || (!g_lte.ho) || (x->state != cx_conn) || x->ho_pending ||
      x->rlf_t)
    return;
  n = p[2];
  if ((n < 1) || (n > g_lte.nb_enb) || (n == c) || (!g_lte.enb[n].power) ||
      cell_gnb(n))
    return;
  e = &(g_lte.enb[n]);
  g_rat->kenb_star(x->kenb, e->pci, e->earfcn, kstar);
  x->ho_pending = 1;
  x->ho_peer = n;
  x->state_t = g_lte.now;
  s1_send(x2_ho_req, c, n, x->ue, x->qci2, (int) x->teid_ul2, x->teid_ul,
          kstar, 32);
}

/* nr: the release with suspend, after inactive= ms of no packet: an
   i-rnti of the cell and the ue; the context served 50 ms more for the
   release to reach the ue, then inactive, its n3 tunnel kept */
static void enb_suspend(int c, t_ctx *x)
{
  uint8_t m[5];
  x->irnti = 0x80000000u | ((uint32_t) c << 8) | (uint32_t) x->ue;
  m[0] = 0;
  put32(m + 1, x->irnti);
  x->state_t = g_lte.now;
  x->ran_paged = 0;
  enb_dcch(x, rr_release, m, 5);
}

/* a packet for an inactive ue: held in its drb, the paging of the ran at
   its occasions in this cell, two cycles */
void enb_ran_page(int c, int u)
{
  t_enb *e = &(g_lte.enb[c]);
  t_ctx *x = e->ctx[u];
  if ((!x) || (x->state != cx_inactive) || x->ran_paged)
    return;
  x->ran_paged = 1;
  e->page[u] = 2;
  e->page_until[u] = g_lte.now + 2560000;
  ev_add(ev_ran_paging, u, c, 0);
}

/* the drb lcid of an inactive context y to x: its sdus held for the
   complete, an am one its counts kept */
static void resume_drb(t_ctx *x, t_ctx *y, int lcid, int k)
{
  t_rb *rb = &(y->rb[lcid]);
  if (!rb->on)
    return;
  x->hold[k].max = LTE_RLC_Q + 8;
  rb_unwrap(rb, lcid, &(x->hold[k]));
  if (lcid == LTE_DRB)
    rb_init(&(x->rb[lcid]), lcid, 1, y->ue, ctx_deliver, x);
  else
    rb_init_ded(&(x->rb[lcid]), x->qci2, 1, y->ue, ctx_deliver, x);
  pdcp_keys(&(x->rb[lcid].pdcp), x->kenb, g_lte.eea, 0);
  if (rb->rlc.mode == rlc_am)
    {
    x->rb[lcid].pdcp.tx_count = rb->pdcp.tx_count;
    x->rb[lcid].pdcp.rx_count = rb->pdcp.rx_count;
    }
}

/* a resume request in a msg3: the context of its i-rnti, inactive or in
   the 50 ms of its release, taken by the new one, KgNB*, the resume on the
   ccch; none: a setup, the ue then sending a service request */
static void enb_resume(int c, t_ctx *x, uint8_t *d)
{
  t_enb *e = &(g_lte.enb[c]);
  uint32_t irnti = get32(d + 2);
  int u = x->ue, l;
  t_ctx *y = e->ctx[u];
  memcpy(x->cr_id, d, 6);
  if ((!y) || (!irnti) || (y->irnti != irnti) ||
      ((y->state != cx_inactive) && (y->state != cx_conn)))
    {
    KTRC("%s %s: ue%d resumes at %s%d with no context there, a setup",
         get_item_kind(), get_item_name(), u, g_rat->cell, c);
    ctx_place(x, u);
    ctx_state(x, cx_setup);
    }
  else
    {
    g_rat->kenb_star(y->kenb, e->pci, e->earfcn, x->kenb);
    x->conn = y->conn;
    x->teid_ul = y->teid_ul;
    x->teid_ul2 = y->teid_ul2;
    x->teid_dl2 = y->teid_dl2;
    x->qci2 = y->qci2;
    x->pdu = y->pdu;
    x->step = y->step;
    x->setup = y->setup;
    for (l = LTE_SRB1; l <= LTE_SRB2; l++)
      pdcp_keys(&(x->rb[l].pdcp), x->kenb, g_lte.eea, 1);
    resume_drb(x, y, LTE_DRB, 0);
    resume_drb(x, y, LTE_DRB2, 1);
    ctx_place(x, u);
    ctx_state(x, cx_resume);
    }
  x->act_t = g_lte.now;
  enb_ccch(x, (x->state == cx_setup) ? rr_setup : rr_resume);
  e->page[u] = 0;
}

/* the complete of a resume: connected, what was held down its drbs */
static void enb_resumed(t_ctx *x)
{
  t_pk *pk;
  int k, l;
  ctx_state(x, cx_conn);
  x->act_t = g_lte.now;
  for (k = 0; k < 2; k++)
    {
    l = k ? LTE_DRB2 : LTE_DRB;
    while ((pk = pq_get(&(x->hold[k]))) != NULL)
      {
      if (x->rb[l].on)
        rb_send(&(x->rb[l]), l, pk->d, pk->len, g_lte.now);
      free(pk);
      }
    }
}

/* an rrc message at the cell, from the context of a ue */
void enb_rrc_rx(int c, t_ctx *x, int lcid, uint8_t *d, int len)
{
  uint32_t tl;
  if (len < 1)
    {
    warn_bound("an empty rrc message at the cell, ignored", x->ue);
    return;
    }
  if (lcid == LTE_SRB0)
    {
    if ((d[0] == rr_resume_req) && (len >= 6) && (x->state == cx_msg3) &&
        (x->ue >= 1) && (g_rat == &g_rat_nr))
      {
      enb_resume(c, x, d);
      return;
      }
    if ((d[0] != rr_request) || (len < 6) || (x->state != cx_msg3) ||
        (x->ue < 1))
      {
      warn_bound("a ccch message the cell does not await, ignored", x->ue);
      return;
      }
    ctx_place(x, x->ue);
    memcpy(x->cr_id, d, 6);
    ctx_state(x, cx_setup);
    enb_ccch(x, rr_setup);
    return;
    }
  if (len < 2)
    {
    warn_bound("a dcch message shorter than its header at the cell, "
               "ignored", x->ue);
    return;
    }
  switch (d[0])
    {
    case rr_complete:
      if (x->state != cx_setup)
        {
        warn_bound("a setup complete out of its procedure, ignored", x->ue);
        break;
        }
      ctx_state(x, cx_conn);
      x->act_t = g_lte.now;
      g_lte.enb[c].page[x->ue] = 0;
      s1_send(s1_initial_ue, c, 0, x->ue, 0, x->conn, 0, d + 2, len - 2);
      break;
    case rr_ul_info:
      s1_send(s1_ul_nas, c, 0, x->ue, 0, 0, 0, d + 2, len - 2);
      break;
    case rr_smc_complete:
      x->rb[LTE_SRB1].pdcp.cipher = (g_lte.eea != 0);
      x->rb[LTE_SRB2].pdcp.cipher = (g_lte.eea != 0);
      if (x->step != 1)
        break;
      if (x->setup)
        {
        x->step = 2;
        enb_dcch(x, rr_cap_enq, NULL, 0);
        }
      else
        enb_reconf(x);
      break;
    case rr_cap_info:
      if (x->step == 2)
        enb_reconf(x);
      break;
    case rr_reconf_complete:
      if (x->sn == 2)
        enb_sn_done(c, x);
      else if (x->state == cx_ho_in)
        {
        ctx_state(x, cx_conn);
        g_lte.enb[c].ho_in += 1;
        ev_add(ev_ho, x->ue, c, x->ho_peer);
        KTRC("%s %s: ue%d confirmed its handover at %s%d", get_item_kind(),
             get_item_name(), x->ue, g_rat->cell, c);
        x->teid_dl = g_lte.teid_next++;
        g_lte.emm[x->ue].teid_dl = x->teid_dl;
        x->teid_dl2 = x->qci2 ? g_lte.teid_next++ : 0;
        s1_send(s1_path_switch, c, 0, x->ue, x->conn, (int) x->teid_dl2,
                g_lte.emm[x->ue].teid_dl, NULL, 0);
        }
      else if (x->step == 4)
        {
        x->step = 5;
        tl = x->teid_ul ? g_lte.teid_next++ : 0;
        x->teid_dl = tl;
        x->teid_dl2 = x->qci2 ? g_lte.teid_next++ : 0;
        s1_send(s1_ctx_setup_resp, c, 0, x->ue, 0, (int) x->teid_dl2, tl,
                NULL, 0);
        }
      else if (x->pdu == 1)
        {
        x->pdu = 2;
        tl = g_lte.teid_next++;
        x->teid_dl2 = x->qci2 ? g_lte.teid_next++ : 0;
        s1_send(s1_pdu_setup_resp, c, 0, x->ue, 0, (int) x->teid_dl2, tl,
                NULL, 0);
        }
      else if (x->erab)
        {
        x->erab = 0;
        x->teid_dl2 = g_lte.teid_next++;
        s1_send(s1_erab_setup_resp, c, 0, x->ue, 0, 0, x->teid_dl2, NULL, 0);
        }
      break;
    case rr_meas:
      enb_meas(c, x, d + 2, len - 2);
      break;
    case rr_meas_nr:
      enb_meas_nr(c, x, d + 2, len - 2);
      break;
    case rr_scg_fail:
      enb_scg_fail(c, x, d + 2, len - 2);
      break;
    case rr_resume_complete:
      if (x->state == cx_resume)
        enb_resumed(x);
      else
        warn_bound("a resume complete out of its procedure, ignored", x->ue);
      break;
    default:
      warn_bound("a dcch message the cell does not know, ignored", x->ue);
    }
}

/* each tti of a cell: the contexts of a procedure that never ended, the
   inactivity, the radio link failure seen from the cell */
void enb_rrc_tti(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  t_ctx *x;
  int u, fail;
  for (u = 1; u <= g_lte.nb_ue; u++)
    {
    if ((x = e->ctx[u]) == NULL)
      continue;
    if (x->state == cx_gone)
      {
      if (g_lte.now >= x->gone_t)
        ctx_free(x);
      continue;
      }
    /* twice the wait of the source: a ue late there is still welcome */
    if ((x->state == cx_ho_in) && (g_lte.now > x->state_t + 2 * HO_US))
      {
      KTRC("%s %s: ue%d did not confirm its handover at %s%d, its "
           "context freed", get_item_kind(), get_item_name(), u, g_rat->cell,
           c);
      ctx_free(x);
      continue;
      }
    if ((x->state == cx_setup) && (g_lte.now > x->state_t + SETUP_US))
      {
      ctx_free(x);
      continue;
      }
    /* a resume never completed, a radio event: released as after an rlf */
    if ((x->state == cx_resume) && (g_lte.now > x->state_t + SETUP_US))
      {
      KTRC("%s %s: ue%d did not complete its resume at %s%d, released",
           get_item_kind(), get_item_name(), u, g_rat->cell, c);
      ctx_lost(c, x);
      continue;
      }
    /* inactive, the paging of the ran unanswered: released toward the
       core, what it held lost, the paging of the core next */
    if (x->state == cx_inactive)
      {
      if ((x->ran_paged == 1) && (!e->page[u]))
        {
        KTRC("%s %s: ue%d did not answer the paging of the ran at %s%d, "
             "released", get_item_kind(), get_item_name(), u, g_rat->cell,
             c);
        x->ran_paged = -1;
        g_lte.emm[u].page_lost += (uint64_t) x->rb[LTE_DRB].rlc.sdu.nb;
        s1_send(s1_release_req, c, 0, u, 0, x->conn, 0, NULL, 0);
        }
      continue;
      }
    /* suspending: served 50 ms for its release, then inactive */
    if ((x->state == cx_conn) && x->irnti)
      {
      if (g_lte.now >= x->state_t + GONE_US)
        x->state = cx_inactive;
      continue;
      }
    /* its target never confirmed it, a radio event (a ue set out of reach
       at once): released as after an rlf; the path switch, its ack and
       the release cross the backhaul */
    if ((x->state == cx_ho_out) &&
        (g_lte.now > x->state_t + HO_US + S1_US(3)))
      {
      KTRC("%s %s: ue%d not confirmed at %s%d in time, released at %s%d",
           get_item_kind(), get_item_name(), u, g_rat->cell, x->ho_peer,
           g_rat->cell, c);
      ctx_lost(c, x);
      continue;
      }
    if ((x->state == cx_conn) && x->ho_pending &&
        (g_lte.now > x->state_t + HO_US + S1_US(2)))
      x->ho_pending = 0;
    if ((x->state != cx_conn) || x->rlf_t)
      continue;
    fail = (x->dl_kos >= DL_KOS_MAX) || rb_failed(x->rb);
    if ((!fail) && g_lte.inactive && (g_rat == &g_rat_nr) &&
        x->teid_ul && (x->pdu != 1) && (x->step == 5) && (!x->ho_pending) &&
        (g_lte.now > x->act_t + (uint64_t) g_lte.inactive * 1000))
      {
      enb_suspend(c, x);
      continue;
      }
    if (fail || (g_lte.inactivity &&
                 (g_lte.now > x->act_t + (uint64_t) g_lte.inactivity * 1000)))
      {
      x->rlf_t = 1;
      x->detach = fail ? 2 : 0;
      s1_send(s1_release_req, c, 0, u, fail, x->conn, 0, NULL, 0);
      }
    }
}

/* what the core sent to a context the cell has not. It crossed the end of
   that context, a cell set again, a ue out of reach: no fault */
static void no_ctx(int c, int u, const char *what)
{
  if (g_lte.now <= g_lte.enb[c].lost_t[u] + S1_US(3))
    KTRC("%s %s: ue%d has just left %s%d, dropped: %s", get_item_kind(),
         get_item_name(), u, g_rat->cell, c, what);
  else
    warn_bound(what, u);
}

/* a nas message of the mme for a ue */
static void enb_nas_down(int c, int u, uint8_t *nas, int len)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  if ((!x) || ((x->state != cx_conn) && (x->state != cx_setup)))
    {
    no_ctx(c, u, "a nas message for a ue of no context at the cell, dropped");
    return;
    }
  enb_dcch(x, rr_dl_info, nas, len);
}

/* the initial context setup: KeNB, the security mode of the access
   stratum, then the drb and the nas of the mme */
static void enb_ctx_setup(int c, int u, uint8_t *kenb, uint8_t *nas, int len,
                          uint32_t teid_ul, int qci2, uint32_t teid_ul2)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  uint8_t m[2];
  int l;
  if ((!x) || (x->state != cx_conn))
    {
    no_ctx(c, u, "a context setup for a ue of no context at the cell, "
           "dropped");
    return;
    }
  memcpy(x->kenb, kenb, 32);
  x->teid_ul = teid_ul;
  x->qci2 = qci2;
  x->teid_ul2 = teid_ul2;
  if ((len > 0) && (len <= LTE_NAS_MAX))
    {
    memcpy(x->nas, nas, len);
    x->nas_len = len;
    }
  for (l = LTE_SRB1; l <= LTE_SRB2; l++)
    {
    pdcp_keys(&(x->rb[l].pdcp), kenb, g_lte.eea, 1);
    x->rb[l].pdcp.cipher = 0;
    }
  x->step = 1;
  m[0] = (uint8_t) g_lte.eea;
  m[1] = 2;
  enb_dcch(x, rr_smc, m, 2);
}

/* the e-rab of a dedicated bearer for a connected ue: its drb, the nas of
   its activation in a reconfiguration */
static void enb_erab_setup(int c, int u, int qci, uint32_t teid_ul2,
                           uint8_t *nas, int len)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  uint8_t m[LTE_NAS_MAX + 4];
  if ((!x) || (x->state != cx_conn) || (x->step != 5) || x->erab ||
      (qci < 1) || (qci > 9) || (len < 1) || (len > LTE_NAS_MAX))
    {
    no_ctx(c, u, "an e-rab setup for a ue not connected at the cell, "
           "dropped");
    return;
    }
  if (x->qci2 != qci)
    rb_free(&(x->rb[LTE_DRB2]));
  x->qci2 = qci;
  x->teid_ul2 = teid_ul2;
  drbs_on(x);
  x->erab = 1;
  m[0] = 16 | 8;
  m[1] = (uint8_t) qci;
  memcpy(m + 2, nas, len);
  enb_dcch(x, rr_reconf, m, len + 2);
}

/* the pdu session of a connected ue of the nr: its drbs, the default
   flow and the one of its 5qi, the nas of its accept in a
   reconfiguration */
static void enb_pdu_setup(int c, int u, uint32_t teid_ul, int qci2,
                          uint32_t teid_ul2, uint8_t *nas, int len)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  uint8_t m[LTE_NAS_MAX + 4];
  int k = 1;
  if ((!x) || (x->state != cx_conn) || (x->step < 4) || (x->pdu == 1) ||
      (!teid_ul) || (qci2 < 0) || (qci2 > 9) || (len < 1) ||
      (len > LTE_NAS_MAX))
    {
    no_ctx(c, u, "a pdu session setup for a ue not connected at the cell, "
           "dropped");
    return;
    }
  x->teid_ul = teid_ul;
  x->qci2 = qci2;
  x->teid_ul2 = teid_ul2;
  drbs_on(x);
  x->pdu = 1;
  m[0] = 1 | 8;
  if (qci2)
    {
    m[0] |= 16;
    m[k++] = (uint8_t) qci2;
    }
  memcpy(m + k, nas, len);
  enb_dcch(x, rr_reconf, m, k + len);
}

/* the release of the mme: the rrc release to the ue, the context after;
   that of a connection the ue has already replaced is nothing to it */
static void enb_release(int c, int u, int detach, int conn)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  uint8_t cause = (uint8_t) detach;
  if ((!x) || (x->conn != conn))
    return;
  if (x->sn)
    s1_send(x2_sgnb_release, c, x->sn_cell, u, 0, 0, 0, NULL, 0);
  x->sn = 0;
  if ((x->state == cx_conn) && (x->detach != 2))
    enb_dcch(x, rr_release, &cause, 1);
  x->state = cx_gone;
  x->gone_t = g_lte.now + ((x->detach == 2) ? 0 : GONE_US);
  s1_send(s1_release_complete, c, 0, u, 0, 0, 0, NULL, 0);
}

/* a paging of the mme: two paging cycles at the occasions of the ue, or
   until its connection at the cell */
static void enb_page(int c, int u)
{
  t_enb *e = &(g_lte.enb[c]);
  if (!e->power)
    return;
  e->page[u] = 1;
  e->page_until[u] = g_lte.now + 2560000;
}

static void enb_path_switched(int c, int u)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  if (x)
    s1_send(x2_release, c, x->ho_peer, u, 0, 0, 0, NULL, 0);
}

/* the target of a handover: a context of KeNB*, a dedicated preamble */
static void enb_ho_req(int c, int src, int u, uint8_t *kstar, int len,
                       uint32_t teid_ul, int qci2, uint32_t teid_ul2)
{
  t_ctx *x;
  int l;
  if ((len < 32) || (!g_lte.enb[c].power))
    return;
  x = ctx_new(c, u, rnti_alloc(c));
  ctx_state(x, cx_ho_in);
  x->ho_peer = src;
  memcpy(x->kenb, kstar, 32);
  x->teid_ul = teid_ul;
  for (l = LTE_SRB1; l <= LTE_SRB2; l++)
    pdcp_keys(&(x->rb[l].pdcp), x->kenb, g_lte.eea, 1);
  x->qci2 = qci2;
  x->teid_ul2 = teid_ul2;
  drbs_on(x);
  x->step = 5;
  s1_send(x2_ho_ack, c, src, u, x->rnti, 52 + (u % 12), 0, NULL, 0);
}

/* the source: the handover command, the sdus of its drbs to the target,
   the counts of the dedicated one after those of the default when am */
static void enb_ho_ack(int c, int target, int u, int rnti, int preamble)
{
  t_ctx *x = g_lte.enb[c].ctx[u];
  uint8_t m[5], cnt[8];
  t_pq q[2];
  t_pk *pk;
  int n = 0, k;
  if ((!x) || (x->state != cx_conn) || (!x->ho_pending))
    {
    warn_bound("a handover acknowledge for no handover under way, ignored",
               u);
    return;
    }
  enb_sn_release(c, x, 0);
  m[0] = 4;
  m[1] = (uint8_t) target;
  put16(m + 2, rnti);
  m[4] = (uint8_t) preamble;
  enb_dcch(x, rr_reconf, m, 5);
  KTRC("%s %s: ue%d sent from %s%d to %s%d, rnti %d", get_item_kind(),
       get_item_name(), u, g_rat->cell, c, g_rat->cell, target, rnti);
  ctx_state(x, cx_ho_out);
  x->ho_peer = target;
  g_lte.enb[c].ho_out += 1;
  memset(q, 0, sizeof(q));
  q[0].max = q[1].max = LTE_RLC_Q + 8;
  rb_unwrap(&(x->rb[LTE_DRB]), LTE_DRB, &(q[0]));
  rb_unwrap(&(x->rb[LTE_DRB2]), LTE_DRB2, &(q[1]));
  if (x->rb[LTE_DRB2].on && (x->rb[LTE_DRB2].rlc.mode == rlc_am))
    {
    put32(cnt, x->rb[LTE_DRB2].pdcp.tx_count);
    put32(cnt + 4, x->rb[LTE_DRB2].pdcp.rx_count);
    n = 8;
    }
  s1_send(x2_sn_status, c, target, u, (int) x->rb[LTE_DRB].pdcp.tx_count,
          (int) x->rb[LTE_DRB].pdcp.rx_count, 0, cnt, n);
  for (k = 0; k < 2; k++)
    while ((pk = pq_get(&(q[k]))) != NULL)
      {
      s1_send(x2_fwd, c, target, u, k, 0, 0, pk->d, pk->len);
      free(pk);
      }
}

/* a cell switched off: its ues lose it, the mme is told; a gnb tells
   the enbs of its ues, an enb the gnbs of theirs */
void enb_power(int c, int on)
{
  t_enb *e = &(g_lte.enb[c]);
  t_ctx *x;
  int u;
  if (on || (!e->power))
    {
    e->power = on ? 1 : e->power;
    return;
    }
  e->power = 0;
  for (u = 1; u <= g_lte.nb_uex; u++)
    if ((x = e->ctx[u]) != NULL)
      {
      if (cell_gnb(c) && (x->state != cx_ho_out) && (x->state != cx_gone))
        s1_send(x2_sgnb_release_req, c, x->ho_peer, ue_main(u), 4, 0, 0,
                NULL, 0);
      else if ((x->state == cx_conn) || (x->state == cx_inactive))
        {
        if (x->sn)
          s1_send(x2_sgnb_release, c, x->sn_cell, u, 0, 0, 0, NULL, 0);
        s1_send(s1_release_req, c, 0, u, 1, x->conn, 0, NULL, 0);
        }
      ctx_free(x);
      }
  for (u = 0; u < 8; u++)
    ctx_free(e->tctx[u]);
  memset(e->rar, 0, sizeof(e->rar));
  memset(e->page, 0, sizeof(e->page));
}

/* a new bw=, tm= or earfcn=: the cell off then on, its connected ues
   through a radio link failure */
void enb_restart(int c)
{
  int u;
  enb_power(c, 0);
  for (u = 1; u <= g_lte.nb_uex; u++)
    if ((g_lte.ue[u].cell == c) && (g_lte.ue[u].rrc == rrc_conn))
      ue_drop_to_idle(u, RLF_CELL);
  enb_power(c, 1);
}

/* a message of the mme or of another cell */
void enb_s1_rx(t_s1 *m)
{
  int c = m->enb, u = m->ue, k, l;
  t_ctx *x;
  switch (m->kind)
    {
    case s1_dl_nas:
      enb_nas_down(c, u, m->d, m->len);
      break;
    case s1_ctx_setup:
      if (m->len < 32)
        warn_bound("a context setup of no key, dropped", u);
      else
        {
        x = g_lte.enb[c].ctx[u];
        if (x)
          x->setup = m->v1;
        k = m->v2 ? 36 : 32;
        if (m->len < k)
          warn_bound("a context setup of no teid for its dedicated bearer, "
                     "dropped", u);
        else
          enb_ctx_setup(c, u, m->d, m->d + k, m->len - k, m->teid, m->v2,
                        m->v2 ? get32(m->d + 32) : 0);
        }
      break;
    case s1_erab_setup:
      enb_erab_setup(c, u, m->v1, m->teid, m->d, m->len);
      break;
    case s1_pdu_setup:
      enb_pdu_setup(c, u, m->teid, m->v1, (uint32_t) m->v2, m->d, m->len);
      break;
    case s1_release_cmd:
      enb_release(c, u, m->v1, m->v2);
      break;
    case s1_paging:
      enb_page(c, u);
      break;
    case s1_path_switch_ack:
      enb_path_switched(c, u);
      break;
    case x2_ho_req:
      enb_ho_req(m->peer, c, u, m->d, m->len, m->teid, m->v1,
                 (uint32_t) m->v2);
      break;
    case x2_ho_ack:
      enb_ho_ack(m->peer, c, u, m->v1, m->v2);
      break;
    case x2_sn_status:
      x = g_lte.enb[m->peer].ctx[u];
      if (x && x->rb[LTE_DRB].on)
        {
        x->rb[LTE_DRB].pdcp.tx_count = (uint32_t) m->v1;
        x->rb[LTE_DRB].pdcp.rx_count = (uint32_t) m->v2;
        }
      if (x && x->rb[LTE_DRB2].on && (m->len >= 8))
        {
        x->rb[LTE_DRB2].pdcp.tx_count = get32(m->d);
        x->rb[LTE_DRB2].pdcp.rx_count = get32(m->d + 4);
        }
      break;
    case x2_fwd:
      x = g_lte.enb[m->peer].ctx[u];
      l = m->v1 ? LTE_DRB2 : LTE_DRB;
      if (x && x->rb[l].on)
        rb_send(&(x->rb[l]), l, m->d, m->len, g_lte.now);
      else
        {
        warn_bound("a packet forwarded between cells for no bearer, dropped",
                 u);
        lte_lost();
        }
      break;
    case x2_release:
      x = g_lte.enb[m->peer].ctx[u];
      if (x && (x->state == cx_ho_out))
        ctx_free(x);
      break;
    default:
      KERR("ERROR %s %s: an s1 message of kind %d at the cell",
           get_item_kind(), get_item_name(), m->kind);
    }
}

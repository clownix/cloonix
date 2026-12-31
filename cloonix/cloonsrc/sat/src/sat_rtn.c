/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* DVB-RCS2 return link: the legacy dama of the gateway and the agent of a
   terminal, the bursts in rle, Slotted Aloha with CRDSA or DSA. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "sat.h"

#define SA_HDR 15
#define NB_REQ (SAT_MAX_ST + SAT_SIM_MAX)

int rtn_slots(t_sat *a, int spot)
{
  t_spot *p = &(a->spot[spot]);
  double bw = p->rtn_bw - p->aloha_bw;
  int i;
  for (i = 1; i <= a->nb_st; i++)
    if ((a->st[i].spot == spot) && (a->st[i].access == acc_scpc))
      bw -= a->st[i].scpc_bw;
  if (bw <= 0)
    return 0;
  return (int) floor(carrier_symrate(bw, p->rtn_ro) * a->rtn_ms / 1000.0 /
                     p->burst);
}

int sa_slots(t_sat *a, int spot)
{
  t_spot *p = &(a->spot[spot]);
  int n;
  if (p->aloha_bw <= 0)
    return 0;
  n = (int) floor(carrier_symrate(p->aloha_bw, p->rtn_ro) * a->rtn_ms /
                  1000.0 / p->burst) * p->sa_frame;
  return (n > SAT_SA_MAX_SLOTS) ? SAT_SA_MAX_SLOTS : n;
}

static int kbps_slots(double kbps, double ms, int pbits)
{
  if (kbps <= 0)
    return 0;
  return (int) ceil(kbps * ms / pbits);
}

/* a terminal or a simulated one, as the dama of its group sees it */
typedef struct t_req
{
  int *alloc;
  int cra;
  int rbdc_max;
  double rbdc_req;
  int rbdc_expire;
  double *vbdc_vol;
  int pbits;
} t_req;

/* the slots S of one group: cra first, rbdc shared fairly when asked beyond
   what is left, vbdc in turn, fca of what remains; an rbdc request taken
   less its cra */
static void dama_group(t_sat *a, t_spot *p, int spot, t_req *r, int n,
                       int S, int *rr)
{
  static int want[NB_REQ];
  int R, i, k, g, sum, used, per;
  for (sum = 0, k = 0; k < n; k++)
    {
    *(r[k].alloc) = kbps_slots(r[k].cra, a->rtn_ms, r[k].pbits);
    sum += *(r[k].alloc);
    }
  if (sum > S)
    {
    warn_bound("the cra of its terminals is more than the carrier holds, "
               "cut in proportion", -spot);
    for (k = 0; k < n; k++)
      *(r[k].alloc) = (int) ((int64_t) *(r[k].alloc) * S / sum);
    sum = S;
    }
  R = S - sum;
  for (sum = 0, k = 0; k < n; k++)
    {
    want[k] = 0;
    if (p->sf < r[k].rbdc_expire)
      want[k] = kbps_slots(fmin(fmax(0, r[k].rbdc_req - r[k].cra),
                                r[k].rbdc_max), a->rtn_ms, r[k].pbits);
    sum += want[k];
    }
  if (sum <= R)
    {
    for (k = 0; k < n; k++)
      *(r[k].alloc) += want[k];
    R -= sum;
    }
  else
    {
    for (used = 0, k = 0; k < n; k++)
      {
      g = (int) ((int64_t) want[k] * R / sum);
      *(r[k].alloc) += g;
      want[k] -= g;
      used += g;
      }
    for (i = 0; (used < R) && (i < n * 2); i++)
      {
      k = (*rr + i) % n;
      if (want[k] > 0)
        {
        *(r[k].alloc) += 1;
        want[k] -= 1;
        used += 1;
        }
      }
    R = 0;
    }
  for (i = 0; (R > 0) && (i < n); i++)
    {
    k = (*rr + i) % n;
    if (*(r[k].vbdc_vol) > 0)
      {
      g = (int) ceil(*(r[k].vbdc_vol) * 1000.0 / r[k].pbits);
      if (g > R)
        g = R;
      *(r[k].alloc) += g;
      *(r[k].vbdc_vol) -= g * r[k].pbits / 1000.0;
      if (*(r[k].vbdc_vol) < 0)
        *(r[k].vbdc_vol) = 0;
      R -= g;
      }
    }
  if ((p->fca > 0) && (R > 0))
    for (k = 0; k < n; k++)
      {
      per = kbps_slots(p->fca, a->rtn_ms, r[k].pbits);
      g = R / n;
      *(r[k].alloc) += (per < g) ? per : g;
      }
  *rr = (*rr + 1) % n;
}

/* each superframe, the slots of the terminals of each group of the spot,
   its share of the dama slots; the simulated terminals are of group 1 */
void dama_ctrl(t_sat *a, int spot)
{
  static t_req r[NB_REQ];
  t_spot *p = &(a->spot[spot]);
  int S = rtn_slots(a, spot), g, i, n, robust;
  t_st *s;
  t_sim *m;
  for (i = 1; i <= a->nb_st; i++)
    if (a->st[i].spot == spot)
      a->st[i].alloc_slots = 0;
  for (i = 0; i < p->nb_sim; i++)
    p->sim[i].alloc = 0;
  robust = wf_payload(wf_required(p->rtn_wf_ok, p->burst, -100.0)) * 8;
  for (g = 0; g < SAT_NB_GRP; g++)
    {
    n = 0;
    for (i = 1; i <= a->nb_st; i++)
      {
      s = &(a->st[i]);
      if ((s->spot != spot) || (!s->gw_logged) || (s->access != acc_dama) ||
          (s->group != g + 1))
        continue;
      s->rtn_wf = wf_required(p->rtn_wf_ok, p->burst, s->rtn_cn_known ?
                              s->rtn_cn - a->rtn_margin : -100.0);
      r[n].alloc = &(s->alloc_slots);
      r[n].cra = s->cra;
      r[n].rbdc_max = s->rbdc_max;
      r[n].rbdc_req = s->rbdc_req;
      r[n].rbdc_expire = s->rbdc_expire;
      r[n].vbdc_vol = &(s->vbdc_vol);
      r[n].pbits = wf_payload(s->rtn_wf) * 8;
      n += 1;
      }
    for (i = 0; (g == 0) && (i < p->nb_sim); i++)
      {
      m = &(p->sim[i]);
      r[n].alloc = &(m->alloc);
      r[n].cra = m->cra;
      r[n].rbdc_max = m->rbdc_max;
      r[n].rbdc_req = m->rbdc_req;
      r[n].rbdc_expire = m->rbdc_expire;
      r[n].vbdc_vol = &(m->vbdc_vol);
      r[n].pbits = robust;
      n += 1;
      }
    if (n)
      dama_group(a, p, spot, r, n, (int) ((int64_t) S * p->rtn_grp[g] / 100),
                 &(p->rr[g]));
    }
}

/* the requests of a terminal, kb/s = b/ms: the rbdc of the fifos of rbdc
   access, the vbdc of those of vbdc access */
void dama_agent_sac(t_sat *a, t_st *s, int *rbdc, int *vbdc)
{
  double sf_ms = a->rtn_ms, sync_sf = a->sync_ms / a->rtn_ms;
  double qbits = 0, arr = 0, vbits = 0, prev = 0, granted, req, r;
  int q, i, win;
  for (q = 0; q < SAT_NB_QOS; q++)
    {
    if (s->fifo_acc[q] == fa_rbdc)
      {
      qbits += s->q[q].bytes * 8.0;
      arr += s->q[q].arrived_bits;
      }
    else if (s->fifo_acc[q] == fa_vbdc)
      vbits += s->q[q].bytes * 8.0;
    s->q[q].arrived_bits = 0;
    }
  for (i = 0; i < s->rbdc_nprev; i++)
    prev += s->rbdc_prev[i];
  granted = sync_sf * prev * sf_ms;
  req = (qbits > granted) ? (qbits - granted) / (s->msl * sf_ms) : 0;
  r = arr / (sync_sf * sf_ms) + req;
  if (r > s->rbdc_max)
    r = s->rbdc_max;
  win = (int) (s->msl / sync_sf) + 1;
  if (win > 8)
    win = 8;
  if (win < 1)
    win = 1;
  /* a cnf of msl or of the superframes shrinks the window: the last ones
     kept */
  if (s->rbdc_nprev >= win)
    {
    memmove(&(s->rbdc_prev[0]), &(s->rbdc_prev[s->rbdc_nprev - win + 1]),
            (win - 1) * sizeof(double));
    s->rbdc_nprev = win;
    }
  else
    s->rbdc_nprev += 1;
  s->rbdc_prev[s->rbdc_nprev - 1] = r;
  *rbdc = (int) ceil(r);
  *vbdc = (int) ceil(vbits / 1000.0);
  if (*vbdc > s->vbdc_max)
    *vbdc = s->vbdc_max;
}

/* the fifos a carrier takes: dama those of rbdc, vbdc and cra access, the
   aloha carrier those of aloha access, or all of a terminal on aloha */
static int fifo_mask(t_st *s, int aloha)
{
  int q, m = 0;
  for (q = 0; q < SAT_NB_QOS; q++)
    if ((s->access == acc_aloha) ? aloha : ((s->fifo_acc[q] == fa_aloha) ==
                                            aloha))
      m |= 1 << q;
  return m;
}

int st_uses_aloha(t_st *s)
{
  return (s->access == acc_aloha) ||
         ((s->access == acc_dama) && fifo_mask(s, 1));
}

/* rle ppdus from the fifos of mask, an alpdu in progress first; 0
   nothing left */
static int fill_rle(t_st *s, uint8_t *d, int off, int room_end, int *qos0,
                    int mask)
{
  int q, n, done;
  t_pk *pk, *cont;
  while (off < room_end)
    {
    pk = NULL;
    for (q = 0; (q < SAT_NB_QOS) &&
                ((!(mask & (1 << q))) || (!s->rle[q].pk)); q++);
    if (q == SAT_NB_QOS)
      {
      for (q = 0; (q < SAT_NB_QOS) &&
                  ((!(mask & (1 << q))) || (!s->q[q].head)); q++);
      if (q == SAT_NB_QOS)
        break;
      pk = s->q[q].head;
      }
    cont = s->rle[q].pk;
    n = rle_put(&(s->rle[q]), q, d + off, room_end - off, pk, g_sat.rle_crc,
                &done);
    if (n == 0)
      break;
    if (*qos0 < 0)
      *qos0 = q;
    if (pk)
      pq_get(&(s->q[q]));
    off += n;
    if (done)
      {
      free(cont ? cont : pk);
      s->c_tx_pk += 1;
      }
    }
  return off;
}

int rtn_bursts(t_sat *a, t_st *s, int slots, int wf,
               void (*emit)(t_st *s, uint8_t *d, int len, int wf, int k))
{
  uint8_t d[SAT_BURST_MAX];
  int P = wf_payload(wf), k, off, qos0, nb = 0, mask = fifo_mask(s, 0);
  if (P > SAT_BURST_MAX)
    {
    warn_bound("a waveform of a payload more than a burst holds, cut", s->tal);
    P = SAT_BURST_MAX;
    }
  for (k = 0; k < slots; k++)
    {
    memset(d, 0, P);
    qos0 = -1;
    off = fill_rle(s, d, SAT_LABEL, P, &qos0, mask);
    if (off == SAT_LABEL)
      break;
    label_put(d, s->tal, a->mesh ? SAT_BCAST : SAT_GW_TAL, qos0);
    emit(s, d, P, wf, k);
    nb += 1;
    }
  return nb;
}

static void boff_ready(t_st *s)
{
  if (s->boff == boff_beb)
    s->cw = 1;
  else if (s->boff == boff_eied)
    s->cw = (int) (s->cw / sqrt((double) s->cw_mult));
  else
    s->cw = s->cw / s->cw_mult;
  if (s->cw < 1)
    s->cw = 1;
  s->boff_wait = (int) (drand48() * s->cw);
}

static void boff_collision(t_st *s)
{
  s->cw = s->cw * s->cw_mult;
  if (s->cw > s->cw_max)
    s->cw = s->cw_max;
  if (s->cw < 1)
    s->cw = 1;
  s->boff_wait = (int) (drand48() * s->cw);
}

void sa_agent_ack(t_st *s, int id)
{
  int i;
  for (i = 0; i < 64; i++)
    if (s->sa[i].used && (s->sa[i].id == id))
      {
      s->sa[i].used = 0;
      s->c_sa_ok += 1;
      boff_ready(s);
      return;
      }
  warn_bound("an aloha ack of a packet given up, sa_timeout less than its "
             "round trip", s->tal);
}

/* a timeout without ack is a collision; retries after the backoff; a count
   of frames gone back, sa_frame= made longer, is one too */
void sa_agent_tick(t_st *s, int frame)
{
  t_sa_pkt *k;
  int i;
  for (i = 0; i < 64; i++)
    {
    k = &(s->sa[i]);
    if (!k->used)
      continue;
    if ((k->sent_frame >= 0) && ((frame < k->sent_frame) ||
                                 (frame - k->sent_frame >= s->sa_timeout)))
      {
      s->c_sa_coll += 1;
      boff_collision(s);
      k->tries += 1;
      if (k->tries > s->sa_retry)
        {
        k->used = 0;
        s->c_sa_drop += 1;
        sat_lost();
        sa_gw_gone(s, k->id);
        continue;
        }
      k->sent_frame = -1;
      k->wait = s->boff_wait;
      }
    else if ((k->sent_frame < 0) && (k->wait > 0))
      k->wait -= 1;
    }
}

static void sa_send(t_st *s, t_sa_pkt *k, int nslots, int frame,
                    void (*emit)(t_st *s, int id, int slot, int frame,
                                 uint8_t *d, int len, int replicas))
{
  int r = s->replicas, i, j, sl[3];
  if (r > nslots)
    r = nslots;
  if (r > 3)
    r = 3;
  for (i = 0; i < r; i++)
    {
    do
      {
      sl[i] = (int) (drand48() * nslots);
      for (j = 0; (j < i) && (sl[j] != sl[i]); j++);
      } while (j < i);
    }
  k->d[8] = (uint8_t) r;
  for (i = 0; i < 3; i++)
    {
    k->d[9 + 2*i] = (uint8_t) ((i < r) ? sl[i] >> 8 : 0);
    k->d[10 + 2*i] = (uint8_t) ((i < r) ? sl[i] : 0);
    }
  for (i = 0; i < r; i++)
    emit(s, k->id, sl[i], frame, k->d, k->len, r);
  k->sent_frame = frame;
}

/* each Slotted Aloha frame: the retries due, then new packets of its aloha
   fifos, sa_max at most, each in replicas slots at random; 64 ids at most
   from the oldest out, the window of the gateway */
void sa_agent_frame(t_sat *a, t_st *s, int frame,
                    void (*emit)(t_st *s, int id, int slot, int frame,
                                 uint8_t *d, int len, int replicas))
{
  int nslots = sa_slots(a, s->spot), P, i, q, sent = 0, qos0, off, span;
  int mask = fifo_mask(s, 1);
  t_sa_pkt *k;
  sa_agent_tick(s, frame);
  if (nslots < 1)
    {
    for (q = 0; q < SAT_NB_QOS; q++)
      if ((mask & (1 << q)) && s->q[q].head)
        {
        warn_bound("an aloha terminal on a spot of no aloha_bw, it waits",
                   s->tal);
        break;
        }
    return;
    }
  P = wf_payload(wf_required(NULL, a->spot[s->spot].burst, -100.0));
  if (P > SAT_BURST_MAX)
    {
    warn_bound("a waveform of a payload more than an aloha packet holds, cut",
               s->tal);
    P = SAT_BURST_MAX;
    }
  for (i = 0; (i < 64) && (sent < s->sa_max); i++)
    {
    k = &(s->sa[i]);
    if (k->used && (k->sent_frame < 0) && (k->wait == 0))
      {
      sa_send(s, k, nslots, frame, emit);
      sent += 1;
      }
    }
  for (span = 0, i = 0; i < 64; i++)
    if (s->sa[i].used && (((s->sa_id - s->sa[i].id) & 0xFFFF) > span))
      span = (s->sa_id - s->sa[i].id) & 0xFFFF;
  for (i = 0; (i < 64) && (sent < s->sa_max) && (span < 64); i++)
    {
    k = &(s->sa[i]);
    if (k->used)
      continue;
    memset(k->d, 0, P);
    qos0 = -1;
    off = fill_rle(s, k->d, SA_HDR, P, &qos0, mask);
    if (off == SA_HDR)
      break;
    k->used = 1;
    k->id = s->sa_id;
    s->sa_id = (s->sa_id + 1) & 0xFFFF;
    k->len = P;
    k->tries = 0;
    k->wait = 0;
    label_put(k->d, s->tal, SAT_GW_TAL, qos0);
    k->d[6] = (uint8_t) (k->id >> 8);
    k->d[7] = (uint8_t) k->id;
    sa_send(s, k, nslots, frame, emit);
    sent += 1;
    span += 1;
    }
}

/* the replicas of a frame, ok per replica of a decoded packet; CRDSA
   cancels the replicas of each packet decoded and tries again, DSA does
   one pass; simu packets of no terminal load the slots */
int sa_resolve(t_sa_rx *rx, int nb, int dsa, int simu, int replicas,
               int slots, int *ok)
{
  int *cnt, *pkt, *dec, *pslot, nb_pkt = 0, i, j, k, prog, nrep, total;
  if (slots < 1)
    return 0;
  if (replicas > 3)
    replicas = 3;
  if (replicas < 1)
    replicas = 1;
  total = nb + simu * replicas;
  cnt = item_alloc(slots * sizeof(int));
  pkt = item_alloc((total + 1) * sizeof(int));
  pslot = item_alloc((total + 1) * sizeof(int));
  dec = item_alloc((nb + simu + 1) * sizeof(int));
  for (i = 0; i < nb; i++)
    {
    for (j = 0; (j < i) && ((rx[j].st != rx[i].st) || (rx[j].id != rx[i].id));
         j++);
    pkt[i] = (j < i) ? pkt[j] : nb_pkt++;
    pslot[i] = rx[i].slot % slots;
    cnt[pslot[i]] += 1;
    }
  nrep = nb;
  for (k = 0; k < simu; k++, nb_pkt++)
    for (j = 0; j < replicas; j++)
      {
      pkt[nrep] = nb_pkt;
      pslot[nrep] = (int) (drand48() * slots);
      cnt[pslot[nrep]] += 1;
      nrep += 1;
      }
  do
    {
    prog = 0;
    for (i = 0; i < nrep; i++)
      if ((!dec[pkt[i]]) && (cnt[pslot[i]] == 1))
        {
        dec[pkt[i]] = 1;
        prog = 1;
        if (!dsa)
          for (j = 0; j < nrep; j++)
            if (pkt[j] == pkt[i])
              cnt[pslot[j]] -= 1;
        }
    } while (prog && !dsa);
  for (k = 0, i = 0; i < nb; i++)
    {
    ok[i] = dec[pkt[i]];
    for (j = 0; (j < i) && (pkt[j] != pkt[i]); j++);
    if (ok[i] && (j == i))
      k += 1;
    }
  free(cnt);
  free(pkt);
  free(pslot);
  free(dec);
  return k;
}

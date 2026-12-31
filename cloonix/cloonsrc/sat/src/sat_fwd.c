/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The forward scheduling of DVB-S2: one BBFrame in progress per modcod, a
   frame leaves when full and its symbols fit, the frames left in progress
   leave at the end of the tick, the symbols unused carried one tick or one
   robust frame. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "sat.h"

double carrier_symrate(double bw_khz, double ro)
{
  return bw_khz * 1000.0 / (1.0 + ro);
}

int ro_bits(double ro)
{
  if ((ro > 0.34) && (ro < 0.36))
    return 0;
  if ((ro > 0.24) && (ro < 0.26))
    return 1;
  if ((ro > 0.19) && (ro < 0.21))
    return 2;
  return 3;
}

void fsch_init(t_fsch *s, t_pq *q)
{
  memset(s, 0, sizeof(t_fsch));
  s->q = q;
  s->fragp = &(s->frag_next);
}

void fsch_free(t_fsch *s)
{
  int i;
  for (i = 0; i < SAT_NB_MC; i++)
    free(s->inc[i]);
  for (i = 0; i < s->nb_pend; i++)
    free(s->pend[i]);
  if (s->gse.pk)
    free(s->gse.pk);
  memset(s->inc, 0, sizeof(s->inc));
  s->nb_order = 0;
  s->nb_pend = 0;
  s->remain = 0;
  memset(&(s->gse), 0, sizeof(t_gse_tx));
}

static t_bbf *frame_of(t_fsch *s, int mc)
{
  t_bbf *f = s->inc[mc];
  if (!f)
    {
    f = item_alloc(sizeof(t_bbf));
    f->mc = mc;
    f->len = SAT_BBHDR;
    f->dmask = 0;
    s->inc[mc] = f;
    s->order[s->nb_order++] = mc;
    }
  return f;
}

static void unorder(t_fsch *s, int mc)
{
  int i;
  for (i = 0; (i < s->nb_order) && (s->order[i] != mc); i++);
  if (i < s->nb_order)
    {
    memmove(&(s->order[i]), &(s->order[i+1]),
            (s->nb_order - i - 1) * sizeof(int));
    s->nb_order -= 1;
    }
  s->inc[mc] = NULL;
}

/* 1: no symbols left, the frame waits as pending */
static int complete(t_fsch *s, t_bbf *f, double *cap,
                    void (*emit)(t_bbf *f, void *ctx), void *ctx, int ro)
{
  double sym = mc_bbf_sym(f->mc);
  unorder(s, f->mc);
  if (*cap >= sym)
    {
    *cap -= sym;
    bbf_header(f, ro);
    emit(f, ctx);
    return 0;
    }
  if (s->nb_pend == 64)
    KOUT("ERROR sat %s: 64 pending frames", get_item_name());
  s->pend[s->nb_pend++] = f;
  return 1;
}

/* a carrier narrower than one frame a tick saves up for the longest one
   that waits, one of the most robust modcod at least */
static double keep_sym(t_fsch *s, double cap_sym)
{
  double keep = fmax(cap_sym, mc_bbf_sym(mc_robust()));
  int i;
  for (i = 0; i < s->nb_pend; i++)
    keep = fmax(keep, mc_bbf_sym(s->pend[i]->mc));
  for (i = 0; i < s->nb_order; i++)
    keep = fmax(keep, mc_bbf_sym(s->order[i]));
  return keep;
}

/* cap_sym: the symbols of this tick; frames emitted counted back */
int fsch_run(t_fsch *s, double cap_sym, int (*mc_of)(int dst, void *ctx),
             void *ctx, void (*emit)(t_bbf *f, void *ctx), int ro)
{
  double cap = cap_sym + s->remain, sym, keep;
  int i, q, n, mc, dst, done, full = 0, nb = 0;
  t_pk *pk, *cont;
  t_bbf *f;
  while (s->nb_pend)
    {
    f = s->pend[0];
    sym = mc_bbf_sym(f->mc);
    if (cap < sym)
      break;
    cap -= sym;
    bbf_header(f, ro);
    emit(f, ctx);
    nb += 1;
    memmove(&(s->pend[0]), &(s->pend[1]), (s->nb_pend - 1) * sizeof(t_bbf *));
    s->nb_pend -= 1;
    }
  if (s->nb_pend)
    full = 1;
  for (q = 0; (!full) && (q < SAT_NB_QOS); q++)
    {
    while ((!full) && (s->gse.pk || s->q[q].head))
      {
      cont = s->gse.pk;
      pk = cont ? NULL : s->q[q].head;
      dst = cont ? cont->dst : pk->dst;
      mc = mc_of(dst, ctx);
      f = frame_of(s, mc);
      n = gse_put(&(s->gse), f->d + f->len, mc_bbf_data(mc) + SAT_BBHDR -
                  f->len, pk, s->fragp, &done);
      if (n == 0)
        {
        if (f->len == SAT_BBHDR)
          KOUT("ERROR sat %s: a pdu no frame of %d holds", get_item_name(), mc);
        full = complete(s, f, &cap, emit, ctx, ro);
        nb += !full;
        continue;
        }
      f->len += n;
      f->dmask |= 1u << (dst & 31);
      if (pk && (pq_get(&(s->q[q])) != pk))
        KOUT("ERROR sat %s: fifo %d head moved", get_item_name(), q);
      if (done)
        free(cont ? cont : pk);
      if (s->gse.pk || (f->len >= mc_bbf_data(mc) + SAT_BBHDR))
        {
        full = complete(s, f, &cap, emit, ctx, ro);
        nb += !full;
        }
      }
    if (s->q[q].head)
      break;
    }
  for (i = 0; (!full) && (s->nb_order); )
    {
    f = s->inc[s->order[i]];
    if (cap < mc_bbf_sym(f->mc))
      break;
    complete(s, f, &cap, emit, ctx, ro);
    nb += 1;
    }
  keep = keep_sym(s, cap_sym);
  s->remain = (cap < keep) ? cap : keep;
  if (s->remain < 0)
    s->remain = 0;
  return nb;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* an lte or an nr: a helper record of a2b.c run by cloonix-lte,
   cloonix-lte nr for an nr, its pdns or dns from attachment 0, its
   ues from LTE_MAX_PDN, its cells inside, its en-gnbs after the plus of
   its cells, <enbs>_<gnbs>, a token suid_power spawns; its settings and
   its capture in item.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "a2b.h"
#include "lte.h"
#include "suid_power.h"

char *lte_kind(t_lte *lte)
{
  return lte->nr ? "nr" : "lte";
}

int lte_side_ok(t_lte *lte, int num)
{
  return (((num >= 0) && (num < lte->pdn)) ||
          ((num >= LTE_MAX_PDN) && (num < LTE_MAX_PDN + lte->ue)));
}

/* pdn<k>, dn<k> of an nr, or ue<k> */
void lte_side_word(t_lte *lte, int num, char *s, int len)
{
  if (num < LTE_MAX_PDN)
    snprintf(s, len, "%s%d", lte->nr ? "dn" : "pdn", num + 1);
  else
    snprintf(s, len, "ue%d", num - LTE_MAX_PDN + 1);
}

static void lte_start(t_a2b *cur)
{
  static char *argv[9 + LTE_MAX_SIDE];
  static char enb[16], pdn[16], ue[16];
  int i, n = 1;
  if (cur->lte->gnb)
    snprintf(enb, sizeof(enb), "%d_%d", cur->lte->enb, cur->lte->gnb);
  else
    snprintf(enb, sizeof(enb), "%d", cur->lte->enb);
  snprintf(pdn, sizeof(pdn), "%d", cur->lte->pdn);
  snprintf(ue, sizeof(ue), "%d", cur->lte->ue);
  argv[0] = utils_bin("lte");
  if (cur->lte->nr)
    argv[n++] = "nr";
  argv[n++] = cfg_get_cloonix_name();
  argv[n++] = cfg_get_root_work();
  argv[n++] = cur->name;
  argv[n++] = enb;
  argv[n++] = pdn;
  argv[n++] = ue;
  for (i = 0; i < cur->nb_side; i++)
    if (lte_side_ok(cur->lte, i))
      argv[n++] = cur->side[i].leg.vhost;
  argv[n] = NULL;
  suid_power_spawn(argv);
}

void lte_add(int cli_llid, int cli_tid, char *name, int enb, int pdn,
                 int ue, int nr, int gnb)
{
  t_lte *lte;
  if ((enb < 1) || (enb > LTE_MAX_ENB) || (pdn < 1) ||
           (pdn > LTE_MAX_PDN) || (ue < 1) || (ue > LTE_MAX_UE))
    KERR_WARN_KO(&cli_llid, &cli_tid, "add %s %s: %s=1..%d, %s=1..%d and "
                 "ues=1..%d, %d %d and %d asked", nr ? "nr" : "lte", name,
                 nr ? "gnbs" : "enbs", LTE_MAX_ENB, nr ? "dns" : "pdns",
                 LTE_MAX_PDN, LTE_MAX_UE, enb, pdn, ue);
  else if ((gnb < 0) || (gnb && (nr || (enb + gnb > LTE_MAX_ENB) ||
                                 (ue > LTE_MAX_UE / 2))))
    KERR_WARN_KO(&cli_llid, &cli_tid, "add %s %s: gnbs=%d refused, the "
                 "en-gnbs of an lte, enbs and gnbs %d at most, ues %d at most "
                 "with them", nr ? "nr" : "lte", name, gnb, LTE_MAX_ENB,
                 LTE_MAX_UE / 2);
  else
    {
    lte = (t_lte *) malloc(sizeof(t_lte));
    if (!lte)
      KOUT("ERROR add %s %s: out of memory", nr ? "nr" : "lte", name);
    memset(lte, 0, sizeof(t_lte));
    lte->enb = enb;
    lte->pdn = pdn;
    lte->ue = ue;
    lte->nr = nr;
    lte->gnb = gnb;
    lte_start(a2b_alloc(cli_llid, cli_tid, name, NULL, lte, NULL));
    }
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* a sat: a helper record of a2b.c run by cloonix-sat, its gateways
   from attachment 0, its terminals from SAT_MAX_GW; its settings and its
   capture in item.c */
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
#include "sat.h"
#include "suid_power.h"

int sat_side_ok(t_sat *sat, int num)
{
  return (((num >= 0) && (num < sat->gw)) ||
          ((num >= SAT_MAX_GW) && (num < SAT_MAX_GW + sat->st)));
}

/* gw<k> or st<k> */
void sat_side_word(int num, char *s, int len)
{
  if (num < SAT_MAX_GW)
    snprintf(s, len, "gw%d", num + 1);
  else
    snprintf(s, len, "st%d", num - SAT_MAX_GW + 1);
}

static void sat_start(t_a2b *cur)
{
  static char *argv[7 + SAT_MAX_SIDE];
  static char gw[16], st[16];
  int i, n = 6;
  snprintf(gw, sizeof(gw), "%d", cur->sat->gw);
  snprintf(st, sizeof(st), "%d", cur->sat->st);
  argv[0] = utils_bin("sat");
  argv[1] = cfg_get_cloonix_name();
  argv[2] = cfg_get_root_work();
  argv[3] = cur->name;
  argv[4] = gw;
  argv[5] = st;
  for (i = 0; i < cur->nb_side; i++)
    if (sat_side_ok(cur->sat, i))
      argv[n++] = cur->side[i].leg.vhost;
  argv[n] = NULL;
  suid_power_spawn(argv);
}

void sat_add(int cli_llid, int cli_tid, char *name, int gw, int st)
{
  t_sat *sat;
  if ((gw < 1) || (gw > SAT_MAX_GW) || (st < 1) || (st > SAT_MAX_ST))
    KERR_WARN_KO(&cli_llid, &cli_tid, "add sat %s: gateways=1..%d and "
                 "terminals=1..%d, %d and %d asked", name, SAT_MAX_GW,
                 SAT_MAX_ST, gw, st);
  else
    {
    sat = (t_sat *) malloc(sizeof(t_sat));
    if (!sat)
      KOUT("ERROR add sat %s: out of memory", name);
    memset(sat, 0, sizeof(t_sat));
    sat->gw = gw;
    sat->st = st;
    sat_start(a2b_alloc(cli_llid, cli_tid, name, sat, NULL, NULL));
    }
}

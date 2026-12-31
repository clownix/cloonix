/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>

#include "io_clownix.h"
#include "relay_stat.h"
#include "points.h"

static t_relay_way *g_ways;
static int g_nb;

void relay_paused(t_relay_way *w, t_relay_end *e)
{
  if (e->paused && (!e->since))
    {
    e->since = cloonix_get_msec();
    w->full += 1;
    }
  else if ((!e->paused) && e->since)
    {
    w->full_ms += cloonix_get_msec() - e->since;
    e->since = 0;
    }
}

void relay_flow(t_relay_way *w, t_relay_end *e, int rx_llid, int tx_llid)
{
  msg_relay_flow_ctrl(rx_llid, tx_llid, &(e->paused));
  relay_paused(w, e);
}

static void stat_lines(FILE *f)
{
  int i;
  stat_process(f, "loop");
  for (i = 0; i < g_nb; i++)
    fprintf(f, "%s reads %llu bytes %llu full %llu full_ms %llu\n",
            g_ways[i].name, (unsigned long long) g_ways[i].reads,
            (unsigned long long) g_ways[i].bytes,
            (unsigned long long) g_ways[i].full,
            (unsigned long long) g_ways[i].full_ms);
}

static uint64_t stat_sum(void)
{
  uint64_t now = 0;
  int i;
  for (i = 0; i < g_nb; i++)
    now += g_ways[i].bytes + g_ways[i].full_ms;
  return now;
}

void relay_stat_start(const char *dir, const char *who, t_relay_way *ways,
                      int nb)
{
  static t_stat_file file = { stat_lines, stat_sum, 0, -1 };
  char path[MAX_PATH_LEN];
  g_ways = ways;
  g_nb = nb;
  snprintf(path, sizeof(path), "%s/%s.relay", dir, who);
  stat_file_start(&file, path);
  snprintf(path, sizeof(path), "%s/%s.points", dir, who);
  points_start(path);
}

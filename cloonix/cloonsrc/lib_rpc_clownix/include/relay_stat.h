/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The test points of the relays of ssh, scp, the cli and the web, in
   proxymous and doorways: a file of the net, read by debug/flowprof.py. */
#include <stdint.h>

typedef struct t_relay_way
{
  const char *name;
  /* reads: the pieces come by this way; full: the times its writer was
     behind, its reader stopped; full_ms: how long, all together */
  uint64_t reads, bytes, full, full_ms;
} t_relay_way;

/* one end of a relay that may stop its reader: since when, 0 if it reads */
typedef struct t_relay_end
{
  int paused;
  long long since;
} t_relay_end;

static inline void relay_read(t_relay_way *w, int len)
{
  w->reads += 1;
  w->bytes += len;
}
/* after each look at paused */
void relay_paused(t_relay_way *w, t_relay_end *e);
/* msg_relay_flow_ctrl, counted */
void relay_flow(t_relay_way *w, t_relay_end *e, int rx_llid, int tx_llid);
/* <dir>/<who>.relay, each second when bytes passed */
void relay_stat_start(const char *dir, const char *who, t_relay_way *ways,
                      int nb);

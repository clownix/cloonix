/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* a sat: its gateways and terminals, its settings, the capture of its
   satellite (item.h) */
#include "item.h"
typedef struct t_sat
{
  int gw;
  int st;
  t_item_set set[ITEM_NB_SET];
  t_sky sky;
} t_sat;

int  sat_side_ok(t_sat *sat, int num);
void sat_side_word(int num, char *s, int len);
void sat_add(int cli_llid, int cli_tid, char *name, int gw, int st);

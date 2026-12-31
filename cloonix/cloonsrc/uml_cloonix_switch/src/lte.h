/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* an lte or an nr: its cells, its pdns or dns and ues, its settings, the
   capture of its air (item.h) */
#include "item.h"
typedef struct t_lte
{
  int enb;
  int pdn;
  int ue;
  int nr;
  /* the en-gnbs of an lte, EN-DC */
  int gnb;
  t_item_set set[ITEM_NB_SET];
  t_sky sky;
} t_lte;

char *lte_kind(t_lte *lte);
int  lte_side_ok(t_lte *lte, int num);
void lte_side_word(t_lte *lte, int num, char *s, int len);
void lte_add(int cli_llid, int cli_tid, char *name, int enb, int pdn,
                 int ue, int nr, int gnb);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* a Bluetooth air: no attachment, its kvm joined through doorways (map.c),
   its settings, the capture of its air (item.h) */
#include "item.h"
typedef struct t_bt
{
  t_item_set set[ITEM_NB_SET];
  t_sky sky;
  char up[BT_MAX_KVM][MAX_NAME_LEN];
} t_bt;

void bt_add(int cli_llid, int cli_tid, char *name);
/* bt_kvm_up|down <air> <kvm> of the air: a kvm whose kernel drives its
   controller there, or gone from it */
void bt_kvm_state(char *air, char *kvm, int up);
int bt_kvm_up(char *air, char *kvm);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* a bt, a Bluetooth air: a helper record of a2b.c run by
   cloonix-bt-air, with no attachment; the controllers of its kvm reach it
   through doorways on <root>/a2b/b<name>, the kvm joined by cnf <kvm>
   bt=<air> of the map; its settings and its capture in item.c */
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
#include "bt.h"
#include "suid_power.h"

static void bt_start(t_a2b *cur)
{
  static char *argv[5];
  argv[0] = utils_bin("bt-air");
  argv[1] = cfg_get_cloonix_name();
  argv[2] = cfg_get_root_work();
  argv[3] = cur->name;
  argv[4] = NULL;
  suid_power_spawn(argv);
}

void bt_add(int cli_llid, int cli_tid, char *name)
{
  t_bt *bt;
  bt = (t_bt *) malloc(sizeof(t_bt));
  if (!bt)
    KOUT("ERROR add bt %s: out of memory", name);
  memset(bt, 0, sizeof(t_bt));
  bt_start(a2b_alloc(cli_llid, cli_tid, name, NULL, NULL, bt));
}

static char *up_slot(char *air, char *kvm, int *free_i)
{
  t_a2b *cur = a2b_exists(air);
  t_bt *bt = cur ? cur->bt : NULL;
  int i;
  if (free_i)
    *free_i = -1;
  if (!bt)
    return NULL;
  for (i = 0; i < BT_MAX_KVM; i++)
    {
    if (!strcmp(bt->up[i], kvm))
      return bt->up[i];
    if (free_i && (*free_i < 0) && (!bt->up[i][0]))
      *free_i = i;
    }
  return (free_i && (*free_i >= 0)) ? bt->up[*free_i] : NULL;
}

void bt_kvm_state(char *air, char *kvm, int up)
{
  int free_i;
  char *slot = up_slot(air, kvm, &free_i);
  if (!a2b_exists(air))
    KTRC("bt %s: %s told %s, no such bt", air, kvm, up ? "up" : "down");
  else if (!slot)
    {
    if (up)
      KERR("WARNING bt %s: %s up, %d kvm at most", air, kvm, BT_MAX_KVM);
    }
  else if (up)
    {
    if (strcmp(slot, kvm))
      KTRC("bt %s: %s on the air", air, kvm);
    strncpy(slot, kvm, MAX_NAME_LEN-1);
    }
  else if (!strcmp(slot, kvm))
    {
    KTRC("bt %s: %s off the air", air, kvm);
    memset(slot, 0, MAX_NAME_LEN);
    }
}

int bt_kvm_up(char *air, char *kvm)
{
  return (up_slot(air, kvm, NULL) != NULL);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "kvm_order.h"
#include "snf.h"
#include "lan_to_name.h"
#include "kvm.h"

static t_ethv_cnx *g_head_ethv;

t_ethv_cnx *kvm_eth(char *name, int num)
{
  t_ethv_cnx *cur = g_head_ethv;
  while (cur && (strcmp(cur->name, name) || (cur->num != num)))
    cur = cur->next;
  return cur;
}

void kvm_eth_free(char *name, int num)
{
  t_ethv_cnx *cur = kvm_eth(name, num);
  if (!cur)
    return;
  leg_free(&(cur->leg));
  CHAIN_OUT(g_head_ethv, cur);
  clownix_free(cur, __FUNCTION__);
}

int kvm_eth_del(char *name, int num)
{
  t_ethv_cnx *cur = kvm_eth(name, num);
  if (!cur)
    return 1;
  snf_set(name, num, 0);
  leg_leave(&(cur->leg));
  if (cur->leg.wait)
    return 0;
  kvm_eth_free(name, num);
  return 1;
}

/* 1 while a plug or an unplug of the eth is in flight, -1 no such eth */
int kvm_eth_busy(char *name, int num)
{
  t_ethv_cnx *cur = kvm_eth(name, num);
  return cur ? (cur->leg.wait != 0) : -1;
}

/* the vhost_up ack came: a snf may start on the eth */
int kvm_vhost_up(char *name, int num, int set)
{
  t_ethv_cnx *cur = kvm_eth(name, num);
  if (cur && set)
    cur->vhost_up = 1;
  return (cur && cur->vhost_up);
}

/* cloonix-kvm makes its taps, then listens to its orders */
int kvm_exists(char *name, int num)
{
  t_ethv_cnx *cur = kvm_eth(name, num);
  return (cur && kvm_order_ready(name));
}

void kvm_add_whole_vm(char *name, int nb_tot_eth, t_eth_table *eth_tab)
{
  t_ethv_cnx *cur;
  int i;
  for (i = 0; i < nb_tot_eth; i++)
    {
    cur = (t_ethv_cnx *) clownix_malloc(sizeof(t_ethv_cnx), 6);
    memset(cur, 0, sizeof(t_ethv_cnx));
    strncpy(cur->name, name, MAX_NAME_LEN-1);
    cur->num = i;
    leg_init(&(cur->leg), item_kvm, name, i, eth_tab[i].vhost_ifname,
             eth_tab[i].mac_addr);
    CHAIN_IN(g_head_ethv, cur);
    }
}

void kvm_topo_endp_push(void)
{
  t_ethv_cnx *cur;
  t_vm *vm;
  for (cur = g_head_ethv; cur; cur = cur->next)
    if ((vm = cfg_get_vm(cur->name)) != NULL)
      cfg_topo_endp_push(cur->name, cur->num,
                         vm->kvm.eth_table[cur->num].endp_type, cur->leg.lan);
}

t_ethv_cnx *get_first_head_ethv(void)
{
  return g_head_ethv;
}

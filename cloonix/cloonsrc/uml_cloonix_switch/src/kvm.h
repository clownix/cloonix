/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "leg.h"
/* an eth of a kvm */
typedef struct t_ethv_cnx
{
  char name[MAX_NAME_LEN];
  int num;
  t_leg leg;
  /* its port is up in the namespace */
  int vhost_up;
  struct t_ethv_cnx *prev;
  struct t_ethv_cnx *next;
} t_ethv_cnx;
void kvm_topo_endp_push(void);
/* the record of an eth, ready or not; it is ready */
t_ethv_cnx *kvm_eth(char *name, int num);
int kvm_exists(char *name, int num);
int kvm_eth_busy(char *name, int num);
void kvm_add_whole_vm(char *name, int nb_tot_eth, t_eth_table *eth_tab);
/* its delete: 1 once it is out of its lan and freed */
int kvm_eth_del(char *name, int num);
/* freed at once, cloonix-lan silent */
void kvm_eth_free(char *name, int num);
t_ethv_cnx *get_first_head_ethv(void);
int kvm_vhost_up(char *name, int num, int set);

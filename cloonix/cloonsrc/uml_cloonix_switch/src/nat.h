/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "leg.h"
#include "helper.h"
typedef struct t_nat
{
  char name[MAX_NAME_LEN];
  t_leg leg;
  t_helper h;
  char ports[NAT_PORTS_LEN];
  char prev_ports[NAT_PORTS_LEN];
  int nat_id;
  int endp_type;
  int ports_ko;
  /* its publish: 0 while proxymous has it, 1 done, -1 refused */
  int published;
  long long pub_ms;
  char pub_why[MAX_PATH_LEN];
  struct t_nat *prev;
  struct t_nat *next;
} t_nat;

t_nat *nat_get_first(int *nb_nat);
void nat_pid_resp(int llid, char *name, int pid);
void nat_sigdiag_resp(int llid, char *line);
t_nat *nat_exists(char *name);
int nat_busy(char *name);

void nat_add(int llid, int tid, char *name, char *ports);
void nat_del(int llid, int tid, char *name);
/* its delete goes on, its leg out of its lan */
void nat_left_lan(char *name);
void nat_topo_endp_push(void);
int nat_whatip(int llid, int tid, char *nat_name, char *name);
int nat_publish(int llid, int tid, char *name, char *ports);
void nat_ports_ko(char *name);
void nat_publish_ko(char *name);
void nat_publish_ok(char *name);

void nat_vm_event(void);

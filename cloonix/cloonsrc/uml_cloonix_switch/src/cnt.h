/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "leg.h"
typedef struct t_cnt
{
  t_topo_cnt cnt;
  t_leg leg[MAX_ETH_VM];
  int poweroff_done;
  int process_gone;
  /* its delete with suid_power */
  int delete_sent;
  int vhost_up[MAX_ETH_VM];
  int count_delete;
  int count_llid;
  int cli_llid;
  int cli_tid;
  int cnt_pid;
  /* ms of its create, then of its delete */
  long long at_ms;
  /* its birth, until the first answer of its agent */
  uint64_t born_us;
  /* the caps in force, for dump commands, and the ones asked */
  int lim_cpu;
  int lim_ram;
  int lim_cpu_asked;
  int lim_ram_asked;
  struct t_cnt *prev;
  struct t_cnt *next;
} t_cnt;
t_cnt *cnt_get_first_cnt(int *nb);
void cnt_topo_endp_push(void);
int  cnt_is_going(char *name);
int  cnt_name_exists(char *name, int *nb_eth);
int  cnt_create(int cli_llid, int cli_tid, int vm_id, t_topo_cnt *cnt,
                char *info);
int  cnt_delete(int cli_llid, int cli_tid, char *name);
/* cloonix-lan answered a request on that name: its delete goes on */
void cnt_delete_go(char *name);
int  cnt_limit(int cli_llid, int cli_tid, char *name, char *cmd, char *err);
void cnt_delete_all(void);
/* suid_power starts again */
void cnt_tell_all(void);
void cnt_timer_beat(void);
int  cnt_busy(char *name, int num);
struct t_list_commands;
int  cnt_why(char *name, struct t_list_commands *list, int qty);
/* those that run */
int cnt_running_nb(void);
void cnt_doorways_ping_ok(char *name);
void cnt_doorways_ping_ko(char *name);
void cnt_doorways_up_and_running(char *name);
t_cnt *find_cnt(char *name);
void cnt_vhost_and_doors_begin(t_cnt *cnt);
void cnt_free_cnt(char *name);
int cnt_air(int cli_llid, int cli_tid, char *name, int idx, char *air,
            char *err);
int cnt_vhost_up(char *name, int num, int set);
int cnt_link_set(char *name, int num, char *vhost, int up);

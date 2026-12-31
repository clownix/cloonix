/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "log_tail.h"
struct t_vm;

typedef struct t_wake_up_eths
{
  int llid;
  int tid;
  int state;
  int pid_count;
  char name[MAX_NAME_LEN];
  long long abs_beat; 
  int ref;
  int destroy_requested;
  int coherency_unlocked;
} t_wake_up_eths;

typedef struct t_zombie
{ 
  char name[MAX_NAME_LEN];
  int vm_id;
  struct t_zombie *next;
  struct t_zombie *prev;
} t_zombie;

typedef struct t_newborn
{
  char name[MAX_NAME_LEN];
  struct t_newborn *next;
  struct t_newborn *prev;
} t_newborn;

typedef struct t_vm
  {
  t_topo_kvm kvm;
  int locked_vm;
  int vm_to_be_killed;
  int vm_poweroff_done;
  int count_no_pid_yet;
  int kvm_off_seen;
  int order_conn;
  t_wake_up_eths *wake_up_eths;
  int pid;
  int ram;
  int cpu;
  unsigned long previous_utime;
  unsigned long previous_cutime;
  unsigned long previous_stime;
  unsigned long previous_cstime;
  char **launcher_argv; 
  /* a clone makes its disk */
  int disk_made;
  struct t_vm *prev;
  struct t_vm *next;
  int qga_silent_beats;
  int qga_retry;
  /* what it writes on its stderr, read up to there */
  long kvm_said_off;
  int kvm_said_beat;
  t_log_fold kvm_fold;
  int birth;
} t_vm;

/* a kvm for a timer: one deleted may have its name taken again */
typedef struct t_vm_ref
  {
  char name[MAX_NAME_LEN];
  int birth;
  } t_vm_ref;
t_vm_ref *cfg_vm_ref(t_vm *vm);
t_vm *cfg_vm_of_ref(t_vm_ref *ref);

typedef struct t_cfg
  {
  t_topo_clc clc;
  int nb_vm;
  t_vm *vm_head;
  } t_cfg;
char *cfg_get_work(void);
char *cfg_get_work_vm(int vm_id);
char *cfg_get_root_work(void);
char *cfg_get_bulk(void);
char *cfg_get_bulk_host(void);
char *cfg_get_bin_dir(void);

void cfg_set_host_conf(t_topo_clc *config);
t_topo_clc *cfg_get_topo_clc(void);

int  cfg_get_server_port(void);
int  cfg_get_web_port(void);

char *cfg_get_ctrl_doors_sock(void);

t_vm *cfg_set_vm(t_topo_kvm *kvm, int vm_id);

int cfg_unset_vm(t_vm *vm);

t_vm *find_vm_with_id(int vm_id);
t_vm   *cfg_get_vm(char *name);
int cfg_get_vm_locked(t_vm *vm);
void cfg_set_vm_locked(t_vm *vm);
void cfg_reset_vm_locked(t_vm *vm);
t_vm   *cfg_get_first_vm(int *nb);

int  cfg_alloc_obj_id(void);
/* an alloc finds one, and the one after it */
int  cfg_obj_id_left(void);
void cfg_free_obj_id(int vm_id);

t_zombie *cfg_is_a_zombie(char *name);

void cfg_del_zombie(char *name);
void cfg_add_zombie(int vm_id, char *name);

void cfg_add_newborn(char *name);
void cfg_del_newborn(char *name);
t_newborn *cfg_is_a_newborn(char *name);

char *cfg_get_cloonix_name(void);
char *cfg_get_version(void);

void cfg_init(void);


t_topo_info *cfg_produce_topo_info(void);
void cfg_topo_endp_push(char *name, int num, int type, char *lan);

int cfg_zombie_qty(void);
int cfg_newborn_qty(void);

void recv_init(void);
int recv_hold_during_del_all(int llid, int len, char *buf);
int get_killing_cloonix(void);
int get_inhib_new_clients(void);
const char *inhib_reason(void);
void recv_held_drop_llid(int llid);
void recv_coherency_lock(void);
void recv_coherency_unlock(void);
int refuse_not_ready(int llid, int tid);
t_vm   *cfg_get_first_vm(int *nb);
int cfg_name_fits(char *name);
/* 0, and in use what it is: 1 no item may have it, 2 a c2c, 3 another item */
int cfg_name_is_in_use(int is_lan, char *name, char *use);
/* the same, said to who adds an item of that name */
int cfg_name_is_taken(char *name, char *use);
int cfg_name_is_iface(char *name);
void cfg_send_vm_evt_order_conn_ok(char *name);
void cfg_send_vm_evt_cloonix_ga_ping_ok(char *name);
void cfg_send_vm_evt_cloonix_ga_ping_ko(char *name);
void cfg_hysteresis_send_topo_info(void);


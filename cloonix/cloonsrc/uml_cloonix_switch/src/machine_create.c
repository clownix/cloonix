/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/un.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <errno.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "machine_create.h"
#include "pid_clone.h"
#include "system_callers.h"
#include "doors_rpc.h"
#include "utils_cmd_line_maker.h"
#include "automates.h"
#include "doorways_mngt.h"
#include "kvm.h"
#include "suid_power.h"
#include "wifi_air.h"
#include "ack_pending.h"

void kvm_vm_automaton(void *unused_data, int status, char *name);
void kvm_said_end(t_vm *vm);

/* a kvm still there is killed again each */
#define KILL_AGAIN_S 30

typedef struct t_action_rm_dir
{
  int vm_id;
  int waited_s;
  char name[MAX_NAME_LEN];
} t_action_rm_dir;
static void death_of_rmdir_clone(void *data, int status, char *name)
{
  t_action_rm_dir *act = (t_action_rm_dir *) data;
  int pid;
  t_vm *vm = find_vm_with_id(act->vm_id);
  if (vm)
    {
    pid = suid_power_get_pid(vm->kvm.vm_id);
    if (pid)
      KERR("ERROR %s: its directory is erased while its pid %d is still "
           "reported", name, pid);
    if (cfg_unset_vm(vm) != act->vm_id)
      KOUT("ERROR guest %s: vm id %d unset as another one", name, act->vm_id);
    cfg_free_obj_id(act->vm_id);
    cfg_hysteresis_send_topo_info();
    }
  if (cfg_is_a_zombie(act->name))
    cfg_del_zombie(act->name);
  else
    KOUT("ERROR guest %s: its directory erased, not a zombie", act->name);
  cfg_hysteresis_send_topo_info();
  dec_lock_self_destruction_dir();
  clownix_free(act, __FUNCTION__);
}

static int rmdir_clone(void *data)
{
  int result = 0;
  char info[MAX_PRINT_LEN];
  t_action_rm_dir *act = (t_action_rm_dir *) data;
  info[0] = 0;
  if (rm_machine_dirs(act->vm_id, info))
    {
    sleep(1);
    if (rm_machine_dirs(act->vm_id, info))
      {
      sleep(1);
      if (rm_machine_dirs(act->vm_id, info))
        {
        KERR("ERROR the directories of a deleted kvm stay: %s", info);
        result = -1;
        }
      }
    }
  return result;
}

static int kvm_pid_gone(void *ctx)
{
  t_action_rm_dir *act = *((t_action_rm_dir **) ctx);
  t_vm *vm = find_vm_with_id(act->vm_id);
  return (suid_power_vm_gone(act->vm_id) && ((!vm) || (!vm->disk_made)));
}

static void erase_dir_go(int llid, int tid, void *ctx);

static void erase_dir_when_dead(t_action_rm_dir *act)
{
  go_when(0, 0, KILL_AGAIN_S * 1000, "erase", kvm_pid_gone, erase_dir_go,
          &act, sizeof(act));
}

static void erase_dir_go(int llid, int tid, void *ctx)
{
  t_action_rm_dir *act = *((t_action_rm_dir **) ctx);
  (void) llid;
  (void) tid;
  if (kvm_pid_gone(ctx))
    pid_clone_launch(rmdir_clone, death_of_rmdir_clone, act, act, act->name);
  else
    {
    act->waited_s += KILL_AGAIN_S;
    KERR("WARNING %s: pid %d still alive %d s after its kill, its "
         "directory cannot be erased yet", act->name,
         suid_power_get_pid(act->vm_id), act->waited_s);
    suid_power_kill_vm(act->vm_id);
    erase_dir_when_dead(act);
    }
}

static void erase_dir_zombie(int vm_id, char *name)
{
  t_action_rm_dir *act;
  act = (t_action_rm_dir *) clownix_malloc(sizeof(t_action_rm_dir),12);
  memset(act, 0, sizeof(t_action_rm_dir));
  act->vm_id = vm_id;
  strcpy(act->name, name);
  inc_lock_self_destruction_dir();
  erase_dir_when_dead(act);
}

static void run_linux_virtual_machine(int llid, int tid, t_vm *vm)
{
  t_wake_up_eths *data;
  if (!vm)
    KOUT("ERROR start of no machine");
  utils_chk_my_dirs(vm);
  data = (t_wake_up_eths *) clownix_malloc(sizeof(t_wake_up_eths), 22);
  memset(data, 0, sizeof(t_wake_up_eths));
  data->state = 0;
  data->llid = llid;
  data->tid = tid;
  strcpy(data->name, vm->kvm.name);
  vm->wake_up_eths = data;
  cfg_set_vm_locked(vm);
  kvm_vm_automaton(NULL, 0, vm->kvm.name);
}

/* refused: its id and the lock of its creation given back */
static void add_vm_refused(int vm_id)
{
  cfg_free_obj_id(vm_id);
  recv_coherency_unlock();
}

void machine_recv_add_vm(int llid, int tid, t_topo_kvm *kvm, int vm_id)
{
  t_vm *vm;
  cfg_del_newborn(kvm->name);
  /* a del all or a stop came while its image was looked at */
  if (get_inhib_new_clients())
    {
    KERR_WARN_KO(&llid, &tid, "%s refused: %s", kvm->name, inhib_reason());
    add_vm_refused(vm_id);
    }
  else if (mk_machine_dirs(kvm->name, vm_id))
    {
    KERR_KO(&llid, &tid, "%s refused: its directory %s cannot be made",
            kvm->name, cfg_get_work_vm(vm_id));
    add_vm_refused(vm_id);
    }
  else
    {
    vm = cfg_set_vm(kvm, vm_id);
    kvm_add_whole_vm(vm->kvm.name, vm->kvm.nb_tot_eth, vm->kvm.eth_table);
    run_linux_virtual_machine(llid, tid, vm);
    cfg_hysteresis_send_topo_info();
    }
}

void machine_death( char *name, int error_death)
{
  t_vm *vm = cfg_get_vm(name);
  if ((!vm) || (vm->vm_to_be_killed == 1))
    {
    KERR("WARNING guest %s: death %d reported, no machine or dying already",
         name, error_death);
    }
  else
    {
    vm->vm_to_be_killed = 1;
    kvm_said_end(vm);
    if ((error_death) && 
        (error_death != error_death_order) &&
        (error_death != error_death_nopid) &&
        (error_death != error_death_pid_diseapeared))
      KERR("ERROR guest %s: death %d", vm->kvm.name, error_death);
    suid_power_kill_vm(vm->kvm.vm_id);
    wifi_air_kvm_gone(vm);
    doors_send_del_vm(get_doorways_llid(), 0, vm->kvm.name);
    if (!cfg_is_a_zombie(vm->kvm.name))
      {
      cfg_add_zombie(vm->kvm.vm_id, vm->kvm.name);
      erase_dir_zombie(vm->kvm.vm_id, vm->kvm.name);
      if (!cfg_get_vm_locked(vm))
        {
        if (vm->wake_up_eths != NULL)
          KOUT("ERROR guest %s: unlocked but its eths wait to wake",
               vm->kvm.name);
        }
      else
        {
        if (vm->wake_up_eths == NULL)
          KOUT("ERROR guest %s: locked but no eths wait to wake",
               vm->kvm.name);
        vm->wake_up_eths->destroy_requested = 1;
        clownix_timeout_del(vm->wake_up_eths->abs_beat,
                            vm->wake_up_eths->ref, __FILE__, __LINE__);
        vm->wake_up_eths->abs_beat = 0;
        vm->wake_up_eths->ref = 0;
        free_wake_up_eths_and_delete_vm(vm, error_death_abort, NULL);
        }
      }
    }
}


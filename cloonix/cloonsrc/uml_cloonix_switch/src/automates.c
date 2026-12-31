/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <signal.h>

#include "io_clownix.h"
#include "commun_daemon.h"
#include "rpc_clownix.h"
#include "pid_clone.h"
#include "cfg_store.h"
#include "automates.h"
#include "system_callers.h"
#include "utils_cmd_line_maker.h"
#include "lan_drv.h"
#include "snf.h"
#include "cnt.h"
#include "llid_trace.h"
#include "doorways_mngt.h"
#include "gui_server_mngt.h"
#include "proxymous.h"
#include "proxybox.h"

char *get_proxymous_dir(void);
t_pid_lst *create_list_pid(int *nb);
int pid_blocks_shutdown(char *name, int pid);

static int lock_self_destruction_dir;
static int glob_req_self_destruction;
/* stops asked while the net stops, answered at its end */
#define MAX_STOP_WAITERS 8
static t_llid_tid g_stop_waiter[MAX_STOP_WAITERS];
static int g_nb_stop_waiter;

static int self_destruction_ok(void)
{
  if ((lan_drv_present() == 0) &&
      (lock_self_destruction_dir == 0)) 
    return 1;
  return 0;
}

void inc_lock_self_destruction_dir(void)
{ 
  lock_self_destruction_dir++; 
}

void dec_lock_self_destruction_dir(void)
{ 
  lock_self_destruction_dir--; 
}

int get_glob_req_self_destruction(void)
{
  return glob_req_self_destruction;
}

/* cs between two looks at what has yet to end */
#define LOOK_BEAT 1

static void extremely_last_action(void *data)
{
  static int count_time=0;
  int i, nb, tot = 0;
  t_pid_lst *lst = create_list_pid(&nb);
  if (nb)
    {
    count_time += 1;
    for (i=0; i<nb; i++)
      {
      if (pid_blocks_shutdown(lst[i].name, lst[i].pid))
        tot += 1;
      }
    if (count_time > 100)
      {
      for (i=0; i<nb; i++)
        if ((lst[i].pid != 0) && pid_blocks_shutdown(lst[i].name, lst[i].pid))
          KERR("WARNING still here at the last step: process %s %d",
               lst[i].name, lst[i].pid);
      kerr_running_pids();
      pid_clone_kill_all();
      }
    if (count_time > 160)
      {
      clownix_free(lst, __FUNCTION__);
      KERR("WARNING stopped, %d process(es) still blocking the stop", tot);
      exit(0);
      }
    if (tot == 0)
      {
      clownix_free(lst, __FUNCTION__);
      KERR("INFO stopped, all its processes ended");
      exit(0);
      }
    }
  else
    KOUT("ERROR stop: no pid list");
  clownix_free(lst, __FUNCTION__);
  llid_free_all_llid();
  clownix_timeout_add(LOOK_BEAT, extremely_last_action, NULL, NULL, NULL);
}

void last_action_self_destruction(void *data)
{
  t_llid_tid *llid_tid = (t_llid_tid *) data;
  int i;
  KTRC("shutdown stage 3: stopping proxymous last, everything that "
       "needed it is done");
  proxybox_kill();
  proxymous_kill();
  gui_server_stop();
  /* doorways is a daemon, not a clone of the table */
  if ((doorways_get_distant_pid() > 0) &&
      (kill(doorways_get_distant_pid(), SIGKILL)) && (errno != ESRCH))
    KERR("ERROR doorways pid %d not killed: %s", doorways_get_distant_pid(),
         strerror(errno));
  /* the links of MEM_DIRS go with the work dir, the sockets with the
     memory dir, a mount point in a toy: emptied */
  rm_work_dir(cfg_get_root_work());
  rm_work_dir(get_proxymous_dir());
  KTRC("shutdown stage 4: directories cleared, the switch exits next");
  clownix_timeout_add(LOOK_BEAT, extremely_last_action, NULL, NULL, NULL);
  if (llid_tid)
    send_status_ok(llid_tid->llid, llid_tid->tid, "selfdestruct");
  for (i = 0; i < g_nb_stop_waiter; i++)
    if (msg_exist_channel(g_stop_waiter[i].llid))
      send_status_ok(g_stop_waiter[i].llid, g_stop_waiter[i].tid,
                     "selfdestruct");
  g_nb_stop_waiter = 0;
}

static void after_action_self_destruction(void *data)
{
  t_llid_tid *llid_tid = (t_llid_tid *) data;
  KTRC("shutdown stage 2: stopping doors");
  kill_doors();
  clownix_timeout_add(LOOK_BEAT, last_action_self_destruction, (void *)llid_tid,
                      NULL, NULL);
}

/* cloonix-lan and the directories 250 s at most, the guests 150, the gui
   server 2: the doors close behind its connections */
static void action_self_destruction(void *data)
{
  static int count = 0;
  int nb_kvm, nb_guests;
  cfg_get_first_vm(&nb_kvm);
  nb_guests = nb_kvm + cnt_running_nb();
  if (((!self_destruction_ok()) && (count <= 25000)) ||
      (nb_guests && (count < 15000)) ||
      ((!gui_server_ended()) && (count < 200)))
    {
    count += 1;
    if ((count % 500) == 0)
      KTRC("shutdown waiting %ds so far: lan_present=%d dir_locks=%d "
           "guests=%d", count / 100, lan_drv_present(),
           lock_self_destruction_dir, nb_guests);
    clownix_timeout_add(LOOK_BEAT, action_self_destruction, data, NULL, NULL);
    return;
    }
  KTRC("shutdown stage 1 done after about %d ms of waiting for cloonix-lan "
       "and the guests to go", count * LOOK_BEAT * 10);
  after_action_self_destruction(data);
}

void auto_self_destruction_wait(int llid, int tid)
{
  if (g_nb_stop_waiter < MAX_STOP_WAITERS)
    {
    g_stop_waiter[g_nb_stop_waiter].llid = llid;
    g_stop_waiter[g_nb_stop_waiter].tid = tid;
    g_nb_stop_waiter += 1;
    KERR("WARNING stop asked again while the net stops: the first stop goes "
         "on, %d more caller(s) answered at its end", g_nb_stop_waiter);
    }
  else
    KERR("WARNING stop asked again while the net stops, %d callers wait "
         "already, the most: this one has no answer", MAX_STOP_WAITERS);
}

void auto_self_destruction(int llid, int tid, char *reason)
{
  t_llid_tid *llid_tid;
  if (glob_req_self_destruction)
    {
    auto_self_destruction_wait(llid, tid);
    return;
    }
  llid_tid = (t_llid_tid *) clownix_malloc(sizeof(t_llid_tid), 11);
  /* Name the caller: this stops the entire net and there are two ways in. */
  if (llid)
    KTRC("net stopping, asked by: %s (llid=%d tid=%d)",
         reason ? reason : "a client", llid, tid);
  else
    KERR("WARNING net stopping, asked by: %s", reason ? reason : "nobody said");
  glob_req_self_destruction = 1;
  llid_tid->llid = llid;
  llid_tid->tid = tid;
  /* Told to stop BEFORE the wait begins, not merely waited for. */
  snf_stop_all();
  KTRC("shutdown stage 1: waiting for cloonix-lan, guests and directories");
  clownix_timeout_add(1, action_self_destruction, (void *)llid_tid, 
                      NULL, NULL);
}

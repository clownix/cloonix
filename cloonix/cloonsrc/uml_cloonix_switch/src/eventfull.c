/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/sysinfo.h>

#include "io_clownix.h"
#include "commun_daemon.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "event_subscriber.h"
#include "llid_trace.h"
#include "snf.h"
#include "cnt.h"

static int glob_rss_shift;
static unsigned long glob_total_ram;

static int get_rss_shift(void)
{
  int shift = 0;
  long size;
  if ((size = sysconf(_SC_PAGESIZE)) == -1)
    {
    printf("ERROR SYSCONF\n");
    KERR("ERROR sysconf: %s", strerror(errno));
    exit(-1);
    }
  size >>= 10;
  while (size > 1)
    {
    shift++;
    size >>= 1;
    }
  return shift;
}

static unsigned long get_totalram_kb(void)
{
  unsigned long result;
  struct sysinfo sys_info;
  if (sysinfo(&sys_info))
    {
    printf("ERROR %s\n", __FUNCTION__);
    KERR("ERROR sysinfo: %s", strerror(errno));
    exit(-1);
    }
  result = (unsigned long) sys_info.totalram;
  result >>= 10;
  result *= sys_info.mem_unit;
  return result;
}

static t_pid_info *read_proc_pid_stat(int pid)
{
  static t_pid_info pid_info;
  t_pid_info *result = NULL;
  FILE *fp;
  char filename[MAX_PATH_LEN];
  char *ptr;
  memset(&pid_info, 0, sizeof(t_pid_info));
  snprintf(filename, MAX_PATH_LEN-1, "/proc/%d/stat", pid);
  if ((fp = fopen(filename, "r")) != NULL)
    {
    if (fscanf(fp, STAT_FORMAT, pid_info.comm,
                                &(pid_info.utime),  &(pid_info.stime),
                                &(pid_info.cutime), &(pid_info.cstime),
                                &(pid_info.rss)) == 6)
      {
      pid_info.rss = ((pid_info.rss) << glob_rss_shift);
      ptr = strchr(pid_info.comm, ')');
      if (ptr)
        {
        *ptr = 0;
        result = &pid_info;
        }
      }
    fclose(fp);
    }
  return result;
}

/* a machine gone is reported and deleted by the monitor of kvm_automaton */
static void update_pid_infos(t_vm *vm)
{
  unsigned long tot_utime, seen;
  t_pid_info *pid_info;
  if ((!vm->pid) || (!(pid_info = read_proc_pid_stat(vm->pid))))
    return;
  seen = vm->previous_utime + vm->previous_cutime +
         vm->previous_stime + vm->previous_cstime;
  tot_utime =  (pid_info->utime  - vm->previous_utime)  +
               (pid_info->cutime - vm->previous_cutime) +
               (pid_info->stime  - vm->previous_stime)  +
               (pid_info->cstime - vm->previous_cstime) ;
  vm->previous_utime   = pid_info->utime;
  vm->previous_cutime  = pid_info->cutime;
  vm->previous_stime   = pid_info->stime;
  vm->previous_cstime  = pid_info->cstime;
  if (seen)
    {
    vm->ram = (pid_info->rss*40)/(glob_total_ram/100);
    vm->cpu = (int) 2*tot_utime;
    }
}

static void refresh_ram_cpu_vm(int nb, t_vm *head_vm)
{
  int i;
  t_vm *cur = head_vm;
  for (i=0; i<nb; i++)
    {
    if (!cur)
      KOUT("ERROR guest list: %d expected, %d found", nb, i);
    update_pid_infos(cur);
    cur = cur->next;
    }
  if (cur)
    KOUT("ERROR guest list: more than the %d expected", nb);
}

static void timeout_collect_eventfull(void *data)
{
  static int i, mn_count = 0 , count = 0;
  int nb, llid, tid, prev_llid = 0, nb_vm, nb_cnt, moved;
  t_vm *vm = cfg_get_first_vm(&nb_vm);
  int tot_evt = snf_get_qty(); 
  t_eventfull_endp *eventfull_endp;

  cnt_get_first_cnt(&nb_cnt);
  eventfull_endp =
  (t_eventfull_endp *) clownix_malloc(tot_evt * sizeof(t_eventfull_endp), 14);
  memset(eventfull_endp, 0, tot_evt * sizeof(t_eventfull_endp));

  mn_count++;
  if (mn_count == 600)
    {
    cfg_hysteresis_send_topo_info();
    mn_count = 0;
    }
  count++;
  if (count == 10)
    {
    refresh_ram_cpu_vm(nb_vm, vm);
    count = 0;
    }
  nb = snf_collect_snf(&(eventfull_endp[0]));
  /* a turn with no traffic draws nothing on the canvas; one in ten goes all
     the same, the gauges and the rates fallen to 0 */
  moved = nb && (count == 0);
  for (i=0; i<nb; i++)
    if (eventfull_endp[i].ptx || eventfull_endp[i].prx)
      moved = 1;
  while (moved && llid_get_event2llid(sub_evt_eventfull, prev_llid, &llid, &tid))
    {
    prev_llid = llid;
    if (msg_exist_channel(llid))
      {
      for (i=0; i<nb; i++)
        {
        if (eventfull_endp[i].num == 0)
          {
          vm = cfg_get_vm(eventfull_endp[i].name);
          if (vm)
            {
            eventfull_endp[i].ram  = vm->ram;
            eventfull_endp[i].cpu  = vm->cpu;
            }
          }
        }
      send_eventfull(llid, tid, nb, eventfull_endp);
      }
    else
      KERR("WARNING eventfull subscriber llid %d has no channel", llid);
    }
  clownix_free(eventfull_endp, __FUNCTION__);
  if ((nb_vm + nb_cnt) < 50)
    clownix_timeout_every(10, timeout_collect_eventfull, NULL);
  else if ((nb_vm + nb_cnt) < 200)
    clownix_timeout_every(20, timeout_collect_eventfull, NULL);
  else
    clownix_timeout_every(40, timeout_collect_eventfull, NULL);
}

void recv_eventfull_sub(int llid, int tid)
{
  event_subscribe(sub_evt_eventfull, llid, tid);
}

void eventfull_init(void)
{
  clownix_timeout_add(500, timeout_collect_eventfull, NULL, NULL, NULL);
  glob_rss_shift = get_rss_shift();
  glob_total_ram = get_totalram_kb();
}


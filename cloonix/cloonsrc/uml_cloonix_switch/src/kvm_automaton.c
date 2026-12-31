/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <signal.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "event_subscriber.h"
#include "pid_clone.h"
#include "machine_create.h"
#include "utils_cmd_line_maker.h"
#include "kvm_order.h"
#include "file_read_write.h"
#include "suid_power.h"
#include "qcow2_hdr.h"
#include "log_tail.h"

int get_conf_rank(void);

typedef struct t_cprootfs_config
{
  char backing[MAX_PATH_LEN];
  char used[MAX_PATH_LEN];
} t_cprootfs_config;

void kvm_vm_automaton(void *unused_data, int status, char *name);

/* its erase waits for this clone: the kvm is there still */
static void cprootfs_clone_death(void *data, int status, char *name)
{
  t_vm *vm = cfg_get_vm(name);
  if (!vm)
    KOUT("ERROR guest %s: gone while its disk was made", name);
  vm->disk_made = 0;
  if (!vm->wake_up_eths)
    KTRC("%s: deleted while its disk was made, status %d", name, status);
  else
    {
    if (status)
      KERR("ERROR guest %s: rootfs copy failed, status %d", name, status);
    kvm_vm_automaton(NULL, status, name);
    }
  clownix_free(data, __FUNCTION__);
}

static int cprootfs_clone(void *data)
{
  int result;
  t_cprootfs_config *cprootfs = (t_cprootfs_config *) data;
  result = qcow2_create_derived(cprootfs->backing, cprootfs->used);
  if (result)
    KERR("ERROR qcow2 overlay %s on %s: %s", cprootfs->used,
         cprootfs->backing, strerror(errno));
  return result;
}

static void derived_file_creation_request(t_vm *vm)
{
  char *name;
  t_cprootfs_config *cprootfs;
  if (!vm)
    KOUT("ERROR rootfs copy asked for no machine");
  name = vm->kvm.name;
  cprootfs=(t_cprootfs_config *)clownix_malloc(sizeof(t_cprootfs_config), 27);
  memset(cprootfs, 0, sizeof(t_cprootfs_config));
  vm->disk_made = 1;
  strncpy(cprootfs->used, vm->kvm.rootfs_used, MAX_PATH_LEN-1);
  strncpy(cprootfs->backing, vm->kvm.rootfs_backing, MAX_PATH_LEN-1);

  pid_clone_launch(cprootfs_clone, cprootfs_clone_death, cprootfs, cprootfs,
                   name);
}

__attribute__((format(printf, 1, 2)))
static char *alloc_argv(const char *fmt, ...)
{
  char *arg = (char *) clownix_malloc(2 * MAX_PATH_LEN, 15);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(arg, 2 * MAX_PATH_LEN, fmt, ap);
  va_end(ap);
  return arg;
}

#define ARGV_MAX (40 + MAX_ETH_VM)

/* The machine, all said on the command line of cloonix-kvm, that suid_power
   checks word by word. The first disk is the one it starts from. */
static char **create_kvm_argv(t_vm *vm)
{
  int i, nb = 0, flags = vm->kvm.vm_config_flags;
  char **argv = (char **) clownix_malloc(ARGV_MAX * sizeof(char *), 27);
  t_eth_table *eth;
  unsigned char *mc;
  memset(argv, 0, ARGV_MAX * sizeof(char *));
  argv[nb++] = alloc_argv("%s", pthexec_dtach_bin());
  argv[nb++] = alloc_argv("-n");
  argv[nb++] = alloc_argv("%s", utils_get_dtach_sock_path(vm->kvm.name));
  argv[nb++] = alloc_argv("%s", pthexec_kvm_bin());
  argv[nb++] = alloc_argv("%s", vm->kvm.name);
  argv[nb++] = alloc_argv("net=%s%s_%s", PATH_NAMESPACE, BASE_NAMESPACE,
                          cfg_get_cloonix_name());
  argv[nb++] = alloc_argv("log=%s", utils_get_kvm_log_path(vm->kvm.name));
  argv[nb++] = alloc_argv("run=%d:%d", (int) getuid(), (int) getgid());
  argv[nb++] = alloc_argv("pid=%s/%s/pid", cfg_get_work_vm(vm->kvm.vm_id),
                          DIR_UMID);
  argv[nb++] = alloc_argv("order=%s", utils_get_order_path(vm->kvm.vm_id));
  argv[nb++] = alloc_argv("screen=%s", utils_get_vnc_path(vm->kvm.vm_id));
  argv[nb++] = alloc_argv("mem=%d", vm->kvm.mem);
  argv[nb++] = alloc_argv("cpus=%d", vm->kvm.cpu);
  argv[nb++] = alloc_argv("%s=%s", (flags & VM_CONFIG_FLAG_PERSISTENT) ?
                          "kept" : "disk", vm->kvm.rootfs_used);
  if (flags & VM_CONFIG_FLAG_ADDED_DISK)
    argv[nb++] = alloc_argv("more=%s", vm->kvm.added_disk);
  if (flags & VM_CONFIG_FLAG_ADDED_CDROM)
    argv[nb++] = alloc_argv("read=%s", vm->kvm.added_cdrom);
  if (flags & VM_CONFIG_FLAG_NO_REBOOT)
    argv[nb++] = alloc_argv("noreboot");
  if (!(flags & VM_CONFIG_FLAG_NO_QEMU_GA))
    {
    argv[nb++] = alloc_argv("read=%s", pthexec_agent_iso_amd64());
    argv[nb++] = alloc_argv("port=net.cloon.0,%s",
                            utils_get_qbackdoor_path(vm->kvm.vm_id));
    argv[nb++] = alloc_argv("port=org.qemu.guest_agent.0,%s",
                            utils_get_qga_path(vm->kvm.vm_id));
    }
  for (i = 0; i < vm->kvm.nb_tot_eth; i++)
    {
    eth = &(vm->kvm.eth_table[i]);
    mc = (unsigned char *) eth->mac_addr;
    if ((eth->endp_type != endp_type_eths) &&
        (eth->endp_type != endp_type_ethv))
      KERR("ERROR guest %s eth %d: endpoint type %d unknown", vm->kvm.name, i,
           eth->endp_type);
    /* plain: a disk with no agent may forward by a driver of its own, its
       frames come finished and of the mtu, as on a cable */
    argv[nb++] = alloc_argv("eth=%s,%02X:%02X:%02X:%02X:%02X:%02X%s",
                            eth->vhost_ifname, mc[0], mc[1], mc[2], mc[3],
                            mc[4], mc[5], (flags & VM_CONFIG_FLAG_NO_QEMU_GA) ?
                            ",plain" : "");
    }
  return argv;
}

static void timer_launch_end(void *data)
{
  t_vm_ref *ref = (t_vm_ref *) data;
  char err[MAX_PRINT_LEN], *name = ref->name;
  t_vm   *vm = cfg_vm_of_ref(ref);
  t_wake_up_eths *wake_up_eths;
  if (vm)
    {
    wake_up_eths = vm->wake_up_eths;
    if (wake_up_eths)
      {
      if (strcmp(wake_up_eths->name, name))
        KERR("ERROR the wake record of %s names %s", name,
                 wake_up_eths->name);
      else
        {
        if (!file_exists(utils_get_dtach_sock_path(name), R_OK))
          {
          char *err_log = utils_get_kvm_log_path(name);
          char kvm_err[MAX_PRINT_LEN];
          FILE *lf;
          memset(kvm_err, 0, MAX_PRINT_LEN);
          lf = fopen(err_log, "r");
          if (lf)
            {
            size_t rd = fread(kvm_err, 1, MAX_PRINT_LEN - 1, lf);
            kvm_err[rd] = 0;
            fclose(lf);
            }
          snprintf(err, MAX_PRINT_LEN-1,
                   "ERROR KVM UNEXPECTED STOP %s\nits stderr (%s):\n%s",
                   name, err_log,
                   (kvm_err[0]) ? kvm_err : "(empty - see logfile)");
          KERR("%s", err);
          free_wake_up_eths_and_delete_vm(vm, error_death_kvm_quiterr, err);
          }
        }
      }
    }
  clownix_free(data, __FUNCTION__);
}

#define MAX_TRIES_NO_PID_YET 600

static void kvm_say(void *ctx, char *line, int repeats)
{
  t_vm *vm = (t_vm *) ctx;
  if (repeats)
    KERR("WARNING guest %s: its cloonix-kvm said %d more time(s) a line like: %s",
         vm->kvm.name, repeats, line);
  else
    KERR("WARNING guest %s: its cloonix-kvm said: %s", vm->kvm.name, line);
}

/* A KERR line went to the syslog by itself, the exit line is judged where the
   machine ends; the rest, of a library, a KERR here. */
static void kvm_said_line(void *ctx, char *line)
{
  t_vm *vm = (t_vm *) ctx;
  if ((!line[0]) || (!strncmp(line, "KERR", 4)) ||
      (!strncmp(line, "kvm exit ", 9)))
    return;
  log_fold_line(&(vm->kvm_fold), line, cloonix_get_msec(), kvm_say, vm);
}

/* what it writes on its stderr while it runs */
static void kvm_said_scan(t_vm *vm)
{
  t_log_tail lt;
  memset(&lt, 0, sizeof(lt));
  lt.off = vm->kvm_said_off;
  log_tail_read(&lt, utils_get_kvm_log_path(vm->kvm.name),
                LOG_TAIL_MAX, 0, kvm_said_line, vm);
  vm->kvm_said_off = lt.off;
  log_fold_tick(&(vm->kvm_fold), cloonix_get_msec(), 0, kvm_say, vm);
}

/* the kvm dies: its repeats not said yet */
void kvm_said_end(t_vm *vm)
{
  log_fold_tick(&(vm->kvm_fold), cloonix_get_msec(), 1, kvm_say, vm);
}

static void timer_kvm_monitor(void *data)
{
  t_vm_ref *ref = (t_vm_ref *) data;
  char tail[MAX_PRINT_LEN], *name = ref->name;
  t_vm   *vm = cfg_vm_of_ref(ref);
  int pid;
  if (!vm)
    {
    clownix_free(data, __FUNCTION__);
    return;
    }
  pid = suid_power_get_pid(vm->kvm.vm_id);
  if ((pid == 0) && (vm->vm_to_be_killed == 0))
    {
    if (vm->pid == 0)
      {
      vm->count_no_pid_yet += 1;
      if (vm->count_no_pid_yet > MAX_TRIES_NO_PID_YET)
        {
        KERR("ERROR KVM PID ABSENT %s after %d tries (%d seconds), "
             "powering it off", name, vm->count_no_pid_yet,
             (vm->count_no_pid_yet * 10 * 10) / 1000);
        poweroff_vm(0, 0, vm);
        clownix_free(data, __FUNCTION__);
        }
      else
        {
        clownix_timeout_add(10, timer_kvm_monitor, data, NULL, NULL);
        }
      }
    else
      {
      if (vm->kvm_off_seen)
        KTRC("%s: pid %d is gone after the guest powered down",
             name, vm->pid);
      else
        {
        utils_kvm_said(name, tail, sizeof(tail));
        KERR("ERROR %s: pid %d died without a guest shutdown: %s "
             "(\"%s\")", name, vm->pid, tail[0] ? tail : "stderr empty",
             utils_get_kvm_log_path(name));
        }
      poweroff_vm(0, 0, vm);
      clownix_free(data, __FUNCTION__);
      }
    }
  else
    {
    vm->kvm_said_beat += 1;
    if (vm->kvm_said_beat >= 10)
      {
      vm->kvm_said_beat = 0;
      kvm_said_scan(vm);
      }
    clownix_timeout_add(10, timer_kvm_monitor, data, NULL, NULL);
    }
}

static void launch_kvm_end(char *name, int ok)
{
  int i;
  char err[MAX_PRINT_LEN];
  t_vm   *vm = cfg_get_vm(name);
  if ((!vm) || (!vm->launcher_argv))
    {
    KERR("ERROR %s: launch answered for a vm that is gone", name);
    }
  else
   {
    for (i=0; vm->launcher_argv[i] != NULL; i++)
      clownix_free(vm->launcher_argv[i], __FUNCTION__);
    clownix_free(vm->launcher_argv, __FUNCTION__);
    vm->launcher_argv = NULL;
    if (!ok)
      {
      if (vm->wake_up_eths)
        {
        snprintf(err, MAX_PRINT_LEN-1, "ERROR suid_power could not launch "
                 "%s, see \"%s\"", name,
                 utils_get_kvm_log_path(name));
        free_wake_up_eths_and_delete_vm(vm, error_death_kvmerr, err);
        }
      else
        poweroff_vm(0, 0, vm);
      return;
      }
    clownix_timeout_add(10, timer_kvm_monitor, cfg_vm_ref(vm), NULL, NULL);
    clownix_timeout_add(3000, timer_launch_end, cfg_vm_ref(vm), NULL, NULL);
   }
}

static void launch_kvm_start(t_vm *vm)
{
  char *log = utils_get_kvm_log_path(vm->kvm.name);
  if (vm->launcher_argv != NULL)
    KOUT("ERROR guest %s: launched twice", vm->kvm.name);
  /* what one of the same name said before it ended */
  if (unlink(log) && (errno != ENOENT))
    KERR("ERROR %s: unlink: %s", log, strerror(errno));
  vm->launcher_argv = create_kvm_argv(vm);
  utils_trace_argv(vm->kvm.name, vm->launcher_argv);
  suid_power_launch_vm(vm, launch_kvm_end);
}

void timer_utils_finish_vm_init(int vm_id)
{
  unsigned long ul_vm_id = (unsigned long) vm_id;
  clownix_timeout_add(1, utils_finish_vm_init, (void *) ul_vm_id, NULL, NULL);
}

void kvm_vm_automaton(void *unused_data, int status, char *name) 
{
  char err[MAX_PRINT_LEN];
  int state;
  t_vm   *vm = cfg_get_vm(name);
  t_wake_up_eths *wake_up;
  if (!vm)
    {
    KERR("WARNING %s is gone before its eths woke", name);
    return;
    }
  wake_up = vm->wake_up_eths;
  if (!wake_up)
    {
    KERR("WARNING %s is gone before its eths woke", name);
    return;
    }
  if (strcmp(wake_up->name, name))
    KOUT("ERROR guest %s: eths of %s woken", name, wake_up->name);
  state = wake_up->state;
  if (status)
    {
    snprintf(err, sizeof(err), "ERROR when creating %s\n", name);
    KERR("%s", err);
    free_wake_up_eths_and_delete_vm(vm, error_death_kvmerr, err);
    return;
    }
  switch (state)
    {
    case auto_idle:
      wake_up->state = auto_disk;
      if (!(vm->kvm.vm_config_flags & VM_CONFIG_FLAG_PERSISTENT))
        {
        derived_file_creation_request(vm);
        break;
        }
      /* fall through */
    case auto_disk:
      wake_up->state = auto_launched;
      launch_kvm_start(vm);
      /* The ok means it runs: looked for each 10 ms, 20 s at most. The
         agent is not part of it. */
      timer_utils_finish_vm_init(vm->kvm.vm_id);
      kvm_order_begin(name);
      wake_up->coherency_unlocked = 1;
      recv_coherency_unlock();
      break;
    default:
      KOUT("ERROR guest %s: wake state %d unknown", name, state);
    }
}


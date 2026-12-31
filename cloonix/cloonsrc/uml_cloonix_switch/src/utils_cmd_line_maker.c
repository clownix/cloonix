/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <sys/wait.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "machine_create.h"
#include "utils_cmd_line_maker.h"
#include "event_subscriber.h"
#include "llid_trace.h"
#include "file_read_write.h"
#include "suid_power.h"
#include "kvm_order.h"
#include "cnt.h"
#include "nat.h"
#include "uml_clownix_switch.h"
#include "wifi_air.h"

void timer_utils_finish_vm_init(int vm_id);
void dec_creation_counter(t_wake_up_eths *wake_up_eths);
void give_back_creation_counter(void);

void utils_send_status_ko(int *llid, int *tid, char *err)
{
  if (msg_exist_channel(*llid))
    send_status_ko(*llid, *tid, err);
  *llid = 0;
  *tid = 0;
}

void utils_say_ko(t_kerr_gate *g, const char *file, const char *func, int line,
                  const char *said, int *llid, int *tid, const char *fmt, ...)
{
  char why[2*MAX_PATH_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(why, sizeof(why), fmt, ap);
  va_end(ap);
  kerr_say(g, file, func, line, said, why);
  utils_send_status_ko(llid, tid, why);
}

void utils_send_status_ok(int *llid, int *tid)
{
  if (msg_exist_channel(*llid))
    send_status_ok(*llid, *tid, "");
  *llid = 0;
  *tid = 0;
}

/* calloc: of its 20 MB only the lines written take memory; to free() */
t_list_commands *utils_lines_alloc(void)
{
  t_list_commands *list = calloc(MAX_LIST_COMMANDS_QTY,
                                 sizeof(t_list_commands));
  if (!list)
    KOUT("ERROR no memory for a list of lines");
  return list;
}

/* one line more in a list of qty lines, the new qty */
int utils_line_store(t_list_commands *list, int qty, const char *fmt, ...)
{
  va_list ap;
  if (qty >= MAX_LIST_COMMANDS_QTY)
    return qty;
  va_start(ap, fmt);
  vsnprintf(list[qty].cmd, MAX_LIST_COMMANDS_LEN, fmt, ap);
  va_end(ap);
  return (qty + 1);
}

/* txt single quoted for a shell, a ' as '\''; its length, -1 when it does
   not fit in size */
int utils_shell_quote(char *out, int size, const char *txt)
{
  int len = 0;
  if (size < 3)
    return -1;
  out[len++] = '\'';
  for (; *txt; txt++)
    {
    if (len + 6 > size)
      return -1;
    if (*txt == '\'')
      len += sprintf(out + len, "'\\''");
    else
      out[len++] = *txt;
    }
  if (len + 2 > size)
    return -1;
  out[len++] = '\'';
  out[len] = 0;
  return len;
}

/* An unplug from lan of name num, which is on lan on: answered here, 1,
   ok when on no lan, refused when on another; 0 when it can go. */
int utils_unplug_answered(int llid, int tid, char *name, int num, char *on,
                          char *lan)
{
  if (!strlen(on))
    {
    KTRC("unplug %s%s %s: on no lan, nothing to do", name,
         wifi_air_iface(name, num), lan);
    send_status_ok(llid, tid, "ok");
    }
  else if (strcmp(on, lan))
    KERR_WARN_KO(&llid, &tid, "unplug %s%s %s refused: it is on lan %s",
                 name, wifi_air_iface(name, num), lan, on);
  else
    return 0;
  return 1;
}

int utils_get_next_tid(void)
{
  static int tid = 0;
  tid += 1;
  if (tid == 0xFFFF)
    tid = 1;
  return tid;
}

int utils_get_eth_numbers(int nb_tot_eth, t_eth_table *eth_tab, int *eth_nb)
{
  int i, result = 0;
  char info[MAX_PATH_LEN];
  (*eth_nb) = 0;
  for (i=0; i<nb_tot_eth; i++)
    {
    if ((eth_tab[i].endp_type == endp_type_eths) ||
        (eth_tab[i].endp_type == endp_type_ethv))
      (*eth_nb)++;
    else
      {
      KERR("ERROR eth %d of %d has the kind %d, not an eth", i, nb_tot_eth,
             eth_tab[i].endp_type);
      snprintf(info, sizeof(info), "Bad input %d for endp_type", eth_tab[i].endp_type);
      result = -1;
      }
    }
  return result;
}

char *utils_get_snf_pcap_dir(void)
{
  static char path[MAX_PATH_LEN];
  char *root = cfg_get_root_work();
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1,"%s/%s", root, SNF_DIR);
  return path;
}

char *utils_get_cnt_dir(void)
{
  static char path[MAX_PATH_LEN];
  char *root = cfg_get_root_work();
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1,"%s/%s", root, CNT_DIR);
  return path;
}

char *utils_get_nat_main_dir(void)
{
  static char path[MAX_PATH_LEN];
  char *root = cfg_get_root_work();
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1,"%s/%s", root, NAT_MAIN_DIR);
  return path;
}

char *utils_get_nat_proxy_dir(void)
{
  static char path[MAX_PATH_LEN];
  char *net = cfg_get_cloonix_name();
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1,"%s_%s/%s",PROXYSHARE_IN,net,NAT_PROXY_DIR);
  return path;
}

/* a socket of a kvm, in memory: sock/vm<id>_<name>, its disks stay in its
   work dir */
static char *vm_sock(int vm_id, const char *name, char *path, int len)
{
  snprintf(path, len, "%s/%s/vm%d_%s", cfg_get_root_work(), SOCK_DIR, vm_id,
           name);
  return path;
}

/* the socket of the agent of a cnt, in memory: box_utils_mountsock of
   suid-power, bound to /cloonixmnt/mountbear of the container */
char *utils_get_cnt_backdoor(char *name)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/%s/cnt_%s/sock", cfg_get_root_work(),
           SOCK_DIR, name);
  return path;
}

char *utils_get_order_path(int vm_id)
{
  static char path[MAX_PATH_LEN];
  return vm_sock(vm_id, ORDER_UNIX, path, sizeof(path));
}

char *utils_get_qga_path(int vm_id)
{
  static char path[MAX_PATH_LEN];
  return vm_sock(vm_id, QGA_UNIX, path, sizeof(path));
}

char *utils_get_cloonix_switch_path(void)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/%s", cfg_get_root_work(), CLOONIX_SWITCH);
  return path;
}

char *utils_get_qbackdoor_path(int vm_id)
{
  static char path[MAX_PATH_LEN];
  return vm_sock(vm_id, QBACKDOOR_UNIX, path, sizeof(path));
}

/* a program of cloonix: its name after cloonix- */
char *utils_bin(char *name)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/cloonfs/bin/cloonix-%s", cfg_get_bin_dir(),
           name);
  return path;
}

char *utils_get_dtach_sock_path(char *name)
{
  static char dtach_sock[MAX_PATH_LEN];
  snprintf(dtach_sock, sizeof(dtach_sock), "%s/%s/%s", cfg_get_root_work(), DTACH_SOCK, name);
  return dtach_sock;
}

/* what the cloonix-kvm of a vm says */
char *utils_get_kvm_log_path(char *name)
{
  static char log_path[MAX_PATH_LEN];
  snprintf(log_path, sizeof(log_path), "%s/%s/%s.stderr", cfg_get_root_work(), DTACH_SOCK, name);
  return log_path;
}

char *utils_get_vnc_path(int vm_id)
{
  static char path[MAX_PATH_LEN];
  return vm_sock(vm_id, VNC_SOCK, path, sizeof(path));
}

char *utils_dir_conf_tmp(int vm_id)
{
  static char dir_conf_tmp[MAX_PATH_LEN];
  snprintf(dir_conf_tmp, sizeof(dir_conf_tmp), "%s/%s", cfg_get_work_vm(vm_id), DIR_CONF);  
  return dir_conf_tmp;
}

char *utils_get_root_fs(char *rootfs)
{
  static char root_fs[MAX_PATH_LEN];
  char host_root_fs[MAX_PATH_LEN];
  memset(root_fs, 0, MAX_PATH_LEN);
  if (rootfs[0] == '/')
    snprintf(root_fs, sizeof(root_fs), "%s", rootfs);
  else
    {
    snprintf(root_fs, sizeof(root_fs), "%s/%s", cfg_get_bulk(), rootfs);
    if (get_running_in_toy())
      {
      snprintf(host_root_fs, sizeof(host_root_fs), "%s/%s", cfg_get_bulk_host(), rootfs);
      if ((!file_exists(root_fs, R_OK)) &&
          (file_exists(host_root_fs, R_OK)))
        {
        memset(root_fs, 0, MAX_PATH_LEN);
        strncpy(root_fs, host_root_fs, MAX_PATH_LEN-1);
        }
      }
    }
  return root_fs;
}

void utils_chk_my_dirs(t_vm *vm)
{
  int vm_id;
  char path[MAX_PATH_LEN];
  if (!vm)
    KOUT("ERROR dir check of no machine");
  vm_id = vm->kvm.vm_id;
  snprintf(path, sizeof(path), "%s", cfg_get_work_vm(vm_id)); 
  if (!file_exists(path, R_OK))
    KOUT("ERROR guest %s: dir %s missing", vm->kvm.name, path);
  if (!file_exists(utils_dir_conf_tmp(vm_id), R_OK))
    KOUT("ERROR guest %s: dir %s missing", vm->kvm.name,
         utils_dir_conf_tmp(vm_id));
  snprintf(path, sizeof(path),"%s/%s", cfg_get_work_vm(vm_id),  DIR_UMID);
  if (!file_exists(path, R_OK))
    KOUT("ERROR guest %s: dir %s missing", vm->kvm.name, path);
}

void free_wake_up_eths(t_vm *vm)
{
  clownix_timeout_del(vm->wake_up_eths->abs_beat, vm->wake_up_eths->ref,
                      __FILE__, __LINE__);
  vm->wake_up_eths->abs_beat = 0;
  vm->wake_up_eths->ref = 0;
  if (!vm->wake_up_eths->coherency_unlocked)
    {
    vm->wake_up_eths->coherency_unlocked = 1;
    recv_coherency_unlock();
    KTRC("%s: create ended in automaton state %d", vm->kvm.name,
         vm->wake_up_eths->state);
    }
  clownix_free(vm->wake_up_eths, __FUNCTION__);
  vm->wake_up_eths = NULL;
  cfg_reset_vm_locked(vm);
}

/* The one ko of a creation that failed: why given, or the generic line. */
void free_wake_up_eths_and_delete_vm(t_vm *vm, int error_death, char *why)
{
  int llid, tid;
  char err[MAX_PATH_LEN];
  llid = vm->wake_up_eths->llid;
  tid = vm->wake_up_eths->tid;
  free_wake_up_eths(vm);
  if (!cfg_is_a_zombie(vm->kvm.name))
    poweroff_vm(0, 0, vm);
  if (llid && ((error_death == error_death_abort) ||
               (error_death == error_death_wakeup)))
    {
    KERR("WARNING %s: deleted, its create refused", vm->kvm.name);
    send_status_ko(llid, tid, "deleted");
    }
  else if (llid)
    {
    if (why == NULL)
      {
      memset(err, 0, MAX_PATH_LEN);
      snprintf(err, MAX_PATH_LEN-1,
               "stopped while being created (step %d), its stderr is "
               "\"%s\"", error_death,
               utils_get_kvm_log_path(vm->kvm.name));
      why = err;
      }
    KERR("ERROR %s: %s", vm->kvm.name, why);
    send_status_ko(llid, tid, why);
    }
  cfg_hysteresis_send_topo_info();
}

static void free_wake_up_eths_and_vm_ok(t_vm *vm)
{
  int llid, tid;
  if ((!vm) || (!vm->wake_up_eths))
    KOUT("ERROR guest end of eths with no machine or no eths");
  llid = vm->wake_up_eths->llid;
  tid = vm->wake_up_eths->tid;
  free_wake_up_eths(vm);
  if (llid)
    send_status_ok(llid, tid, "addvm");
  nat_vm_event();
}

static void strip_newlines(char *buf)
{
  size_t rd = strlen(buf);
  while (rd && ((buf[rd-1] == '\n') || (buf[rd-1] == '\r')))
    buf[--rd] = 0;
}

/* A KERR line without its stamp, "KERR: <net> ", in its own line */
static char *unstamped(char *line)
{
  if ((!strncmp(line, "KERR: ", 6)) && (strchr(line + 6, ' ')))
    return strchr(line + 6, ' ') + 1;
  return line;
}

/* The last line it wrote on its stderr; once it ended by "kvm exit N",
   "<that line> (kvm exit N)" and 1. */
int utils_kvm_said(char *name, char *said, int len)
{
  char buf[4096], *last, *prev;
  size_t rd;
  FILE *lf = fopen(utils_get_kvm_log_path(name), "r");
  memset(said, 0, len);
  if (!lf)
    return 0;
  if (fseek(lf, -((long) sizeof(buf) - 1), SEEK_END))
    rewind(lf);
  rd = fread(buf, 1, sizeof(buf) - 1, lf);
  fclose(lf);
  buf[rd] = 0;
  strip_newlines(buf);
  last = strrchr(buf, '\n');
  last = last ? last + 1 : buf;
  if (strncmp(last, "kvm exit ", 9))
    {
    snprintf(said, len, "%s", unstamped(last));
    return 0;
    }
  prev = NULL;
  if (last > buf)
    {
    last[-1] = 0;
    strip_newlines(buf);
    prev = strrchr(buf, '\n');
    prev = prev ? prev + 1 : buf;
    }
  snprintf(said, len, "%s (%s)", (prev && prev[0]) ? unstamped(prev) :
           "it said nothing", last);
  return 1;
}

static int kvm_ended(char *name, char *why, int len)
{
  char said[MAX_PRINT_LEN];
  memset(why, 0, len);
  if (!utils_kvm_said(name, said, sizeof(said)))
    return 0;
  snprintf(why, len-1, "cloonix-kvm ended at its start: %s", said);
  return 1;
}

void utils_finish_vm_init(void *ul_vm_id)
{
  int vm_id = (unsigned long) ul_vm_id;
  char why[MAX_PATH_LEN];
  t_vm *vm = find_vm_with_id(vm_id);
  if ((vm) && (vm->wake_up_eths))
    {
    if (vm->wake_up_eths->destroy_requested)
      free_wake_up_eths_and_delete_vm(vm, error_death_wakeup, NULL);
    else
      {
      /* A pid is not a machine that runs: the ok waits for its answer. */
      vm->pid = suid_power_get_pid(vm->kvm.vm_id);
      if (((!vm->pid) || (!kvm_order_ready(vm->kvm.name))) &&
          (kvm_ended(vm->kvm.name, why, MAX_PATH_LEN)))
        {
        KERR("ERROR %s refused: %s", vm->kvm.name, why);
        free_wake_up_eths_and_delete_vm(vm, error_death_timeout_no_pid, why);
        }
      else if ((!vm->pid) || (!kvm_order_ready(vm->kvm.name)))
        {
        vm->wake_up_eths->pid_count += 1;
        if (vm->wake_up_eths->pid_count < 2000)
          timer_utils_finish_vm_init(vm->kvm.vm_id);
        else
          {
          KERR("ERROR %s: no pid or no answer of its cloonix-kvm in 20 s (pid %d)",
               vm->kvm.name, vm->pid);
          free_wake_up_eths_and_delete_vm(vm, error_death_timeout_no_pid, NULL);
          }
        }
      else
        {
        if (vm->wake_up_eths->pid_count)
          KTRC("%s alive after %d looks", vm->kvm.name,
               vm->wake_up_eths->pid_count);
        free_wake_up_eths_and_vm_ok(vm);
        }
      }
    }
}

char *utils_get_disks_path_name(int vm_id)
{
  static char rootfs[MAX_PATH_LEN];
  snprintf(rootfs, sizeof(rootfs),"%s/%s", cfg_get_work_vm(vm_id), DIR_CLOONIX_DISKS);
  return rootfs;
}

/* trace kvm: its command line, to paste in a shell */
void utils_trace_argv(char *name, char **argv)
{
  char txt[MAX_PRINT_LEN];
  int i, ln = 0;
  if (!event_trace_wanted(trace_kind_kvm))
    return;
  txt[0] = 0;
  for (i = 0; argv[i] && (ln < MAX_PRINT_LEN); i++)
    ln += snprintf(txt + ln, MAX_PRINT_LEN - ln,
                   strchr(argv[i], ' ') ? "\"%s\" " : "%s ", argv[i]);
  event_trace(trace_kind_kvm, name, txt);
}

int utils_execv(void *ptr)
{
  char **argv = (char **) ptr;
  execv(argv[0], argv);
  KOUT("ERROR execv %s: %s", argv[0], strerror(errno));
  return -1;
}

/* The password in CLOONIX_PASSWD: ps shows argv to every user, the
   environment to its owner only. */
int utils_execv_passwd(void *ptr)
{
  t_execv_passwd *e = (t_execv_passwd *) ptr;
  if (setenv("CLOONIX_PASSWD", e->passwd, 1))
    KOUT("ERROR setenv CLOONIX_PASSWD for %s: %s", e->argv[0],
         strerror(errno));
  return utils_execv(e->argv);
}

int util_get_max_tempo_fail(void)
{
  int nb, nb_vm, nb_cnt;
  t_vm  *vm  = cfg_get_first_vm(&nb_vm);
  t_cnt *cnt = cnt_get_first_cnt(&nb_cnt);
  (void) vm;
  (void) cnt;
  nb = nb_vm + nb_cnt/3;
  return (nb*250 + 10000); 
}

int helper_connect(char *sock, int type, char *name, char *suidroot)
{
  char label[2 * MAX_NAME_LEN];
  int llid;
  /* a2b:nr1, counted as a2b */
  snprintf(label, sizeof(label), "%.*s:%s", (int) strcspn(suidroot, "_"),
           suidroot, name);
  llid = string_client_unix(sock, uml_clownix_switch_error_cb,
                            uml_clownix_switch_rx_cb, label);
  if (llid)
    {
    llid_trace_alloc(llid);
    rpct_send_pid_req(llid, type, name, 0);
    rpct_send_sigdiag_msg(llid, type, suidroot);
    }
  return llid;
}

void utils_random_mac(unsigned char *mac, int id, char *txt)
{
  int i;
  for (i = 0; i < 6; i++)
    mac[i] = 0xFF & rand();
  mac[0] = 0x2;
  mac[4] = id % 100;
  snprintf(txt, MAX_NAME_LEN, "%02hhx:%02hhx:%02hhx:%02hhx:%02hhx:%02hhx",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/* fnv-1a of one string, carried on from h */
static unsigned int fnv_str(unsigned int h, char *str)
{
  unsigned char *ptr = (unsigned char *) str;
  while (*ptr)
    {
    h = (h ^ (*ptr)) * 16777619U;
    ptr += 1;
    }
  return h;
}

/* a mac of an interface of a guest, from its net, its name and its number:
   the net keeps two nets of one host, whose radios share one hwsim, apart */
void utils_derive_mac(unsigned char *mac, unsigned char lead,
                      char *name, int eth)
{
  unsigned int h = 2166136261U;
  h = fnv_str(h, cfg_get_cloonix_name());
  h = fnv_str(h, "/");
  h = fnv_str(h, name);
  mac[0] = lead;
  mac[1] = (h >> 24) & 0xFF;
  mac[2] = (h >> 16) & 0xFF;
  mac[3] = (h >>  8) & 0xFF;
  mac[4] = h & 0xFF;
  mac[5] = eth & 0xFF;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "pid_clone.h"
#include "utils_cmd_line_maker.h"
#include "suid_power.h"
#include "tool_answer.h"
#include "event_subscriber.h"
#include "uml_clownix_switch.h"
#include "automates.h"
#include "hop_event.h"
#include "llid_trace.h"
#include "cnt.h"
#include "box.h"
#include "wifi_air.h"
#include "map.h"
#include "lan_dump.h"
#include "lan_drv.h"
#include "stall_detect.h"

static int g_nb_pid_resp;
static int g_nb_pid_resp_warning;
static int g_llid;
static int g_monitored;
static int g_suid_power_pid;
static long long g_born_ms;
static int g_short_lives;
static char g_sock_path[MAX_PATH_LEN];
static int g_tab_pid[MAX_VM];
/* a kill of it asked, not answered */
static char g_tab_kill[MAX_VM];
static t_kvm_launch_end g_kvm_launch_end;
static void suid_power_start(void);

static t_topo_info_phy g_topo_info_phy[MAX_PHY];
static int g_nb_phy;

int get_glob_req_self_destruction(void);

int get_conf_rank(void);

/* a life shorter than that, ms, and those in a row before the net stops */
#define SHORT_LIFE_MS 5000
#define SHORT_LIVES_MAX 3

static int g_destroy_req;

static char *linearize(t_vm *vm)
{
  static char line[MAX_PRINT_LEN];
  char **argv = vm->launcher_argv;
  char *dtach, *name = vm->kvm.name;
  int i, ln, argc = 0, len = 0, vm_id = vm->kvm.vm_id;
  int nb_eth;
  utils_get_eth_numbers(vm->kvm.nb_tot_eth, vm->kvm.eth_table, &nb_eth);
  while (argv[argc])
    {
    if (strchr(argv[argc], '"'))
      KOUT("ERROR suid_power argument with a quote: %s", argv[argc]);
    len += strlen(argv[argc]) + 4;
    if (len + 100 > MAX_PRINT_LEN)
      KOUT("ERROR suid_power command of %d args, %d bytes: over %d", argc, len,
           MAX_PRINT_LEN);
    argc++;
    }
  dtach = utils_get_dtach_sock_path(name);
  ln = snprintf(line, sizeof(line), 
       "cloonsuid_req_launch name=%s vm_id=%d dtach=%s argc=%d:",
       name, vm_id, dtach, argc);
  for (i=0; i<argc; i++)
    {
    ln += sprintf(line+ln, "\"%s", argv[i]);
    }
  ln += sprintf(line+ln, "\"");
  return line;
}

static void timer_monitoring(void *data)
{
  static int old_nb_pid_resp;
  static int count = 0;

  if (get_glob_req_self_destruction())
    {
    if ((g_llid) && (msg_exist_channel(g_llid)))
      rpct_send_pid_req(g_llid, type_hop_suid_power, "suid_power", 0);
    return;
    }

  cnt_timer_beat();
  count += 1;
  if (count == 10)
    {
    rpct_send_poldiag_msg(g_llid, type_hop_suid_power, "cloonsuid_req_phy");
    count = 0;
    }
  if (old_nb_pid_resp == g_nb_pid_resp)
    g_nb_pid_resp_warning++;
  else
    g_nb_pid_resp_warning = 0;
  /* waited for: it is root, not to be killed from here, and it cleans the
     whole net when its link closes */
  if (g_nb_pid_resp_warning && ((g_nb_pid_resp_warning % 100) == 0))
    KERR("WARNING suid_power pid %d has not answered for %d s, what is asked "
         "of the containers waits", g_suid_power_pid, g_nb_pid_resp_warning);
  if ((g_llid) && (msg_exist_channel(g_llid)))
    rpct_send_pid_req(g_llid, type_hop_suid_power, "suid_power", 0);
  old_nb_pid_resp = g_nb_pid_resp;
  clownix_timeout_every(100, timer_monitoring, NULL);
}

static void timer_connect(void *data)
{
  static int count = 0;
  int llid;
  char *ctrl = (char *) data;
  if (get_glob_req_self_destruction())
    return;
  llid = string_client_unix(ctrl, uml_clownix_switch_error_cb,
                                  uml_clownix_switch_rx_cb, "suid_power");
  if (llid)
    {
    count = 0;
    g_suid_power_pid = 0;
    g_llid = llid;
    llid_trace_alloc(llid);
    rpct_send_pid_req(llid, type_hop_suid_power, "suid_power", 0);
    if (!g_monitored)
      clownix_timeout_every(100, timer_monitoring, NULL);
    g_monitored = 1;
    }
  else
    {
    count++;
    if (count < 5000)
      clownix_timeout_add(1, timer_connect, data, NULL, NULL);
    else
      KOUT("suid_power wait giving up");
    }
}

static void end_process(void *unused_data, int status, char *name)
{
}

static void suid_power_start(void)
{
  char rank[16];
  char *argv[6] = { pthexec_cloonfs_suid_power(), cfg_get_cloonix_name(),
                    cfg_get_root_work(), cfg_get_bin_dir(), rank, NULL };

  if (get_glob_req_self_destruction())
    return;
  snprintf(rank, sizeof(rank), "%d", get_conf_rank());
  g_born_ms = stall_now_ms();
  pid_clone_launch(utils_execv, end_process, (void *) argv, NULL,
                   "suid_power");
  clownix_timeout_add(1, timer_connect, (void *)g_sock_path,NULL,NULL);
}

void suid_power_pid_resp(int llid, int tid, char *name, int pid)
{
  char *msg1 = "cloonsuid_req_suidroot";
  char *msg2 = "cloonsuid_req_phy";
  if (get_glob_req_self_destruction())
    return;
  if (llid != g_llid)
    KERR("ERROR suid_power pid on llid %d, its llid is %d", llid, g_llid);
  if ((tid != type_hop_suid_power) || (strcmp(name, "suid_power")))
    KERR("ERROR suid_power pid of %s hop %d, not suid_power hop %d", name, tid,
         type_hop_suid_power);
  if ((g_suid_power_pid) && (g_suid_power_pid != pid))
    {
    KERR("ERROR suid_power pid changed from %d to %d", g_suid_power_pid, pid);
    }
  g_nb_pid_resp++;
  if (!g_suid_power_pid)
    {
    rpct_send_sigdiag_msg(llid, type_hop_suid_power, msg1);
    rpct_send_poldiag_msg(llid, type_hop_suid_power, msg2);
    }
  g_suid_power_pid = pid;
}

int suid_power_diag_llid(int llid)
{
  int result = 0;
  if (g_llid == llid)
    result = 1;
  return result;
}

void suid_power_poldiag_resp(int llid, int tid, char *line)
{
  char name[MAX_NAME_LEN];
  int i, j, prev_nb_phy, nb_phy;
  char *ptr;
  t_topo_info_phy *phy;

  if (llid != g_llid)
    KERR("ERROR suid_power message on llid %d, its llid is %d", llid, g_llid);
  if (tid != type_hop_suid_power)
    KERR("ERROR suid_power message of hop %d, not hop %d", tid,
         type_hop_suid_power);

  if (sscanf(line,
  "cloonsuid_resp_phy nb_phys=%d", &nb_phy) == 1)
    {
    if (nb_phy > MAX_PHY)
      KOUT("ERROR suid_power phy list of %d, over %d", nb_phy, MAX_PHY);
    prev_nb_phy = g_nb_phy;
    phy = (t_topo_info_phy *) malloc(prev_nb_phy * sizeof(t_topo_info_phy));
    memcpy(phy, g_topo_info_phy, prev_nb_phy * sizeof(t_topo_info_phy));
    memset(g_topo_info_phy, 0, prev_nb_phy * sizeof(t_topo_info_phy));
    ptr = line;
    j = 0;
    for (i=0; i<nb_phy; i++)
      {
      ptr = strstr(ptr, "phy_name:");
      if (!ptr)
        {
        KERR("ERROR suid_power phy %d of %d missing: %.100s", i, nb_phy, line);
        break;
        }
      if (sscanf(ptr, "phy_name:%63s", name) != 1)
        KERR("ERROR suid_power phy %d unreadable: %.100s", i, ptr);
      else
        {
        strncpy(g_topo_info_phy[j].name, name, MAX_NAME_LEN-1);
        j += 1;
        }
      ptr += strlen("phy_name:");
      }
    g_nb_phy = j;
    if ((prev_nb_phy != g_nb_phy) ||
        (memcmp(phy, g_topo_info_phy, prev_nb_phy * sizeof(t_topo_info_phy))))
      {
      cfg_hysteresis_send_topo_info();
      }
    free(phy);
    }
  else
    KERR("ERROR suid_power message unknown: %.100s", line);
}

/* one that starts again knows nothing: the guests that run told to it */
static void tell_guests(void)
{
  char req[MAX_PATH_LEN];
  int i, nb;
  t_vm *vm = cfg_get_first_vm(&nb);
  for (i = 0; i < nb; i++, vm = vm->next)
    {
    snprintf(req, sizeof(req), "cloonsuid_req_known name=%s vm_id=%d pid=%d",
             vm->kvm.name, vm->kvm.vm_id, g_tab_pid[vm->kvm.vm_id]);
    suid_power_ask(req);
    if (g_tab_kill[vm->kvm.vm_id])
      suid_power_kill_vm(vm->kvm.vm_id);
    }
  cnt_tell_all();
}

int suid_power_comes(void)
{
  return ((!g_destroy_req) && (g_short_lives < SHORT_LIVES_MAX));
}

int suid_power_ask(char *req)
{
  if ((!g_llid) || (!msg_exist_channel(g_llid)))
    return -1;
  rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, req);
  return 0;
}

int suid_power_ns_cmd(int cli_llid, int cli_tid, int nb, t_pid_lst *lst)
{
  char req[MAX_PATH_LEN];
  int i, mark;
  if ((!g_llid) || (!msg_exist_channel(g_llid)))
    return -2;
  mark = tool_answer_begin(cli_llid, cli_tid, "namespaces");
  if (!mark)
    return -1;
  for (i=0; i<nb; i++)
    {
    if (lst[i].pid <= 0)
      continue;
    snprintf(req, sizeof(req), "cloonsuid_req_ns_pid name=%s pid=%d",
             lst[i].name, lst[i].pid);
    rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, req);
    }
  snprintf(req, sizeof(req), "cloonsuid_req_ns_go mark=%d", mark);
  rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, req);
  return 0;
}

void suid_power_sigdiag_resp(int llid, int tid, char *line)
{
  char name[MAX_NAME_LEN];
  int  vm_id, pid, mark, at;

  if (llid != g_llid)
    KERR("ERROR suid_power message on llid %d, its llid is %d", llid, g_llid);
  if (tid != type_hop_suid_power)
    KERR("ERROR suid_power message of hop %d, not hop %d", tid,
         type_hop_suid_power);

  if (sscanf(line,
  "cloonsuid_resp_ns_line mark=%d%n", &mark, &at) == 1)
    tool_answer_line(mark, line + at + (line[at] == ' '));
  else if (sscanf(line,
  "cloonsuid_resp_ns_end mark=%d", &mark) == 1)
    tool_answer_end(mark, 0);
  else if (!strcmp(line,
  "cloonsuid_resp_suidroot_ko"))
    KERR("ERROR cloonix-suid-power answered %s: it is not suid root", line);
  else if (!strcmp(line,
  "cloonsuid_resp_suidroot_ok")) 
    {
    if (lan_drv_ready())
      tell_guests();
    else
      {
      net_step("suid_power");
      lan_drv_start();
      }
    }
  else if (sscanf(line,
  "cloonsuid_resp_launch_vm_ok name=%63s", name) == 1)
    {
    g_kvm_launch_end(name, 1);
    }
  else if (sscanf(line,
  "cloonsuid_resp_launch_vm_ko name=%63s", name) == 1)
    {
    KERR("ERROR suid_power could not launch %s", name);
    g_kvm_launch_end(name, 0);
    }
  else if (sscanf(line,
  "cloonsuid_resp_pid_ok vm_id=%d pid=%d",
           &vm_id, &pid) == 2)
    {
    if ((vm_id < 0) || (vm_id >= MAX_VM))
      KERR("ERROR suid_power pid of vm id %d, out of range", vm_id);
    else
      g_tab_pid[vm_id] = pid;
    }
  else if (sscanf(line,
  "cloonsuid_resp_pid_ko vm_id=%d", &vm_id) == 1)
    {
    if ((vm_id < 0) || (vm_id >= MAX_VM))
      KERR("ERROR suid_power pid failure of vm id %d, out of range", vm_id);
    else
      g_tab_pid[vm_id] = g_tab_kill[vm_id] = 0;
    }
  else if (!strncmp(line,
  "cloonsuid_trace ", strlen("cloonsuid_trace ")))
    {
    int kind = 0;
    char *ptr = strstr(line, " txt=");
    if ((sscanf(line, "cloonsuid_trace kind=%d name=%63s", &kind, name) == 2)
        && (ptr != NULL))
      event_trace(kind, name, ptr + strlen(" txt="));
    else
      KERR("ERROR malformed trace from suid_power: %s", line);
    }
  else if (!strncmp(line,
  "cloonsuid_box", strlen("cloonsuid_box")))
    box_sigdiag_resp(line);
  else if (!strncmp(line,
  "cloonsuid_air_cnt_resp", strlen("cloonsuid_air_cnt_resp")))
    box_sigdiag_resp(line);
  else if (!strncmp(line,
  "cloonsuid_air_kvm_resp", strlen("cloonsuid_air_kvm_resp")))
    wifi_air_kvm_done(line);
  else if (!strncmp(line, "cloonsuid_air_snf_resp ", 23))
    wifi_air_snf_done(line);
  else if ((!strncmp(line, "cloonsuid_air_map_resp ", 23)) ||
           (!strncmp(line, "cloonsuid_air_env_resp ", 23)) ||
           (!strncmp(line, "cloonsuid_air_show_resp ", 24)))
    map_air_resp(line);
  else 
    KERR("ERROR suid_power message unknown: %.100s", line);
}

int suid_power_get_topo_info_phy(t_topo_info_phy **phy)
{
  *phy = g_topo_info_phy;
  return g_nb_phy;
}

void suid_power_first_start(void)
{
  suid_power_start();
}

void suid_power_launch_vm(t_vm *vm, t_kvm_launch_end end)
{
  char *msg;
  g_kvm_launch_end = end;
  msg = linearize(vm);
  rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, msg);
}

void suid_power_spawn(char **argv)
{
  static char line[MAX_PRINT_LEN];
  int i, ln;
  ln = snprintf(line, MAX_PRINT_LEN-1, "cloonsuid_req_spawn");
  for (i=0; argv[i]; i++)
    ln += snprintf(line+ln, MAX_PRINT_LEN-1-ln, " %s", argv[i]);
  if (suid_power_ask(line))
    KERR("ERROR suid_power down, cannot start %s", argv[0]);
}

int suid_power_get_pid(int vm_id)
{
  if ((vm_id < 0) || (vm_id >= MAX_VM))
    KOUT("ERROR suid_power pid asked for vm id %d, out of range", vm_id);
  return g_tab_pid[vm_id];
}

void suid_power_kill_vm(int vm_id)
{
  char req[MAX_PATH_LEN];
  snprintf(req, sizeof(req), "cloonsuid_req_vm_kill vm_id: %d", vm_id);
  if (suid_power_ask(req))
    KERR("ERROR no channel to suid_power, vm %d not killed yet", vm_id);
  g_tab_kill[vm_id] = suid_power_comes();
}

int suid_power_vm_gone(int vm_id)
{
  return ((!suid_power_get_pid(vm_id)) && (!g_tab_kill[vm_id]));
}

/* Kill a pid the switch cannot kill itself. */
void suid_power_kill_pid(int pid)
{
  char req[MAX_PATH_LEN];
  snprintf(req, sizeof(req), "cloonsuid_req_pid_kill pid: %d", pid);
  if (pid <= 0)
    KERR("ERROR kill of pid %d asked for", pid);
  else if (suid_power_ask(req))
    KERR("ERROR no channel to suid_power, pid %d cannot be killed", pid);
}

int suid_power_pid(void)
{
  return (g_suid_power_pid);
}

void suid_power_llid_closed(int llid, int from_clone)
{
  if ((!from_clone) && (llid == g_llid))
    {
    g_llid = 0;
    if (g_suid_power_pid)
      kill(g_suid_power_pid, SIGKILL);
    g_suid_power_pid = 0;
    if (g_destroy_req)
      return;
    g_short_lives = (stall_now_ms() - g_born_ms < SHORT_LIFE_MS) ?
                    g_short_lives + 1 : 0;
    KERR("ERROR suid_power is lost, %s", suid_power_comes() ? "started again, "
         "the wlan of the containers are gone with it" :
         "it cannot live: the net stops");
    if (suid_power_comes())
      suid_power_start();
    else
      recv_kill_uml_clownix(0, 0);
    }
}

static void timer_kill(void *data)
{
  g_llid = 0;
  if (g_suid_power_pid)
    kill(g_suid_power_pid, SIGKILL);
  g_suid_power_pid = 0;
}

void suid_power_self_kill(void)
{
  g_destroy_req = 1;
  rpct_send_kil_req(g_llid, 0);
  clownix_timeout_add(50, timer_kill, NULL, NULL, NULL);
}

void suid_power_init(void)
{
  snprintf(g_sock_path, sizeof(g_sock_path), "%s/%s", cfg_get_root_work(),
           SUID_POWER_SOCK_DIR);
}

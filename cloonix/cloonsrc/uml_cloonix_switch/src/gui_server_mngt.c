/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* gui_server_mngt.c — launch and monitor cloonix-gui-server. Mirrors
   suid_power.c in uml_cloonix_switch */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <signal.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "pid_clone.h"
#include "automates.h"
#include "utils_cmd_line_maker.h"
#include "hop_event.h"
#include "llid_trace.h"
#include "uml_clownix_switch.h"
#include "gui_server_mngt.h"
#include "proxybox.h"
#include "stall_detect.h"

static void timer_watchdog_gui(void *data);

/* The silence of the gui server on its pid_req, wall clock, the time this
   process did not run forgiven (stall_detect.h): a WARNING past 16 s, past
   20 s it is killed and process_died starts it again. Only the canvas is
   lost meanwhile, the net goes on. */
#define GUI_MONITOR_MS  500
#define GUI_WARN_MS   16000
#define GUI_LIMIT_MS  20000
static t_stall   g_gui_stall;
static long long g_gui_seen_ms;
static int       g_gui_warned;
static int       g_watch_armed;

static char g_bin_gui[MAX_PATH_LEN];
static char g_snf_dir[MAX_PATH_LEN];
static char g_web_port[MAX_NAME_LEN];
static char g_ctrl_sock[MAX_PATH_LEN];  /* Unix socket path for RPC */
static char g_doors_path[MAX_PATH_LEN]; /* cloonix main doors socket */
static char g_passwd[MSG_DIGEST_LEN];   /* cloonix network password */
static int  g_web_port_num;
static int  g_gui_server_pid;
static int  g_initialised;
static int  g_stopping;
static int  g_ended;
static int  g_llid;                     /* RPC channel to gui-server */
static int  g_connect_armed;

static void gui_server_start(void);
static void timer_restart(void *data);

static void process_died(void *data, int status, char *nm)
{
  g_gui_server_pid = 0;
  g_ended = 1;
  if (g_stopping)
    return;

  if (get_glob_req_self_destruction() || get_killing_cloonix())
    return;

  KERR("WARNING cloonix-gui-server died unexpectedly port=%s snf=%s",
       g_web_port, g_snf_dir);
  clownix_timeout_add(100, timer_restart, NULL, NULL, NULL);
}

static void timer_connect(void *data)
{
  int llid;
  char *ctrl = (char *) data;
  static int count = 0;

  g_connect_armed = 0;
  if (get_glob_req_self_destruction() || g_stopping)
    return;

  llid = string_client_unix(ctrl,
                             uml_clownix_switch_error_cb,
                             uml_clownix_switch_rx_cb,
                             "gui_server");
  if (llid)
    {
    count = 0;
    g_llid = llid;
    g_gui_seen_ms = stall_now_ms();
    g_gui_warned = 0;
    stall_init(&g_gui_stall, GUI_MONITOR_MS, GUI_LIMIT_MS);
    llid_trace_alloc(llid);
    rpct_send_pid_req(llid, type_hop_gui_server, "gui_server", 0);
    if (!g_watch_armed)
      {
      g_watch_armed = 1;
      clownix_timeout_every(GUI_MONITOR_MS / 10, timer_watchdog_gui, NULL);
      }
    KTRC("gui_server RPC connected llid=%d port=%s", llid, g_web_port);
    }
  else
    {
    count++;
    if ((count % 600) == 0)
      KERR("ERROR cloonix-gui-server RPC socket not reachable after %d s: "
           "%s, no canvas until it is", count / 50, ctrl);
    g_connect_armed = 1;
    clownix_timeout_add(2, timer_connect, data, NULL, NULL);
    }
}

static void timer_watchdog_gui(void *data)
{
  long long silence;
  int credit;

  if ((g_stopping) || (!g_initialised) || (!g_llid) ||
      get_glob_req_self_destruction() || get_killing_cloonix())
    {
    g_watch_armed = 0;
    return;
    }
  (void) stall_beat(&g_gui_stall);
  credit = stall_credit_ms(&g_gui_stall);
  silence = stall_now_ms() - g_gui_seen_ms;
  if (silence > GUI_LIMIT_MS + credit)
    {
    KERR("ERROR cloonix-gui-server pid %d silent for %lld ms (%d ms forgiven "
         "as this process was not running), killed, started again",
         g_gui_server_pid, silence, credit);
    g_watch_armed = 0;
    if (g_gui_server_pid > 0)
      kill(g_gui_server_pid, SIGKILL);
    return;
    }
  if ((!g_gui_warned) && (silence > GUI_WARN_MS + credit))
    {
    g_gui_warned = 1;
    KERR("WARNING cloonix-gui-server silent for %lld ms, port=%s", silence,
         g_web_port);
    }
  if (msg_exist_channel(g_llid))
    rpct_send_pid_req(g_llid, type_hop_gui_server, "gui_server", 0);
  clownix_timeout_every(GUI_MONITOR_MS / 10, timer_watchdog_gui, NULL);
}

void gui_server_pid_resp(int llid, int tid, char *name, int num,
                         int toppid, int pid)
{
  if (llid != g_llid)
    KERR("ERROR gui_server_pid_resp bad llid %d %d", llid, g_llid);
  if (tid != type_hop_gui_server)
    KERR("ERROR gui_server_pid_resp bad tid %d", tid);
  g_gui_seen_ms = stall_now_ms();
  stall_answered(&g_gui_stall);
  g_gui_warned = 0;
  if (pid > 0)
    g_gui_server_pid = pid;
}

int gui_server_get_pid(void)
{
  return g_gui_server_pid;
}

void gui_server_llid_closed(int llid, int from_clone)
{
  if ((!from_clone) && (llid == g_llid))
    {
    if (!g_stopping)
      KERR("ERROR unexpected gui-server RPC disconnection llid=%d port=%s",
           llid, g_web_port);
    g_llid = 0;
    if (g_gui_server_pid > 0)
      kill(g_gui_server_pid, SIGTERM);
    g_gui_server_pid = 0;
    }
}

static void timer_restart(void *data)
{
  gui_server_start();
}

static void gui_server_start(void)
{
  static char *argv[] = { g_bin_gui, g_snf_dir, g_web_port,
                           g_ctrl_sock, g_doors_path, NULL };
  static t_execv_passwd exe = { argv, g_passwd };

  if (!g_initialised)
    {
    KERR("ERROR gui_server_start called before gui_server_init");
    return;
    }
  if (get_glob_req_self_destruction())
    {
    KERR("WARNING gui_server_start: self_destruction in progress");
    return;
    }
  if (get_killing_cloonix())
    {
    KERR("WARNING gui_server_start: killing_cloonix in progress");
    return;
    }
  if (access(g_bin_gui, X_OK))
    {
    KERR("ERROR cloonix-gui-server binary not found: %s", g_bin_gui);
    return;
    }
  g_llid = 0;
  g_ended = 0;
  g_gui_server_pid = pid_clone_launch(utils_execv_passwd, process_died,
                                      (void *) &exe, NULL, "gui_server");
  KTRC("cloonix-gui-server launched: %s %s %s %s %s",
       g_bin_gui, g_snf_dir, g_web_port, g_ctrl_sock, g_doors_path);
  if (!g_connect_armed)
    {
    g_connect_armed = 1;
    clownix_timeout_add(2, timer_connect, (void *) g_ctrl_sock, NULL, NULL);
    }
}

void gui_server_init(char *net, char *root_work, int web_port,
                     char *passwd, char *doors_addr)
{
  memset(g_bin_gui,    0, MAX_PATH_LEN);
  memset(g_snf_dir,    0, MAX_PATH_LEN);
  memset(g_web_port,   0, MAX_NAME_LEN);
  memset(g_ctrl_sock,  0, MAX_PATH_LEN);
  memset(g_doors_path, 0, MAX_PATH_LEN);
  memset(g_passwd,     0, MSG_DIGEST_LEN);
  g_gui_server_pid    = 0;
  g_initialised       = 0;
  g_stopping          = 0;
  g_llid              = 0;
  g_web_port_num      = web_port;

  if (web_port <= 0)
    {
    KTRC("gui_server_init: no cloonix_web port, gui-server not started");
    return;
    }

  snprintf(g_bin_gui,    MAX_PATH_LEN-1, "%s", pthexec_cloonfs_gui_server());
  snprintf(g_snf_dir,    MAX_PATH_LEN-1, "%s/snf", root_work);
  snprintf(g_web_port,   MAX_NAME_LEN-1, "%d", web_port);
  snprintf(g_ctrl_sock,  MAX_PATH_LEN-1, "%s/%s", root_work, GUI_SERVER_SOCK_DIR);
  if (get_running_in_toy())
    snprintf(g_doors_path, MAX_PATH_LEN-1, "%s_%s/proxy_pmain.sock",
             PROXYSHARE_IN, cfg_get_cloonix_name());
  else
    strncpy(g_doors_path, doors_addr, MAX_PATH_LEN-1);
  strncpy(g_passwd,      passwd, MSG_DIGEST_LEN-1);

  KTRC("gui_server_init: bin=%s snf=%s port=%s ctrl=%s doors=%s",
       g_bin_gui, g_snf_dir, g_web_port, g_ctrl_sock, g_doors_path);

  g_initialised = 1;
  gui_server_start();
}

static void timer_term(void *data)
{
  if (g_llid && msg_exist_channel(g_llid))
    {
    rpct_send_kil_req(g_llid, 0);
    g_llid = 0;
    }
  if (g_gui_server_pid > 0)
    {
    KTRC("gui_server_stop: SIGTERM to pid=%d port=%s",
         g_gui_server_pid, g_web_port);
    kill(g_gui_server_pid, SIGTERM);
    g_gui_server_pid = 0;
    }
}

int gui_server_ended(void)
{
  return ((!g_initialised) || g_ended);
}

/* The web port of proxymous closes one beat before the gui server stops: a
   browser that reconnects at once finds no port, not a relay with no server
   behind it. */
void gui_server_stop(void)
{
  if (!g_initialised || g_web_port_num <= 0)
    return;
  if (!g_stopping)
    proxybox_transmit_web_close();
  g_stopping = 1;
  clownix_timeout_add(1, timer_term, NULL, NULL, NULL);
}

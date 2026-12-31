/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <signal.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "pid_clone.h"
#include "utils_cmd_line_maker.h"
#include "uml_clownix_switch.h"
#include "llid_trace.h"
#include "proxybox.h"

static int g_pid;
static int g_watchdog_count;
static int g_llid;
static int g_count;
static int g_started;

static char g_own_passwd[MSG_DIGEST_LEN];
static char g_socket[MAX_PATH_LEN];
int get_glob_req_self_destruction(void);
int get_running_in_toy(void);
char *get_proxymous_dir(void);

static void process_demonized(void *unused_data, int status, char *name)
{
}

static void proxymous_start(void)
{
  char *argv[4] = { utils_bin("proxymous"), get_proxymous_dir(),
                    cfg_get_cloonix_name(), NULL };
  pid_clone_launch(utils_execv, process_demonized, (void *) argv, NULL,
                   "proxymous");
}

static int try_connect(char *socket, char *name)
{
  int llid = string_client_unix(socket, uml_clownix_switch_error_cb,
                                uml_clownix_switch_rx_cb, name);
  if (llid)
    {
    llid_trace_alloc(llid);
    rpct_send_pid_req(llid, type_hop_proxymous, name, 0);
    }
  return llid;
}

/* Counts only until the ctrl connection exists; once connected, the
   verdict on a silent proxymous is proxybox's, on the wall clock. */
static void timer_heartbeat(void *data)
{
  int llid;
  if (get_glob_req_self_destruction())
    return;
  if (g_started == 0)
    {
    if (!get_running_in_toy())
      proxymous_start();
    g_started = 1;
    g_watchdog_count = 0;
    }
  else if (g_llid == 0)
    {
    g_watchdog_count += 1;
    llid = try_connect(g_socket, "proxymus");
    if (llid)
      {
      proxybox_init(g_own_passwd);
      g_llid = llid;
      g_count = 0;
      }
    else if (g_watchdog_count >= 2000)
      {
      KERR("ERROR IMPOSSIBLE CTRL CONNECTION TO PROXYMOUS %s, stopping the "
           "net", g_socket);
      recv_kill_uml_clownix(0, 0);
      return;
      }
    }
  else
    {
    g_count += 1;
    if (g_count == 5)
      {
      rpct_send_pid_req(g_llid, type_hop_proxymous, "proxymus", 0);
      g_count = 0;
      }
    }
  clownix_timeout_every(g_llid ? 20 : 1, timer_heartbeat, NULL);
}

void proxymous_pid_resp(int llid, char *name, int pid)
{
  if (g_pid == 0)
    g_pid = pid;
  else if (g_pid && (g_pid != pid))
    KERR("ERROR proxymous pid changed from %d to %d", g_pid, pid);
}

int proxymous_get_pid(void)
{
  return g_pid;
}

static void process_forget(void)
{
  if (g_pid)
    kill(g_pid, SIGKILL);
  g_started = 0;
  g_pid = 0;
  g_watchdog_count = 0;
  g_llid = 0;
  g_count = 0;
}

void proxymous_llid_closed(int llid, int from_clone)
{
  if ((!from_clone) && (llid == g_llid))
    {
    if (!get_glob_req_self_destruction())
      {
      KERR("ERROR proxymous control link lost");
      }
    if (!get_running_in_toy())
      process_forget();
    }
}

static void timer_kill(void *data)
{
  process_forget();
}

void proxymous_kill(void)
{
  if ((g_llid) && (msg_exist_channel(g_llid)))
    rpct_send_kil_req(g_llid, 0);
  else
    KERR("ERROR proxymous kill not sent: no link");
  clownix_timeout_add(5, timer_kill, NULL, NULL, NULL);
}

void proxymous_init(char *passwd)
{
  strncpy(g_own_passwd, passwd, MSG_DIGEST_LEN-1);
  snprintf(g_socket, MAX_PATH_LEN, "%s/%s", get_proxymous_dir(), PROXYMOUS);
  timer_heartbeat(NULL);
}

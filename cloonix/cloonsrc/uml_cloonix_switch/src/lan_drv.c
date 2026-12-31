/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "utils_cmd_line_maker.h"
#include "uml_clownix_switch.h"
#include "hop_event.h"
#include "llid_trace.h"
#include "file_read_write.h"
#include "lan_drv.h"
#include "lan_dump.h"
#include "tool_answer.h"
#include "msg.h"
#include "suid_power.h"
#include "gui_server_mngt.h"

t_pid_lst *create_list_pid(int *nb);
int pid_blocks_shutdown(char *name, int pid);

#define LAN_DRV "lan"
/* cs */
#define CONNECT_BEAT 1
#define CONNECT_TRIES 1000
#define PID_BEAT 250
#define PID_UNHEARD_MAX 100
#define END_BEAT 1
#define END_WAIT 1000

static int g_llid;
static int g_pid;
static int g_connect_tries;
static int g_unheard;
static int g_end_asked;
static int g_ended;

static char *sock_path(void)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/%s/%s", cfg_get_root_work(), SOCK_DIR,
           LAN_DRV);
  return path;
}

static void pid_ask(void)
{
  /* its pid, for what cloonix-lan says when it hears it no more */
  rpct_send_pid_req(g_llid, type_hop_lan, LAN_DRV, getpid());
}

static void timer_pid(void *data)
{
  if (g_llid && (!g_ended))
    {
    g_unheard += 1;
    if (g_unheard > PID_UNHEARD_MAX)
      {
      KERR("ERROR cloonix-lan: %d pid requests unanswered, the net stops",
           g_unheard);
      g_unheard = 0;
      recv_kill_uml_clownix(0, 0);
      }
    pid_ask();
    }
  clownix_timeout_every(PID_BEAT, timer_pid, NULL);
}

static void timer_connect(void *data)
{
  g_llid = string_client_unix(sock_path(), uml_clownix_switch_error_cb,
                              uml_clownix_switch_rx_cb, LAN_DRV);
  if (g_llid)
    {
    llid_trace_alloc(g_llid);
    pid_ask();
    clownix_timeout_every(PID_BEAT, timer_pid, NULL);
    }
  else if (g_connect_tries++ > CONNECT_TRIES)
    KOUT("ERROR cloonix-lan does not listen, its KERR says why");
  else
    clownix_timeout_add(CONNECT_BEAT, timer_connect, NULL, NULL, NULL);
}

void lan_drv_start(void)
{
  char *argv[4] = { pthexec_cloonfs_lan(), cfg_get_cloonix_name(),
                    sock_path(), NULL };
  unlink(sock_path());
  suid_power_spawn(argv);
  clownix_timeout_add(CONNECT_BEAT, timer_connect, NULL, NULL, NULL);
}

int lan_drv_ready(void)
{
  return (g_pid > 0);
}

int lan_drv_pid(void)
{
  return g_pid;
}

int lan_drv_present(void)
{
  return (!g_ended);
}

int lan_drv_is_llid(int llid)
{
  return (llid && (llid == g_llid));
}

void lan_drv_pid_resp(int llid, char *name, int pid)
{
  if (!lan_drv_is_llid(llid))
    {
    KERR("WARNING the pid %d of %s on llid %d, that of cloonix-lan is %d",
         pid, name, llid, g_llid);
    return;
    }
  g_unheard = 0;
  if (!g_pid)
    {
    net_step("lan");
    printf("\n    LANS READY\n\n");
    }
  g_pid = pid;
}

static int blocks_the_end(void)
{
  static unsigned long nb_told;
  int i, nb, result = 0;
  t_pid_lst *lst = create_list_pid(&nb);
  for (i = 0; i < nb; i++)
    if (pid_blocks_shutdown(lst[i].name, lst[i].pid))
      {
      if ((nb_told++ % 100) == 0)
        KTRC("the end of the net waits for the process %s", lst[i].name);
      result = 1;
      }
  clownix_free(lst, __FUNCTION__);
  return result;
}

/* A beat more once the last guest is gone: its traces and its answers
   leave. */
static void timer_end(void *data)
{
  static int waited, quiet;
  int blocked = blocks_the_end();
  if (blocked && (waited++ < END_WAIT))
    quiet = 0;
  else if (quiet++ > 0)
    {
    if (blocked)
      KERR("ERROR processes of the net still here after %d s, it ends "
           "without them", END_WAIT * END_BEAT / 100);
    g_ended = 1;
    if (g_llid)
      rpct_send_sigdiag_msg(g_llid, 0, "destroy");
    gui_server_stop();
    suid_power_self_kill();
    unlink(sock_path());
    return;
    }
  clownix_timeout_add(END_BEAT, timer_end, NULL, NULL, NULL);
}

void lan_drv_destroy(void)
{
  if (g_end_asked)
    return;
  g_end_asked = 1;
  if (!g_llid)
    KERR("WARNING the net ends, its link with cloonix-lan is gone already");
  clownix_timeout_add(END_BEAT, timer_end, NULL, NULL, NULL);
}

void lan_drv_llid_closed(int llid, int from_clone)
{
  if ((!from_clone) && lan_drv_is_llid(llid))
    {
    g_llid = 0;
    if (!g_end_asked)
      {
      KERR("ERROR cloonix-lan is lost, no lan works without it: the net "
           "stops");
      recv_kill_uml_clownix(0, 0);
      }
    }
}

int lan_drv_ask(int tid, char *line)
{
  if ((!g_pid) || (!g_llid) || (!msg_exist_channel(g_llid)))
    return -1;
  rpct_send_sigdiag_msg(g_llid, tid, line);
  return 0;
}

int lan_drv_dump(int cli_llid, int cli_tid, char *lan)
{
  char line[MAX_PATH_LEN];
  int tid = tool_answer_begin(cli_llid, cli_tid, "lans");
  snprintf(line, sizeof(line), "dump lan=%s", lan);
  if (tid && lan_drv_ask(tid, line))
    {
    KERR("ERROR no link to cloonix-lan, not sent: %s", line);
    tool_answer_end(tid, -1);
    }
  return tid ? 0 : -1;
}

/* the lines of a dump and its end, or the line of a request behind OK or KO */
void lan_drv_rx(int llid, int tid, char *line)
{
  int val;
  if (!strncmp(line, "LINE ", 5))
    tool_answer_line(tid, lan_dump_line(line + 5));
  else if (sscanf(line, "END status=%d", &val) == 1)
    tool_answer_end(tid, val);
  else if ((!strncmp(line, "OK ", 3)) || (!strncmp(line, "KO ", 3)))
    msg_answered(tid, line[0] == 'K', line + 3);
  else
    KERR("ERROR cloonix-lan says: %.100s", line);
}

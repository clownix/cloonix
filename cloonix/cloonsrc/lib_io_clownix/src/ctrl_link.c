/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The ctrl link of a helper: one unix connection, its close and kil_req stop,
   and the grace of the first pid_req; any other stop is one KERR then
   exit(0). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

#include "io_clownix.h"
#include "glob_common.h"
#include "stall_detect.h"

/* 10 ms beats, monotonic. A server that ends closes the link: one silent for
   20 s is waited for. */
#define CTRL_LINK_BEAT_MS  20000
#define CTRL_LINK_POLL_BEATS 20
#define CTRL_LINK_MAX_PATH 6

static char g_name[MAX_NAME_LEN];
/* what its lines name: "<kind> <name>" or the label given before init */
static char g_who[3 * MAX_NAME_LEN];
static int g_type_hop;
static int g_llid;
static long long g_fed_ms;
static unsigned long g_nb_pid_req;
static t_stall g_stall;
static int g_nb_path;
static char g_path[CTRL_LINK_MAX_PATH][MAX_PATH_LEN];
static int g_said_killed;

int ctrl_link_llid(void)
{
  return g_llid;
}

void ctrl_link_stop(void)
{
  int i;
  for (i=0; i<g_nb_path; i++)
    unlink(g_path[i]);
  exit(0);
}

/* a path left behind: the previous holder was killed */
void ctrl_link_add_path(char *path)
{
  if (g_nb_path >= CTRL_LINK_MAX_PATH)
    KOUT("ERROR %s: too many paths", g_who);
  if (!access(path, R_OK))
    {
    if (!g_said_killed)
      KERR("WARNING %s: the previous one left %s behind, so it was "
           "killed rather than stopped. Erasing and carrying on",
           g_who, path);
    g_said_killed = 1;
    unlink(path);
    }
  memset(g_path[g_nb_path], 0, MAX_PATH_LEN);
  strncpy(g_path[g_nb_path], path, MAX_PATH_LEN-1);
  g_nb_path += 1;
}

void ctrl_link_pid_req(int llid, int tid, char *name, int num)
{
  if (llid != g_llid)
    KERR("ERROR %s: a pid_req on llid %d, its control link is %d", g_who,
         llid, g_llid);
  if (tid != g_type_hop)
    KERR("ERROR %s: a pid_req of type %d, %d expected", g_who, tid,
         g_type_hop);
  if (strcmp(g_name, name))
    KERR("ERROR %s: a pid_req for %s", g_who, name);
  rpct_send_pid_resp(llid, tid, name, num, cloonix_get_pid(), getpid());
  g_fed_ms = stall_now_ms();
  stall_answered(&g_stall);
  g_nb_pid_req += 1;
}

static void err_ctrl_cb(int llid, int err, int from)
{
  KERR("WARNING %s: the ctrl connection to the main server closed, "
       "stopping", g_who);
  ctrl_link_stop();
}

static void rx_ctrl_cb(int llid, int len, char *buf)
{
  if (rpct_decoder(llid, len, buf))
    KOUT("ERROR %s: a message of the main server it cannot decode: %s",
         g_who, buf);
}

/* listener kept, a second connection replaces the first */
static void connect_from_ctrl_client(int llid, int llid_new)
{
  if ((g_llid) && (g_llid != llid_new) && (msg_exist_channel(g_llid)))
    {
    KERR("WARNING %s: a new connection from the main server replaces "
         "the previous one", g_who);
    msg_delete_channel(g_llid);
    }
  msg_mngt_set_callbacks(llid_new, err_ctrl_cb, rx_ctrl_cb);
  g_llid = llid_new;
  g_fed_ms = stall_now_ms();
}

static void timeout_watchdog(void *data)
{
  long long silence = stall_now_ms() - g_fed_ms;
  int limit = (g_nb_pid_req == 0) ? CTRL_LINK_GRACE_MS : CTRL_LINK_BEAT_MS;
  int gap = stall_beat(&g_stall);
  if (gap > 0)
    KERR("WARNING %s: this loop did not beat for %d ms (%s), not "
         "counted against the main server", g_who, gap,
         stall_why(&g_stall));
  limit += stall_credit_ms(&g_stall);
  if (silence > limit)
    {
    if (g_nb_pid_req == 0)
      {
      KERR("WARNING %s: never heard from the main server within %d ms, "
           "so it was deleted while still starting, stopping",
           g_who, limit);
      ctrl_link_stop();
      }
    KERR("WARNING %s: the main server said nothing for %d ms after "
         "%lu pid_req, waited for", g_who, limit, g_nb_pid_req);
    g_fed_ms = stall_now_ms();
    }
  clownix_timeout_every(CTRL_LINK_POLL_BEATS, timeout_watchdog, NULL);
}

/* Before ctrl_link_init: its lines name the object as label rather than */
/* as "<kind> <name>". */
void ctrl_link_who(char *label)
{
  memset(g_who, 0, sizeof(g_who));
  strncpy(g_who, label, sizeof(g_who)-1);
}

void ctrl_link_init(char *net, char *kind, char *name, int type_hop,
                    char *ctrl_path)
{
  memset(g_name, 0, MAX_NAME_LEN);
  strncpy(g_name, name, MAX_NAME_LEN-1);
  if (!g_who[0])
    snprintf(g_who, sizeof(g_who), "%s %s", kind, name);
  g_type_hop = type_hop;
  g_llid = 0;
  g_fed_ms = stall_now_ms();
  g_nb_pid_req = 0;
  stall_init(&g_stall, CTRL_LINK_POLL_BEATS * 10, CTRL_LINK_BEAT_MS);
  ctrl_link_add_path(ctrl_path);
  string_server_unix(ctrl_path, connect_from_ctrl_client, "ctrl");
  clownix_timeout_every(CTRL_LINK_POLL_BEATS, timeout_watchdog, NULL);
}

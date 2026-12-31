/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "ways.h"
#include "flow_item.h"
#include "flow_stat.h"
#include "rxtx.h"
#include "circle.h"
#include "sched.h"
#include "replace.h"
#include "profile.h"

static t_flow_item g_a2b;

static int config_replace(char *line)
{
  char type[32];
  int dir, n;
  uint8_t t[4], s[4];
  n = sscanf(line, "%31s dir=%d %hhu.%hhu.%hhu.%hhu with %hhu.%hhu.%hhu.%hhu",
             type, &dir, &(t[0]), &(t[1]), &(t[2]), &(t[3]),
             &(s[0]), &(s[1]), &(s[2]), &(s[3]));
  if (n == 10)
    return replace_cnf(dir, type, 1, t, s);
  return ((n < 2) || strncmp(type, "un", 2)) ? -1 :
         replace_cnf(dir, type + 2, 0, t, s);
}

/* profile dir=<d> epoch=<usec>\n<text>, or profile dir=<d> off */
static int config_profile(char *line, char *why, int len)
{
  char err[MAX_PATH_LEN];
  unsigned long long epoch;
  int dir = -1, n = 0;
  memset(err, 0, MAX_PATH_LEN);
  if ((sscanf(line, "profile dir=%d off%n", &dir, &n) == 1) && n &&
      ((dir == 0) || (dir == 1)))
    {
    profile_off(dir);
    return 0;
    }
  n = 0;
  if ((sscanf(line, "profile dir=%d epoch=%llu%n", &dir, &epoch, &n) != 2) ||
      (line[n] != '\n'))
    snprintf(err, MAX_PATH_LEN-1, "a profile it cannot read");
  else if (!profile_set(dir, (uint64_t) epoch, line + n + 1, err,
                        MAX_PATH_LEN-1))
    return 0;
  snprintf(why, len, "%s profile, %s", dir == 1 ? "B2A" : "A2B", err);
  KERR("WARNING a2b %s: %s, refused", g_a2b.name, why);
  return -1;
}

/* 0 when applied: the ok of the cnf goes back only then. */
static int config(char *line, char *why, int len)
{
  char cmd[MAX_NAME_LEN];
  int dir, val;
  if (!strncmp(line, "profile ", strlen("profile ")))
    return config_profile(line, why, len);
  if (sscanf(line, "dir_cmd_val=dir=%d cmd=%63s val=%d", &dir, cmd, &val) == 3)
    return sched_cnf(dir, cmd, val, why, len);
  if (!config_replace(line))
    return 0;
  snprintf(why, len, "a config it does not know");
  KERR("ERROR a2b %s: %s, refused: %.200s", g_a2b.name, why, line);
  return -1;
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  char resp[MAX_PATH_LEN], why[MAX_PATH_LEN] = "", name[MAX_NAME_LEN];
  int cli_llid, cli_tid, err, n = 0;
  if (llid != ctrl_link_llid())
    KERR("ERROR a2b %s: a sigdiag on llid %d, its control link is %d",
         g_a2b.name, llid, ctrl_link_llid());
  if (tid != type_hop_a2b)
    KERR("ERROR a2b %s: a sigdiag of type %d, %d expected", g_a2b.name,
         tid, type_hop_a2b);
  if (!strncmp(line, "a2b_suidroot", strlen("a2b_suidroot")))
    snprintf(resp, sizeof(resp), "a2b_suidroot_ok %s", g_a2b.name);
  else if ((sscanf(line, "a2b_param_config %d %d %63s %n", &cli_llid,
                   &cli_tid, name, &n) == 3) && n)
    {
    ways_lock();
    err = config(line + n, why, sizeof(why));
    ways_unlock();
    snprintf(resp, sizeof(resp), err ? "a2b_param_config_ko %d %d %s %s" :
             "a2b_param_config_ok %d %d %s", cli_llid, cli_tid, name, why);
    }
  else
    {
    KERR("ERROR a2b %s: a sigdiag it does not know: %.200s", g_a2b.name,
         line);
    return;
    }
  rpct_send_sigdiag_msg(llid, tid, resp);
}

char *get_item_name(void)
{
  return g_a2b.name;
}

int main(int argc, char *argv[])
{
  flow_item_args(&g_a2b, argc, argv, 5, A2B_DIR);
  rxtx_tap_open(g_a2b.netns, argv[4], argv[5]);
  msg_mngt_init("a2b", TRAF_TAP_BUF_LEN);
  ctrl_link_init(g_a2b.net, "a2b", g_a2b.name, type_hop_a2b, g_a2b.ctrl);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon %s", strerror(errno));
  /* The taps are open: root is not needed again, and is not kept. */
  cloonix_drop_root();
  cloonix_set_pid(getpid());
  flow_stat_start(g_a2b.stat, sched_stat);
  rxtx_start();
  msg_mngt_loop();
  return 0;
}

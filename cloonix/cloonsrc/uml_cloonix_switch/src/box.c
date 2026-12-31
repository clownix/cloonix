/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <signal.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cnt.h"
#include "box.h"
#include "hop_event.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "suid_power.h"
#include "uml_clownix_switch.h"
#include "file_read_write.h"
#include "stall_detect.h"
#include "points.h"

static void air_done(t_cnt *cur, char *line)
{
  char air[MAX_NAME_LEN];
  int idx;
  if ((sscanf(line, "%*s name=%*s idx=%d air=%63s", &idx, air) != 2) ||
      (idx < 0) || (idx >= cur->cnt.nb_tot_nb_vwif))
    {
    KERR("ERROR %s: no wlan of it in %.100s", cur->cnt.name, line);
    return;
    }
  memset(cur->cnt.vwif_air[idx], 0, MAX_NAME_LEN);
  if (strcmp(air, "-"))
    strncpy(cur->cnt.vwif_air[idx], air, MAX_NAME_LEN-1);
  cfg_hysteresis_send_topo_info();
  utils_send_status_ok(&(cur->cli_llid), &(cur->cli_tid));
}

/* One refusal, one line for the log and the client: the reason of suid_power,
   which left nothing of it, or its whole answer when it gave none. */
static void create_refused(t_cnt *cur, char *why)
{
  char txt[MAX_PATH_LEN];
  KERR("ERROR cnt %s refused by suid_power: %s", cur->cnt.name, why);
  snprintf(txt, sizeof(txt), "CNT ERROR %s: %s", cur->cnt.name, why);
  utils_send_status_ko(&(cur->cli_llid), &(cur->cli_tid), txt);
  cnt_free_cnt(cur->cnt.name);
}

/* <step>_resp_ok or <step>_resp_ko name=<cnt> ... */
void box_sigdiag_resp(char *line)
{
  char step[MAX_NAME_LEN], name[MAX_NAME_LEN];
  char *why = strstr(line, "reason=");
  int box_pid, idx;
  t_cnt *cur;
  why = why ? why + strlen("reason=") : line;
  if (sscanf(line, "%63s name=%63s", step, name) != 2)
    {
    KERR("ERROR suid_power box answer unknown: %.100s", line);
    return;
    }
  cur = find_cnt(name);
  /* refused, or in its delete, whose client waits for its end alone */
  if ((!cur) || (cur->poweroff_done &&
                 strcmp(step, "cloonsuid_box_delete_resp_ok")))
    KTRC("%.80s, the container is deleted or being so", line);
  else if (sscanf(line, "cloonsuid_box_create_resp_ok name=%*s box_pid=%d",
                  &box_pid) == 1)
    {
    if (cur->cnt_pid)
      KERR("ERROR %s: started as pid %d, it was as pid %d already", name,
           box_pid, cur->cnt_pid);
    cur->cnt_pid = box_pid;
    cur->born_us = point_now();
    KTRC("%s: started in %lld ms", name, stall_now_ms() - cur->at_ms);
    utils_send_status_ok(&(cur->cli_llid), &(cur->cli_tid));
    cnt_vhost_and_doors_begin(cur);
    }
  else if (!strcmp(step, "cloonsuid_air_cnt_resp_ok"))
    air_done(cur, line);
  else if (sscanf(line, "cloonsuid_air_cnt_resp_ko name=%*s idx=%d", &idx) == 1)
    KERR_KO(&(cur->cli_llid), &(cur->cli_tid), "%s wlan%d refused: %s", name,
            idx, why);
  else if (!strcmp(step, "cloonsuid_box_update_resp_ok"))
    {
    cur->lim_cpu = cur->lim_cpu_asked;
    cur->lim_ram = cur->lim_ram_asked;
    utils_send_status_ok(&(cur->cli_llid), &(cur->cli_tid));
    }
  else if (!strcmp(step, "cloonsuid_box_update_resp_ko"))
    KERR_KO(&(cur->cli_llid), &(cur->cli_tid), "%s: cpu= ram= refused: %s",
            name, why);
  else if (!strcmp(step, "cloonsuid_box_delete_resp_ok"))
    {
    utils_send_status_ok(&(cur->cli_llid), &(cur->cli_tid));
    cnt_free_cnt(name);
    }
  else if (sscanf(line, "cloonsuid_box_killed name=%*s box_pid=%d",
                  &box_pid) == 1)
    {
    if (box_pid != cur->cnt_pid)
      KERR("ERROR %s: the death of pid %d told, its own is %d", name, box_pid,
           cur->cnt_pid);
    KERR("ERROR %s: its process pid %d died, deleting it", name, box_pid);
    utils_send_status_ko(&(cur->cli_llid),&(cur->cli_tid),
                         "its process ended, it is deleted");
    cur->process_gone = 1;
    cnt_delete(0, 0, name);
    }
  else if (strstr(step, "_resp_ko"))
    create_refused(cur, why);
  else
    KERR("ERROR suid_power box answer unknown: %.100s", line);
}

static int mac_txt(char *txt, unsigned char *m)
{
  return sprintf(txt, "%02x%02x%02x%02x%02x%02x", m[0], m[1], m[2], m[3],
                 m[4], m[5]);
}

static int box_ask(char *what, int vm_id, t_topo_cnt *cnt, int pid)
{
  char req[MAX_SIZE_VMOUNT + 5*MAX_PATH_LEN], path[MAX_PATH_LEN];
  char macs[12*MAX_ETH_VM + 2] = "-", radio[16];
  unsigned char mac[6];
  char *bulk = cfg_get_bulk();
  int i;
  if (get_running_in_toy())
    {
    snprintf(path, sizeof(path), "%s/%s", bulk, cnt->image);
    if (!file_exists(path, R_OK))
      {
      snprintf(path, sizeof(path), "%s/%s", cfg_get_bulk_host(), cnt->image);
      if (file_exists(path, R_OK))
        bulk = cfg_get_bulk_host();
      }
    }
  for (i = 0; i < cnt->nb_tot_eth; i++)
    mac_txt(macs + 12*i, cnt->eth_table[i].mac_addr);
  memcpy(mac, cnt->eth_table[0].mac_addr, 6);
  mac[5] = (unsigned char) cnt->nb_tot_eth;
  mac[3] += 1;
  mac_txt(radio, mac);
  snprintf(req, sizeof(req), "cloonsuid_box_%s name=%s vm_id=%d bulk=%s "
           "image=%s is_persistent=%d nb_vwif=%d mac_vwif=%s nb_eth=%d "
           "macs=%s box_pid=%d <startup_env_keyid>%s</startup_env_keyid> "
           "<startup_vmount>%s</startup_vmount>", what, cnt->name, vm_id,
           bulk, cnt->image, cnt->is_persistent, cnt->nb_tot_nb_vwif, radio,
           cnt->nb_tot_eth, macs, pid, cnt->startup_env, cnt->vmount);
  return suid_power_ask(req);
}

int box_create(int vm_id, t_topo_cnt *cnt)
{
  return box_ask("create", vm_id, cnt, 0);
}

int box_known(int vm_id, t_topo_cnt *cnt, int pid)
{
  return box_ask("known", vm_id, cnt, pid);
}

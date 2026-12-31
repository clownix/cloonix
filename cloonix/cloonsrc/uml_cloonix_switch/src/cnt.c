/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "hop_event.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "cnt.h"
#include "system_callers.h"
#include "snf.h"
#include "msg.h"
#include "lan_to_name.h"
#include "doors_rpc.h"
#include "doorways_mngt.h"
#include "box.h"
#include "suid_power.h"
#include "pthexec.h"
#include "uml_clownix_switch.h"
#include "pid_clone.h"
#include "stall_detect.h"
#include "ack_pending.h"
#include "points.h"

static t_cnt *g_head_cnt;

t_cnt *find_cnt(char *name)
{
  t_cnt *cur = g_head_cnt;
  while (cur && strcmp(cur->cnt.name, name))
    cur = cur->next;
  return cur;
}

static void alloc_cnt(int cli_llid, int cli_tid, t_topo_cnt *cnt, int vm_id)
{
  t_cnt *cur = (t_cnt *) malloc(sizeof(t_cnt));
  int i;
  if (!cur)
    KOUT("ERROR add cnt %s: out of memory", cnt->name);
  memset(cur, 0, sizeof(t_cnt));
  memcpy(&(cur->cnt), cnt, sizeof(t_topo_cnt));
  memset(cur->cnt.vwif_air, 0, sizeof(cur->cnt.vwif_air));
  for (i = 0; i < cnt->nb_tot_nb_vwif; i++)
    strncpy(cur->cnt.vwif_air[i], CNTWIFI_LAN, MAX_NAME_LEN-1);
  for (i = 0; i < cnt->nb_tot_eth; i++)
    leg_init(&(cur->leg[i]), item_cnt, cnt->name, i,
             cnt->eth_table[i].vhost_ifname, cnt->eth_table[i].mac_addr);
  cur->cnt.vm_id = vm_id;
  cur->cli_llid = cli_llid;
  cur->cli_tid = cli_tid;
  cur->at_ms = stall_now_ms();
  CHAIN_IN(g_head_cnt, cur);
  cfg_hysteresis_send_topo_info();
}

void cnt_free_cnt(char *name)
{
  t_cnt *cur = find_cnt(name);
  int i;
  if (!cur)
    return;
  KTRC("%s: gone, %lld ms after its delete or its create", name,
       stall_now_ms() - cur->at_ms);
  cfg_free_obj_id(cur->cnt.vm_id);
  for (i = 0; i < cur->cnt.nb_tot_eth; i++)
    leg_free(&(cur->leg[i]));
  CHAIN_OUT(g_head_cnt, cur);
  free(cur);
  cfg_hysteresis_send_topo_info();
}

void cnt_vhost_and_doors_begin(t_cnt *cnt)
{
  char *eth_name, *name;
  int i;
  name = cnt->cnt.name;
  for (i=0; i<cnt->cnt.nb_tot_eth; i++)
    {
    eth_name = cnt->cnt.eth_table[i].vhost_ifname;
    if (msg_send_vhost_up(name, i, eth_name))
      KERR("ERROR cnt %s eth %d %s: vhost up could not be sent to cloonix-lan", name,
           i, eth_name);
    }
  doors_send_del_vm(get_doorways_llid(), 0, name);
  doors_send_add_vm(get_doorways_llid(), 0, name,
                    utils_get_cnt_backdoor(name));
}

t_cnt *cnt_get_first_cnt(int *nb)
{
  t_cnt *cur;
  *nb = 0;
  for (cur = g_head_cnt; cur; cur = cur->next)
    *nb += 1;
  return g_head_cnt;
}

void cnt_topo_endp_push(void)
{
  t_cnt *cur;
  int i;
  for (cur = g_head_cnt; cur; cur = cur->next)
    for (i = 0; i < cur->cnt.nb_tot_eth; i++)
      if (cur->leg[i].lan[0])
        cfg_topo_endp_push(cur->cnt.name, i, cur->cnt.eth_table[i].endp_type,
                           cur->leg[i].lan);
}

/* no cnt of that name, or one being deleted */
int cnt_is_going(char *name)
{
  t_cnt *cur = find_cnt(name);
  return ((!cur) || (cur->poweroff_done));
}

int cnt_name_exists(char *name, int *nb_eth)
{
  int result = 0;
  t_cnt *cur = find_cnt(name);
  if (cur != NULL)
    {
    *nb_eth = cur->cnt.nb_tot_eth;
    result = 1;
    }
  return result;
}

static int leg_waits(t_cnt *cur)
{
  int i;
  for (i = 0; i < cur->cnt.nb_tot_eth; i++)
    if (cur->leg[i].wait)
      return 1;
  return 0;
}

/* 1 while a request on it is in flight, -1 no cnt of that name, 0 free */
int cnt_busy(char *name, int num)
{
  t_cnt *cur = find_cnt(name);
  (void) num;
  if (cur == NULL)
    return -1;
  return (cur->cli_llid || leg_waits(cur));
}

/* the vhost_up ack came: a snf may start on the eth */
int cnt_vhost_up(char *name, int num, int set)
{
  t_cnt *cur = find_cnt(name);
  if ((!cur) || (num < 0) || (num >= cur->cnt.nb_tot_eth))
    return 0;
  if (set)
    cur->vhost_up[num] = 1;
  return cur->vhost_up[num];
}

/* the cable of eth num cut or mended, told by the topology; -1 when the
   cnt or that veth is gone meanwhile */
int cnt_link_set(char *name, int num, char *vhost, int up)
{
  t_cnt *cur = find_cnt(name);
  if ((!cur) || (num < 0) || (num >= cur->cnt.nb_tot_eth) ||
      (strcmp(cur->cnt.eth_table[num].vhost_ifname, vhost)))
    return -1;
  cur->cnt.eth_table[num].link_down = !up;
  cfg_hysteresis_send_topo_info();
  return 0;
}

static int cnt_root_net_refused(char *err)
{
  if (get_running_in_toy())
    return 0;
  if (getuid() != 0)
    return 0;
  snprintf(err, MAX_PATH_LEN-1,
           "this net runs as root and a container needs a user: start it "
           "as a user, cloonix start <net> without sudo");
  return -1;
}

int cnt_create(int cli_llid, int cli_tid, int vm_id,
               t_topo_cnt *cnt, char *err)
{
  int i;
  for (i=0; i<cnt->nb_tot_eth; i++)
    {
    if ((cnt->eth_table[i].endp_type != endp_type_ethv) &&
        (cnt->eth_table[i].endp_type != endp_type_eths))
      {
      snprintf(err, MAX_PATH_LEN-1,
               "%s eth%d must be vhost or spy", cnt->name, i);
      KERR("ERROR %s", err);
      return -1;
      }
    memset(cnt->eth_table[i].vhost_ifname, 0, MAX_NAME_LEN);
    strncpy(cnt->eth_table[i].vhost_ifname, pthexec_lan_port(vm_id, i),
            MAX_NAME_LEN-1);
    }
  if (cnt_root_net_refused(err))
    {
    KERR("ERROR %s", err);
    return -1;
    }
  if (box_create(vm_id, cnt))
    {
    snprintf(err, MAX_PATH_LEN-1, "%s: the create could not be sent to "
             "suid_power", cnt->name);
    return -1;
    }
  alloc_cnt(cli_llid, cli_tid, cnt, vm_id);
  return 0;
}

/* Its delete goes to suid_power once cloonix-lan has answered all of it: at
   once, or by the last answer. */
void cnt_delete_go(char *name)
{
  t_cnt *cur = find_cnt(name);
  char req[MAX_PATH_LEN];
  if ((!cur) || (!cur->poweroff_done) || cur->delete_sent ||
      leg_waits(cur) || msg_lanreq_exists_name(name))
    return;
  KTRC("%s: out of its lans in %lld ms", name, stall_now_ms() - cur->at_ms);
  doors_send_del_vm(get_doorways_llid(), 0, name);
  snprintf(req, sizeof(req), "cloonsuid_box_delete name=%s", name);
  cur->delete_sent = !suid_power_ask(req);
  if ((!cur->delete_sent) && suid_power_comes())
    KERR("WARNING del %s: it waits for suid_power, started again", name);
  else if (!cur->delete_sent)
    {
    KERR_KO(&(cur->cli_llid), &(cur->cli_tid), "del %s: the delete could "
            "not be sent to suid_power", name);
    cnt_free_cnt(name);
    }
}

static int still_there(char *name)
{
  return (find_cnt(name) != NULL);
}

int cnt_delete(int cli_llid, int cli_tid, char *name)
{
  t_cnt *cur = find_cnt(name);
  int i;
  if (cur == NULL)
    {
    KERR("nothing has that name");
    if (cli_llid)
      send_status_ko(cli_llid, cli_tid, "nothing has that name");
    return -1;
    }
  /* a second del waits for the end of the first */
  if (cur->poweroff_done)
    {
    ack_when_gone(&cli_llid, &cli_tid, "cnt", name, still_there);
    return 0;
    }
  cur->poweroff_done = 1;
  cur->at_ms = stall_now_ms();
  if (cur->cli_llid || cur->cli_tid)
    {
    KERR("WARNING %s: deleted, %s refused", name,
         cur->cnt_pid ? "a request on it" : "its create");
    utils_send_status_ko(&(cur->cli_llid), &(cur->cli_tid), "deleted");
    }
  cur->cli_llid = cli_llid;
  cur->cli_tid = cli_tid;
  for (i = 0; i < cur->cnt.nb_tot_eth; i++)
    {
    snf_set(name, i, 0);
    leg_leave(&(cur->leg[i]));
    }
  cnt_delete_go(name);
  return 0;
}

/* cmd: "cpu=<percent of one core>" and/or "ram=<mega bytes>", 0 for no
   cap; a cap not named keeps its value. */
static int limit_parse(t_cnt *cur, char *cmd, int *cpu, int *ram)
{
  char buf[MAX_PATH_LEN], *tok, *save = NULL;
  int nb = 0;
  *cpu = cur->lim_cpu;
  *ram = cur->lim_ram;
  memset(buf, 0, MAX_PATH_LEN);
  strncpy(buf, cmd, MAX_PATH_LEN-1);
  for (tok = strtok_r(buf, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    {
    if ((sscanf(tok, "cpu=%d", cpu) != 1) && (sscanf(tok, "ram=%d", ram) != 1))
      return -1;
    nb += 1;
    }
  return ((nb == 0) || (*cpu < 0) || (*cpu > 100000) || (*ram < 0));
}

int cnt_limit(int cli_llid, int cli_tid, char *name, char *cmd,
              char *err)
{
  t_cnt *cur = find_cnt(name);
  char req[MAX_PATH_LEN];
  int cpu, ram, result = -1;
  memset(err, 0, MAX_PATH_LEN);
  if (cur == NULL)
    snprintf(err, MAX_PATH_LEN-1, "nothing has that name");
  else if (limit_parse(cur, cmd, &cpu, &ram))
    snprintf(err, MAX_PATH_LEN-1,
             "ERROR %s: want cpu=<percent> and/or ram=<megabytes>, got: %s",
             name, cmd);
  else if ((cur->cli_llid != 0) || (cur->cli_tid != 0))
    snprintf(err, MAX_PATH_LEN-1, "ERROR %s: another request is running",
             name);
  else if (cur->poweroff_done)
    snprintf(err, MAX_PATH_LEN-1, "WARNING %s is being deleted", name);
  else
    {
    memset(req, 0, MAX_PATH_LEN);
    snprintf(req, MAX_PATH_LEN-1,
             "cloonsuid_box_update name=%s cpu=%d ram=%d", name, cpu, ram);
    if (suid_power_ask(req))
      snprintf(err, MAX_PATH_LEN-1, "ERROR %s: suid_power not reachable",
               name);
    else
      {
      cur->cli_llid = cli_llid;
      cur->cli_tid = cli_tid;
      cur->lim_cpu_asked = cpu;
      cur->lim_ram_asked = ram;
      result = 0;
      }
    }
  return result;
}

int cnt_air(int cli_llid, int cli_tid, char *name, int idx,
            char *air, char *err)
{
  t_cnt *cur = find_cnt(name);
  char req[MAX_PATH_LEN];
  int result = -1;
  memset(err, 0, MAX_PATH_LEN);
  if (cur == NULL)
    snprintf(err, MAX_PATH_LEN-1, "nothing has that name");
  else if ((idx < 0) || (idx >= cur->cnt.nb_tot_nb_vwif))
    snprintf(err, MAX_PATH_LEN-1, "%s has no wlan%d", name, idx);
  else if ((cur->cli_llid != 0) || (cur->cli_tid != 0))
    snprintf(err, MAX_PATH_LEN-1, "%s: another request is running", name);
  else if ((cur->poweroff_done) || (!cur->cnt_pid))
    snprintf(err, MAX_PATH_LEN-1, "%s is not running", name);
  else
    {
    memset(req, 0, MAX_PATH_LEN);
    snprintf(req, MAX_PATH_LEN-1, "cloonsuid_air_cnt name=%s idx=%d air=%s",
             name, idx, air[0] ? air : "-");
    if (suid_power_ask(req))
      snprintf(err, MAX_PATH_LEN-1, "%s: suid_power not reachable", name);
    else
      {
      cur->cli_llid = cli_llid;
      cur->cli_tid = cli_tid;
      result = 0;
      }
    }
  return result;
}

/* what was asked of the one lost has no answer: a create or a cap is refused,
   a delete is asked again */
void cnt_tell_all(void)
{
  t_cnt *next, *cur;
  for (cur = g_head_cnt; cur; cur = next)
    {
    next = cur->next;
    box_known(cur->cnt.vm_id, &(cur->cnt), cur->cnt_pid);
    if (cur->cli_llid && (!cur->poweroff_done) && (!leg_waits(cur)))
      KERR_KO(&(cur->cli_llid), &(cur->cli_tid), "%s: suid_power was lost "
              "before its answer", cur->cnt.name);
    if (cur->poweroff_done)
      {
      cur->delete_sent = 0;
      cnt_delete_go(cur->cnt.name);
      }
    else if (!cur->cnt_pid)
      cnt_delete(0, 0, cur->cnt.name);
    }
}

void cnt_delete_all(void)
{
  t_cnt *next, *cur;
  for (cur = g_head_cnt; cur; cur = next)
    {
    next = cur->next;
    cur->count_delete += 1;
    if (cur->count_delete > 51)
      {
      KERR("ERROR delete all: cnt %s still there after 50 tries, freed",
           cur->cnt.name);
      cnt_free_cnt(cur->cnt.name);
      }
    else if (cur->poweroff_done == 0)
      cnt_delete(0, 0, cur->cnt.name);
    }
}

void cnt_timer_beat(void)
{
  char req[MAX_PATH_LEN];
  t_cnt *next, *cur;
  for (cur = g_head_cnt; cur; cur = next)
    {
    next = cur->next;
    cur->count_llid = cur->cli_llid ? cur->count_llid + 1 : 0;
    if (cur->count_llid < 100)
      continue;
    KERR("ERROR %s: a request without answer of suid_power in 100 s",
         cur->cnt.name);
    snprintf(req, sizeof(req), "cloonsuid_box_delete name=%s",
             cur->cnt.name);
    if (suid_power_ask(req))
      KERR("ERROR %s: its delete could not be sent to suid_power",
           cur->cnt.name);
    utils_send_status_ko(&(cur->cli_llid), &(cur->cli_tid),
                         "no answer of suid_power in time");
    cnt_free_cnt(cur->cnt.name);
    }
}

int cnt_running_nb(void)
{
  t_cnt *cur;
  int nb = 0;
  for (cur = g_head_cnt; cur; cur = cur->next)
    nb += (cur->cnt_pid != 0);
  return nb;
}

void cnt_doorways_ping_ok(char *name)
{
  t_cnt *cur = find_cnt(name);
  if (cur == NULL)
    KERR("ERROR ping ok of cnt %s: no such cnt", name);
  else
    {
    cur->cnt.ping_ok = 1;
    if (cur->born_us)
      point_note("cnt", "agent", point_now() - cur->born_us);
    cur->born_us = 0;
    cfg_send_vm_evt_cloonix_ga_ping_ok(name);
    }
}

void cnt_doorways_ping_ko(char *name)
{
  t_cnt *cur = find_cnt(name);
  if (cur == NULL)
    KERR("ERROR ping ko of cnt %s: no such cnt", name);
  else
    {
    cur->cnt.ping_ok = 0;
    cfg_send_vm_evt_cloonix_ga_ping_ko(name);
    }
}

void cnt_doorways_up_and_running(char *name)
{
  int door_llid = get_doorways_llid(); 
  t_cnt *cur = find_cnt(name);
  if (cur == NULL)
    KERR("ERROR cnt %s up and running: no such cnt", name);
  else
    doors_send_command(door_llid, 0, name, CLOONIX_UP_VPORT_AND_RUNNING);
}

/* cli <net> why <guest>: the lines of a container, 0 when none has that
   name */
int cnt_why(char *name, t_list_commands *list, int qty)
{
  t_cnt *cur = find_cnt(name);
  if (!cur)
    return 0;
  if (cur->process_gone)
    qty = utils_line_store(list, qty, "cnt %s: its process is gone", name);
  else if (cur->cnt_pid)
    qty = utils_line_store(list, qty, "cnt %s: box pid %d, running", name,
                           cur->cnt_pid);
  else
    qty = utils_line_store(list, qty, "cnt %s: no pid yet, its create goes "
                           "on", name);
  qty = utils_line_store(list, qty, "its agent: %s", cur->cnt.ping_ok ?
                         "answers its pings" : "does not answer its pings");
  if (cnt_busy(name, 0) == 1)
    qty = utils_line_store(list, qty, "a request on it is in flight: its "
                           "create, a plug or an unplug");
  return qty;
}

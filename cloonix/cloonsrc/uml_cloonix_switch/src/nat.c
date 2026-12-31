/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "nat.h"
#include "suid_power.h"
#include "cnt.h"
#include "lan_to_name.h"
#include "snf.h"
#include "proxybox.h"
#include "pthexec.h"
#include "ack_pending.h"
#include "stall_detect.h"

static t_nat *g_head_nat;
static int g_nb_nat;

t_nat *nat_exists(char *name)
{
  t_nat *cur = g_head_nat;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

static void free_nat(char *name)
{
  t_nat *cur = nat_exists(name);
  snf_set(name, 0, 0);
  proxybox_transmit_req_nat(name, 0, "none");
  cfg_free_obj_id(cur->nat_id);
  leg_free(&(cur->leg));
  helper_free(&(cur->h));
  CHAIN_OUT(g_head_nat, cur);
  g_nb_nat -= 1;
  free(cur);
  cfg_hysteresis_send_topo_info();
}

#define PORTS_WHY "(a host port in use, or under 1024?)"

static void ports_refused(t_nat *cur)
{
  KERR_KO(&(cur->h.cli_llid), &(cur->h.cli_tid),
          "nat %s: the host could not hold the ports %.150s " PORTS_WHY,
          cur->name, cur->ports);
  free_nat(cur->name);
}

void nat_pid_resp(int llid, char *name, int pid)
{
  t_nat *cur = nat_exists(name);
  int ready = helper_pid_resp(llid, name, pid);
  if (cur && cur->ports_ko)
    ports_refused(cur);
  else if (ready)
    {
    utils_send_status_ok(&(cur->h.cli_llid), &(cur->h.cli_tid));
    cfg_hysteresis_send_topo_info();
    nat_vm_event();
    }
}

/* the ports of a new nat: its add refused, once its process hears us; it is
   not ready without them */
void nat_ports_ko(char *name)
{
  t_nat *cur = nat_exists(name);
  if (cur == NULL)
    KERR("WARNING ports answer for nat %s: no such nat", name);
  else if (cur->h.llid)
    ports_refused(cur);
  else
    cur->ports_ko = 1;
}

void nat_sigdiag_resp(int llid, char *line)
{
  char name[MAX_NAME_LEN];
  char msg[MAX_PATH_LEN];
  char ip[MAX_NAME_LEN];
  int cli_llid, cli_tid;

  if (sscanf(line,
  "nat_suidroot_ok %63s", name) == 1)
    helper_root_ok(llid);

  else if (sscanf(line,
  "nat_whatip_ok cli_llid=%d cli_tid=%d name=%63s ip=%63s",
           &cli_llid, &cli_tid, name, ip) == 4)
    {
    memset(msg, 0, MAX_PATH_LEN);
    snprintf(msg, MAX_PATH_LEN-1, "OK=%s", ip);
    if (msg_exist_channel(cli_llid))
      send_status_ok(cli_llid, cli_tid, msg);
    else
      KERR("WARNING nat %s whatip answered ok, its client left", name);
    }
  else if (sscanf(line,
  "nat_whatip_ko cli_llid=%d cli_tid=%d name=%63s",
           &cli_llid, &cli_tid, name) == 3)
    {
    if (msg_exist_channel(cli_llid))
      send_status_ko(cli_llid, cli_tid, "the nat knows no address of it");
    else
      KERR("WARNING nat %s whatip answered ko, its client left", name);
    }

  else
    KERR("ERROR nat answer unknown: %s", line);
}

t_nat *nat_get_first(int *nb_nat)
{
  *nb_nat = g_nb_nat;
  return g_head_nat;
}

void nat_topo_endp_push(void)
{
  t_nat *cur;
  for (cur = g_head_nat; cur; cur = cur->next)
    if (cur->leg.lan[0])
      cfg_topo_endp_push(cur->name, 0, cur->endp_type, cur->leg.lan);
}

void nat_add(int cli_llid, int cli_tid, char *name, char *ports)
{
  char *argv[6] = { utils_bin("nat"), cfg_get_cloonix_name(),
                    cfg_get_root_work(), name, NULL, NULL };
  t_nat *cur = (t_nat *) malloc(sizeof(t_nat));
  if (!cur)
    KOUT("ERROR add nat %s: out of memory", name);
  memset(cur, 0, sizeof(t_nat));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->nat_id = cfg_alloc_obj_id();
  cur->endp_type = endp_type_natv;
  cur->published = 1;
  if (ports)
    snprintf(cur->ports, NAT_PORTS_LEN, "%s", ports);
  leg_init(&(cur->leg), item_nat, name, 0, pthexec_lan_port(cur->nat_id, 0),
           NULL);
  CHAIN_IN(g_head_nat, cur);
  g_nb_nat += 1;
  helper_init(&(cur->h), type_hop_nat_main, "nat_suidroot", "nat", name,
              utils_get_nat_main_dir(), cli_llid, cli_tid, free_nat);
  proxybox_transmit_req_nat(name, 1, cur->ports);
  argv[4] = cur->leg.vhost;
  suid_power_spawn(argv);
  cfg_hysteresis_send_topo_info();
}

/* 1 while a request on it is in flight, -1 no nat of that name, 0 free */
int nat_busy(char *name)
{
  t_nat *cur = nat_exists(name);
  if (!cur)
    return -1;
  return (cur->h.cli_llid || cur->leg.wait);
}

void nat_left_lan(char *name)
{
  t_nat *cur = nat_exists(name);
  if (!cur->leg.wait)
    helper_stop(&(cur->h));
}

void nat_del(int cli_llid, int cli_tid, char *name)
{
  t_nat *cur = nat_exists(name);
  if (nat_busy(name))
    {
    /* no client: the del all, it asks again */
    if (cli_llid)
      del_when_free(cli_llid, cli_tid, name, "nat", nat_busy, nat_del);
    return;
    }
  cur->h.cli_llid = cli_llid;
  cur->h.cli_tid = cli_tid;
  snf_set(name, 0, 0);
  leg_leave(&(cur->leg));
  nat_left_lan(name);
}

/* the macs of a guest, for dump ip */
static void tell_macs(t_nat *cur, char *name, int nb_eth, t_eth_table *eth)
{
  char msg[MAX_PATH_LEN];
  unsigned char *m;
  int i;
  for (i = 0; i < nb_eth; i++)
    {
    m = eth[i].mac_addr;
    snprintf(msg, MAX_PATH_LEN, "nat_machine_add %s eth:%d mac:"
             "%02hhx:%02hhx:%02hhx:%02hhx:%02hhx:%02hhx", name, i,
             m[0], m[1], m[2], m[3], m[4], m[5]);
    rpct_send_sigdiag_msg(cur->h.llid, type_hop_nat_main, msg);
    }
}

void nat_vm_event(void)
{
  int nb;
  t_vm *vm;
  t_cnt *cnt;
  t_nat *cur;
  for (cur = g_head_nat; cur; cur = cur->next)
    {
    if (!cur->h.llid)
      continue;
    rpct_send_sigdiag_msg(cur->h.llid, type_hop_nat_main, "nat_machine_begin");
    for (vm = cfg_get_first_vm(&nb); vm; vm = vm->next)
      tell_macs(cur, vm->kvm.name, vm->kvm.nb_tot_eth, vm->kvm.eth_table);
    for (cnt = cnt_get_first_cnt(&nb); cnt; cnt = cnt->next)
      tell_macs(cur, cnt->cnt.name, cnt->cnt.nb_tot_eth, cnt->cnt.eth_table);
    rpct_send_sigdiag_msg(cur->h.llid, type_hop_nat_main, "nat_machine_end");
    }
}

int nat_whatip(int llid, int tid, char *nat_name, char *name)
{
  char msg[MAX_PATH_LEN];
  t_nat *cur = nat_exists(nat_name);
  if (!cur->h.llid)
    {
    KERR("ERROR %s not connected", nat_name);
    return -1;
    }
  snprintf(msg, MAX_PATH_LEN, "nat_whatip cli_llid=%d cli_tid=%d name=%s",
           llid, tid, name);
  rpct_send_sigdiag_msg(cur->h.llid, type_hop_nat_main, msg);
  return 0;
}

/* the answers of proxymous to a publish: the ports bound, a connection to
   them taken from now, or those of before kept */
void nat_publish_ok(char *name)
{
  t_nat *cur = nat_exists(name);
  if (cur == NULL)
    KERR("WARNING publish answer for nat %s: no such nat", name);
  else
    cur->published = 1;
}

void nat_publish_ko(char *name)
{
  t_nat *cur = nat_exists(name);
  if (cur == NULL)
    KERR("ERROR publish answer for nat %s: no such nat", name);
  else
    {
    snprintf(cur->pub_why, sizeof(cur->pub_why), "nat %s: the host could not "
             "hold the ports %.100s " PORTS_WHY ", the previous publish "
             "%.80s is kept", name, cur->ports, cur->prev_ports);
    memcpy(cur->ports, cur->prev_ports, NAT_PORTS_LEN);
    cur->published = -1;
    }
}

#define PUB_MAX_MS 15000

static int publish_test(void *ctx, char *err)
{
  t_nat *cur = nat_exists((char *) ctx);
  if (!cur)
    {
    snprintf(err, MAX_PATH_LEN-1, "the nat is gone");
    return -2;
    }
  if (cur->published)
    snprintf(err, MAX_PATH_LEN-1, "%s", cur->pub_why);
  else if (stall_now_ms() - cur->pub_ms > PUB_MAX_MS)
    {
    snprintf(err, MAX_PATH_LEN-1, "proxymous did not answer");
    return -1;
    }
  return cur->published;
}

int nat_publish(int llid, int tid, char *name, char *ports)
{
  t_nat *cur = nat_exists(name);
  long long now = stall_now_ms();
  char what[MAX_PATH_LEN];
  if ((!cur->published) && (now - cur->pub_ms <= PUB_MAX_MS))
    {
    KERR("ERROR %s: a publish is already in progress", name);
    return -1;
    }
  memcpy(cur->prev_ports, cur->ports, NAT_PORTS_LEN);
  snprintf(cur->ports, NAT_PORTS_LEN, "%s", ports);
  cur->published = 0;
  cur->pub_ms = now;
  proxybox_transmit_req_nat_publish(name, cur->ports);
  snprintf(what, MAX_PATH_LEN, "cnf %s publish=%s", name, ports);
  ack_pending(llid, tid, 2 * PUB_MAX_MS, what, publish_test, strdup(name));
  return 0;
}

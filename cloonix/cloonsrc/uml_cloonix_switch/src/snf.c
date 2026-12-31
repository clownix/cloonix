/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The captures: for each interface sniffed a cloonix-snf, which gives the
   frames of its port to its receivers. The type of the interface says what is
   wanted, its t_snf what is there, from the launch of the process to its end,
   seen by the control link that closes. One that ends while its interface is
   sniffed is started again. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <signal.h>
#include <errno.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "stall_detect.h"
#include "cfg_store.h"
#include "event_subscriber.h"
#include "utils_cmd_line_maker.h"
#include "uml_clownix_switch.h"
#include "pcap_relay.h"
#include "llid_trace.h"
#include "suid_power.h"
#include "nat.h"
#include "a2b.h"
#include "tap.h"
#include "phy.h"
#include "c2c.h"
#include "cnt.h"
#include "kvm.h"
#include "snf.h"

/* beats of 10 ms: while one starts or ends, then its pid asked */
#define SNF_STEP 1
#define SNF_ASK 100
#define SNF_START_MS 12000
#define SNF_END_MS 4000
#define SNF_SILENT_MS 20000
/* up so long, its ends before are forgotten; so many in a row, no more */
#define SNF_SOUND_MS 60000
#define SNF_ENDS_MAX 5
#define SNF_AGAIN_MS 300

typedef struct t_snf
{
  char name[MAX_NAME_LEN];
  int num;
  char vhost[MAX_NAME_LEN];
  char sock[MAX_PATH_LEN];
  int llid;
  /* known once it answers: its capture is served */
  int pid;
  int stopping;
  int closed;
  /* its ends in a row; the time it is launched again, 0 when it is */
  int ends;
  long long again_ms;
  /* of its launch, then of its last answer, then of its stop */
  long long at_ms;
  long long up_ms;
  int pkt_tx;
  int pkt_rx;
  int byte_tx;
  int byte_rx;
  struct t_snf *next;
} t_snf;

static t_snf *g_head_snf;
static int g_stepping;
static int g_net_ends;

/* an interface that can be captured */
typedef struct t_endp
{
  int *type;
  char *vhost;
  /* its guest is being deleted */
  int going;
} t_endp;

static int endp_find(char *name, int num, t_endp *e)
{
  t_cnt *cnt = find_cnt(name);
  t_vm *vm = cfg_get_vm(name);
  t_a2b *a2b = a2b_exists(name);
  t_tap *tap = tap_exists(name);
  t_nat *nat = nat_exists(name);
  t_c2c *c2c = c2c_exists(name);
  t_phy *phy = phy_exists_vhost(name);
  memset(e, 0, sizeof(t_endp));
  if (cnt && (num >= 0) && (num < cnt->cnt.nb_tot_eth))
    {
    e->type = &(cnt->cnt.eth_table[num].endp_type);
    e->vhost = cnt->cnt.eth_table[num].vhost_ifname;
    e->going = cnt->poweroff_done;
    }
  else if (vm && (num >= 0) && (num < vm->kvm.nb_tot_eth))
    {
    e->type = &(vm->kvm.eth_table[num].endp_type);
    e->vhost = vm->kvm.eth_table[num].vhost_ifname;
    e->going = vm->vm_poweroff_done || vm->vm_to_be_killed;
    }
  else if (a2b && a2b_side_ok(a2b, num))
    {
    e->type = &(a2b->side[num].endp_type);
    e->vhost = a2b->side[num].leg.vhost;
    }
  else if (tap && (num == 0))
    {
    e->type = &(tap->endp_type);
    e->vhost = tap->leg.vhost;
    }
  else if (nat && (num == 0))
    {
    e->type = &(nat->endp_type);
    e->vhost = nat->leg.vhost;
    }
  else if (c2c && (num == 0))
    {
    e->type = &(c2c->topo.endp_type);
    e->vhost = c2c->vhost;
    }
  else if (phy && (num == 0))
    {
    e->type = &(phy->endp_type);
    e->vhost = phy->leg.vhost;
    }
  return (e->type != NULL);
}

int snf_sniffed(int endp_type)
{
  return ((endp_type == endp_type_eths) || (endp_type == endp_type_taps) ||
          (endp_type == endp_type_nats) || (endp_type == endp_type_c2cs) ||
          (endp_type == endp_type_phyas) || (endp_type == endp_type_phyms));
}

int snf_wanted(char *name, int num)
{
  t_endp e;
  return (endp_find(name, num, &e) && snf_sniffed(*(e.type)) && (!e.going));
}

static t_snf *snf_find(char *name, int num)
{
  t_snf *cur = g_head_snf;
  while (cur && ((cur->num != num) || strcmp(cur->name, name)))
    cur = cur->next;
  return cur;
}

static t_snf *snf_of_llid(int llid)
{
  t_snf *cur = g_head_snf;
  while (cur && ((!llid) || (cur->llid != llid)))
    cur = cur->next;
  return cur;
}

int snf_state(char *name, int num)
{
  t_snf *cur = snf_find(name, num);
  if (!cur)
    return 0;
  return (cur->pid && (!cur->stopping) && (!cur->closed)) ? 2 : 1;
}

/* Sniffed for a client only once its capture is up, so that the green of an
   interface means its webshark opens; each sniffed type is followed by its
   unsniffed one. */
int snf_shown(char *name, int num, int endp_type)
{
  if (snf_sniffed(endp_type) && (snf_state(name, num) != 2))
    return endp_type + 1;
  return endp_type;
}

/* a step in its life: a KTRC, a line of trace snf */
__attribute__((format(printf, 2, 3)))
static void say(t_snf *cur, char *format, ...)
{
  char txt[MAX_PATH_LEN], who[2 * MAX_NAME_LEN];
  va_list ap;
  va_start(ap, format);
  vsnprintf(txt, sizeof(txt), format, ap);
  va_end(ap);
  KTRC("snf of %s %d on %s: %s", cur->name, cur->num, cur->vhost, txt);
  if (event_trace_wanted(trace_kind_snf))
    {
    snprintf(who, sizeof(who), "%s %d", cur->name, cur->num);
    event_trace_fmt(trace_kind_snf, who, "%s", txt);
    }
}

void snf_state_explain(char *name, int num, char *err)
{
  t_snf *cur = snf_find(name, num);
  if (!cur)
    snprintf(err, MAX_PATH_LEN-1, "snf of %s %d: none", name, num);
  else
    snprintf(err, MAX_PATH_LEN-1, "snf of %s %d on %s: %s, pid %d, %s, "
             "%d end(s) in a row", name, num, cur->vhost,
             cur->stopping ? "stopping" :
             (cur->again_ms ? "waiting to be started again" : "started"),
             cur->pid, cur->llid ? "connected" : "not connected", cur->ends);
}

/* this loop held for seconds, by a suspended or a loaded machine: not counted
   as a silence of theirs */
static void loop_held(long long now)
{
  static long long last;
  long long gap = last ? now - last - SNF_ASK * 10 : 0;
  t_snf *cur;
  last = now;
  for (cur = g_head_snf; cur && (gap > 1000); cur = cur->next)
    cur->at_ms += gap;
}

static void timer_step(void *data);

static void step_soon(void)
{
  if (!g_stepping)
    clownix_timeout_add(SNF_STEP, timer_step, NULL, NULL, NULL);
  g_stepping = 1;
}

static void launch(t_snf *cur, char *vhost)
{
  char name_num[MAX_NAME_LEN + 16];
  char *argv[6] = { utils_bin("snf"), cfg_get_cloonix_name(),
                    cfg_get_root_work(), cur->vhost, name_num, NULL };
  snprintf(name_num, sizeof(name_num), "%s_%d", cur->name, cur->num);
  memset(cur->vhost, 0, MAX_NAME_LEN);
  strncpy(cur->vhost, vhost, MAX_NAME_LEN-1);
  if (snprintf(cur->sock, MAX_PATH_LEN, "%s/c%s", utils_get_snf_pcap_dir(),
               vhost) >= MAX_PATH_LEN)
    KOUT("ERROR the path of a snf socket does not fit: %s", cur->sock);
  cur->llid = cur->pid = cur->closed = 0;
  cur->again_ms = 0;
  cur->at_ms = stall_now_ms();
  say(cur, "started");
  suid_power_spawn(argv);
  step_soon();
}

static void capture_start(char *name, int num, char *vhost)
{
  t_snf *cur = snf_find(name, num);
  /* one that stops is followed by another at its end */
  if (cur || g_net_ends)
    return;
  cur = (t_snf *) clownix_malloc(sizeof(t_snf), 9);
  memset(cur, 0, sizeof(t_snf));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->num = num;
  cur->next = g_head_snf;
  g_head_snf = cur;
  launch(cur, vhost);
}

static void record_free(t_snf *cur)
{
  t_snf **at = &g_head_snf;
  while (*at != cur)
    at = &((*at)->next);
  *at = cur->next;
  clownix_free(cur, __FUNCTION__);
  cfg_hysteresis_send_topo_info();
}

static void capture_stop(t_snf *cur)
{
  if (cur->stopping)
    return;
  pcap_relay_gone(cur->name, cur->num);
  say(cur, "stopped");
  /* no process to wait for */
  if (cur->again_ms)
    {
    record_free(cur);
    return;
    }
  cur->stopping = 1;
  cur->at_ms = stall_now_ms();
  if (cur->llid)
    rpct_send_kil_req(cur->llid, type_hop_snf);
  step_soon();
}

int snf_set(char *name, int num, int on)
{
  t_snf *cur = snf_find(name, num);
  t_endp e;
  if (!endp_find(name, num, &e))
    return -1;
  if (on != snf_sniffed(*(e.type)))
    *(e.type) += on ? -1 : 1;
  if (cur && (!on))
    capture_stop(cur);
  else if (on)
    {
    /* given up: tried again */
    if (cur && (cur->ends >= SNF_ENDS_MAX))
      record_free(cur);
    capture_start(name, num, e.vhost);
    }
  return 0;
}

/* its socket gone, a dir cleaned by hand: another snf in its place */
int snf_renew(char *name, int num)
{
  t_snf *cur = snf_find(name, num);
  if ((!cur) || (snf_state(name, num) != 2))
    return -1;
  capture_stop(cur);
  return 0;
}

/* The process ended: the next one, when its interface is sniffed. */
static void ended(t_snf *cur)
{
  char name[MAX_NAME_LEN];
  int num = cur->num, wanted = snf_wanted(cur->name, cur->num);
  t_endp e;
  strncpy(name, cur->name, MAX_NAME_LEN);
  say(cur, "ended");
  if (cur->stopping || (!wanted) || g_net_ends)
    {
    record_free(cur);
    if (wanted && endp_find(name, num, &e))
      capture_start(name, num, e.vhost);
    return;
    }
  if (cur->up_ms && (stall_now_ms() - cur->up_ms > SNF_SOUND_MS))
    cur->ends = 0;
  cur->ends += 1;
  cur->llid = cur->pid = cur->closed = 0;
  cur->up_ms = 0;
  cur->again_ms = stall_now_ms() + SNF_AGAIN_MS;
  if (cur->ends >= SNF_ENDS_MAX)
    KERR("ERROR nothing captures %s %d on %s now: its snf ended %d times in a "
         "row on its own", cur->name, cur->num, cur->vhost, cur->ends);
  else
    KERR("WARNING the snf of %s %d on %s ended on its own: another one is "
         "started", cur->name, cur->num, cur->vhost);
  cfg_hysteresis_send_topo_info();
}

static void connect_try(t_snf *cur)
{
  char label[2 * MAX_NAME_LEN];
  int llid;
  snprintf(label, sizeof(label), "snf:%s", cur->vhost);
  llid = string_client_unix(cur->sock, uml_clownix_switch_error_cb,
                            uml_clownix_switch_rx_cb, label);
  if (llid)
    {
    cur->llid = llid;
    cur->at_ms = stall_now_ms();
    llid_trace_alloc(llid);
    if (cur->stopping)
      rpct_send_kil_req(llid, type_hop_snf);
    else
      rpct_send_pid_req(llid, type_hop_snf, cur->vhost, 0);
    }
  else if (stall_now_ms() - cur->at_ms > SNF_START_MS)
    {
    KERR("ERROR the snf of %s %d on %s did not listen on %s in %d s",
         cur->name, cur->num, cur->vhost, cur->sock, SNF_START_MS / 1000);
    cur->closed = 1;
    }
}

/* it did not end when told, or says nothing: its link closes with it */
static void kill_it(t_snf *cur, char *why)
{
  KERR("WARNING the snf of %s %d on %s %s, killed", cur->name, cur->num,
       cur->vhost, why);
  cur->at_ms = stall_now_ms();
  if (!cur->pid)
    llid_trace_free(cur->llid, 0, __FUNCTION__);
  else if (kill(cur->pid, SIGKILL) && (errno == EPERM))
    suid_power_kill_pid(cur->pid);
}

/* while one of them starts or ends */
static void timer_step(void *data)
{
  t_snf *next, *cur = g_head_snf;
  long long now = stall_now_ms();
  int busy = 0;
  t_endp e;
  loop_held(now);
  g_stepping = 0;
  while (cur)
    {
    next = cur->next;
    if (cur->again_ms)
      {
      if ((cur->ends < SNF_ENDS_MAX) && (now >= cur->again_ms))
        {
        if (snf_wanted(cur->name, cur->num) &&
            endp_find(cur->name, cur->num, &e))
          launch(cur, e.vhost);
        else
          record_free(cur);
        }
      busy |= (cur->ends < SNF_ENDS_MAX);
      }
    else if (cur->closed)
      {
      ended(cur);
      busy = 1;
      }
    else
      {
      if (!cur->llid)
        connect_try(cur);
      else if (cur->stopping && (now - cur->at_ms > SNF_END_MS))
        kill_it(cur, "did not end when told");
      else if ((!cur->pid) && (now - cur->at_ms > SNF_START_MS))
        kill_it(cur, "did not answer");
      busy |= (cur->stopping || (!cur->pid));
      }
    cur = next;
    }
  if (busy)
    step_soon();
}

static void timer_ask(void *data)
{
  t_snf *cur;
  long long now = stall_now_ms();
  t_endp e;
  loop_held(now);
  for (cur = g_head_snf; cur; cur = cur->next)
    {
    if (cur->stopping || cur->closed || (!cur->pid))
      continue;
    if (now - cur->at_ms > SNF_SILENT_MS)
      kill_it(cur, "says nothing");
    else
      rpct_send_pid_req(cur->llid, type_hop_snf, cur->vhost, 0);
    if ((!endp_find(cur->name, cur->num, &e)) || (!snf_sniffed(*(e.type))))
      {
      KERR("ERROR the snf of %s %d on %s: its interface is gone or no longer "
           "sniffed and nothing stopped it, stopped now", cur->name,
           cur->num, cur->vhost);
      capture_stop(cur);
      }
    }
  clownix_timeout_every(SNF_ASK, timer_ask, NULL);
}

void snf_pid_resp(int llid, char *vhost, int pid)
{
  t_snf *cur = snf_of_llid(llid);
  if (!cur)
    {
    KERR("ERROR pid %d answers for a snf on %s: no such snf", pid, vhost);
    return;
    }
  if (!cur->stopping)
    cur->at_ms = stall_now_ms();
  if (cur->pid)
    return;
  cur->pid = pid;
  cur->up_ms = stall_now_ms();
  say(cur, "up, pid %d", pid);
  cfg_hysteresis_send_topo_info();
}

void snf_llid_closed(int llid, int from_clone)
{
  t_snf *cur = from_clone ? NULL : snf_of_llid(llid);
  if (!cur)
    return;
  cur->llid = 0;
  cur->closed = 1;
  step_soon();
}

int snf_diag_llid(int llid)
{
  return (snf_of_llid(llid) != NULL);
}

void snf_poldiag_resp(int llid, int tid, char *line)
{
  t_snf *cur = snf_of_llid(llid);
  int ptx, btx, prx, brx;
  if (sscanf(line, "endp_eventfull_tx_rx %*s %d %d %d %d", &ptx, &btx, &prx,
             &brx) != 4)
    KERR("ERROR the traffic said by the snf of %s %d not read: %s",
         cur->name, cur->num, line);
  else
    {
    cur->pkt_tx += ptx;
    cur->pkt_rx += prx;
    cur->byte_tx += btx;
    cur->byte_rx += brx;
    }
}

int snf_get_qty(void)
{
  t_snf *cur;
  int nb = 0;
  for (cur = g_head_snf; cur; cur = cur->next)
    nb += 1;
  return nb;
}

int snf_collect_snf(t_eventfull_endp *eventfull)
{
  t_snf *cur;
  int nb = 0;
  for (cur = g_head_snf; cur; cur = cur->next)
    {
    strncpy(eventfull[nb].name, cur->name, MAX_NAME_LEN-1);
    eventfull[nb].type = endp_type_eths;
    eventfull[nb].num = cur->num;
    eventfull[nb].ms = (int) cloonix_get_msec();
    eventfull[nb].ptx = cur->pkt_tx;
    eventfull[nb].prx = cur->pkt_rx;
    eventfull[nb].btx = cur->byte_tx;
    eventfull[nb].brx = cur->byte_rx;
    cur->pkt_tx = cur->pkt_rx = cur->byte_tx = cur->byte_rx = 0;
    nb += 1;
    }
  return nb;
}

int snf_get_all_pid(t_pid_lst *lst)
{
  t_snf *cur;
  int nb = 0;
  for (cur = g_head_snf; cur; cur = cur->next)
    if (cur->pid)
      {
      snprintf(lst[nb].name, MAX_NAME_LEN, "snf_%s_%d", cur->name, cur->num);
      lst[nb++].pid = cur->pid;
      }
  return nb;
}

/* the port of an eth of a guest is there: its capture, when it is sniffed */
void snf_eth_born(char *name, int num)
{
  t_endp e;
  if (snf_wanted(name, num) && endp_find(name, num, &e))
    capture_start(name, num, e.vhost);
}

void snf_stop_all(void)
{
  t_snf *next, *cur = g_head_snf;
  g_net_ends = 1;
  while (cur)
    {
    next = cur->next;
    capture_stop(cur);
    cur = next;
    }
}

void snf_init(void)
{
  clownix_timeout_every(SNF_ASK, timer_ask, NULL);
}

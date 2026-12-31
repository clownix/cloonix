/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <signal.h>

#include "io_clownix.h"
#include "stall_detect.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "event_subscriber.h"
#include "utils_cmd_line_maker.h"
#include "uml_clownix_switch.h"
#include "hop_event.h"
#include "c2c.h"
#include "ack_pending.h"
#include "suid_power.h"
#include "llid_trace.h"
#include "msg.h"
#include "c2c_peer.h"
#include "snf.h"
#include "proxybox.h"
#include "c2c_chainlan.h"
#include "pthexec.h"

/* a line for trace c2c, nothing when nobody subscribes */
#define C2C_TRC(name, fmt, a...) \
  event_trace_fmt(trace_kind_c2c, name, fmt, ## a)
/* a silence worth a line: two pings missed, a beat (1.5 s) counted
   in excess at most */
#define C2C_TRC_SILENCE_MS 4500

#define SUIDROOT "c2c_suidroot"

static t_c2c *g_head_c2c;
static int g_nb_c2c;

/* cs: while one is made, waits for its peer, runs */
#define BEAT_FAST 2
#define BEAT_WAIT 50
#define BEAT_SLOW 150
/* for its process to end, its link then closes */
#define KIL_BEATS_MAX 50
static void timer_heartbeat(void *data);
static long long g_beat_abs;
static int g_beat_ref;
/* of the armed beat, 0 while one plays; what was asked meanwhile */
static int g_beat_len;
static int g_beat_asked = BEAT_SLOW;

static void beat_arm(int len)
{
  g_beat_len = (g_beat_asked < len) ? g_beat_asked : len;
  g_beat_asked = BEAT_SLOW;
  clownix_timeout_add(g_beat_len, timer_heartbeat, NULL, &g_beat_abs,
                      &g_beat_ref);
}

/* a c2c waits on the beat: the one armed brought forward */
static void beat_fast(void)
{
  g_beat_asked = BEAT_FAST;
  if (g_beat_len > BEAT_FAST)
    {
    clownix_timeout_del(g_beat_abs, g_beat_ref, __FILE__, __LINE__);
    beat_arm(BEAT_FAST);
    }
}

/* Restart tally per c2c: a pair that cannot agree is stopped. */
#define C2C_PEER_SILENCE_MS 20000
#define NB_RESTART_TALLY 32
#define MAX_RESTART_IN_A_ROW 5
/* "IN A ROW" now means in a row, and not ever. */
#define RESTART_TALLY_WINDOW_MS 60000
static char g_restart_name[NB_RESTART_TALLY][MAX_NAME_LEN];
static int  g_restart_count[NB_RESTART_TALLY];
static long long g_restart_last_ms[NB_RESTART_TALLY];
static int  g_restart_idx;

static int *restart_tally(char *name)
{
  int i;
  long long now = stall_now_ms();
  for (i = 0; i < NB_RESTART_TALLY; i++)
    if (!strcmp(g_restart_name[i], name))
      {
      if ((g_restart_last_ms[i]) &&
          (now - g_restart_last_ms[i] > RESTART_TALLY_WINDOW_MS))
        {
        if (g_restart_count[i])
          KERR("WARNING %s restarted last over %d s ago, so the %d before "
               "that were not in a row: counting again from zero",
               name, RESTART_TALLY_WINDOW_MS / 1000, g_restart_count[i]);
        g_restart_count[i] = 0;
        }
      g_restart_last_ms[i] = now;
      return &(g_restart_count[i]);
      }
  memset(g_restart_name[g_restart_idx], 0, MAX_NAME_LEN);
  strncpy(g_restart_name[g_restart_idx], name, MAX_NAME_LEN-1);
  g_restart_count[g_restart_idx] = 0;
  g_restart_last_ms[g_restart_idx] = now;
  i = g_restart_idx;
  g_restart_idx = (g_restart_idx + 1) % NB_RESTART_TALLY;
  return &(g_restart_count[i]);
}

static void restart_tally_clear(char *name)
{
  int i;
  for (i = 0; i < NB_RESTART_TALLY; i++)
    if (!strcmp(g_restart_name[i], name))
      g_restart_count[i] = 0;
}

static char *state_text(int state)
{
  switch (state)
    {
    case state_idle: return "idle";
    case state_master_c2c_start_done: return "master_c2c_start_done";
    case state_master_up_initialised: return "master_up_initialised";
    case state_master_try_connect_to_peer:
      return "master_try_connect_to_peer";
    case state_master_connection_peered: return "master_connection_peered";
    case state_master_udp_peer_conf_sent: return "master_udp_peer_conf_sent";
    case state_master_udp_peer_conf_received:
      return "master_udp_peer_conf_received";
    case state_udp_connection_tx_configured:
      return "udp_connection_tx_configured";
    case state_master_up_process_running: return "master_up_process_running";
    case state_slave_up_initialised: return "slave_up_initialised";
    case state_slave_connection_peered: return "slave_connection_peered";
    case state_slave_udp_peer_conf_sent: return "slave_udp_peer_conf_sent";
    case state_slave_udp_peer_conf_received:
      return "slave_udp_peer_conf_received";
    case state_slave_up_process_running: return "slave_up_process_running";
    default: KOUT("ERROR c2c state %d unknown", state);
    }
  return "";
}

void c2c_state_progress_up(t_c2c *cur, int state)
{
  long long now = stall_now_ms();
  if (state != cur->state_up)
    {
    C2C_TRC(cur->name, "%s -> %s after %lld ms", state_text(cur->state_up),
            state_text(state), now - cur->state_ms);
    cur->state_ms = now;
    }
  cur->state_up = state;
}

t_c2c *c2c_exists(char *name)
{
  t_c2c *cur = g_head_c2c;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

static void free_c2c(t_c2c *cur)
{
  int restart = 0;
  int sniffed = (cur->topo.endp_type == endp_type_c2cs);
  char took[MAX_NAME_LEN];
  memset(took, 0, MAX_NAME_LEN);
  snf_set(cur->name, 0, 0);
  if (cur->destroy_ms)
    snprintf(took, MAX_NAME_LEN-1, ", %lld ms after its destroy",
             stall_now_ms() - cur->destroy_ms);
  cfg_free_obj_id(cur->c2c_id);
  if (cur->drv_llid)
    {
    llid_trace_free(cur->drv_llid, 0, __FUNCTION__);
    cur->drv_llid = 0;
    }
  CHAIN_OUT(g_head_c2c, cur);
  g_nb_c2c -= 1;
  /* Tell proxymous, restart or not: it has no other way of knowing, its peer
     entry is never released, and its link to the peer blocks the connection
     of a restarted master. */
  proxybox_transmit_c2c_del(cur->name);
  c2c_chainlan_partial_del(cur);
  if ((cur->must_restart) && (!cur->recv_delete_req_from_client))
    {
    int *tally = restart_tally(cur->name);
    *tally += 1;
    if (*tally > MAX_RESTART_IN_A_ROW)
      KERR("ERROR %s restarted %d times without settling, deleted: %s ends "
           "its link each time. cloonix_passwd of %s in the cloonix.cfg here "
           "is not its password, it serves %d c2c already, or both sides ran "
           "'add c2c', one does", cur->name, *tally, cur->topo.dist_cloon,
           cur->topo.dist_cloon, MAX_C2C);
    else
      restart = 1;
    }
  if (restart)
    {
    /* Only name, dist_cloon and dist_passwd are strings; the addresses and
       ports are integers and copy by value. */
    char r_name[MAX_NAME_LEN];
    char r_dist_cloon[MAX_NAME_LEN];
    char r_dist_passwd[MSG_DIGEST_LEN];
    uint32_t r_loc_udp_ip  = cur->topo.loc_udp_ip;
    uint32_t r_dist_tcp_ip = cur->topo.dist_tcp_ip;
    uint32_t r_dist_udp_ip = cur->topo.dist_udp_ip;
    uint16_t r_dist_tcp_port = cur->topo.dist_tcp_port;
    uint16_t r_udp_low = cur->c2c_udp_port_low;

    memset(r_name, 0, MAX_NAME_LEN);
    memset(r_dist_cloon, 0, MAX_NAME_LEN);
    memset(r_dist_passwd, 0, MSG_DIGEST_LEN);
    strncpy(r_name, cur->name, MAX_NAME_LEN-1);
    strncpy(r_dist_cloon, cur->topo.dist_cloon, MAX_NAME_LEN-1);
    strncpy(r_dist_passwd, cur->dist_passwd, MSG_DIGEST_LEN-1);
    free(cur);

    KERR("WARNING RESTARTING %s (nobody asked for it to be deleted, so "
         "the master goes back to waiting for its peer)", r_name);
    C2C_TRC(r_name, "freed, restarted as master%s", took);
    c2c_add(0, 0, r_name, r_loc_udp_ip, r_dist_cloon,
                r_dist_tcp_ip, r_dist_tcp_port,
                r_dist_passwd, r_dist_udp_ip, r_udp_low);
    if (!c2c_exists(r_name))
      KERR("ERROR %s: the restart did not produce a new entry", r_name);
    else if (sniffed)
      snf_set(r_name, 0, 1);
    cfg_hysteresis_send_topo_info();
    return;
    }
  /* A slave whose master was not deleted keeps its shadow lan: the master
     that comes back makes it again, and it goes back on its lan. */
  if ((cur->topo.local_is_master == 1) || (cur->recv_delete_req_from_client))
    {
    c2c_chainlan_del(cur);
    shadown_lan_del_name(cur->name);
    }
  C2C_TRC(cur->name, "freed%s%s", cur->recv_delete_req_from_client ?
          ", as asked" : "", took);
  free(cur);
  cfg_hysteresis_send_topo_info();
}

static void process_gone(t_c2c *cur);

/* a line to its process, which may be gone */
__attribute__((format(printf, 2, 3)))
static void tell(t_c2c *cur, char *format, ...)
{
  char msg[MAX_PATH_LEN];
  va_list ap;
  va_start(ap, format);
  vsnprintf(msg, sizeof(msg), format, ap);
  va_end(ap);
  if (msg_exist_channel(cur->drv_llid))
    rpct_send_sigdiag_msg(cur->drv_llid, type_hop_c2c, msg);
  else
    process_gone(cur);
}

static void tell_probe(t_c2c *cur, int probe_idx)
{
  char ip[MAX_NAME_LEN];
  int_to_ip_string(cur->topo.dist_udp_ip, ip);
  tell(cur, "c2c_send_probe_udp %s ip %s port %hu probe_idx %d", cur->name,
       ip, cur->topo.dist_udp_port, probe_idx);
}

/* how far this side is, to its peer */
static void ping_peer(t_c2c *cur)
{
  wrap_send_c2c_peer_ping(cur, cur->topo.udp_connection_peered ?
                          status_peer_ping_two : cur->udp_loc_port_chosen ?
                          status_peer_ping_one : status_peer_ping_zero);
}

static void init_get_udp_port(t_c2c *cur)
{
  if ((cur->get_udp_port_done == 0) &&
      (cur->topo.tcp_connection_peered == 1) &&
      (msg_exist_channel(cur->drv_llid)))
    {
    cur->get_udp_port_done = 1;
    proxybox_transmit_req_udp(cur->name, cur->c2c_udp_port_low);
    }
}

static t_c2c *alloc_c2c_base(char *name, char *dist_name)
{
  char *root = cfg_get_root_work();
  int id = cfg_alloc_obj_id();
  t_c2c *cur = (t_c2c *) malloc(sizeof(t_c2c));
  if (!cur)
    KOUT("ERROR c2c %s: out of memory", name);
  if ((!name) || (!strlen(name)))
    KOUT("ERROR c2c alloc with no name");
  if ((!dist_name) || (!strlen(dist_name)))
    KOUT("ERROR c2c %s alloc with no distant name", name);
  memset(cur, 0, sizeof(t_c2c));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->c2c_id = id;
  cur->topo.endp_type = endp_type_c2cv;
  if (snprintf(cur->socket, MAX_PATH_LEN, "%s/%s/c%s", root, C2C_DIR, name)
      >= MAX_PATH_LEN)
    KOUT("ERROR the c2c socket path does not fit: %s/%s/c%s",
         root, C2C_DIR, name);
  snprintf(cur->vhost, (MAX_NAME_LEN-1), "%s", pthexec_lan_port(id, 0));

  strncpy(cur->topo.name, name, MAX_NAME_LEN-1);
  strncpy(cur->topo.dist_cloon, dist_name, MAX_NAME_LEN-1);
  cur->state_ms = stall_now_ms();

  CHAIN_IN(g_head_c2c, cur);
  g_nb_c2c += 1;
  c2c_chainlan_add(cur);
  return cur;
}

static void alloc_c2c_master(char *name, char *dist_name,
                             uint32_t loc_udp_ip, uint32_t dist_ip,
                             uint16_t dist_port, char *dist_passwd,
                             uint32_t dist_udp_ip, uint16_t c2c_udp_port_low)
{
  uint32_t localhost;
  t_c2c *cur = alloc_c2c_base(name, dist_name);
  memset(cur->dist_passwd, 0, MSG_DIGEST_LEN);
  strncpy(cur->dist_passwd, dist_passwd, MSG_DIGEST_LEN-1);
  cur->topo.local_is_master = 1;
  cur->topo.dist_tcp_ip = dist_ip;
  cur->topo.dist_tcp_port = dist_port;
  cur->topo.loc_udp_ip = loc_udp_ip;
  cur->topo.dist_udp_ip = dist_udp_ip;
  cur->c2c_udp_port_low = c2c_udp_port_low;
  if (event_trace_wanted(trace_kind_c2c))
    {
    char tcp_ip[MAX_NAME_LEN];
    int_to_ip_string(dist_ip, tcp_ip);
    C2C_TRC(name, "created, master toward %s at %s:%hu", dist_name, tcp_ip,
            dist_port);
    }
  ip_string_to_int(&localhost, "127.0.0.1");
  if ((dist_ip != localhost) && (loc_udp_ip == localhost))
    {
    KERR("WARNING c2c %s: its local udp ip is 127.0.0.1 and its peer net is "
         "elsewhere, the peer will not reach it", name);
    }
}

static t_c2c *alloc_c2c_peer(int llid, int tid, char *name,
                                 char *dist_name, uint16_t c2c_udp_port_low)
{
  t_c2c *cur = alloc_c2c_base(name, dist_name);
  cur->c2c_udp_port_low = (int) c2c_udp_port_low;
  init_get_udp_port(cur);
  cur->peer_llid = llid;
  cur->ref_tid = tid;
  C2C_TRC(name, "created, slave of %s", dist_name);
  return cur;
}

/* After the del-port of its lan is answered: its tap goes after its port. */
static void c2c_kil(t_c2c *cur)
{
  cur->kil_done = 1;
  if ((cur->drv_llid) && msg_exist_channel(cur->drv_llid))
    {
    C2C_TRC(cur->name, "kil sent to its process %d", cur->pid);
    rpct_send_kil_req(cur->drv_llid, type_hop_c2c);
    }
  else
    {
    int llid = helper_connect(cur->socket, type_hop_c2c, cur->name, SUIDROOT);
    if (llid)
      {
      cur->drv_llid = llid;
      KTRC("%s: destroyed before its process reported in, connected "
           "to it now to stop it", cur->name);
      C2C_TRC(cur->name, "kil sent to its process on a new connection");
      rpct_send_kil_req(llid, type_hop_c2c);
      }
    else if (cur->closed_llid_received ||
             (cur->pid && kill(cur->pid, 0) && (errno == ESRCH)))
      {
      KTRC("%s: destroyed, its process %d already gone",
           cur->name, cur->pid);
      C2C_TRC(cur->name, "its process %d already gone", cur->pid);
      }
    else
      KERR("WARNING %s: destroyed before its process reported in and "
           "its socket is not there yet, so there is nothing to stop it "
           "with. It will stop itself on its own watchdog in about 15 "
           "seconds", cur->name);
    }
}

void carefull_destroy_c2c(t_c2c *cur)
{
  KTRC("%s destroy: drv_llid=%d (channel %s) pid=%d state_up=%d -- %s",
       cur->name, cur->drv_llid,
       (cur->drv_llid && msg_exist_channel(cur->drv_llid)) ? "open"
                                                          : "gone",
       cur->pid, cur->state_up,
       (cur->drv_llid && msg_exist_channel(cur->drv_llid)) ?
       "a kil can be sent" :
       "NOTHING can be sent, the process must stop itself");
  if (cur->destroy_c2c_done)
    KTRC("%s: destroy asked again while one is already under way",
         cur->name);
  else
    {
    cur->destroy_c2c_done = 1;
    cur->destroy_ms = stall_now_ms();
    beat_fast();
    C2C_TRC(cur->name, "destroy in %s, %s", state_text(cur->state_up),
            cur->recv_delete_req_from_client ? "asked" :
            "on a fault, the KERR before it says which");
    wrap_send_c2c_peer_ping(cur, cur->recv_delete_req_from_client ?
                            status_peer_ping_deleted : status_peer_ping_error);
    c2c_chainlan_partial_del(cur);
    }
  if ((!cur->recv_delete_req_from_client) &&
      (cur->topo.local_is_master == 1))
    cur->must_restart = 1;
}

/* its process gone, whichever path sees it first: one KERR, the destroy */
static void process_gone(t_c2c *cur)
{
  if (!cur->destroy_c2c_done)
    {
    KERR("WARNING c2c %s: its channel closed, destroying this side",
         cur->name);
    carefull_destroy_c2c(cur);
    }
}

static void c2c_start(char *name, char *vhost, char *type)
{
  char *argv[7] = { utils_bin("c2c"), cfg_get_cloonix_name(),
                    cfg_get_root_work(), name, vhost, type, NULL };
  suid_power_spawn(argv);
}

#define C2C_BIRTH_MS 10000
#define C2C_STUCK_WARN_MS 5000
#define C2C_STUCK_MS 7500
#define C2C_SAY_MS 500

/* a step is a state, its links and its ports: 1 when the peer or the process
   is to be spoken to, at once in a new step, then each C2C_SAY_MS */
static int step_beat(t_c2c *cur, long long now, int elapsed)
{
  int step = (cur->state_up << 8) | ((cur->drv_llid != 0) << 7) |
             ((cur->suid_root_done != 0) << 6) |
             ((cur->pair_llid != 0) << 5) | ((cur->peer_llid != 0) << 4) |
             ((cur->topo.tcp_connection_peered != 0) << 3) |
             ((cur->topo.udp_connection_peered != 0) << 2) |
             ((cur->udp_loc_port_chosen != 0) << 1) |
             (cur->peer_conf_done != 0);
  /* a loop held for seconds is not a c2c that does not move */
  cur->step_ms += (elapsed > C2C_SAY_MS) ? C2C_SAY_MS : elapsed;
  if (step != cur->step)
    cur->step_ms = 0;
  cur->step = step;
  if ((step == cur->step_said) && (now - cur->said_ms < C2C_SAY_MS))
    return 0;
  cur->step_said = step;
  cur->said_ms = now;
  return 1;
}

/* Its process launched, then connected, then root; 1: freed or destroyed */
static int birth_step(t_c2c *cur, int say)
{
  char *what = cur->drv_llid ? "did not become root" : "never answered";
  if (cur->step_ms >= C2C_BIRTH_MS)
    {
    KERR("ERROR c2c %s: its process on %s %s in %d s, freed", cur->name,
         cur->socket, what, C2C_BIRTH_MS / 1000);
    free_c2c(cur);
    return 1;
    }
  if (!cur->drv_llid)
    {
    cur->drv_llid = helper_connect(cur->socket, type_hop_c2c, cur->name,
                                   SUIDROOT);
    if (cur->drv_llid)
      init_get_udp_port(cur);
    }
  else if (!msg_exist_channel(cur->drv_llid))
    {
    process_gone(cur);
    return 1;
    }
  else if (say)
    rpct_send_sigdiag_msg(cur->drv_llid, type_hop_c2c, SUIDROOT);
  return 0;
}

/* A state that lasts in its making: said, then its side destroyed. A master
   waits for its peer for ever, restarted or not. */
static void stuck_look(t_c2c *cur, int elapsed)
{
  static unsigned long nb_connect;
  if (cur->state_up == state_master_try_connect_to_peer)
    {
    if (cur->step_ms >= C2C_STUCK_MS)
      {
      cur->step_ms = 0;
      nb_connect += 1;
      if ((nb_connect % 50) == 1)
        KERR("WARNING c2c %s: its peer net does not answer, the master "
             "keeps trying (%lu tries of all c2c so far, one in 50 "
             "said)", cur->name, nb_connect);
      }
    }
  else if (cur->step_ms >= C2C_STUCK_MS)
    {
    KERR("ERROR %s: in state_%s for %d ms, destroyed", cur->name,
         state_text(cur->state_up), cur->step_ms);
    carefull_destroy_c2c(cur);
    }
  else if ((cur->step_ms >= C2C_STUCK_WARN_MS) &&
           (cur->step_ms - elapsed < C2C_STUCK_WARN_MS))
    KERR("WARNING %s is stuck in state_%s, %d ms without moving; it will be "
         "destroyed at %d", cur->name, state_text(cur->state_up), cur->step_ms,
         C2C_STUCK_MS);
}

/* its shadow lan to cloonix-lan: on a beat, a plug, an unplug, the running state */
static void cable_step(t_c2c *cur)
{
  char lan[MAX_NAME_LEN];
  if (c2c_chainlan_action_heartbeat(cur, lan))
    {
    if (strlen(lan))
      {
      C2C_TRC(cur->name, "on lan %s", lan);
      strncpy(cur->topo.attlan, lan, MAX_NAME_LEN-1);
      }
    else
      {
      C2C_TRC(cur->name, "off lan %s", cur->topo.attlan);
      memset(cur->topo.attlan, 0, MAX_NAME_LEN);
      }
    cfg_hysteresis_send_topo_info();
    }
}

int c2c_running(t_c2c *cur)
{
  return ((cur->state_up == state_master_up_process_running) ||
          (cur->state_up == state_slave_up_process_running));
}

void c2c_cable_now(char *name)
{
  t_c2c *cur = c2c_exists(name);
  if ((cur) && (!cur->destroy_c2c_done))
    {
    cable_step(cur);
    if (c2c_chainlan_pending(cur))
      beat_fast();
    }
}

static void timer_heartbeat(void *data)
{
  char *name;
  long long now;
  int elapsed, say, beat = BEAT_SLOW;
  t_c2c *next, *cur = g_head_c2c;

  g_beat_len = 0;
  while(cur)
    {
    next = cur->next;
    name = cur->name;

    if (cur->closed_count > 0)
      { 
      cur->closed_count -= 1;
      if (cur->closed_count == 0)
        process_gone(cur);
      }

    /* No verdict on the peer while proxymous itself is silent (wall clock,
       the ctrl_link limit), nor on a side being destroyed, silent by design */
    now = stall_now_ms();
    elapsed = (cur->watch_ms) ? (int) (now - cur->watch_ms) : 0;
    cur->watch_ms = now;
    if ((proxybox_silence_ms() >= 2000) || (cur->destroy_c2c_done))
      elapsed = 0;
    if ((cur->topo.udp_connection_peered == 1) &&
        (cur->topo.local_is_master == 1))
      {
      if ((cur->probe_silence_ms < C2C_TRC_SILENCE_MS) &&
          (cur->probe_silence_ms + elapsed >= C2C_TRC_SILENCE_MS))
        C2C_TRC(cur->name, "no udp probe answered for %d ms",
                cur->probe_silence_ms + elapsed);
      cur->probe_silence_ms += elapsed;
      if (cur->probe_silence_ms > C2C_PEER_SILENCE_MS)
        {
        KERR("ERROR %s: the peer answered no probe on the udp tunnel "
             "for %d ms, destroying this side",
             cur->name, cur->probe_silence_ms);
        carefull_destroy_c2c(cur);
        cur->probe_silence_ms = 0;
        cur->peer_silence_ms = 0;
        elapsed = 0;
        }
      }
    /* One verdict per turn: a peer wholly gone reaches both limits at once. */
    if ((cur->state_up == state_master_up_process_running) ||
        (cur->state_up == state_slave_up_process_running))
      {
      if ((cur->peer_silence_ms < C2C_TRC_SILENCE_MS) &&
          (cur->peer_silence_ms + elapsed >= C2C_TRC_SILENCE_MS))
        C2C_TRC(cur->name, "no ping of the peer for %d ms",
                cur->peer_silence_ms + elapsed);
      cur->peer_silence_ms += elapsed;
      if (cur->peer_silence_ms > C2C_PEER_SILENCE_MS)
        {
        KERR("ERROR %s: the peer stopped answering while up, %d ms, "
             "destroying this side", cur->name, cur->peer_silence_ms);
        carefull_destroy_c2c(cur);
        cur->probe_silence_ms = 0;
        cur->peer_silence_ms = 0;
        }
      }

    say = step_beat(cur, now, elapsed);
    if (cur->destroy_c2c_done)
      {
      beat = BEAT_FAST;
      /* the del-port of its lan answered (lanreq timeout bound), its kil,
         its free on the next beat */
      if (msg_lanreq_exists_name(cur->name))
        KTRC("%s: its delete waits for its port to leave its lan", name);
      else if (!cur->kil_done)
        c2c_kil(cur);
      else if ((!cur->drv_llid) || (++cur->kil_beats > KIL_BEATS_MAX))
        free_c2c(cur);
      cur = next;
      continue;
      }
    if ((cur->state_up == state_master_c2c_start_done) ||
        (cur->state_up == state_slave_up_initialised))
      {
      if (cur->state_up == state_master_c2c_start_done)
        {
        c2c_state_progress_up(cur, state_master_up_initialised);
        }
      else
        {
        cur->topo.tcp_connection_peered = 1;
        c2c_state_progress_up(cur, state_slave_connection_peered);
        wrap_send_c2c_peer_create(cur, 1);
        }
      cfg_hysteresis_send_topo_info();
      }
    else if ((!cur->closed_llid_received) &&
             ((!cur->drv_llid) || (!cur->suid_root_done)))
      {
      beat = BEAT_FAST;
      if (birth_step(cur, say))
        {
        cur = next;
        continue;
        }
      }
    else if (cur->closed_llid_received)
      {
      /* its process is gone: closed_count above destroys this side */
      cur = next;
      continue;
      }
    else if (!msg_exist_channel(cur->drv_llid))
      {
      process_gone(cur);
      cur = next;
      continue;
      }
    else if (say)
      {
      /* Every pass: the watchdog of the helper allows 20 s of silence. */
      rpct_send_pid_req(cur->drv_llid, type_hop_c2c, cur->name, 0);
      if (cur->topo.local_is_master == 1)
        {
        if ((cur->peer_llid == 0) && (cur->pair_llid == 0))
          {
          wrap_try_connect_to_peer(cur);
          /* given its time before the next */
          step_beat(cur, now, 0);
          }
        else if (cur->topo.tcp_connection_peered == 0)
          wrap_send_c2c_peer_create(cur, 0);
        }
      ping_peer(cur);
      if ((cur->udp_loc_port_chosen == 1) &&
          (cur->peer_conf_done == 0))
        {
        if (!wrap_send_c2c_peer_conf(cur, 0))
          cur->peer_conf_done = 1;
        }
      }

    cable_step(cur);
    /* a lan not in cloonix-lan yet: fast beats until it is */
    if (c2c_chainlan_pending(cur))
      beat = BEAT_FAST;

    if (!c2c_running(cur))
      {
      if (cur->state_up != state_master_try_connect_to_peer)
        beat = BEAT_FAST;
      else if (beat > BEAT_WAIT)
        beat = BEAT_WAIT;
      stuck_look(cur, elapsed);
      }

    cur = next;
    }
  beat_arm(beat);
}

static void probe_received(t_c2c *cur, int probe_idx)
{
  if (cur->probe_silence_ms >= C2C_TRC_SILENCE_MS)
    KERR("WARNING c2c %s: its peer answered no udp probe for %d ms, it "
         "answers again", cur->name, cur->probe_silence_ms);
  cur->probe_silence_ms = 0;
  if (cur->topo.local_is_master == 0)
    tell_probe(cur, probe_idx);
  else
    tell(cur, "c2c_enter_traffic_udp %s probe_idx %d", cur->name, probe_idx);
}

void c2c_peer_add(int llid, int tid, char *name, char *dist,
                      char *loc, uint16_t c2c_udp_port_low)
{
  char *locnet = cfg_get_cloonix_name();
  t_c2c *cur = c2c_exists(name);
  if (cur)
    {
    KERR("WARNING c2c %s: a peer create of %s came while it exists here, "
         "the stale one destroyed for the retry", name, dist);
    carefull_destroy_c2c(cur);
    }
  else if (strcmp(loc, locnet))
    KERR("ERROR c2c %s: a peer create of %s for the net %s, not this one, "
         "refused", name, dist, loc);
  else
    {
    cur = alloc_c2c_peer(llid, tid, name, dist, c2c_udp_port_low);
    c2c_start(name, cur->vhost, "slave");
    c2c_state_progress_up(cur, state_slave_up_initialised);
    beat_fast();
    }
}

void c2c_peer_add_ack(int llid, int tid, char *name,
                          char *dist, char *loc, int ack)
{
  char *locnet = cfg_get_cloonix_name();
  t_c2c *cur = c2c_exists(name);
  if (!cur)
    KERR("WARNING c2c %s: an ack of %s for a c2c gone here, ignored",
         name, dist);
  else if (strcmp(loc, locnet))
    KERR("ERROR c2c %s: an ack of %s for the net %s, not this one, ignored",
         name, dist, loc);
  else if (cur->topo.local_is_master == 0)
    KERR("ERROR c2c %s: an ack of %s on the slave side, ignored", name, dist);
  else if (tid != cur->ref_tid)
    KERR("ERROR c2c %s: an ack of %s with tid %d, %d agreed, ignored",
         name, dist, tid, cur->ref_tid);
  else
    {
    cur->topo.tcp_connection_peered = 1;
    c2c_state_progress_up(cur, state_master_connection_peered);
    init_get_udp_port(cur);
    cfg_hysteresis_send_topo_info();
    }
}

void c2c_transmit_get_free_udp_port(char *name, uint16_t udp_port)
{
  t_c2c *cur = c2c_exists(name);
  if (!cur)
    KERR("WARNING c2c %s: udp port %hu from proxymous for a c2c gone here, "
         "ignored", name, udp_port);
  else if (!msg_exist_channel(cur->drv_llid))
    KERR("ERROR c2c %s: udp port %hu not passed on, no channel to its "
         "c2c process", cur->name, udp_port);
  else
    tell(cur, "c2c_get_free_udp_port %s proxybox %hu", name, udp_port);
}

void c2c_pid_resp(int llid, char *name, int pid)
{
  t_c2c *cur = c2c_exists(name);
  if (!cur)
    KTRC(": pid %d answered for c2c %s, which is gone", pid,
         name);
  else
    {
    if ((cur->pid == 0) && (cur->suid_root_done == 1))
      {
      cur->pid = pid;
      }
    else if (cur->pid && (cur->pid != pid))
      KERR("ERROR %s: it answers with pid %d and %d was recorded",
           name, pid, cur->pid);
    }
}

int c2c_diag_llid(int llid)
{
  t_c2c *cur = g_head_c2c;
  while (cur && (cur->drv_llid != llid))
    cur = cur->next;
  return (cur != NULL);
}

void c2c_proxy_dist_udp_ip_port_OK(char *name,
                                       uint32_t ip, uint16_t udp_port)
{
  t_c2c *cur = c2c_exists(name);
  if (!cur)
    KERR("WARNING c2c %s: proxymous set its udp peer after it was deleted "
         "here, ignored", name);
  else
    {
    cur->udp_connection_tx_configured = 1;
    c2c_state_progress_up(cur, state_udp_connection_tx_configured);
    }
}

void c2c_sigdiag_resp(int llid, int tid, char *line)
{
  char what[MAX_NAME_LEN], name[MAX_NAME_LEN];
  uint16_t port;
  int nb = sscanf(line, "%63s %63s", what, name), idx;
  t_c2c *cur = (nb == 2) ? c2c_exists(name) : NULL;
  if ((nb == 2) && (!cur))
    KERR("WARNING c2c %s: its process answered after it was deleted here, "
         "ignored: %s", name, line);
  else if (cur && (!strcmp(what, "c2c_suidroot_ok")))
    {
    cur->suid_root_done = 1;
    rpct_send_pid_req(llid, type_hop_c2c, name, 0);
    beat_fast();
    }
  else if (cur && (!strcmp(what, "c2c_get_free_udp_port_ko")))
    KERR("ERROR %s: the peer refused the udp port", name);
  else if (cur && (sscanf(line, "c2c_get_free_udp_port_ok %*s udp_port=%hu",
                          &port) == 1))
    {
    cur->topo.loc_udp_port = port;
    cur->udp_loc_port_chosen = 1;
    C2C_TRC(name, "local udp port %hu", port);
    }
  else if (cur && (sscanf(line, "c2c_receive_probe_udp %*s %d", &idx) == 1))
    probe_received(cur, idx);
  else if (cur && (!strcmp(what, "c2c_enter_traffic_udp_ack")))
    {
    if (!cur->topo.udp_connection_peered)
      C2C_TRC(name, "udp traffic entered");
    cur->topo.udp_connection_peered = 1;
    }
  else
    KERR("ERROR an unknown message from a c2c process, dropped: %s", line);
}

/* its process gone: process_gone on the second beat, if no other path saw
   it first */
void c2c_llid_closed(int llid, int from_clone)
{
  t_c2c *cur = g_head_c2c;
  if (!from_clone)
    {
    while(cur)
      {
      if ((cur->drv_llid == llid) && (!cur->closed_llid_received))
        {
        cur->closed_llid_received = 1;
        cur->drv_llid = 0;
        cur->closed_count = 2;
        }
      cur = cur->next;
      }
    }
}

void c2c_attlan_clear(char *name)
{
  t_c2c *cur = c2c_exists(name);
  if (cur)
    memset(cur->topo.attlan, 0, MAX_NAME_LEN);
}

/* no c2c of that name, or one being destroyed */
int c2c_is_going(char *name)
{
  t_c2c *cur = c2c_exists(name);
  return ((!cur) || (cur->destroy_c2c_done));
}

t_c2c *c2c_get_first(int *nb_c2c)
{
  t_c2c *result = g_head_c2c;
  *nb_c2c = g_nb_c2c;
  return result;
}

void c2c_topo_endp_push(void)
{
  t_c2c *cur = g_head_c2c;
  while(cur)
    {
    if (strlen(cur->topo.attlan))
      cfg_topo_endp_push(cur->name, 0, cur->topo.endp_type, cur->topo.attlan);
    cur = cur->next;
    }
}

void c2c_add(int llid, int tid, char *name, uint32_t loc_udp_ip,
                 char *dist_name, uint32_t dist_ip, uint16_t dist_port,
                 char *dist_passwd, uint32_t dist_udp_ip,
                 uint16_t c2c_udp_port_low)
{
  char *locnet = cfg_get_cloonix_name();
  t_c2c *cur = c2c_exists(name);
  char *ctx;
  if (cur)
    {
    KERR("ERROR c2c %s refused: it exists already", name);
    if (llid)
      send_status_ko(llid, tid, "Exists already");
    }
  else if (!strcmp(locnet, dist_name))
    {
    KERR("ERROR c2c %s refused: its peer net is this net", name);
    if (llid)
      send_status_ko(llid, tid, "Cannot c2c to our own name");
    }
  else
    {
    /* the restarts of one of before are not its own */
    if (llid)
      restart_tally_clear(name);
    alloc_c2c_master(name, dist_name, loc_udp_ip, dist_ip, dist_port,
                     dist_passwd, dist_udp_ip, c2c_udp_port_low);
    cur = c2c_exists(name);
    if (!cur)
      KOUT("ERROR c2c %s not found just after its alloc", name);
    if (llid)
      {
      ctx = (char *) malloc(MAX_NAME_LEN);
      memset(ctx, 0, MAX_NAME_LEN);
      strncpy(ctx, name, MAX_NAME_LEN-1);
      ack_pending(llid, tid, 15000, "add c2c", c2c_up_test, ctx);
      }
    c2c_start(name, cur->vhost, "master");
    c2c_state_progress_up(cur, state_master_c2c_start_done);
    beat_fast();
    }
}

int c2c_up_test(void *ctx, char *err)
{
  t_c2c *cur = c2c_exists((char *) ctx);
  if (!cur)
    {
    snprintf(err, MAX_PATH_LEN-1, "c2c %s died before it was up",
             (char *) ctx);
    return -1;
    }
  if (cur->pid)
    return 1;
  return 0;
}

static int c2c_still_there(char *name)
{
  return (c2c_exists(name) != NULL);
}

void c2c_del(int llid, int tid, char *name)
{
  t_c2c *cur = c2c_exists(name);
  if (cur)
    C2C_TRC(name, "delete asked%s", llid ? " by a client" : "");
  if (!cur)
    {
    KERR("ERROR del c2c %s refused: it does not exist", name);
    if (llid)
      send_status_ko(llid, tid, "nothing has that name");
    }
  else if (cur->destroy_c2c_done)
    {
    if (cur->recv_delete_req_from_client)
      KTRC("%s: delete asked again while its delete runs", name);
    else
      KERR("WARNING %s: delete arrived while it was already being "
           "destroyed, remembering it so that no restart follows", name);
    cur->recv_delete_req_from_client = 1;
    wrap_send_c2c_peer_ping(cur, status_peer_ping_deleted);
    ack_when_gone(&llid, &tid, "c2c", name, c2c_still_there);
    }
  else if (!cur->topo.local_is_master)
    {
    if (llid)
      {
      KERR("ERROR del c2c %s refused: it is the slave side, delete it on "
           "its master net", name);
      send_status_ko(llid, tid, "Slave, cannot be deleted"); 
      }
    else if (tid == 7777)
      {
      cur->recv_delete_req_from_client = 1;
      carefull_destroy_c2c(cur);
      }
    } 
  else
    {
    cur->recv_delete_req_from_client = 1;
    carefull_destroy_c2c(cur);
    ack_when_gone(&llid, &tid, "c2c", name, c2c_still_there);
    }
}

t_c2c *c2c_find_with_pair_llid(int llid)
{
  t_c2c *cur = g_head_c2c;
  while (cur && (cur->pair_llid != llid))
    cur = cur->next;
  return cur;
}

void c2c_peer_conf(int llid, int tid, char *name, int peer_status,
                       char *dist,     char *loc,
                       uint32_t dist_udp_ip,   uint32_t loc_udp_ip,
                       uint16_t dist_udp_port, uint16_t loc_udp_port)
{
  t_c2c *cur = c2c_exists(name);
  if (!cur)
    KERR("WARNING c2c %s: a peer conf of %s for a c2c gone here, ignored",
         name, dist);
  else if (tid != cur->ref_tid)
    KERR("ERROR c2c %s: a peer conf of %s with tid %d, %d agreed, ignored",
         name, dist, tid, cur->ref_tid);
  else if (peer_status == -1)
    KERR("ERROR c2c %s: a peer conf of %s carrying a failure, ignored",
         name, dist);
  else
    {
    cur->topo.dist_udp_port = dist_udp_port;
    if (cur->topo.local_is_master == 0)
      {
      cur->topo.dist_udp_ip = dist_udp_ip;
      cur->topo.loc_udp_ip = loc_udp_ip;
      c2c_state_progress_up(cur, state_slave_udp_peer_conf_received);
      }
    else
      c2c_state_progress_up(cur, state_master_udp_peer_conf_received);
    if (event_trace_wanted(trace_kind_c2c))
      {
      char ip[MAX_NAME_LEN];
      int_to_ip_string(cur->topo.dist_udp_ip, ip);
      C2C_TRC(name, "peer udp %s:%hu", ip, dist_udp_port);
      }
    cur->udp_dist_port_chosen = 1;
    cfg_hysteresis_send_topo_info();
    }
}
    
static void master_and_slave_ping_process(t_c2c *cur, int peer_status)
{
  uint32_t ip = cur->topo.dist_udp_ip;
  uint16_t port = cur->topo.dist_udp_port;
  if (cur->peer_silence_ms >= C2C_TRC_SILENCE_MS)
    KERR("WARNING c2c %s: its peer said nothing for %d ms, it speaks again",
         cur->name, cur->peer_silence_ms);
  cur->peer_silence_ms = 0;
  if ((cur->udp_connection_tx_configured == 0) &&
      (peer_status > 0) &&
      (cur->udp_loc_port_chosen == 1)  &&
      (cur->udp_dist_port_chosen == 1))
    {
    if ((ip == 0) || (port == 0))
      KERR("ERROR c2c %s: the udp ip or port of its peer is zero in state_%s, the "
           "udp link not set", cur->name, state_text(cur->state_up));
    else
      proxybox_transmit_dist_udp_ip_port(cur->name, ip, port);
    }
  else if ((cur->topo.local_is_master == 0) &&
           (cur->topo.udp_connection_peered == 0) &&
           (peer_status > 1))
    tell(cur, "c2c_enter_traffic_udp %s probe_idx 0", cur->name);
  /* The two confs crossed, in the order they came: the port of the peer is
     known here, that of this side was sent. */
  else if ((cur->topo.udp_connection_peered == 1) && (peer_status > 1) &&
           cur->udp_dist_port_chosen && cur->peer_conf_done &&
           (!c2c_running(cur)))
    {
    c2c_state_progress_up(cur, cur->topo.local_is_master ?
                          state_master_up_process_running :
                          state_slave_up_process_running);
    cfg_hysteresis_send_topo_info();
    c2c_cable_now(cur->name);
    }
  if (cur->udp_connection_tx_configured)
    tell_probe(cur, 0);
  if ((cur->topo.local_is_master == 0) && (!cur->destroy_c2c_done))
    ping_peer(cur);
}

void c2c_peer_ping(int llid, int tid, char *name, int peer_status)
{
  t_c2c *cur = c2c_exists(name);
  if (cur)
    {
    if (tid != cur->ref_tid)
      {
      if (cur->ref_tid == 0)
        KERR("WARNING %s: ping with tid %d but no session agreed yet, "
             "ignoring it as stale rather than destroying", name, tid);
      else
        {
        /* Two ends holding different non-zero tids will not settle by being
           destroyed: each restarts and sends its own tid again. */
        KERR("ERROR %s: ping tid %d does not match the agreed tid %d, "
             "the two ends are on different sessions", name,
             tid, cur->ref_tid);
        carefull_destroy_c2c(cur);
        }
      }
    else if ((peer_status == status_peer_ping_error) ||
             (peer_status == status_peer_ping_deleted))
      {
      if (!cur->destroy_c2c_done)
        C2C_TRC(name, "the peer reported itself %s",
                (peer_status == status_peer_ping_deleted) ? "deleted" :
                "in error");
      if ((cur->topo.local_is_master == 1) &&
          (cur->recv_delete_req_from_client))
        {
        KTRC("%s: the peer is down, as asked", name);
        }
      else if (cur->topo.local_is_master == 0)
        {
        KTRC("%s: the master reported itself down, destroying this side", name);
        if (peer_status == status_peer_ping_deleted)
          cur->recv_delete_req_from_client = 1;
        carefull_destroy_c2c(cur);
        }
      else if (!cur->destroy_c2c_done)
        {
        KERR("WARNING %s: the peer end reported itself down and no "
             "delete was asked for here, destroying this side", name);
        carefull_destroy_c2c(cur);
        }
      }
    else if (cur->destroy_c2c_done)
      {
      /* Its process stopped or stopping: no probe, no state move. */
      KTRC("%s: a ping of the peer during its destroy, ignored", name);
      }
    else
      {
      /* The tids agree: earlier faults must not count against a restart. */
      restart_tally_clear(name);
      master_and_slave_ping_process(cur, peer_status);
      }
    }
}
     
/* Stored for the lan attach, and sent now when the c2c already runs; the
   caller found the c2c. */
int c2c_mac_mangle(char *name, uint8_t *mac)
{
  char txt[MAX_NAME_LEN];
  t_c2c *cur = c2c_exists(name);
  int up = msg_exist_channel(cur->drv_llid);
  if (c2c_chainlan_store_cmd(name, mac))
    {
    KERR("ERROR %s: mac_mangle could not be stored", name);
    return -1;
    }
  snprintf(txt, sizeof(txt), "%02hhX:%02hhX:%02hhX:%02hhX:%02hhX:%02hhX",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  if (up)
    tell(cur, "c2c_mac_mangle %s %s", name, txt);
  C2C_TRC(name, "mac_mangle %s%s", txt, up ? "" : ", kept for its start");
  return 0;
}

void c2c_init(void)
{
  beat_arm(1);
}

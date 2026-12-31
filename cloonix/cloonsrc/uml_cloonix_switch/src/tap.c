/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "tap.h"
#include "msg.h"
#include "lan_to_name.h"
#include "snf.h"
#include "pthexec.h"
#include "ack_pending.h"

static t_tap *g_head_tap;
static int g_nb_tap;

t_tap *tap_exists(char *name)
{
  t_tap *cur = g_head_tap;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

static void free_tap(t_tap *cur)
{
  snf_set(cur->name, 0, 0);
  cfg_free_obj_id(cur->tap_id);
  leg_free(&(cur->leg));
  CHAIN_OUT(g_head_tap, cur);
  g_nb_tap -= 1;
  free(cur);
  cfg_hysteresis_send_topo_info();
}

/* cloonix-lan made or removed it, or could not */
void tap_resp_msg_tap(int is_ko, int is_add, char *name)
{
  t_tap *cur = tap_exists(name);
  if (!cur)
    KERR("ERROR tap %s: cloonix-lan answered its %s (ko=%d) but it has no record",
         name, is_add ? "add" : "del", is_ko);
  else
    {
    if (is_ko)
      KERR_KO(&(cur->llid), &(cur->tid), "tap %s: cloonix-lan could not %s "
              "it, its ERROR line in syslog says which step", name,
              is_add ? "make" : "remove");
    else
      utils_send_status_ok(&(cur->llid), &(cur->tid));
    /* A refused add left no tap: keep no record of it. */
    if ((!is_add) || is_ko)
      free_tap(cur);
    }
}

t_tap *tap_get_first(int *nb_tap)
{
  *nb_tap = g_nb_tap;
  return g_head_tap;
}

void tap_add(int llid, int tid, char *name)
{
  t_tap *cur = (t_tap *) malloc(sizeof(t_tap));
  char mac[MAX_NAME_LEN];
  unsigned char *mc;
  if (!cur)
    KOUT("ERROR add tap %s: out of memory", name);
  memset(cur, 0, sizeof(t_tap));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->tap_id = cfg_alloc_obj_id();
  cur->llid = llid;
  cur->tid = tid;
  cur->endp_type = endp_type_tapv;
  mc = cur->mac_addr;
  utils_random_mac(mc, cur->tap_id, mac);
  leg_init(&(cur->leg), item_tap, name, 0, pthexec_lan_port(cur->tap_id, 0),
           mc);
  CHAIN_IN(g_head_tap, cur);
  g_nb_tap += 1;
  cfg_hysteresis_send_topo_info();
  if (msg_send_add_tap(name, cur->leg.vhost, mac))
    {
    KERR_KO(&(cur->llid), &(cur->tid),
            "tap %s: the add could not be sent to cloonix-lan", name);
    free_tap(cur);
    }
}

/* 1 while a request on it is in flight, -1 no tap of that name, 0 free */
int tap_busy(char *name)
{
  t_tap *cur = tap_exists(name);
  if (!cur)
    return -1;
  return (cur->llid || cur->leg.wait || cur->del_sent);
}

void tap_left_lan(char *name)
{
  t_tap *cur = tap_exists(name);
  if (cur->leg.wait)
    return;
  cur->del_sent = 1;
  if (msg_send_del_tap(name, cur->leg.vhost))
    {
    KERR_KO(&(cur->llid), &(cur->tid),
            "tap %s: the del could not be sent to cloonix-lan", name);
    free_tap(cur);
    }
}

void tap_del(int llid, int tid, char *name)
{
  t_tap *cur = tap_exists(name);
  if (tap_busy(name))
    {
    /* no client: the del all, it asks again */
    if (llid)
      del_when_free(llid, tid, name, "tap", tap_busy, tap_del);
    return;
    }
  cur->llid = llid;
  cur->tid = tid;
  snf_set(name, 0, 0);
  leg_leave(&(cur->leg));
  tap_left_lan(name);
}

void tap_topo_endp_push(void)
{
  t_tap *cur;
  for (cur = g_head_tap; cur; cur = cur->next)
    if (cur->leg.lan[0])
      cfg_topo_endp_push(cur->name, 0, cur->endp_type, cur->leg.lan);
}

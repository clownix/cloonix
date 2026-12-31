/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "c2c.h"
#include "lan_to_name.h"
#include "snf.h"
#include "mactopo.h"
#include "c2c_chainlan.h"
#include "msg.h"
#include "hop_event.h"
#include "ack_pending.h"

/* cloonix-lan refusals of a lan add retried by the heartbeat before giving up */
#define ADD_KO_MAX 5

typedef struct t_chainlan
{
  char name[MAX_NAME_LEN];
  char lan[MAX_NAME_LEN];
  char vhost[MAX_NAME_LEN];
  int cmd_mac_mangle;
  int add_ko;
  char why[MAX_PATH_LEN];
  int made;
  uint8_t mac_mangle[6];
  struct t_chainlan *prev;
  struct t_chainlan *next;
} t_chainlan;

static t_chainlan *g_head_chainlan;

static void chainlan_alloc(char *name, char *vhost)
{
  t_chainlan *cur = (t_chainlan *) malloc(sizeof(t_chainlan));
  memset(cur, 0, sizeof(t_chainlan));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  strncpy(cur->vhost, vhost, MAX_NAME_LEN-1);
  CHAIN_IN(g_head_chainlan, cur);
}

static t_chainlan *chainlan_find(char *name)
{
  t_chainlan *cur = g_head_chainlan;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

static void mac_mangle(t_chainlan *cur, int drv_llid)
{
  char msg[MAX_PATH_LEN];
  uint8_t *mc = cur->mac_mangle;
  if ((cur->cmd_mac_mangle) &&
      (drv_llid) &&
      (msg_exist_channel(drv_llid)))
    {
    memset(msg, 0, MAX_PATH_LEN);
    snprintf(msg, MAX_PATH_LEN-1,
    "c2c_mac_mangle %s %02hhX:%02hhX:%02hhX:%02hhX:%02hhX:%02hhX", cur->name,
                  mc[0], mc[1], mc[2], mc[3], mc[4], mc[5]);
    rpct_send_sigdiag_msg(drv_llid, type_hop_c2c, msg);
    }
}

void c2c_chainlan_resp_del_lan(int is_ko, char *name, int num,
                               char *vhost, char *lan)
{
  if (is_ko)
    KERR("ERROR c2c %s: cloonix-lan refused the del of lan %s, port %s may be left "
         "on the bridge", name, lan, vhost);
  mactopo_del_resp(item_c2c, name, num, lan);
  cfg_hysteresis_send_topo_info();
}

void c2c_chainlan_resp_add_lan(int is_ko, char *name, int num,
                               char *vhost, char *lan)
{
  t_chainlan *cur = chainlan_find(name);
  if (!cur)
    {
    KTRC("plug response for c2c %s (is_ko=%d): no chainlan any more",
         name, is_ko);
    mactopo_add_resp(0, item_c2c, name, num, lan);
    }
  else if (is_ko)
    {
    mactopo_add_resp(0, item_c2c, name, num, lan);
    /* not when a delete took it out of the lan meanwhile */
    if (mactopo_test_exists(name, num))
      {
      mactopo_del_req(item_c2c, name, num, lan);
      lan_del_name(lan, name, 0);
      }
    c2c_attlan_clear(name);
    snprintf(cur->why, MAX_PATH_LEN-1, "cloonix-lan refused it %d times",
             ADD_KO_MAX + 1);
    if (c2c_is_going(name))
      KTRC("c2c %s: its add of lan %s undone, its destroy runs", name, lan);
    else if (++cur->add_ko <= ADD_KO_MAX)
      KERR("WARNING c2c %s: cloonix-lan refused the add of lan %s (%d), the "
           "heartbeat will retry", name, lan, cur->add_ko);
    else
      KERR("ERROR c2c %s: cloonix-lan refused the add of lan %s %d times, giving "
           "up, the c2c stays uncabled", name, lan, cur->add_ko);
    }
  else
    {
    cur->add_ko = 0;
    cur->made = !strcmp(cur->lan, lan);
    mactopo_add_resp(1, item_c2c, name, num, lan);
    }
  cfg_hysteresis_send_topo_info();
}

static void action_heartbeat_del(char *name, char *lan, char *vhost)
{
  t_chainlan *cur = chainlan_find(name);
  if (!cur)
    KERR("ERROR c2c %s: lan %s del on heartbeat, no such c2c", name, lan);
  else
    cur->made = 0;
  mactopo_del_req(item_c2c, name, 0, lan);
  /* del-port queued before the del-br of a lan left empty */
  msg_send_del_lan_endp(item_c2c, name, 0, vhost, lan);
  lan_del_name(lan, name, 0);
}

/* 1: asked to cloonix-lan */
static int action_heartbeat_add(t_chainlan *cur, int drv_llid)
{
  char *name = cur->name, *lan = cur->lan;
  int asked = 0;
  cur->made = 0;
  lan_add_name(lan, name, 0);
  if (mactopo_add_req(item_c2c, name, 0, lan, NULL, NULL, cur->why))
    KERR("ERROR c2c %s not put in lan %s: %s", name, lan, cur->why);
  else if (msg_send_add_lan_endp(item_c2c, name, 0, cur->vhost, lan))
    {
    KERR("ERROR lan %s add on c2c %s could not be sent to cloonix-lan", lan, name);
    snprintf(cur->why, MAX_PATH_LEN-1, "cloonix-lan not reached");
    mactopo_del_req(item_c2c, name, 0, lan);
    }
  else
    asked = 1;
  if (!asked)
    {
    /* not tried again before its unplug */
    cur->add_ko = ADD_KO_MAX + 1;
    lan_del_name(lan, name, 0);
    }
  mac_mangle(cur, drv_llid);
  return asked;
}

int c2c_chainlan_action_heartbeat(t_c2c *c2c, char *lan)
{
  t_chainlan *cur = chainlan_find(c2c->name);
  int result = 0;
  char shadow_lan[MAX_NAME_LEN];
  memset(lan, 0, MAX_NAME_LEN);
  if (cur)
    {
    /* the shadow list to its lan, then to cloonix-lan, in the same beat */
    if (strlen(cur->lan) == 0)
      {
      if ((strlen(c2c->topo.attlan) == 0) &&
          (shadown_lan_exists(c2c->name, 0, shadow_lan)))
        strncpy(cur->lan, shadow_lan, MAX_NAME_LEN-1);
      }
    else if (!shadown_lan_exists(c2c->name, 0, shadow_lan))
      {
      memset(cur->lan, 0, MAX_NAME_LEN);
      cur->add_ko = 0;
      }
    if (strlen(cur->lan) == 0)
      {
      if (strlen(c2c->topo.attlan))
        {
        action_heartbeat_del(c2c->name, c2c->topo.attlan, c2c->vhost);
        result = 1;
        }
      }
    else if (c2c_running(c2c))
      {
      if (strlen(c2c->topo.attlan))
        {
        if (strcmp(c2c->topo.attlan, cur->lan))
          KERR("ERROR c2c %s: peered on lan %s, its lan is %s", c2c->name,
               c2c->topo.attlan, cur->lan);
        }
      else if ((cur->add_ko <= ADD_KO_MAX) &&
               action_heartbeat_add(cur, c2c->drv_llid))
        {
        strncpy(lan, cur->lan, MAX_NAME_LEN-1);
        result = 1;
        }
      }
    }
  return result;
}

void c2c_chainlan_del(t_c2c *c2c)
{
  t_chainlan *cur = chainlan_find(c2c->name);
  CHAIN_OUT(g_head_chainlan, cur);
  free(cur);
}

void c2c_chainlan_partial_del(t_c2c *c2c)
{
  t_chainlan *cur = chainlan_find(c2c->name);
  /* after an unplug cur->lan is empty one beat: a kept record would refuse
         the lan to the next c2c of that name */
  if (!mactopo_test_exists(cur->name, 0))
    return;
  if (strlen(c2c->topo.attlan))
    action_heartbeat_del(cur->name, c2c->topo.attlan, cur->vhost);
  else if (strlen(cur->lan))
    action_heartbeat_del(cur->name, cur->lan, cur->vhost);
  else
    {
    KERR("ERROR %s: a mac record and no lan to unplug it from", c2c->name);
    mactopo_del_req(item_c2c, cur->name, 0, "");
    }
}

/* kept while a master restarts: its new vhost */
void c2c_chainlan_add(t_c2c *c2c)
{
  t_chainlan *cur = chainlan_find(c2c->name);
  if (cur)
    {
    memset(cur->vhost, 0, MAX_NAME_LEN);
    strncpy(cur->vhost, c2c->vhost, MAX_NAME_LEN-1);
    }
  else
    chainlan_alloc(c2c->name, c2c->vhost);
  cfg_hysteresis_send_topo_info();
}

int c2c_chainlan_store_cmd(char *name, uint8_t *mac)
{
  t_chainlan *cur = chainlan_find(name);
  uint8_t *mc = cur ? cur->mac_mangle : NULL;
  int i, result = -1;
  if (!cur)
    KERR("ERROR c2c %s: command stored for no such c2c", name);
  else
    {
    if (cur->cmd_mac_mangle)
      KTRC("%s replacing %02X:%02X:%02X:%02X:%02X:%02X", name,
           mc[0], mc[1], mc[2], mc[3], mc[4], mc[5]);
    result = 0;
    cur->cmd_mac_mangle = 1;
    for (i=0; i<6; i++)
      cur->mac_mangle[i] = mac[i];
    }
  return result;
}

/* the mac_mangle in force on a c2c, for dump commands: 1 when there is one */
int c2c_chainlan_mac_mangle(char *name, uint8_t *mac)
{
  t_chainlan *cur = chainlan_find(name);
  if ((!cur) || (!cur->cmd_mac_mangle))
    return 0;
  memcpy(mac, cur->mac_mangle, 6);
  return 1;
}

typedef struct t_lan_ack
{
  char name[MAX_NAME_LEN];
  char lan[MAX_NAME_LEN];
} t_lan_ack;

static void *lan_ack_alloc(char *name, char *lan)
{
  t_lan_ack *a = (t_lan_ack *) malloc(sizeof(t_lan_ack));
  memset(a, 0, sizeof(t_lan_ack));
  strncpy(a->name, name, MAX_NAME_LEN-1);
  strncpy(a->lan, lan, MAX_NAME_LEN-1);
  return a;
}

/* 1 once cloonix-lan has it in the lan, or at once with no peer: the lan waits in
   the shadow list until there is one; cloonix-lan has it once both sides carry
   traffic */
static int plug_test(void *ctx, char *err)
{
  t_lan_ack *a = (t_lan_ack *) ctx;
  t_c2c *c2c = c2c_exists(a->name);
  t_chainlan *cur = chainlan_find(a->name);
  char shadow[MAX_NAME_LEN];
  if (cur && (cur->add_ko > ADD_KO_MAX) && (!strcmp(cur->lan, a->lan)))
    {
    snprintf(err, MAX_PATH_LEN-1, "c2c %s not in %s: %s", a->name, a->lan,
             cur->why);
    shadown_lan_del_name(a->name);
    return -1;
    }
  if ((!shadown_lan_exists(a->name, 0, shadow)) || strcmp(shadow, a->lan))
    {
    snprintf(err, MAX_PATH_LEN-1, "c2c %s left %s before being in it",
             a->name, a->lan);
    return -2;
    }
  if ((c2c) && (c2c->destroy_c2c_done) && (c2c->recv_delete_req_from_client))
    {
    snprintf(err, MAX_PATH_LEN-1, "c2c %s deleted before being in %s",
             a->name, a->lan);
    return -2;
    }
  if ((!c2c) || (!cur) || (c2c->destroy_c2c_done) ||
      (c2c->topo.tcp_connection_peered == 0) ||
      (c2c->topo.udp_connection_peered == 0))
    return 1;
  if ((cur->made) && (!strcmp(cur->lan, a->lan)) &&
      (!msg_lanreq_exists_name(a->name)))
    return 1;
  snprintf(err, MAX_PATH_LEN-1, "c2c %s not in %s yet", a->name, a->lan);
  return 0;
}

/* 1 once cloonix-lan has it out of the lan */
static int unplug_test(void *ctx, char *err)
{
  t_lan_ack *a = (t_lan_ack *) ctx;
  t_c2c *c2c = c2c_exists(a->name);
  t_chainlan *cur = chainlan_find(a->name);
  char shadow[MAX_NAME_LEN];
  if ((!c2c) || (!cur))
    return 1;
  if (shadown_lan_exists(a->name, 0, shadow))
    {
    snprintf(err, MAX_PATH_LEN-1, "c2c %s plugged to %s before out of %s",
             a->name, shadow, a->lan);
    return -2;
    }
  if ((!strcmp(cur->lan, a->lan)) || (!strcmp(c2c->topo.attlan, a->lan)) ||
      (msg_lanreq_exists_name(a->name)))
    {
    snprintf(err, MAX_PATH_LEN-1, "c2c %s still in %s", a->name, a->lan);
    return 0;
    }
  return 1;
}

/* 1: a lan of it to put in or take out of cloonix-lan, or cloonix-lan still at it */
int c2c_chainlan_pending(t_c2c *c2c)
{
  t_chainlan *cur;
  char shadow[MAX_NAME_LEN];
  if (msg_lanreq_exists_name(c2c->name))
    return 1;
  if (!shadown_lan_exists(c2c->name, 0, shadow))
    return (strlen(c2c->topo.attlan) != 0);
  cur = chainlan_find(c2c->name);
  return ((strlen(c2c->topo.attlan) == 0) && c2c_running(c2c) &&
          (cur->add_ko <= ADD_KO_MAX));
}

void c2c_chainlan_ack_plug(int llid, int tid, char *name, char *lan)
{
  /* a refusal of before its plug is not its answer */
  chainlan_find(name)->add_ko = 0;
  c2c_cable_now(name);
  ack_pending(llid, tid, 15000, "plug c2c", plug_test,
              lan_ack_alloc(name, lan));
}

void c2c_chainlan_ack_unplug(int llid, int tid, char *name, char *lan)
{
  c2c_cable_now(name);
  ack_pending(llid, tid, 15000, "unplug c2c", unplug_test,
              lan_ack_alloc(name, lan));
}

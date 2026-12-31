/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/un.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "utils_cmd_line_maker.h"
#include "hop_event.h"
#include "kvm.h"
#include "cnt.h"
#include "nat.h"
#include "a2b.h"
#include "tap.h"
#include "phy.h"
#include "c2c.h"
#include "c2c_chainlan.h"
#include "mactopo.h"
#include "wifi_air.h"
#include "ack_pending.h"
#include "stall_detect.h"

static void local_add_lan(int llid, int tid, char *name, int num, char *lan);
static void redo_del_lan(int llid, int tid, char *name, int num, char *lan);

/* A plug waits first for the creations of kvm that run and for a kvm of
   that name being deleted, then for its endpoint. */
#define LOCK_WAIT_MS 500000
#define ENDP_WAIT_MS 100000
/* an endpoint that is not there comes within that, or never */
#define ENDP_ABSENT_MS 1000

typedef struct t_plug
{
  int  existed_when_asked;
  int  llid;
  int  tid;
  char name[MAX_NAME_LEN];
  int  num;
  char lan[MAX_NAME_LEN];
  long long asked_at_ms;
  int  cancelled;
  struct t_plug *prev;
  struct t_plug *next;
} t_plug;
typedef struct t_shadown_lan
{
  char name[MAX_NAME_LEN];
  int num;
  char lan[MAX_NAME_LEN];
  struct t_shadown_lan *prev;
  struct t_shadown_lan *next;
} t_shadown_lan;
static t_plug *g_head_plug;
static int glob_coherency;
static t_shadown_lan *g_head_shadown_lan;

static void shadown_lan_alloc(char *name, int num, char *lan)
{
  t_shadown_lan *cur = (t_shadown_lan *) malloc(sizeof(t_shadown_lan));
  memset(cur, 0, sizeof(t_shadown_lan));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  strncpy(cur->lan, lan, MAX_NAME_LEN-1);
  cur->num = num;
  CHAIN_IN(g_head_shadown_lan, cur);
}

static void shadown_lan_free(t_shadown_lan *cur)
{
  CHAIN_OUT(g_head_shadown_lan, cur);
  free(cur);
}

/* The shadow of a c2c goes with the c2c: kept across its restarts, freed */
/* with its record, or the next c2c of that name is cabled to an old lan. */
void shadown_lan_del_name(char *name)
{
  t_shadown_lan *next, *cur = g_head_shadown_lan;
  while (cur)
    {
    next = cur->next;
    if (!strcmp(cur->name, name))
      {
      KTRC("c2c %s: its shadow lan %s freed with it", name, cur->lan);
      shadown_lan_free(cur);
      }
    cur = next;
    }
}

void shadown_lan_del_all(void)
{
  t_shadown_lan *next, *cur = g_head_shadown_lan;
  while (cur)
    {
    next = cur->next;
    shadown_lan_free(cur);
    cur = next;
    }
}

static t_shadown_lan *shadown_lan_find(char *name, int num, char *lan)
{
  t_shadown_lan *cur = g_head_shadown_lan;
  while (cur && (strcmp(cur->name, name) || (cur->num != num) ||
                 strcmp(cur->lan, lan)))
    cur = cur->next;
  return cur;
}

int shadown_lan_exists(char *name, int num, char *lan)
{
  t_shadown_lan *cur = g_head_shadown_lan;
  memset(lan, 0, MAX_NAME_LEN);
  while (cur && (strcmp(cur->name, name) || (cur->num != num)))
    cur = cur->next;
  if (cur)
    strncpy(lan, cur->lan, MAX_NAME_LEN-1);
  return (cur != NULL);
}

int shadown_lan_named(char *lan)
{
  t_shadown_lan *cur = g_head_shadown_lan;
  while (cur && (strcmp(cur->lan, lan) || (!c2c_exists(cur->name))))
    cur = cur->next;
  return (cur != NULL);
}

void recv_coherency_unlock(void)
{
  glob_coherency -= 1;
  if (glob_coherency < 0)
    KOUT("ERROR coherency lock count below zero");
} 
  
void recv_coherency_lock(void)
{
  glob_coherency += 1;
}

static t_plug *plug_find(char *name, int num)
{
  t_plug *cur = g_head_plug;
  while (cur && (strcmp(cur->name, name) || (cur->num != num)))
    cur = cur->next;
  return cur;
}

/* a kvm whose delete runs: refused at once, at the ask or in the wait */
static void refuse_zombie(int llid, int tid, char *name, int num, char *lan)
{
  KERR("WARNING plug %s %d %s refused: its delete is running", name, num, lan);
  send_status_ko(llid, tid, "its delete is running");
}

/* its item, ready or not: a cnt with a request in flight, a kvm whose tap is
   not there yet */
static int endpoint_is_there(char *name, int num)
{
  return (kvm_eth(name, num) || find_cnt(name) || tap_exists(name) ||
          phy_exists_vhost(name) || nat_exists(name) || a2b_exists(name));
}

static int endpoint_ready(char *name, int num)
{
  if (find_cnt(name))
    return (cnt_busy(name, num) == 0);
  if (kvm_eth(name, num))
    return kvm_exists(name, num);
  return endpoint_is_there(name, num);
}

static int plug_ready(void *ctx)
{
  t_plug *p = *((t_plug **) ctx);
  return (p->cancelled || endpoint_ready(p->name, p->num) ||
          cfg_is_a_zombie(p->name) ||
          ((!endpoint_is_there(p->name, p->num)) &&
           (stall_now_ms() - p->asked_at_ms > ENDP_ABSENT_MS)));
}

static void plug_go(int llid, int tid, void *ctx)
{
  t_plug *p = *((t_plug **) ctx);
  char use[MAX_PATH_LEN], *why;
  int known, fault;
  CHAIN_OUT(g_head_plug, p);
  /* cancelled: answered by the unplug that did it */
  if ((!p->cancelled) && endpoint_ready(p->name, p->num))
    local_add_lan(llid, tid, p->name, p->num, p->lan);
  else if ((!p->cancelled) && cfg_is_a_zombie(p->name))
    refuse_zombie(llid, tid, p->name, p->num, p->lan);
  else if (!p->cancelled)
    {
    /* a delete meanwhile is no fault */
    fault = known = cfg_name_is_in_use(0, p->name, use);
    why = "endpoint never appeared";
    if (endpoint_is_there(p->name, p->num))
      why = "machine never became ready";
    else if (p->existed_when_asked)
      {
      why = "deleted during the plug";
      fault = 0;
      }
    KERR("%s plug %s %d %s refused: %s, the config says %s",
         fault ? "ERROR" : "WARNING", p->name, p->num, p->lan, why,
         known ? use : "nothing has that name");
    send_status_ko(llid, tid, why);
    }
  clownix_free(p, __FUNCTION__);
}

/* Every add answers ok once its item exists: a name nothing has at the plug
   does not come later. */
static int nothing_has_name(char *name, int num)
{
  char use[MAX_PATH_LEN];
  return ((!endpoint_is_there(name, num)) && (!c2c_exists(name)) &&
          (!cfg_name_is_in_use(0, name, use)));
}

/* 1 while a plug of name num waits for its endpoint */
static int plug_waits(char *name, int num)
{
  return (plug_find(name, num) != NULL);
}

static void plug_endp(int llid, int tid, char *name, int num, char *lan)
{
  t_plug *p;
  char what[MAX_PATH_LEN];
  snprintf(what, MAX_PATH_LEN-1, "plug %s%s %s", name,
           wifi_air_iface(name, num), lan);
  if (plug_waits(name, num))
    /* another plug of it waits: this one waits its turn */
    lan_when_free(llid, tid, name, num, lan, what, 0, plug_waits, plug_endp);
  else if (nothing_has_name(name, num))
    {
    KERR("WARNING plug %s %d %s refused: nothing has that name",
         name, num, lan);
    send_status_ko(llid, tid, "nothing has that name");
    }
  else if (cfg_is_a_zombie(name))
    refuse_zombie(llid, tid, name, num, lan);
  else
    {
    p = (t_plug *) clownix_malloc(sizeof(t_plug), 4);
    memset(p, 0, sizeof(t_plug));
    strncpy(p->name, name, MAX_NAME_LEN-1);
    strncpy(p->lan, lan, MAX_NAME_LEN-1);
    p->num = num;
    p->llid = llid;
    p->tid = tid;
    p->existed_when_asked = endpoint_is_there(name, num);
    p->asked_at_ms = stall_now_ms();
    CHAIN_IN(g_head_plug, p);
    go_when(llid, tid, ENDP_WAIT_MS, what, plug_ready, plug_go, &p,
            sizeof(p));
    }
}

typedef struct t_plug_ask
{
  char name[MAX_NAME_LEN];
  int  num;
  char lan[MAX_NAME_LEN];
} t_plug_ask;

static int no_kvm_moves(void *ctx)
{
  return ((glob_coherency == 0) &&
          (!cfg_is_a_zombie(((t_plug_ask *) ctx)->name)));
}

static void plug_ask_go(int llid, int tid, void *ctx)
{
  t_plug_ask *a = (t_plug_ask *) ctx;
  if (glob_coherency)
    {
    KERR("ERROR plug %s %d %s refused: the creation of a kvm runs since %d s",
         a->name, a->num, a->lan, LOCK_WAIT_MS / 1000);
    send_status_ko(llid, tid, "the creation of a kvm does not end");
    }
  else
    plug_endp(llid, tid, a->name, a->num, a->lan);
}

/* 1 while a request on the item of name num is in flight, -1 nothing has
   that name, 0 free */
static int item_busy(char *name, int num)
{
  int st = cnt_busy(name, num);
  if (st == -1)
    st = kvm_eth_busy(name, num);
  if (st == -1)
    st = tap_busy(name);
  if (st == -1)
    st = phy_busy(name);
  if (st == -1)
    st = nat_busy(name);
  if (st == -1)
    st = a2b_busy(name);
  return st;
}

/* nothing has that name, or what has it has not that interface */
static void refuse_iface(int llid, int tid, char *verb, char *name, int num,
                         char *lan)
{
  char info[MAX_PATH_LEN], use[MAX_PATH_LEN], *on = wifi_air_iface(name, num);
  t_vm *vm = cfg_get_vm(name);
  t_a2b *a2b = a2b_exists(name);
  int len, nb_eth = vm ? vm->kvm.nb_tot_eth : 0;
  int machine = vm || cnt_name_exists(name, &nb_eth);
  len = snprintf(info, MAX_PATH_LEN-1, "%s %s%s%s%s refused: ", verb, name,
                 on, lan[0] ? " " : "", lan);
  if (!cfg_name_is_in_use(0, name, use))
    {
    KERR("WARNING %snothing has that name", info);
    send_status_ko(llid, tid, "nothing has that name");
    return;
    }
  if (nb_eth > num)
    snprintf(info + len, MAX_PATH_LEN-1 - len, "%s starts or goes", name);
  else if (nb_eth)
    snprintf(info + len, MAX_PATH_LEN-1 - len, "%s has no%s, %d eth in all",
             name, on, nb_eth);
  else if (machine)
    snprintf(info + len, MAX_PATH_LEN-1 - len, "%s has no eth, it was made "
             "without: eth=1 in its add makes one", name);
  else if (a2b && a2b->bt)
    snprintf(info + len, MAX_PATH_LEN-1 - len, "%s is a bt, no cable goes "
             "to it, a kvm does: cnf <kvm> bt=%s", name, name);
  else if (a2b)
    snprintf(info + len, MAX_PATH_LEN-1 - len, "%s has no%s", name, on);
  else
    snprintf(info + len, MAX_PATH_LEN-1 - len, "%s has one end, its name is "
             "enough", name);
  KERR("ERROR %s", info);
  send_status_ko(llid, tid, info);
}

static void local_add_lan(int llid, int tid, char *name, int num, char *lan)
{
  t_leg *l = leg_find(name, num);
  char info[MAX_PATH_LEN], use[MAX_PATH_LEN];

  if (get_inhib_new_clients())
    KERR_WARN_KO(&llid, &tid, "plug %s%s %s refused: %s", name,
                 wifi_air_iface(name, num), lan, inhib_reason());
  else if (cfg_name_is_in_use(1, lan, use))
    KERR_KO(&llid, &tid, "plug %s%s %s refused: %s", name,
            wifi_air_iface(name, num), lan, use);
  else if (item_busy(name, num) == 1)
    {
    /* a request on it in flight: this one waits its turn */
    snprintf(info, MAX_PATH_LEN-1, "plug %s%s %s", name,
             wifi_air_iface(name, num), lan);
    lan_when_free(llid, tid, name, num, lan, info, 0, item_busy,
                  local_add_lan);
    }
  else if (l && endpoint_ready(name, num))
    leg_plug(l, llid, tid, lan);
  else
    refuse_iface(llid, tid, "plug", name, num, lan);
}

void recv_add_lan_endp(int llid, int tid, char *name, int wire_num,
                       char *lan)
{
  char on[MAX_NAME_LEN], use[MAX_PATH_LEN];
  int idx, num = wifi_air_num(name, wire_num);
  t_c2c *c2c = c2c_exists(name);
  t_plug_ask ask;

  KTRC("%s %d: the add of lan %s arrived", name, num, lan);

  if (refuse_not_ready(llid, tid))
    return;

  if (get_inhib_new_clients())
    KERR_WARN_KO(&llid, &tid, "plug %s%s %s refused: %s", name,
                 wifi_air_iface(name, num), lan, inhib_reason());
  else if (num < 0)
    KERR_KO(&llid, &tid, "plug %s%s %s refused: %s has no%s", name,
            wifi_air_iface(name, wire_num), lan, name,
            wifi_air_iface(name, wire_num));
  else if (wifi_air_wlan(name, num, &idx))
    wifi_air_plug(llid, tid, name, num, lan, 1);
  else if (wifi_air_in_use(name))
    KERR_KO(&llid, &tid, "plug %s %s refused: %s is an air, the wlans of the "
            "guests are plugged onto it", name, lan, name);
  else if (wifi_air_in_use(lan))
    KERR_KO(&llid, &tid, "plug %s%s %s refused: %s is an air of wlans, an eth "
            "goes on a lan", name, wifi_air_iface(name, num), lan, lan);
  else if (cfg_name_is_in_use(1, lan, use))
    KERR_KO(&llid, &tid, "plug %s%s%s%s refused: %s", name,
            wifi_air_iface(name, num), lan[0] ? " " : "", lan, use);
  else if ((!strlen(name)) || (!strlen(lan)))
    KERR_KO(&llid, &tid, "plug refused: the %s is empty",
            strlen(name) ? "lan" : "endpoint name");
  else if (c2c && mactopo_macvlan_on(lan))
    KERR_KO(&llid, &tid, "plug %s %s refused: the lan has a macvlan phy, "
            "which has nothing but its one guest beside it", name, lan);
  else if (c2c && shadown_lan_exists(name, num, on))
    KERR_KO(&llid, &tid, "c2c %s is already cabled to lan %s, unplug it "
            "first", name, on);
  else 
    {
    if (c2c)
      {
      KTRC("%s %d: lan %s goes to the shadow of its c2c", name, num, lan);
      shadown_lan_alloc(name, num, lan);
      c2c_chainlan_ack_plug(llid, tid, name, lan);
      }
    else
      {
      memset(&ask, 0, sizeof(ask));
      strncpy(ask.name, name, MAX_NAME_LEN-1);
      strncpy(ask.lan, lan, MAX_NAME_LEN-1);
      ask.num = num;
      go_when(llid, tid, LOCK_WAIT_MS, "plug", no_kvm_moves, plug_ask_go,
              &ask, sizeof(ask));
      }
    }
}

/* shadow: the unplug freed a shadow lan of name, the plug of a c2c not
   connected yet */
static void local_del_lan(int llid, int tid, char *name, int num, char *lan,
                          int shadow)
{
  char info[MAX_PATH_LEN], on[MAX_NAME_LEN];
  t_leg *l = leg_find(name, num);
  t_plug *pending = plug_find(name, num);

  if ((pending) && (!strcmp(pending->lan, lan)))
    {
    pending->cancelled = 1;
    KERR("WARNING unplug %s%s %s during its plug: the plug refused",
         name, wifi_air_iface(name, num), lan);
    utils_send_status_ko(&(pending->llid), &(pending->tid),
                         "unplugged during the plug");
    send_status_ok(llid, tid, "OK");
    }
  else if (item_busy(name, num) == 1)
    {
    /* a request on it in flight: this one waits its turn */
    snprintf(info, MAX_PATH_LEN-1, "unplug %s%s %s", name,
             wifi_air_iface(name, num), lan);
    lan_when_free(llid, tid, name, num, lan, info, 1, item_busy,
                  redo_del_lan);
    }
  else if (l && endpoint_ready(name, num))
    leg_unplug(l, llid, tid, lan);
  else if (shadow && c2c_exists(name))
    c2c_chainlan_ack_unplug(llid, tid, name, lan);
  else if (shadow)
    send_status_ok(llid, tid, "ok");
  else if (c2c_exists(name) && (num == 0))
    {
    shadown_lan_exists(name, num, on);
    if (!utils_unplug_answered(llid, tid, name, num, on, lan))
      send_status_ok(llid, tid, "ok");
    }
  else
    refuse_iface(llid, tid, "unplug", name, num, lan);
}


static void redo_del_lan(int llid, int tid, char *name, int num, char *lan)
{
  local_del_lan(llid, tid, name, num, lan, 0);
}

void recv_del_lan_endp(int llid, int tid, char *name, int wire_num,
                       char *lan)
{
  int num = wifi_air_num(name, wire_num);
  t_shadown_lan *cur = shadown_lan_find(name, num, lan);
  int idx;

  if (refuse_not_ready(llid, tid))
    return;
  if (num < 0)
    KERR_KO(&llid, &tid, "unplug %s%s %s refused: %s has no%s", name,
            wifi_air_iface(name, wire_num), lan, name,
            wifi_air_iface(name, wire_num));
  else if (wifi_air_wlan(name, num, &idx))
    wifi_air_plug(llid, tid, name, num, lan, 0);
  else
    {
    if (cur)
      shadown_lan_free(cur);
    local_del_lan(llid, tid, name, num, lan, (cur != NULL));
    }
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The requests to cloonix-lan: a line of text each, sent with a number,
   recorded, answered by the same line behind OK or KO. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "msg.h"
#include "lan_drv.h"
#include "utils_cmd_line_maker.h"
#include "cnt.h"
#include "kvm.h"
#include "snf.h"
#include "tap.h"
#include "phy.h"
#include "nat.h"
#include "a2b.h"
#include "c2c.h"
#include "lan_to_name.h"
#include "c2c_chainlan.h"
#include "mactopo.h"
#include "leg.h"

typedef struct t_lanreq
{
  int tid;
  char line[MAX_PATH_LEN];
  void (*done)(struct t_lanreq *r, int ko);
  int item;
  char name[MAX_NAME_LEN];
  int num;
  char vhost[MAX_NAME_LEN];
  char lan[MAX_NAME_LEN];
  /* the client answered by cloonix-lan itself, and what it asked */
  int cli_llid;
  int cli_tid;
  int val;
  int beats;
  struct t_lanreq *prev;
  struct t_lanreq *next;
} t_lanreq;

static t_lanreq *g_head_lanreq;
static int g_qty_lanreq;

/* Beats of 2 s with requests waiting and no answer from cloonix-lan: a burst
   drains slowly but is answered all along, a stuck one answers nothing. */
#define LAN_SILENT_BEATS 10
static int g_silent_beats;
/* beats before a request is taken as KO; that of a client before its 30 s, a
   stalled disk of the host holds the kernel of a kvm for as long */
#define LAN_MAX_BEATS 100
#define CLIENT_MAX_BEATS 12

/* the delete of a cnt goes on at the last answer for it */
static void lanreq_free(t_lanreq *r)
{
  char name[MAX_NAME_LEN];
  strcpy(name, r->name);
  CHAIN_OUT(g_head_lanreq, r);
  clownix_free(r, __FUNCTION__);
  g_qty_lanreq -= 1;
  cnt_delete_go(name);
}

/* sent and recorded until its answer, NULL when it cannot be */
__attribute__((format(printf, 7, 8)))
static t_lanreq *ask(void (*done)(t_lanreq *r, int ko), int item, char *name,
                     int num, char *vhost, char *lan, char *format, ...)
{
  t_lanreq *r = (t_lanreq *) clownix_malloc(sizeof(t_lanreq), 32);
  va_list ap;
  int len;
  memset(r, 0, sizeof(t_lanreq));
  va_start(ap, format);
  len = vsnprintf(r->line, sizeof(r->line), format, ap);
  va_end(ap);
  r->tid = utils_get_next_tid();
  if ((len >= (int) sizeof(r->line)) || lan_drv_ask(r->tid, r->line))
    {
    KERR("ERROR not sent to cloonix-lan: %s", r->line);
    clownix_free(r, __FUNCTION__);
    return NULL;
    }
  r->done = done;
  r->item = item;
  r->num = num;
  strncpy(r->name, name, MAX_NAME_LEN-1);
  strncpy(r->vhost, vhost, MAX_NAME_LEN-1);
  strncpy(r->lan, lan, MAX_NAME_LEN-1);
  CHAIN_IN(g_head_lanreq, r);
  g_qty_lanreq += 1;
  return r;
}

void msg_answered(int tid, int ko, char *line)
{
  t_lanreq *r = g_head_lanreq;
  while (r && (r->tid != tid))
    r = r->next;
  if (!r)
    KERR("ERROR cloonix-lan answers %s too late, or to nothing: %.200s",
         ko ? "KO" : "OK", line);
  else
    {
    g_silent_beats = 0;
    if (strcmp(line, r->line))
      KERR("ERROR cloonix-lan answers %.200s to %s", line, r->line);
    r->done(r, ko);
    lanreq_free(r);
    }
}

/* the endpoint of an add is being deleted, its delete says so */
static int add_endp_going(t_lanreq *r)
{
  if (r->item == item_cnt)
    return cnt_is_going(r->name);
  if (r->item == item_kvm)
    {
    t_vm *vm = cfg_get_vm(r->name);
    return ((!vm) || (vm->vm_poweroff_done) || (!kvm_eth(r->name, r->num)));
    }
  if (r->item == item_c2c)
    return c2c_is_going(r->name);
  return 0;
}

/* the leg a request was for, NULL when its item is gone, another of its name
   made since; a phy is found by its item, <interface>_<n> */
static t_leg *leg_of(t_lanreq *r)
{
  int phy = ((r->item == item_phya) || (r->item == item_phym));
  t_leg *l = phy ? leg_find(r->vhost, 0) : leg_find(r->name, r->num);
  return (l && (!strcmp(l->vhost, r->vhost))) ? l : NULL;
}

static void plug_done(t_lanreq *r, int ko)
{
  t_leg *l = leg_of(r);
  if (!lan_get_with_name(r->lan))
    {
    if (add_endp_going(r))
      KTRC("%s %s %d: the lan went with its endpoint while the add was in "
           "flight", r->lan, r->name, r->num);
    else
      {
      KERR("WARNING %s %s %d: the lan went away while the add was in "
           "flight, refusing the add instead of recreating it",
           r->lan, r->name, r->num);
      lan_history_dump(r->lan);
      }
    ko = 1;
    }
  if (r->item == item_c2c)
    c2c_chainlan_resp_add_lan(ko, r->name, r->num, r->vhost, r->lan);
  else if (l)
    leg_plugged(l, ko, r->lan);
  else
    KTRC("%s (ko=%d) answered after its free", r->line, ko);
}

static void unplug_done(t_lanreq *r, int ko)
{
  t_leg *l = leg_of(r);
  if (r->item == item_c2c)
    c2c_chainlan_resp_del_lan(ko, r->name, r->num, r->vhost, r->lan);
  else if (l)
    {
    leg_unplugged(l, ko, r->lan);
    /* the delete of its item goes on, that of a kvm has its beat */
    if (l->stopped && (r->item == item_nat))
      nat_left_lan(r->name);
    else if (l->stopped && (r->item == item_a2b))
      a2b_left_lan(r->name);
    else if (l->stopped && (r->item == item_tap))
      tap_left_lan(r->name);
    else if (l->stopped && ((r->item == item_phya) ||
                            (r->item == item_phym)))
      phy_left_lan(r->vhost);
    }
  else if (ko)
    KERR("ERROR %s refused after its free, the port may be left on the "
         "bridge", r->line);
}

/* the port of an eth is up in the namespace: it can be captured */
static void vhost_up_done(t_lanreq *r, int ko)
{
  t_cnt *cnt = find_cnt(r->name);
  if ((!cnt) && (!cfg_get_vm(r->name)))
    KTRC("%s answered after the object was deleted", r->line);
  else if (ko)
    KERR("ERROR vhost_up REFUSED for %s %d vhost %s", r->name, r->num,
         r->vhost);
  else
    {
    if (cnt)
      cnt_vhost_up(r->name, r->num, 1);
    else
      kvm_vhost_up(r->name, r->num, 1);
    snf_eth_born(r->name, r->num);
    }
}

static void tap_add_done(t_lanreq *r, int ko)
{
  tap_resp_msg_tap(ko, 1, r->name);
}

static void tap_del_done(t_lanreq *r, int ko)
{
  tap_resp_msg_tap(ko, 0, r->name);
}

static void phy_add_done(t_lanreq *r, int ko)
{
  phy_resp_msg_phy(ko, 1, r->name, r->num, r->vhost);
}

static void phy_del_done(t_lanreq *r, int ko)
{
  phy_resp_msg_phy(ko, 0, r->name, r->num, r->vhost);
}

static void lan_done(t_lanreq *r, int ko)
{
  if (ko)
    KERR("ERROR cloonix-lan refused %s", r->line);
}

/* why: NULL when it is done */
static void client_answer(t_lanreq *r, char *what, char *why)
{
  char reason[MAX_PATH_LEN];
  if (!why)
    send_status_ok(r->cli_llid, r->cli_tid, "ok");
  else
    {
    snprintf(reason, sizeof(reason), "%s: %s", what,
             (r->beats > CLIENT_MAX_BEATS) ? "no answer from cloonix-lan" :
             why);
    KERR("ERROR %s", reason);
    send_status_ko(r->cli_llid, r->cli_tid, reason);
    }
}

static void stp_done(t_lanreq *r, int ko)
{
  char what[MAX_PATH_LEN];
  snprintf(what, sizeof(what), "stp %s val=%d", r->lan, r->val);
  if (!ko)
    lan_stp_set(r->lan, r->val);
  client_answer(r, what, ko ? "KO from cloonix-lan" : NULL);
}

static void link_done(t_lanreq *r, int ko)
{
  char what[MAX_PATH_LEN];
  snprintf(what, sizeof(what), "link %s eth%d %s", r->name, r->num,
           r->val ? "up" : "down");
  client_answer(r, what, ko ? "KO from cloonix-lan" :
                (cnt_link_set(r->name, r->num, r->vhost, r->val) ?
                 "the cnt is gone meanwhile" : NULL));
}

int msg_send_add_lan_endp(int item, char *name, int num, char *vhost,
                          char *lan)
{
  return ask(plug_done, item, name, num, vhost, lan,
             "plug name=%s num=%d vhost=%s lan=%s isolated=%d", name, num,
             vhost, lan, (item == item_tap) || (item == item_nat)) ? 0 : -1;
}

int msg_send_del_lan_endp(int item, char *name, int num, char *vhost,
                          char *lan)
{
  t_lanreq *r = g_head_lanreq;
  while (r && ((r->done != unplug_done) || (r->num != num) ||
               strcmp(r->name, name) || strcmp(r->vhost, vhost) ||
               strcmp(r->lan, lan)))
    r = r->next;
  if (!lan_get_with_name(lan))
    KTRC("del of lan %s for %s %d: the lan is already gone", lan, name, num);
  else if (r)
    KERR("ERROR %s %d: a del of lan %s is already in flight", name, num, lan);
  else if (ask(unplug_done, item, name, num, vhost, lan,
               "unplug name=%s num=%d vhost=%s lan=%s", name, num, vhost, lan))
    return 0;
  return -1;
}

int msg_send_vhost_up(char *name, int num, char *vhost)
{
  return ask(vhost_up_done, 0, name, num, vhost, "",
             "vhost_up name=%s num=%d vhost=%s", name, num, vhost) ? 0 : -1;
}

int msg_send_add_tap(char *name, char *vhost, char *mac)
{
  return ask(tap_add_done, item_tap, name, 0, vhost, "",
             "add_tap name=%s vhost=%s mac=%s", name, vhost, mac) ? 0 : -1;
}

int msg_send_del_tap(char *name, char *vhost)
{
  return ask(tap_del_done, item_tap, name, 0, vhost, "",
             "del_tap name=%s vhost=%s", name, vhost) ? 0 : -1;
}

int msg_send_add_phy(char *name, char *vhost, char *mac, int num_macvlan)
{
  return ask(phy_add_done, 0, name, num_macvlan, vhost, "",
             "add_phy name=%s vhost=%s mac=%s num_macvlan=%d", name, vhost,
             mac, num_macvlan) ? 0 : -1;
}

int msg_send_del_phy(char *name, char *vhost, int num_macvlan)
{
  return ask(phy_del_done, 0, name, num_macvlan, vhost, "",
             "del_phy name=%s vhost=%s num_macvlan=%d", name, vhost,
             num_macvlan) ? 0 : -1;
}

int msg_send_port_mac(char *vhost, char *mac)
{
  return ask(lan_done, 0, "", 0, vhost, "", "port_mac vhost=%s mac=%s",
             vhost, mac) ? 0 : -1;
}

void msg_lan_add_name(char *lan)
{
  ask(lan_done, 0, "", 0, "", lan, "add_lan lan=%s", lan);
}

void msg_lan_del_name(char *lan)
{
  ask(lan_done, 0, "", 0, "", lan, "del_lan lan=%s", lan);
}

/* a client answered on the OK or KO of cloonix-lan, never before */
static void for_client(t_lanreq *r, int llid, int tid, int val)
{
  if (!r)
    send_status_ko(llid, tid, "not sent to cloonix-lan");
  else
    {
    r->cli_llid = llid;
    r->cli_tid = tid;
    r->val = val;
    }
}

void msg_lan_stp(int llid, int tid, char *lan, int val)
{
  for_client(ask(stp_done, 0, "", 0, "", lan, "stp_lan lan=%s val=%d", lan,
                 val), llid, tid, val);
}

/* the cable of a cnt eth: its veth on the side of cloonix-lan set down or up */
void msg_eth_link(int llid, int tid, char *name, int num, char *vhost,
                  int up)
{
  for_client(ask(link_done, item_cnt, name, num, vhost, "",
                 "vhost_link name=%s num=%d vhost=%s up=%d", name, num, vhost,
                 up), llid, tid, up);
}

static void timer_msg_beat(void *data)
{
  t_lanreq *next, *r;
  for (r = g_head_lanreq; r; r = next)
    {
    next = r->next;
    r->beats += 1;
    if (r->beats <= (r->cli_llid ? CLIENT_MAX_BEATS : LAN_MAX_BEATS))
      continue;
    KERR("ERROR cloonix-lan never answered in %d beats, taken as KO: %s",
         r->beats, r->line);
    r->done(r, 1);
    lanreq_free(r);
    }
  if (g_qty_lanreq == 0)
    g_silent_beats = 0;
  else if (++g_silent_beats == LAN_SILENT_BEATS)
    {
    /* the oldest request is the last: new ones go in at the head */
    for (r = g_head_lanreq; r->next; r = r->next);
    KERR("WARNING cloonix-lan slow: no answer for %d beats of 2 s, %d "
         "request(s) waiting, each taken as KO at %d, the oldest for %d "
         "beats: %s", LAN_SILENT_BEATS, g_qty_lanreq, LAN_MAX_BEATS,
         r->beats, r->line);
    }
  clownix_timeout_every(200, timer_msg_beat, NULL);
}

int msg_lanreq_exists_name(char *name)
{
  t_lanreq *r = g_head_lanreq;
  while (r && strcmp(r->name, name))
    r = r->next;
  return (r != NULL);
}

int msg_lanreq_get_qty(void)
{
  return g_qty_lanreq;
}

void msg_init(void)
{
  g_qty_lanreq = 0;
  g_head_lanreq = NULL;
  clownix_timeout_every(200, timer_msg_beat, NULL);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "lan_to_name.h"
#include "mactopo.h"
#include "msg.h"
#include "cnt.h"
#include "kvm.h"
#include "tap.h"
#include "phy.h"
#include "nat.h"
#include "a2b.h"
#include "leg.h"

void leg_init(t_leg *l, int item, char *name, int num, char *vhost,
              unsigned char *mac)
{
  memset(l, 0, sizeof(t_leg));
  l->item = item;
  strncpy(l->name, name, MAX_NAME_LEN-1);
  l->num = num;
  strncpy(l->vhost, vhost, MAX_NAME_LEN-1);
  if (mac)
    memcpy(l->mac, mac, 6);
}

t_leg *leg_find(char *name, int num)
{
  t_cnt *cnt = find_cnt(name);
  t_ethv_cnx *eth = kvm_eth(name, num);
  t_a2b *a2b = a2b_exists(name);
  t_tap *tap = tap_exists(name);
  t_phy *phy = phy_exists_vhost(name);
  t_nat *nat = nat_exists(name);
  if (cnt && (num >= 0) && (num < cnt->cnt.nb_tot_eth))
    return &(cnt->leg[num]);
  if (eth)
    return &(eth->leg);
  if (a2b && a2b_side_ok(a2b, num))
    return &(a2b->side[num].leg);
  if (tap && (num == 0))
    return &(tap->leg);
  if (phy && (num == 0))
    return &(phy->leg);
  if (nat && (num == 0))
    return &(nat->leg);
  return NULL;
}

/* its item is <interface>_<n>, mactopo and cloonix-lan know the interface */
static int is_phy(t_leg *l)
{
  return ((l->item == item_phya) || (l->item == item_phym));
}

static char *item_name(t_leg *l)
{
  return is_phy(l) ? l->vhost : l->name;
}

static int item_num(t_leg *l)
{
  return is_phy(l) ? 0 : l->num;
}

static char *said(t_leg *l)
{
  static char txt[2 * MAX_NAME_LEN];
  if ((l->item == item_cnt) || (l->item == item_kvm))
    snprintf(txt, sizeof(txt), "%s eth%d", l->name, l->num);
  else if (l->item == item_a2b)
    snprintf(txt, sizeof(txt), "%s %s side %s", a2b_kind(a2b_exists(l->name)),
             l->name, a2b_side_word(l->name, l->num));
  else
    snprintf(txt, sizeof(txt), "%s%s", is_phy(l) ? "phy " : "",
             item_name(l));
  return txt;
}

static void lan_forget(t_leg *l)
{
  lan_del_name(l->lan_added, item_name(l), item_num(l));
  memset(l->lan_added, 0, MAX_NAME_LEN);
}

void leg_plug(t_leg *l, int llid, int tid, char *lan)
{
  char err[MAX_PATH_LEN];
  memset(err, 0, MAX_PATH_LEN);
  if (l->stopped)
    {
    KERR("WARNING plug %s %s refused: its delete is running", said(l), lan);
    send_status_ko(llid, tid, "its delete is running");
    }
  else if (l->lan_added[0])
    KERR_WARN_KO(&llid, &tid, "%s is already cabled to lan %s, %s asked",
                 said(l), l->lan_added, lan);
  else
    {
    strncpy(l->lan_added, lan, MAX_NAME_LEN-1);
    lan_add_name(lan, item_name(l), item_num(l));
    if (mactopo_add_req(l->item, l->name, l->num, lan, l->vhost, l->mac, err))
      {
      KERR("ERROR %s %s: %s", said(l), lan, err);
      send_status_ko(llid, tid, err);
      lan_forget(l);
      }
    else if (msg_send_add_lan_endp(l->item, l->name, l->num, l->vhost, lan))
      {
      KERR("ERROR %s: the add of lan %s could not be sent to cloonix-lan",
           said(l), lan);
      send_status_ko(llid, tid, "msg_send_add_lan_endp error");
      mactopo_del_req(l->item, l->name, l->num, lan);
      lan_forget(l);
      }
    else
      {
      l->wait += 1;
      l->llid = llid;
      l->tid = tid;
      }
    }
}

/* the del-port is queued before the del-br of a lan left empty */
static int out_of_lan(t_leg *l)
{
  int ko;
  mactopo_del_req(l->item, l->name, l->num, l->lan_added);
  ko = msg_send_del_lan_endp(l->item, l->name, l->num, l->vhost,
                             l->lan_added);
  if (ko)
    memset(l->lan, 0, MAX_NAME_LEN);
  else
    l->wait += 1;
  lan_forget(l);
  return ko;
}

void leg_unplug(t_leg *l, int llid, int tid, char *lan)
{
  if (l->stopped)
    {
    KERR("WARNING unplug %s %s refused: its delete is running", said(l), lan);
    send_status_ko(llid, tid, "its delete is running");
    }
  else if (!utils_unplug_answered(llid, tid, item_name(l), item_num(l),
                                  l->lan, lan))
    {
    if (out_of_lan(l))
      KERR_KO(&llid, &tid, "%s: the del of lan %s could not be sent to "
              "cloonix-lan", said(l), lan);
    else
      {
      l->llid = llid;
      l->tid = tid;
      }
    }
}

void leg_leave(t_leg *l)
{
  l->stopped = 1;
  /* a plug in flight is refused, an unplug is done */
  if (l->llid && l->lan_added[0])
    {
    KERR("WARNING %s: deleted while its plug to lan %s was in flight, the "
         "plug is refused", said(l), l->lan_added);
    utils_send_status_ko(&(l->llid), &(l->tid),
                         "deleted while the plug was in flight");
    }
  else
    utils_send_status_ok(&(l->llid), &(l->tid));
  if (l->lan_added[0] && out_of_lan(l))
    KERR("ERROR %s: the del of its lan could not be sent, deleting it anyway",
         said(l));
}

void leg_free(t_leg *l)
{
  if (l->lan_added[0])
    KERR("WARNING %s is freed while still cabled to lan %s, telling the mac "
         "topology and cloonix-lan", said(l), l->lan_added);
  leg_leave(l);
}

void leg_plugged(t_leg *l, int is_ko, char *lan)
{
  mactopo_add_resp(!is_ko, l->item, l->name, l->num, lan);
  if (l->wait <= 0)
    KERR("ERROR %s: an add of lan %s answered, none is waited for", said(l),
         lan);
  l->wait -= 1;
  if (!l->lan_added[0])
    KTRC("%s: the add of lan %s (ko=%d) answered in its delete", said(l), lan,
         is_ko);
  else if (is_ko)
    {
    KERR_KO(&(l->llid), &(l->tid), "%s: the add of lan %s was refused",
            said(l), lan);
    mactopo_del_req(l->item, l->name, l->num, l->lan_added);
    lan_forget(l);
    }
  else
    {
    strncpy(l->lan, lan, MAX_NAME_LEN-1);
    utils_send_status_ok(&(l->llid), &(l->tid));
    }
  cfg_hysteresis_send_topo_info();
}

void leg_unplugged(t_leg *l, int is_ko, char *lan)
{
  mactopo_del_resp(l->item, l->name, l->num, lan);
  if (l->wait <= 0)
    KERR("ERROR %s: a del of lan %s answered, none is waited for", said(l),
         lan);
  l->wait -= 1;
  memset(l->lan, 0, MAX_NAME_LEN);
  if (is_ko)
    KERR_KO(&(l->llid), &(l->tid), "%s: the del of lan %s was refused",
            said(l), lan);
  else
    utils_send_status_ok(&(l->llid), &(l->tid));
  cfg_hysteresis_send_topo_info();
}

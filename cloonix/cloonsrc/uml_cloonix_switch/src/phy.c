/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>
#include <net/if_arp.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "phy.h"
#include "msg.h"
#include "lan_to_name.h"
#include "snf.h"
#include "ack_pending.h"

static t_phy *g_head_phy;
static int g_nb_phy;

static t_phy *find_phy(char *name, int num)
{
  t_phy *cur = g_head_phy;
  while (cur && (strcmp(cur->name, name) || (cur->num_macvlan != num)))
    cur = cur->next;
  return cur;
}

t_phy *phy_exists_vhost(char *name)
{
  t_phy *cur = g_head_phy;
  while (cur && strcmp(cur->leg.vhost, name))
    cur = cur->next;
  return cur;
}

/* 0 for an absorbed one, else the first macvlan free on that interface */
static int find_num_macvlan(char *name, int type)
{
  int num = 0;
  if ((type == endp_type_phyms) || (type == endp_type_phymv))
    for (num = 1; find_phy(name, num); num++);
  return num;
}

static void free_phy(t_phy *cur)
{
  snf_set(cur->leg.vhost, 0, 0);
  cfg_free_obj_id(cur->phy_id);
  leg_free(&(cur->leg));
  CHAIN_OUT(g_head_phy, cur);
  g_nb_phy -= 1;
  free(cur);
  cfg_hysteresis_send_topo_info();
}

/* cloonix-lan took it or gave it back, or could not */
void phy_resp_msg_phy(int is_ko, int is_add,
                          char *name, int num, char *vhost)
{
  t_phy *cur = phy_exists_vhost(vhost);
  if (!cur)
    KERR("ERROR phy answer for %s %d (%s): no such vhost", name, num, vhost);
  else
    {
    if (is_ko)
      KERR_KO(&(cur->llid), &(cur->tid),
              "phy %s %d (%s): %s refused by cloonix-lan (ko %d)",
              name, num, vhost, is_add ? "add" : "del", is_ko);
    else
      utils_send_status_ok(&(cur->llid), &(cur->tid));
    if ((!is_add) || is_ko)
      free_phy(cur);
    }
}

t_phy *phy_get_first(int *nb_phy)
{
  *nb_phy = g_nb_phy;
  return g_head_phy;
}

static int sys_net_has(char *name, char *file)
{
  char path[MAX_PATH_LEN];
  struct stat sb;
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1, "/sys/class/net/%s/%s", name, file);
  return (lstat(path, &sb) == 0);
}

/* A wifi interface in station mode carries only its own mac. */
static int phy_is_wireless(char *name)
{
  return sys_net_has(name, "phy80211");
}

/* 0 if the host interface can be a phy, else 1 and why not. Any ethernet
   interface named, listed (a nic) or not: veth, vlan, bridge, bond. */
int phy_unfit(char *name, int absorb, char *why)
{
  char path[MAX_PATH_LEN], master[MAX_PATH_LEN], *kind = NULL;
  int len, type = -1;
  FILE *fh;
  memset(why, 0, MAX_PATH_LEN);
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1, "/sys/class/net/%s/type", name);
  fh = fopen(path, "r");
  if (fh)
    {
    if (fscanf(fh, "%d", &type) != 1)
      type = -1;
    fclose(fh);
    }
  snprintf(path, MAX_PATH_LEN-1, "/sys/class/net/%s/master", name);
  len = readlink(path, master, MAX_PATH_LEN-1);
  master[(len > 0) ? len : 0] = 0;
  if (sys_net_has(name, "bridge"))
    kind = "a bridge";
  else if (sys_net_has(name, "bonding"))
    kind = "a bond";
  if (!sys_net_has(name, "."))
    snprintf(why, MAX_PATH_LEN-1, "no host interface of that name");
  else if (type != ARPHRD_ETHER)
    snprintf(why, MAX_PATH_LEN-1, "not an ethernet interface (type %d)",
             type);
  else if (len > 0)
    snprintf(why, MAX_PATH_LEN-1, "already a port of %s",
             strrchr(master, '/') ? strrchr(master, '/') + 1 : master);
  else if (absorb && kind)
    snprintf(why, MAX_PATH_LEN-1, "%s stays on the host, --macvlan takes it",
             kind);
  return (why[0] != 0);
}

void phy_add(int llid, int tid, char *name, int type)
{
  t_phy *cur = find_phy(name, 0);
  int num_macvlan = find_num_macvlan(name, type);
  char mac[MAX_NAME_LEN];
  char vhost[MAX_NAME_LEN], use[MAX_PATH_LEN];

  /* the item is <name>_<n>: a name no other item may have */
  memset(vhost, 0, MAX_NAME_LEN);
  snprintf(vhost, MAX_NAME_LEN-1, "%s_%d", name, num_macvlan);
  if ((type != endp_type_phyas) && (type != endp_type_phyav) &&
      (type != endp_type_phyms) && (type != endp_type_phymv))
    {
    KERR("ERROR add phy %s refused: %d is not a phy type", name, type);
    send_status_ko(llid, tid, "Bad type");
    }
  else if ((cur) && ((type == endp_type_phyas) || (type == endp_type_phyav)))
    {
    KERR("WARNING add phy %s refused: that interface is already taken",
         name);
    send_status_ko(llid, tid, "Exists already");
    }
  else if (cur)
    {
    send_status_ko(llid, tid, "Bad type");
    KERR("WARNING add phy %s refused: taken already whole, no macvlan on it",
         name);
    }
  else if (cfg_name_is_taken(vhost, use))
    {
    KERR("WARNING add phy %s refused: its item would be %s, but %s",
         name, vhost, use);
    send_status_ko(llid, tid, use);
    }
  /* the interface takes the name of its item in the net */
  else if (strlen(vhost) > 15)
    {
    snprintf(use, MAX_PATH_LEN-1, "%s, its name in the net, is over the 15 "
             "chars of an interface: ip link set %s name <shorter>", vhost,
             name);
    KERR("WARNING add phy %s refused: %s", name, use);
    send_status_ko(llid, tid, use);
    }
  else
    {
    if (phy_is_wireless(name))
      KERR("WARNING add phy %s is a wifi interface: a station carries only "
           "its own mac, so the guests' frames go out and nothing comes "
           "back. Use a nat to give them the web, unless this radio is an "
           "ap or a 4-address link", name);
    cur = (t_phy *) malloc(sizeof(t_phy));
    if (!cur)
      KOUT("ERROR add phy %s: out of memory", name);
    memset(cur, 0, sizeof(t_phy));
    strncpy(cur->name, name, MAX_NAME_LEN-1);
    cur->phy_id = cfg_alloc_obj_id();
    cur->llid = llid;
    cur->tid = tid;
    cur->num_macvlan = num_macvlan;
    cur->endp_type = type;
    utils_random_mac(cur->mac_addr, cur->phy_id, mac);
    leg_init(&(cur->leg), num_macvlan ? item_phym : item_phya, name,
             num_macvlan, vhost, cur->mac_addr);
    CHAIN_IN(g_head_phy, cur);
    g_nb_phy += 1;
    cfg_hysteresis_send_topo_info();
    if (msg_send_add_phy(name, vhost, mac, num_macvlan))
      {
      KERR_KO(&(cur->llid), &(cur->tid),
              "phy %s: the add could not be sent to cloonix-lan", name);
      free_phy(cur);
      }
    }
}

/* 1 while a request on it is in flight, -1 no phy of that vhost, 0 free */
int phy_busy(char *name)
{
  t_phy *cur = phy_exists_vhost(name);
  if (!cur)
    return -1;
  return (cur->llid || cur->leg.wait || cur->del_sent);
}

void phy_left_lan(char *name)
{
  t_phy *cur = phy_exists_vhost(name);
  if (cur->leg.wait)
    return;
  cur->del_sent = 1;
  if (msg_send_del_phy(cur->name, name, cur->num_macvlan))
    {
    KERR_KO(&(cur->llid), &(cur->tid),
            "phy %s: the del could not be sent to cloonix-lan", name);
    free_phy(cur);
    }
}

void phy_del(int llid, int tid, char *name)
{
  t_phy *cur = phy_exists_vhost(name);
  if (phy_busy(name))
    {
    /* no client: the del all, it asks again */
    if (llid)
      del_when_free(llid, tid, name, "phy", phy_busy, phy_del);
    return;
    }
  cur->llid = llid;
  cur->tid = tid;
  snf_set(name, 0, 0);
  leg_leave(&(cur->leg));
  phy_left_lan(name);
}

void phy_topo_endp_push(void)
{
  t_phy *cur;
  for (cur = g_head_phy; cur; cur = cur->next)
    if (cur->leg.lan[0])
      cfg_topo_endp_push(cur->leg.vhost, 0, cur->endp_type, cur->leg.lan);
}

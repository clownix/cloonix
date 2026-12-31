/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "hop_event.h"
#include "lan_to_name.h"
#include "mactopo.h"
#include "a2b.h"
#include "msg.h"
#include "event_subscriber.h"

/* a line for trace lan, nothing when nobody subscribes */
#define LAN_TRC(lan, fmt, a...) \
  event_trace_fmt(trace_kind_lan, lan, fmt, ## a)

typedef struct t_item_mactopo
{
  int item_type;
  char name[MAX_NAME_LEN];
  int num;
  char lan[MAX_NAME_LEN];
  char vhost[MAX_NAME_LEN];
  char mac[MAX_NAME_LEN];
  unsigned long req_ms;
  struct t_item_mactopo *prev;
  struct t_item_mactopo *next;
} t_item_mactopo;

static t_item_mactopo *g_head_topo;

static t_item_mactopo *find_cur(char *name, int num)
{
  t_item_mactopo *cur = g_head_topo;
  while (cur && (strcmp(name, cur->name) || (num != cur->num)))
    cur = cur->next;
  return cur;
}

static t_item_mactopo *phym_on_lan(char *lan)
{
  t_item_mactopo *cur = g_head_topo;
  while (cur && ((cur->item_type != item_phym) || strcmp(lan, cur->lan)))
    cur = cur->next;
  return cur;
}

int mactopo_macvlan_on(char *lan)
{
  return (phym_on_lan(lan) != NULL);
}

/* the macvlan of lan, or that across an a2b with a side on lan */
static t_item_mactopo *find_lan_phym(char *lan)
{
  t_item_mactopo *cur, *phym = phym_on_lan(lan);
  t_a2b *a2b;
  for (cur = g_head_topo; cur && (!phym); cur = cur->next)
    if ((cur->item_type == item_a2b) && (!strcmp(lan, cur->lan)) &&
        ((a2b = a2b_exists(cur->name)) != NULL) &&
        (!a2b->sat) && (!a2b->lte) && (!a2b->bt))
      phym = phym_on_lan(a2b->side[!(cur->num)].leg.lan_added);
  return phym;
}

static void alloc_cur(int item_type, char *name, int num,
                      char *lan, char *vhost, char *mac)
{
  t_item_mactopo *cur;
  cur = (t_item_mactopo *) malloc(sizeof(t_item_mactopo));
  memset(cur, 0, sizeof(t_item_mactopo));
  cur->item_type = item_type;
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->num = num;
  strncpy(cur->lan, lan, MAX_NAME_LEN-1);
  if (vhost)
    strncpy(cur->vhost, vhost, MAX_NAME_LEN-1);
  strncpy(cur->mac, mac, MAX_NAME_LEN-1);
  cur->req_ms = cloonix_get_msec();
  LAN_TRC(lan, "plug of %s %d asked", name, num);
  CHAIN_IN(g_head_topo, cur);
}

static void free_cur(t_item_mactopo *cur)
{
  CHAIN_OUT(g_head_topo, cur);
  free(cur);
}

/* the endpoints of a type on lan */
static int type_exists_with_lan(char *lan, int type)
{
  int result = 0;
  t_item_mactopo *cur = g_head_topo;
  while (cur)
    {
    if ((!strcmp(cur->lan, lan)) && (cur->item_type == type))
      result += 1;
    cur = cur->next;
    }
  return result;
}

static int guests_on_lan(char *lan)
{
  return (type_exists_with_lan(lan, item_cnt) +
          type_exists_with_lan(lan, item_kvm) +
          type_exists_with_lan(lan, item_a2b));
}

/* what a macvlan phy, which takes the mac of its one guest, cannot have
   beside it on lan */
static char *macvlan_blocker(char *lan)
{
  if (type_exists_with_lan(lan, item_tap))
    return "a tap";
  if (type_exists_with_lan(lan, item_phya))
    return "an absorbed phy";
  if (type_exists_with_lan(lan, item_phym))
    return "a macvlan phy";
  if (type_exists_with_lan(lan, item_nat))
    return "a nat";
  if (type_exists_with_lan(lan, item_c2c))
    return "a c2c";
  return NULL;
}
  
/* the first cnt or kvm with a mac on lan, none for no lan */
static t_item_mactopo *vm_cnt_on_lan(char *lan)
{
  t_item_mactopo *cur = g_head_topo;
  if (!strlen(lan))
    return NULL;
  while (cur)
    {
    if (((cur->item_type == item_cnt) || (cur->item_type == item_kvm)) &&
        (!strcmp(cur->lan, lan)) && (strlen(cur->mac)))
      break;
    cur = cur->next;
    }
  return cur;
}

/* the mac across an a2b, else on its own side; none for a side not yet
   on its lan, a sat, an lte or a bt (no single other side) */
static t_item_mactopo *get_lan_a2b_vm_cnt_mac(char *a2b_name, int a2b_num)
{
  t_a2b *a2b = a2b_exists(a2b_name);
  t_item_mactopo *cur = NULL;
  if (a2b && (!a2b->sat) && (!a2b->lte) && (!a2b->bt))
    {
    cur = vm_cnt_on_lan(a2b->side[!a2b_num].leg.lan_added);
    if (cur == NULL)
      cur = vm_cnt_on_lan(a2b->side[a2b_num].leg.lan_added);
    }
  return cur;
}

/* the mac of a cnt or kvm on lan, or across an a2b side on lan */
static char *get_vm_cnt_mac(char *lan)
{
  t_item_mactopo *cur_a2b, *cur = g_head_topo;
  char *result = NULL;
  while(cur)
    {
    if ((cur->item_type == item_a2b) && (!strcmp(cur->lan, lan)))
      {
      cur_a2b = get_lan_a2b_vm_cnt_mac(cur->name, cur->num);
      if (cur_a2b)
        {
        result = cur_a2b->mac;
        break;
        }
      }
    else if (((cur->item_type == item_cnt) || (cur->item_type == item_kvm)) &&
             (!strcmp(cur->lan, lan)) && (strlen(cur->mac)))
      {
      result = cur->mac;
      break;
      }
    cur = cur->next;
    }
  return result;
}

static void macvlan_change(t_item_mactopo *cur, int item_type, char *lan)
{
  t_item_mactopo *cur_a2b, *cur_phym = find_lan_phym(lan);
  if (cur_phym)
    {
    if ((item_type == item_cnt) || (item_type == item_kvm))
      {
      if (msg_send_port_mac(cur_phym->vhost, cur->mac))
        KERR("ERROR lan %s: mac %s of %s not sent to the macvlan %s", lan,
             cur->mac, cur->vhost, cur_phym->vhost);
      else
        {
        memset(cur_phym->mac, 0, MAX_NAME_LEN);
        strncpy(cur_phym->mac, cur->mac, MAX_NAME_LEN-1);
        }
      }
    else if (item_type == item_a2b)
      {
      cur_a2b = get_lan_a2b_vm_cnt_mac(cur->name, cur->num);
      if (cur_a2b)
        {
        if (msg_send_port_mac(cur_phym->vhost, cur_a2b->mac))
          KERR("ERROR lan %s: mac %s of an a2b not sent to the macvlan %s",
               lan, cur_a2b->mac, cur_phym->vhost);
        else
          {
          memset(cur_phym->mac, 0, MAX_NAME_LEN);
          strncpy(cur_phym->mac, cur_a2b->mac, MAX_NAME_LEN-1);
          }
        }
      }
    else
      KOUT("ERROR mac topology: item type %d unknown", item_type);
    }
}

static int check_add_req(int item_type, char *name, int num, char *lan,
                         char *vhost, unsigned char *mac_addr, char *err,
                         char *mac)
{
  int result = -1;
  memset(mac, 0, MAX_PATH_LEN);
  memset(err, 0, MAX_PATH_LEN);
  if ((!name) || (strlen(name) == 0) || (strlen(name) >= MAX_NAME_LEN))
    KOUT("ERROR mac topology add with a bad name");
  if ((!lan) || (strlen(lan) == 0) || (strlen(lan) >= MAX_NAME_LEN))
    KOUT("ERROR mac topology add of %s with a bad lan", name);
  if ((item_type == item_cnt)  ||
      (item_type == item_kvm)  ||
      (item_type == item_phym) ||
      (item_type == item_phya) ||
      (item_type == item_tap))
    { 
    if (!mac_addr)
      KOUT("ERROR mac topology add of %s %d without its mac", name, num);
    if ((!vhost) || (strlen(vhost) == 0))
      KOUT("ERROR mac topology add of %s %d without its vhost", name, num);
    sprintf(mac,"%02X:%02X:%02X:%02X:%02X:%02X",
            mac_addr[0] & 0xFF, mac_addr[1] & 0xFF, mac_addr[2] & 0xFF,
            mac_addr[3] & 0xFF, mac_addr[4] & 0xFF, mac_addr[5] & 0xFF);
    } 
  if (find_cur(name, num))
    {
    snprintf(err, MAX_PATH_LEN-1, "Record %s %d exists", name, num);
    KERR("ERROR %s %d lan exists, %s cannot be added",name, num, lan);
    }
  else
    {
    result = 0;
    }
  return result;
}

void mactopo_del_req(int item_type, char *name, int num, char *lan)
{
  t_item_mactopo *cur = find_cur(name, num);
  if (!cur)
    KERR("ERROR mac topology del of %s %d lan %s: no such endpoint", name, num,
         lan);
  else
    {
    if (strcmp(lan, cur->lan))
      KERR("ERROR mac topology del of %s %d lan %s: it is on lan %s", name,
           num, lan, cur->lan);
    if (cur->item_type != item_type)
      KERR("ERROR mac topology del of %s %d: type %d recorded, %d asked", name,
           num, cur->item_type, item_type);
    LAN_TRC(cur->lan, "unplug of %s %d asked, %lu ms after its plug", name,
            num, cloonix_get_msec() - cur->req_ms);
    free_cur(cur);
    }
}

void mactopo_del_resp(int item_type, char *name, int num, char *lan)
{
  t_item_mactopo *cur = find_cur(name, num);
  if (cur)
    KERR("WARNING mac topology del of %s %d lan %s answered, it is plugged "
         "again", name, num, lan);
  else
    LAN_TRC(lan, "unplug of %s %d made", name, num);
}

int mactopo_test_exists(char *name, int num)
{
  return (find_cur(name, num) != NULL);
}

int mactopo_add_req(int item_type, char *name, int num, char *lan,
                    char *vhost, unsigned char *mac_addr, char *err)
{
  int result = -1;
  char mac[MAX_PATH_LEN];
  if (check_add_req(item_type, name, num, lan, vhost, mac_addr, err, mac))
    {
    result = -1;
    }
  else if (item_type == item_phym)
    {
    if (macvlan_blocker(lan))
      snprintf(err, MAX_PATH_LEN-1, "lan %s has %s, a macvlan phy takes "
               "the mac of one guest and has nothing else beside it", lan,
               macvlan_blocker(lan));
    else if (guests_on_lan(lan) > 1)
      snprintf(err, MAX_PATH_LEN-1, "lan %s has %d guests, a macvlan phy "
               "takes the mac of one", lan, guests_on_lan(lan));
    if (err[0])
      KERR("ERROR %s %d refused: %s", name, num, err);
    else
      {
      alloc_cur(item_type, name, num, lan, vhost, mac);
      result = 0;
      }
    }
  else if ((item_type == item_tap)  ||
           (item_type == item_phya) ||
           (item_type == item_nat)  ||
           (item_type == item_c2c))
    {
    if (type_exists_with_lan(lan, item_phym))
      {
      snprintf(err, MAX_PATH_LEN-1, "lan %s has a macvlan phy, which has "
               "nothing but its one guest beside it", lan);
      KERR("ERROR %s %d refused: %s", name, num, err);
      }
    else
      {
      alloc_cur(item_type, name, num, lan, vhost, mac);
      result = 0;
      }
    }
  else if ((item_type == item_cnt)  ||
           (item_type == item_kvm)  ||
           (item_type == item_a2b))
    {
    if ((type_exists_with_lan(lan, item_phym)) && (guests_on_lan(lan)))
      {
      snprintf(err, MAX_PATH_LEN-1, "lan %s has a macvlan phy and its one "
               "guest already", lan);
      KERR("ERROR %s %d refused: %s", name, num, err);
      }
    else
      {
      alloc_cur(item_type, name, num, lan, vhost, mac);
      result = 0;
      }
    }
  else
    {
    KOUT("ERROR mac topology add: item type %d unknown", item_type);
    }
  return result;
}

void mactopo_add_resp(int is_ok, int item_type, char *name, int num, char *lan)
{
  t_item_mactopo *cur = find_cur(name, num);
  char *mac;
  if (!cur)
    {
    KTRC("mac topology add for %s %d on lan %s: the endpoint is gone",
         name, num, lan);
    LAN_TRC(lan, "plug of %s %d answered (ok=%d) after its unplug", name,
            num, is_ok);
    }
  else
    {
    LAN_TRC(lan, "plug of %s %d %s after %lu ms", name, num,
            is_ok ? "made" : "REFUSED by cloonix-lan", cloonix_get_msec() - cur->req_ms);
    if (strcmp(lan, cur->lan))
      KERR("ERROR mac topology add of %s %d lan %s answered: it is on lan %s",
           name, num, lan, cur->lan);
    if (cur->item_type != item_type)
      KERR("ERROR mac topology add of %s %d answered: type %d recorded, %d "
           "asked", name, num, cur->item_type, item_type);
    if (is_ok == 0)
      KERR("ERROR cloonix-lan refused the add of %s %d to lan %s: the endpoint is "
           "cabled to nothing", name, num, lan);
    else if ((item_type == item_tap)  ||
             (item_type == item_c2c)  ||
             (item_type == item_nat)  ||
             (item_type == item_phya))
      {
      }
    else if (item_type == item_phym)
      {
      mac = get_vm_cnt_mac(lan);
      if (mac)
        {
        if (msg_send_port_mac(cur->vhost, mac))
          KERR("ERROR lan %s: mac %s not sent to the macvlan %s", lan, mac,
               cur->vhost);
        else
          {
          memset(cur->mac, 0, MAX_NAME_LEN);
          strncpy(cur->mac, mac, MAX_NAME_LEN-1);
          }
        }
      }
    else if ((item_type == item_cnt)  ||
             (item_type == item_kvm)  ||
             (item_type == item_a2b))
      {
      macvlan_change(cur, item_type, lan);
      }
    else
      KERR("ERROR mac topology add answered: item type %d unknown", item_type);
    }
}

void mactopo_init(void)
{
  g_head_topo = NULL;
}


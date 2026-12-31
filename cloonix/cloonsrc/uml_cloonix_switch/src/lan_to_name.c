/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "msg.h"
#include "lan_to_name.h"
#include "event_subscriber.h"

typedef struct t_bij_elem
{
  char name[MAX_NAME_LEN];
  int idx;
  int nb_users;
  /* stp on, for dump commands; gone with the lan */
  int stp;
} t_bij_elem;
static int glob_total_elems;
static t_bij_elem *tab_elems[MAX_LAN];

static int get_hash_of_id(int len, void *ident)
{
  int i, result;
  short *short_ident = (short *) ident;
  char *char_ident;
  short last;
  short hash = 0;
  if (len < 1)
    KOUT("ERROR lan hash of an empty name");
  else if (len == 1)
    {
    char_ident = (char *) ident;
    result = (*char_ident & 0x3FFF) + 1;
    }
  else
    {
    for (i=0; i<(len/2); i++)
      hash ^= short_ident[i];
    if (len%2)
      {
      char_ident = (char *) ident;
      last = (short) (char_ident[len - 1] & 0xFF);
      hash ^= last;
      }
    result = (hash & 0x3FFF) + 1;
    }
  return result;
}

static int find_elem_with_name(char *name)
{
  int result = 0;
  int i, index, idx;
  idx = get_hash_of_id(strlen(name), (void *)name);
  for (i = idx; i < idx + MAX_LAN; i++)
    {
    index = i;
    if (index >= MAX_LAN)
      {
      index -= MAX_LAN;
      if (index == 0)
        index = 1;
      }
    if ((index<=0) || (index>=MAX_LAN))
      KOUT("ERROR lan index %d out of range", index);
    if ((tab_elems[index]) &&
        (!strcmp(tab_elems[index]->name, name)))
      {
      result = index;  
      break;
      }
    }
  return result;
}

static int find_free_idx_for_name(char *name)
{
  int idx, count = 0;
  if ((!name) || (!name[0]) || (strlen(name) >= MAX_NAME_LEN))
    KOUT("ERROR lan index asked for a bad name");
  idx = get_hash_of_id(strlen(name), (void *)name);
  while(tab_elems[idx])
    {
    count++;
    if (count == MAX_LAN)
      KOUT("ERROR lan table full: %d lans", MAX_LAN);
    idx++;
    if (idx == MAX_LAN)
      idx = 1;
    }
  return idx;
}

#define NB_LAN_HISTORY 64

typedef struct t_lan_event
{
  char name[MAX_NAME_LEN];
  char what[MAX_NAME_LEN+16];
  int users;
  unsigned long at_ms;
} t_lan_event;

static t_lan_event g_lan_history[NB_LAN_HISTORY];
static int g_lan_history_idx;

static void lan_history_add(char *name, char *what, int nb_users)
{
  t_lan_event *ev = &(g_lan_history[g_lan_history_idx]);
  memset(ev, 0, sizeof(t_lan_event));
  strncpy(ev->name, name, MAX_NAME_LEN-1);
  strncpy(ev->what, what, sizeof(ev->what)-1);
  ev->users = nb_users;
  ev->at_ms = cloonix_get_msec();
  g_lan_history_idx = (g_lan_history_idx + 1) % NB_LAN_HISTORY;
  if (!strcmp(what, "BORN"))
    event_trace_fmt(trace_kind_lan, name, "made");
  else if (!strcmp(what, "DIED"))
    event_trace_fmt(trace_kind_lan, name, "gone");
  else
    event_trace_fmt(trace_kind_lan, name, "%s, %d now", what, nb_users);
}

static int lan_history_match(int i, char *name)
{
  int idx = (g_lan_history_idx + i) % NB_LAN_HISTORY;
  return (g_lan_history[idx].name[0] &&
          !strcmp(g_lan_history[idx].name, name));
}

/* the last NB_LAN_DUMP events of the lan */
#define NB_LAN_DUMP 8
void lan_history_dump(char *name)
{
  unsigned long now = cloonix_get_msec();
  int i, idx, passed = 0, nb = 0, skip = 0;
  t_lan_event *ev;
  for (i=0; i<NB_LAN_HISTORY; i++)
    skip += lan_history_match(i, name);
  if (!skip)
    KERR("WARNING lan %s history: nothing in the last %d lan events",
         name, NB_LAN_HISTORY);
  skip = (skip > NB_LAN_DUMP) ? (skip - NB_LAN_DUMP) : 0;
  for (i=0; i<NB_LAN_HISTORY; i++)
    {
    if (!lan_history_match(i, name))
      continue;
    if (skip)
      {
      skip -= 1;
      continue;
      }
    idx = (g_lan_history_idx + i) % NB_LAN_HISTORY;
    ev = &(g_lan_history[idx]);
    /* one block: the first line is gated, the others follow it */
    if (nb == 0)
      KERR_HEAD(passed, "WARNING lan %s history: %s (users=%d) %lu ms ago",
                name, ev->what, ev->users, now - ev->at_ms);
    else
      KERR_MORE(passed, "WARNING lan %s history: %s (users=%d) %lu ms ago",
                name, ev->what, ev->users, now - ev->at_ms);
    nb += 1;
    }
}

int lan_add_name(char *name, char *item_name, int item_num)
{
  int idx;
  t_bij_elem *target;
  char what[MAX_NAME_LEN+16];
  if ((!name) || (!name[0]) || (strlen(name) >= MAX_NAME_LEN))
    KOUT("ERROR lan add of a bad name");
  idx = find_elem_with_name(name);
  if (!idx)
    {
    idx = find_free_idx_for_name(name);
    target = (t_bij_elem *) clownix_malloc(sizeof(t_bij_elem), 20);
    memset(target, 0, sizeof(t_bij_elem));
    target->idx = idx;
    strcpy(target->name, name);
    tab_elems[idx] = target;
    glob_total_elems++;
    if (glob_total_elems >= MAX_LAN)
      KOUT("ERROR lan table full: %d lans", MAX_LAN);
    msg_lan_add_name(name);
    lan_history_add(name, "BORN", 0);
    }
  else
    target = tab_elems[idx];
  target->nb_users += 1;
  snprintf(what, sizeof(what), "%s %d joined", item_name, item_num);
  lan_history_add(name, what, target->nb_users);
  return idx;
}

void lan_del_name(char *name, char *item_name, int item_num)
{
  int target_idx;
  char what[MAX_NAME_LEN+16];
  if ((!name) || (!name[0]) || (strlen(name) >= MAX_NAME_LEN))
    KOUT("ERROR lan del of a bad name");
  target_idx = find_elem_with_name(name);
  if (target_idx)
    {
    if (tab_elems[target_idx]->nb_users <= 0)
      KOUT("ERROR lan %s del with %d users", name,
           tab_elems[target_idx]->nb_users);
    tab_elems[target_idx]->nb_users -= 1;
    snprintf(what, sizeof(what), "%s %d left", item_name, item_num);
    lan_history_add(name, what, tab_elems[target_idx]->nb_users);
    if (tab_elems[target_idx]->nb_users == 0)
      {
      lan_history_add(name, "DIED", 0);
      clownix_free(tab_elems[target_idx], __FUNCTION__);
      tab_elems[target_idx] = NULL;
      glob_total_elems--;
      if (glob_total_elems < 0)
        KOUT("ERROR lan count below zero");
      msg_lan_del_name(name);
      }
    }
}

/* a name as a client gives it: empty or too long, no lan has it */
int lan_get_with_name(char *name)
{
  if ((!name[0]) || (strlen(name) >= MAX_NAME_LEN))
    return 0;
  return find_elem_with_name(name);
}

void lan_stp_set(char *name, int val)
{
  int idx = find_elem_with_name(name);
  if (idx)
    tab_elems[idx]->stp = val;
}

/* the lans with a spanning tree */
int lan_stp_names(char names[][MAX_NAME_LEN], int max)
{
  int i, nb = 0;
  for (i = 0; (i < MAX_LAN) && (nb < max); i++)
    if ((tab_elems[i]) && (tab_elems[i]->stp))
      {
      memset(names[nb], 0, MAX_NAME_LEN);
      strncpy(names[nb], tab_elems[i]->name, MAX_NAME_LEN-1);
      nb += 1;
      }
  return nb;
}

void lan_init(void)
{
  glob_total_elems = 0;
  memset(tab_elems, 0, MAX_LAN * sizeof(t_bij_elem *));
}


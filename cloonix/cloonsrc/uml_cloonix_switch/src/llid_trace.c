/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "event_subscriber.h"
#include "llid_trace.h"
#include "hop_event.h"
#include "suid_power.h"
#include "gui_server_mngt.h"
#include "snf.h"
#include "c2c.h"
#include "helper.h"
#include "proxymous.h"
#include "lan_drv.h"
typedef struct t_event_to_llid
{
  int llid;
  int tid;
  struct t_event_to_llid *prev;
  struct t_event_to_llid *next;
} t_event_to_llid;
typedef struct t_llid_trace_data
{
  int sub_event_tab[sub_evt_max];
} t_llid_trace_data;
static int g_nb_llid;
static t_llid_trace_data *llid_trace_data[CLOWNIX_MAX_CHANNELS];
static t_event_to_llid *event_to_llid[sub_evt_max];

static void insert_llid_in_event_chain(int event, int llid, int tid,
                                       t_llid_trace_data *llid_data)
{
  t_event_to_llid *cur;
  cur = (t_event_to_llid *) clownix_malloc(sizeof(t_event_to_llid), 24);
  memset(cur, 0, sizeof(t_event_to_llid));
  cur->llid = llid;
  cur->tid = tid;
  CHAIN_IN(event_to_llid[event], cur);
  llid_data->sub_event_tab[event] = 1;
}

static t_event_to_llid *get_event_to_llid(int llid, int event)
{
  t_event_to_llid *cur = event_to_llid[event];
  while (cur && (cur->llid != llid))
    cur = cur->next;
  return cur;
}

static void extract_llid_from_event_chain(int event, int llid,
                                          t_llid_trace_data *llid_data)
{
  t_event_to_llid *cur = get_event_to_llid(llid, event);
  if (!cur)
    KOUT("ERROR event %d: llid %d not in its chain", event, llid);
  CHAIN_OUT(event_to_llid[event], cur);
  llid_data->sub_event_tab[event] = 0;
  clownix_free(cur, __FUNCTION__);
}

void llid_set_event2llid(int llid, int event, int tid)
{
  t_llid_trace_data *cur;
  if ((event<=sub_evt_min) || (event>=sub_evt_max))
    KOUT("ERROR event %d for llid %d out of range", event, llid);
  if ((llid <1) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR event llid %d out of range", llid);
  if (!get_event_to_llid(llid, event))
    {
    cur = llid_trace_data[llid];
    if (!cur)
      KOUT("ERROR event for llid %d: llid not traced", llid);
    insert_llid_in_event_chain(event, llid, tid, cur);
    }
}

static t_event_to_llid *get_evt2llid(t_event_to_llid *head, int prev_llid)
{
  t_event_to_llid *cur = head;
  t_event_to_llid *result = NULL;
  if (cur)
    {
    if (prev_llid == 0)
      result = cur;
    else
      {
      while(cur)
        {
        if (cur->llid == prev_llid)
          break;
        cur = cur->next;
        }
      if (!cur)
        KOUT("ERROR event chain: llid %d not in it", prev_llid);
      if (cur->next)
        result = cur->next;
      }
    }
  return result;
}

int llid_get_event2llid(int event, int prev_llid, int *llid, int *tid)
{
  int result = 0;
  t_llid_trace_data *llid_data;
  t_event_to_llid *cur;
  *llid = 0;
  *tid = 0;
  if ((event<=sub_evt_min) || (event>=sub_evt_max))
    KOUT("ERROR event %d out of range", event);
  if ((prev_llid <0) || (prev_llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR event llid %d out of range", prev_llid);
  if (prev_llid)
    {
    llid_data = llid_trace_data[prev_llid];
    if (!llid_data)
      KOUT("ERROR event for llid %d: llid not traced", prev_llid);
    }
  cur = event_to_llid[event];
  cur = get_evt2llid(cur, prev_llid);
  if (cur)
      {
      *llid = cur->llid;
      *tid = cur->tid;
      result = 1;
      }
  return result;
}

void llid_unset_event2llid(int llid, int event)
{
  t_llid_trace_data *cur;
  if ((event<=sub_evt_min) || (event>=sub_evt_max))
    KOUT("ERROR event %d unset for llid %d: out of range", event, llid);
  if ((llid <1) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR event unset: llid %d out of range", llid);
  cur = llid_trace_data[llid];
  if (!cur)
    KOUT("ERROR event unset for llid %d: llid not traced", llid);
  if (!cur->sub_event_tab[event])
    KERR("WARNING llid %d ends its event %d, never asked for", llid, event);
  else
    extract_llid_from_event_chain(event, llid, cur);
}

int llid_trace_nb(void)
{
  return g_nb_llid;
}

void llid_trace_alloc(int llid)
{
  t_llid_trace_data *cur;
  if ((llid <1) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR llid %d traced: out of range", llid);
  if (llid_trace_data[llid])
    KOUT("ERROR llid %d traced twice", llid);
  cur = (t_llid_trace_data *) clownix_malloc(sizeof(t_llid_trace_data), 23);
  memset(cur, 0, sizeof(t_llid_trace_data));
  llid_trace_data[llid] = cur;
  g_nb_llid += 1;
}

void llid_trace_free(int llid, int from_clone, const char* fct)
{
  int i;
  t_llid_trace_data *cur;

  if ((llid <1) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR llid %d freed by %s: out of range", llid, fct);

  lan_drv_llid_closed(llid, from_clone);
  proxymous_llid_closed(llid, from_clone);
  c2c_llid_closed(llid, from_clone);
  helper_llid_closed(llid, from_clone);

  suid_power_llid_closed(llid, from_clone);
  gui_server_llid_closed(llid, from_clone);
  snf_llid_closed(llid, from_clone);

  cur = llid_trace_data[llid];
  if (cur)
    {
    g_nb_llid -= 1;
    for (i=sub_evt_min; i<sub_evt_max; i++)
      if (cur->sub_event_tab[i])
        llid_unset_event2llid(llid, i);
    if (msg_exist_channel(llid))
      msg_delete_channel(llid);  

    llid_trace_data[llid] = NULL;
    clownix_free(cur, __FUNCTION__);
    }
  else if (!from_clone)
    KERR("WARNING llid %d freed by %s: not traced", llid, fct);

  if (!from_clone)
    {
    for (i=0; i<CLOWNIX_MAX_CHANNELS; i++)
      {
      if (msg_exist_channel(i))
        {
        cur = llid_trace_data[i];
        if (!cur)
          KERR("WARNING llid %d open but not traced", i);
        }
      }
    }
}

int llid_trace_exists(int llid)
{
  int result = 0;
  if ((llid > 0) && (llid < CLOWNIX_MAX_CHANNELS))
    {
    if (llid_trace_data[llid])
      result = 1;
    }
  return result;
}

void llid_free_all_llid(void)
{
  int i;
  t_llid_trace_data *cur;
  for (i=0; i<CLOWNIX_MAX_CHANNELS; i++)
    {
    cur = llid_trace_data[i];
    if (cur)
      llid_trace_free(i, 1, __FUNCTION__);
    }
}

void llid_trace_free_if_exists(int llid)
{
  t_llid_trace_data *cur;
  if ((llid <1) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR llid %d freed: out of range", llid);
  cur = llid_trace_data[llid];
  if (cur)
    llid_trace_free(llid, 1, __FUNCTION__);
}

void llid_trace_init(void)
{
  memset(llid_trace_data,0,CLOWNIX_MAX_CHANNELS*sizeof(t_llid_trace_data *));
  memset(event_to_llid, 0, sub_evt_max*sizeof(t_event_to_llid *));
}


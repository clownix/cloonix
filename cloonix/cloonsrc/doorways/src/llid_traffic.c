/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "llid_traffic.h"
#include "llid_backdoor.h"
#include "dispach.h"
#include "doorways.h"
#include "doorways_sock.h"

/* the answer to a client: 199 characters and a zero, padded with spaces */
#define RESP_LEN 200
/* a leg waits for an agent that does not answer yet, a try each 20 ms:
   12 s, within the 15 s a client waits for its answer by default */
/* its display port, 4 characters, then what the agent is given */
#define COOKIE_MIN 4
#define LEG_WAIT_CS 2
#define LEG_WAITS 600
/* the agent opens the byte pipe asked within */
#define LINK_WAIT_CS 3000

typedef struct t_llid_traf
{
  int dido_llid;
  char name[MAX_NAME_LEN];
  t_backdoor_vm *bvm;      /* from the request of the leg to its end */
  int opened;              /* the agent said yes */
  char resp[RESP_LEN];     /* why it is refused, until it opens */
  int del_pending;
  int del_pending_queue;
  /* the wait of the agent, of its answer; the end */
  long long auto_timer_abs;
  int auto_timer_ref;
  long long end_timer_abs;
  int end_timer_ref;
  /* flow control of the leg, see pace() */
  int agent_xoff;
  int bd_full;
  t_relay_end in;      /* reads from the client stopped */
  t_relay_end out;     /* the agent told to stop */
  int watched;
  int stall_q;
  long long stall_ms;
  int stall_said;
  /* a leg asked while the agent does not answer yet: its request kept */
  char *leg_req;
  int leg_waits;
  struct t_llid_traf *wprev;
  struct t_llid_traf *wnext;
} t_llid_traf;

static t_llid_traf *g_llid_traf[CLOWNIX_MAX_CHANNELS];
static t_llid_traf *g_watch;
static int g_watch_timer;
/* what an agent sent for sessions whose client left already */
static int g_late;
static void traf_shutdown(t_llid_traf *lt);

static void resp_set(t_llid_traf *lt, char *start, char *name)
{
  int len = snprintf(lt->resp, RESP_LEN, "%s DBSSH_CLI_DOORS_RESP name=%s",
                     start, name);
  if (len < RESP_LEN - 1)
    memset(lt->resp + len, ' ', RESP_LEN - 1 - len);
  lt->resp[RESP_LEN - 1] = 0;
}

static t_llid_traf *llid_traf_get(int dido_llid)
{
  if ((dido_llid <= 0) || (dido_llid >= CLOWNIX_MAX_CHANNELS))
    return NULL;
  return (g_llid_traf[dido_llid]);
}

/* Leg flow control: client unread while agent xoff or guest backdoor over
   msg_tx_queue_high; held 10 s without shrinking warns. */
#define STALL_MS 10000

static void watch_del(t_llid_traf *lt)
{
  if (!lt->watched)
    return;
  if (lt->wprev)
    lt->wprev->wnext = lt->wnext;
  if (lt->wnext)
    lt->wnext->wprev = lt->wprev;
  if (lt == g_watch)
    g_watch = lt->wnext;
  lt->wprev = lt->wnext = NULL;
  lt->watched = 0;
}

static void tell_agent(t_llid_traf *lt, int val, char *txt)
{
  if (lt->bvm)
    llid_backdoor_tx(lt->bvm, lt->dido_llid, header_type_ctrl_agent, val, txt,
                     strlen(txt) + 1);
}

static int agent_llid(t_llid_traf *lt)
{
  int llid = lt->bvm ? lt->bvm->backdoor_llid : 0;
  return (llid && msg_exist_channel(llid)) ? llid : 0;
}

static int held_bytes(t_llid_traf *lt)
{
  int q = 0, bd = agent_llid(lt);
  if (msg_exist_channel(lt->dido_llid))
    q += (int) channel_get_tx_queue_len(lt->dido_llid);
  if (bd)
    q += (int) channel_get_tx_queue_len(bd);
  return q;
}

static void stall_check(t_llid_traf *lt)
{
  long long now = cloonix_get_msec();
  int q = held_bytes(lt);
  if ((!lt->stall_ms) || (q < lt->stall_q))
    {
    lt->stall_ms = now;
    lt->stall_said = 0;
    }
  lt->stall_q = q;
  if ((!lt->stall_said) && (q) && (now - lt->stall_ms >= STALL_MS))
    {
    lt->stall_said = 1;
    KERR("WARNING byte pipe %d of %s held %d s, %d bytes queued and not "
         "shrinking", lt->dido_llid, lt->name, STALL_MS / 1000, q);
    }
}

static void timer_watch(void *data);

static void pace(t_llid_traf *lt)
{
  int bd = agent_llid(lt);
  int cl = msg_exist_channel(lt->dido_llid);
  int want;
  if ((!lt->bd_full) && bd && msg_tx_queue_high(bd))
    lt->bd_full = 1;
  else if ((lt->bd_full) && ((!bd) || msg_tx_queue_low(bd)))
    lt->bd_full = 0;
  want = (lt->bd_full || lt->agent_xoff);
  if (cl && (want != lt->in.paused))
    {
    channel_rx_local_flow_ctrl(lt->dido_llid, want);
    lt->in.paused = want;
    }
  if ((!lt->out.paused) && cl && msg_tx_queue_high(lt->dido_llid))
    {
    tell_agent(lt, header_val_xoff, "xoff");
    lt->out.paused = 1;
    }
  else if ((lt->out.paused) && ((!cl) || msg_tx_queue_low(lt->dido_llid)))
    {
    tell_agent(lt, header_val_xon, "xon");
    lt->out.paused = 0;
    }
  relay_paused(&g_ways[way_leg_in], &(lt->in));
  relay_paused(&g_ways[way_leg_out], &(lt->out));
  if ((lt->in.paused || lt->out.paused) && (!lt->watched))
    {
    lt->watched = 1;
    lt->stall_ms = 0;
    lt->wnext = g_watch;
    if (g_watch)
      g_watch->wprev = lt;
    g_watch = lt;
    if (!g_watch_timer)
      {
      g_watch_timer = 1;
      clownix_timeout_add(2, timer_watch, NULL, NULL, NULL);
      }
    }
  else if ((!lt->in.paused) && (!lt->out.paused))
    watch_del(lt);
  if (lt->watched)
    stall_check(lt);
}

static void timer_watch(void *data)
{
  t_llid_traf *next, *cur = g_watch;
  while (cur)
    {
    next = cur->wnext;
    pace(cur);
    cur = next;
    }
  if (g_watch)
    clownix_timeout_add(2, timer_watch, NULL, NULL, NULL);
  else
    g_watch_timer = 0;
}

/* a client found gone there takes its record with it */
static void send_to_client(int dido_llid, int val, int len, char *buf)
{
  t_llid_traf *lt;
  if (doorways_tx_bufraw(dido_llid, 0, doors_type_dbssh, val, len, buf))
    {
    KERR("ERROR %d bytes (val %d) not sent to the client of byte pipe %d, "
         "closing it", len, val, dido_llid);
    if ((lt = llid_traf_get(dido_llid)))
      traf_shutdown(lt);
    }
}

static void auto_timer_del(t_llid_traf *lt)
{
  if (lt->auto_timer_abs)
    clownix_timeout_del(lt->auto_timer_abs, lt->auto_timer_ref,
                        __FILE__, __LINE__);
  lt->auto_timer_abs = 0;
  lt->auto_timer_ref = 0;
}

/* once: the end of the agent and that of the client may both ask for it */
static void agent_left(t_llid_traf *lt)
{
  tell_agent(lt, header_val_del_dido_llid, LABREAK);
  lt->bvm = NULL;
}

/* the end of the client frees the record: llid_traf_client_gone */
static void timer_end(void *data)
{
  t_llid_traf *lt = (t_llid_traf *) data;
  lt->end_timer_abs = 0;
  lt->end_timer_ref = 0;
  doorways_clean_llid(lt->dido_llid);
}

static void traf_shutdown(t_llid_traf *lt)
{
  if (lt->end_timer_abs)
    return;
  clownix_timeout_add(2, timer_end, (void *) lt, &(lt->end_timer_abs),
                      &(lt->end_timer_ref));
  agent_left(lt);
  auto_timer_del(lt);
  if ((!lt->opened) && msg_exist_channel(lt->dido_llid))
    send_to_client(lt->dido_llid, doors_val_link_ko, RESP_LEN, lt->resp);
}

static void timer_auto(void *data)
{
  t_llid_traf *lt = (t_llid_traf *) data;
  lt->auto_timer_abs = 0;
  lt->auto_timer_ref = 0;
  KERR("WARNING %s: its agent has not opened byte pipe %d in %d s, closed",
       lt->name, lt->dido_llid, LINK_WAIT_CS / 100);
  traf_shutdown(lt);
}

/* the leg into a guest carries the wire version of its client */
static void check_wire_version(char *data)
{
  static int last_reported = CLOONIX_WIRE_VERSION;
  char *ptr, who[MAX_NAME_LEN];
  int ver = -1;
  memset(who, 0, MAX_NAME_LEN);
  ptr = strstr(data, "name=");
  if ((!ptr) || (sscanf(ptr, "name=%63s", who) != 1))
    strncpy(who, "?", MAX_NAME_LEN-1);
  ptr = strstr(data, " wire=");
  if (ptr)
    {
    if (sscanf(ptr, " wire=%d", &ver) != 1)
      ver = -1;
    }
  if (ver == CLOONIX_WIRE_VERSION)
    return;
  if (ver == last_reported)
    return;
  last_reported = ver;
  if (ver == -1)
    KERR("WARNING a client opened a leg into %s with no wire version, so it "
         "is older than %d, from before the numbering was fixed. This cloonix "
         "speaks %d. The leg is allowed through; if anything behaves oddly on "
         "it, this is the first thing to suspect",
         who, CLOONIX_WIRE_VERSION_MIN, CLOONIX_WIRE_VERSION);
  else if (ver < CLOONIX_WIRE_VERSION_MIN)
    KERR("WARNING a client of a leg into %s speaks wire version %d, older "
         "than the %d where the numbering was fixed. This cloonix speaks %d. "
         "The leg is allowed through; if anything behaves oddly on it, this "
         "is the first thing to suspect",
         who, ver, CLOONIX_WIRE_VERSION_MIN, CLOONIX_WIRE_VERSION);
  else
    KERR("WARNING a client of a leg into %s speaks wire version %d, this "
         "cloonix speaks %d. Both are %d or later so they agree on everything "
         "%d knew about, and the leg is allowed through",
         who, ver, CLOONIX_WIRE_VERSION, CLOONIX_WIRE_VERSION_MIN,
         CLOONIX_WIRE_VERSION_MIN);
}

/* 0 the leg goes on, 1 its guest has no agent answering yet, -1 refused */
static int leg_try(t_llid_traf *lt)
{
  char name[MAX_NAME_LEN], req[MAX_A2D_LEN];
  char *ptr, *cookie;
  t_backdoor_vm *bvm;
  int res;
  if (!strstr(lt->leg_req, "DBSSH_CLI_DOORS_REQ name="))
    {
    resp_set(lt, "KO err1", "noname");
    return -1;
    }
  check_wire_version(lt->leg_req);
  ptr = strstr(lt->leg_req, "name=") + strlen("name=");
  cookie = strstr(ptr, " cookie=");
  if ((!cookie) || (strlen(cookie) < strlen(" cookie=") + COOKIE_MIN))
    {
    KERR("ERROR a byte pipe request with no cookie, refused: %.200s",
         lt->leg_req);
    resp_set(lt, "KO err2", "noname");
    return -1;
    }
  snprintf(name, MAX_NAME_LEN, "%.*s", (int) (cookie - ptr), ptr);
  res = llid_backdoor_ready(name, &bvm);
  if (res)
    {
    resp_set(lt, (res == -1) ? "KO_name_not_found" : (res == -2) ?
             "KO_bad_connection" : "KO_ping_to_agent", name);
    return (res == -1) ? -1 : 1;
    }
  strcpy(lt->name, name);
  lt->bvm = bvm;
  lt->leg_waits = 0;
  resp_set(lt, "KO link_associate timeout", name);
  auto_timer_del(lt);
  clownix_timeout_add(LINK_WAIT_CS, timer_auto, (void *) lt,
                      &(lt->auto_timer_abs), &(lt->auto_timer_ref));
  snprintf(req, sizeof(req), DBSSH_SERV_DOORS_REQ,
           cookie + strlen(" cookie=") + COOKIE_MIN);
  tell_agent(lt, header_val_add_dido_llid, req);
  return 0;
}

static void timer_leg_wait(void *data)
{
  t_llid_traf *lt = (t_llid_traf *) data;
  int res;
  lt->auto_timer_abs = 0;
  lt->auto_timer_ref = 0;
  res = leg_try(lt);
  if (res == 0)
    return;
  if ((res == 1) && (++(lt->leg_waits) < LEG_WAITS))
    clownix_timeout_add(LEG_WAIT_CS, timer_leg_wait, data,
                        &(lt->auto_timer_abs), &(lt->auto_timer_ref));
  else
    {
    if (res == 1)
      KERR("WARNING a leg refused after %d s: its agent does not answer, "
           "%.100s", LEG_WAITS * LEG_WAIT_CS / 100, lt->resp);
    traf_shutdown(lt);
    }
}

static void agent_answer(t_llid_traf *lt, int val, char *buf)
{
  if (val != header_val_add_dido_llid)
    {
    KERR("WARNING %s sent %d %d on a byte pipe not yet open", lt->name,
         header_type_ctrl_agent, val);
    traf_shutdown(lt);
    }
  else if (strncmp(buf, DBSSH_SERV_DOORS_RESP, strlen(DBSSH_SERV_DOORS_RESP)))
    {
    /* the agent wrote its reason in its own KERR */
    KTRC("%s: byte pipe closed on the answer of the agent: %.200s",
         lt->name, buf);
    traf_shutdown(lt);
    }
  else
    {
    auto_timer_del(lt);
    lt->opened = 1;
    resp_set(lt, "OK", lt->name);
    send_to_client(lt->dido_llid, doors_val_link_ok, RESP_LEN, lt->resp);
    }
}

/* for a session whose client left already */
static void agent_late(int dido_llid, int type, int val)
{
  if (((type == header_type_traffic) && (val == header_val_none)) ||
      ((type == header_type_ctrl_agent) &&
       ((val == header_val_add_dido_llid) || (val == header_val_del_dido_llid)
        || (val == header_val_xoff) || (val == header_val_xon))))
    g_late += 1;
  else
    KERR("ERROR no session %d for header type %d val %d",
         dido_llid, type, val);
}

void llid_traf_tx_to_client(t_backdoor_vm *bvm, int dido_llid, int len,
                            int type, int val, char *buf)
{
  t_llid_traf *lt = llid_traf_get(dido_llid);
  if ((!lt) || lt->end_timer_abs)
    agent_late(dido_llid, type, val);
  else if (strcmp(lt->name, bvm->name))
    KERR("WARNING %s spoke on the byte pipe %d of %s, dropped",
         bvm->name, dido_llid, lt->name);
  else if ((type == header_type_ctrl_agent) && (!lt->opened))
    agent_answer(lt, val, buf);
  else if ((type == header_type_ctrl_agent) &&
           (val == header_val_del_dido_llid))
    {
    /* its last output may still be on the way out to the client */
    if ((msg_exist_channel(dido_llid)) &&
        (doorways_tx_or_rx_still_in_queue(dido_llid)))
      {
      lt->del_pending = 1;
      lt->del_pending_queue = 0;
      }
    else
      traf_shutdown(lt);
    }
  else if ((type == header_type_traffic) && (val == header_val_none) &&
           (lt->opened))
    {
    relay_read(&g_ways[way_leg_out], len);
    send_to_client(dido_llid, doors_val_none, len, buf);
    if ((lt = llid_traf_get(dido_llid)))
      pace(lt);
    }
  else if ((type == header_type_ctrl_agent) &&
           ((val == header_val_xoff) || (val == header_val_xon)))
    {
    lt->agent_xoff = (val == header_val_xoff);
    pace(lt);
    }
  else
    KERR("ERROR %s: a message of type %d val %d on byte pipe %d, %s, "
         "dropped", bvm->name, type, val, dido_llid,
         lt->opened ? "open" : "not open yet");
}

#define DEL_PENDING_MAX_SEC 30

void llid_traf_heartbeat(void)
{
  int i, queue;
  t_llid_traf *lt;
  if (g_late)
    KTRC("%d messages of agents for sessions whose client had left", g_late);
  g_late = 0;
  for (i = 0; i < CLOWNIX_MAX_CHANNELS; i++)
    {
    lt = g_llid_traf[i];
    if ((!lt) || (!lt->del_pending))
      continue;
    /* Ask about the channel only while there is one */
    if (!msg_exist_channel(lt->dido_llid))
      {
      lt->del_pending = 0;
      traf_shutdown(lt);
      continue;
      }
    if (!doorways_tx_or_rx_still_in_queue(lt->dido_llid))
      {
      lt->del_pending = 0;
      traf_shutdown(lt);
      continue;
      }
    /* A queue that shrinks is a slow client being served, not a stuck
       one: the seconds count only while nothing leaves. */
    queue = doorways_tx_queue_bytes(lt->dido_llid);
    if ((lt->del_pending_queue) && (queue < lt->del_pending_queue))
      lt->del_pending = 1;
    else
      lt->del_pending += 1;
    lt->del_pending_queue = queue;
    if (lt->del_pending > DEL_PENDING_MAX_SEC)
      {
      KERR("ERROR llid %d asked to close and nothing left its queue for "
           "%d sec, %d bytes still in it, forcing it", lt->dido_llid,
           DEL_PENDING_MAX_SEC, queue);
      lt->del_pending = 0;
      traf_shutdown(lt);
      }
    }
}

/* the client is no more: called once, by the end of its llid */
void llid_traf_client_gone(int dido_llid)
{
  t_llid_traf *lt = llid_traf_get(dido_llid);
  if (!lt)
    return;
  agent_left(lt);
  auto_timer_del(lt);
  if (lt->end_timer_abs)
    clownix_timeout_del(lt->end_timer_abs, lt->end_timer_ref,
                        __FILE__, __LINE__);
  watch_del(lt);
  g_llid_traf[dido_llid] = NULL;
  clownix_free(lt->leg_req, __FUNCTION__);
  clownix_free(lt, __FUNCTION__);
}

void llid_traf_end_of(t_backdoor_vm *bvm)
{
  int i;
  for (i = 0; i < CLOWNIX_MAX_CHANNELS; i++)
    if (g_llid_traf[i] && (g_llid_traf[i]->bvm == bvm))
      traf_shutdown(g_llid_traf[i]);
}

/* the first bytes of a client: which guest, its cookie */
static void leg_asked(int dido_llid, int len, char *rx)
{
  t_llid_traf *lt = (t_llid_traf *) clownix_malloc(sizeof(t_llid_traf), 9);
  int res;
  memset(lt, 0, sizeof(t_llid_traf));
  g_llid_traf[dido_llid] = lt;
  lt->dido_llid = dido_llid;
  lt->leg_req = (char *) clownix_malloc(len + 1, 9);
  memcpy(lt->leg_req, rx, len);
  lt->leg_req[len] = 0;
  res = leg_try(lt);
  if (res == 1)
    {
    lt->leg_waits = 1;
    clownix_timeout_add(LEG_WAIT_CS, timer_leg_wait, (void *) lt,
                        &(lt->auto_timer_abs), &(lt->auto_timer_ref));
    }
  else if (res)
    traf_shutdown(lt);
}

void llid_traf_rx_from_client(int dido_llid, int len, char *rx)
{
  t_llid_traf *lt = llid_traf_get(dido_llid);
  if (!lt)
    leg_asked(dido_llid, len, rx);
  else if (lt->end_timer_abs)
    {
    /* a command that ended before its stdin: nominal */
    if (lt->opened)
      KTRC("%s: %d bytes after the end of byte pipe %d", lt->name, len,
           dido_llid);
    else
      KERR("WARNING %d bytes on byte pipe %d, refused, dropped", len,
           dido_llid);
    }
  else if (lt->leg_waits)
    {
    KERR("WARNING %d bytes on byte pipe %d before its leg opened, the leg "
         "refused", len, dido_llid);
    traf_shutdown(lt);
    }
  else
    {
    llid_backdoor_tx(lt->bvm, dido_llid, header_type_traffic, header_val_none,
                     rx, len);
    if ((lt = llid_traf_get(dido_llid)))
      pace(lt);
    }
}

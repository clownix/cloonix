/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "ack_pending.h"
#include "json_min.h"
#include "points.h"

/* A client that waits. Looked at each WAIT_BEAT, and as soon as this loop
   served a message or lost a link: what it waits for came by one. */
#define WAIT_BEAT 2
/* past that many, one more is over at once, as if its time had passed */
#define WAIT_MAX 5000
typedef struct t_wait
{
  int llid;
  int tid;
  int left_ms;
  int limit_ms;
  char what[MAX_PATH_LEN];
  /* 1: over, its client answered */
  int (*look)(struct t_wait *w);
  /* a state awaited */
  t_ack_test test;
  void *ctx;
  /* a request put aside */
  t_ready ready;
  t_go go;
  /* a request redone once its item is free */
  int num;
  int unplug;
  char name[MAX_NAME_LEN];
  char lan[MAX_NAME_LEN];
  t_del_busy busy;
  t_lan_busy busy_lan;
  t_del_redo redo;
  t_lan_redo redo_lan;
  struct t_wait *next;
} t_wait;

static t_wait *g_head_wait;
static int g_looking;
static int g_beating;

/* the oldest first; one added by a redo is looked at in the same pass */
static void look_all(int spent_ms)
{
  t_wait *w, **at = &g_head_wait;
  if (g_looking)
    return;
  g_looking = 1;
  while ((w = *at) != NULL)
    {
    w->left_ms -= spent_ms;
    if ((!w->go) && (!msg_exist_channel(w->llid)))
      KTRC("%s: its client left while it waited", w->what);
    else if (!w->look(w))
      {
      at = &(w->next);
      continue;
      }
    else
      KTRC("%s: over after %d ms", w->what, w->limit_ms - w->left_ms);
    *at = w->next;
    free(w->ctx);
    free(w);
    }
  g_looking = 0;
}

static void timer_wait(void *data)
{
  look_all(WAIT_BEAT * 10);
  g_beating = (g_head_wait != NULL);
  if (g_beating)
    clownix_timeout_add(WAIT_BEAT, timer_wait, NULL, NULL, NULL);
}

void ack_look_now(void)
{
  if (g_head_wait)
    look_all(0);
}

static t_wait *wait_alloc(int llid, int tid, int limit_ms, char *what,
                          int (*look)(t_wait *w))
{
  t_wait *w = (t_wait *) malloc(sizeof(t_wait));
  if (!w)
    KOUT("ERROR %s: out of memory", what);
  memset(w, 0, sizeof(t_wait));
  w->llid = llid;
  w->tid = tid;
  w->left_ms = limit_ms;
  w->limit_ms = limit_ms;
  strncpy(w->what, what, MAX_PATH_LEN-1);
  w->look = look;
  return w;
}

static void wait_add(t_wait *w)
{
  static t_say say;
  int nb = 0;
  t_wait **at;
  for (at = &g_head_wait; *at; at = &((*at)->next))
    nb += 1;
  *at = w;
  if (nb >= WAIT_MAX)
    {
    w->left_ms = w->limit_ms = 0;
    if (say_due(&say))
      KERR("WARNING %s refused: %d requests wait already", w->what, nb);
    }
  if (!g_beating)
    clownix_timeout_add(WAIT_BEAT, timer_wait, NULL, NULL, NULL);
  g_beating = 1;
}

static int look_state(t_wait *w)
{
  char err[MAX_PATH_LEN];
  int r;
  memset(err, 0, MAX_PATH_LEN);
  r = w->test(w->ctx, err);
  if ((r == 0) && (w->left_ms > 0))
    return 0;
  if (r == 1)
    send_status_ok(w->llid, w->tid, "ok");
  else if (r)
    {
    KERR("%s %s: %s", (r == -1) ? "ERROR" : "WARNING", w->what, err);
    send_status_ko(w->llid, w->tid, err);
    }
  else
    {
    KERR("ERROR %s: still not done after %d ms, the client is told TIMEOUT%s%s",
         w->what, w->limit_ms, err[0] ? ": " : "", err);
    snprintf(err, MAX_PATH_LEN-1, "TIMEOUT %.200s", w->what);
    send_status_ko(w->llid, w->tid, err);
    }
  return 1;
}

void ack_pending(int llid, int tid, int limit_ms, char *what,
                 t_ack_test test, void *ctx)
{
  t_wait *w = wait_alloc(llid, tid, limit_ms, what, look_state);
  w->test = test;
  w->ctx = ctx;
  if (msg_exist_channel(llid) && (!look_state(w)))
    wait_add(w);
  else
    {
    free(ctx);
    free(w);
    }
}

static int look_go(t_wait *w)
{
  if ((!w->ready(w->ctx)) && (w->left_ms > 0))
    return 0;
  w->go(msg_exist_channel(w->llid) ? w->llid : 0, w->tid, w->ctx);
  return 1;
}

void go_when(int llid, int tid, int limit_ms, char *what,
             t_ready ready, t_go go, void *ctx, int len)
{
  t_wait *w = wait_alloc(llid, tid, limit_ms, what, look_go);
  w->ctx = malloc(len);
  if (!w->ctx)
    KOUT("ERROR %s: out of memory", what);
  memcpy(w->ctx, ctx, len);
  w->ready = ready;
  w->go = go;
  if (look_go(w))
    {
    free(w->ctx);
    free(w);
    }
  else
    wait_add(w);
}

#define BUSY_WAIT_MS 10000

/* 1 when its item was busy for too long: refused */
static int busy_too_long(t_wait *w)
{
  char *why = w->limit_ms ? "a request on it did not end in 10 s" :
                            "too many requests wait";
  if (w->left_ms > 0)
    return 0;
  KERR("ERROR %s refused: %s", w->what, why);
  send_status_ko(w->llid, w->tid, why);
  return 1;
}

static int look_del(t_wait *w)
{
  int st = w->busy(w->name);
  if (st > 0)
    return busy_too_long(w);
  if (st == -1)
    send_status_ok(w->llid, w->tid, "ok");
  else
    w->redo(w->llid, w->tid, w->name);
  return 1;
}

static int look_lan(t_wait *w)
{
  int st = w->busy_lan(w->name, w->num);
  if (st > 0)
    return busy_too_long(w);
  if ((st == -1) && (w->unplug))
    {
    KERR("WARNING %s: deleted while it waited, its cable with it", w->what);
    send_status_ok(w->llid, w->tid, "ok");
    }
  else if (st == -1)
    {
    KERR("WARNING %s refused: deleted while it waited", w->what);
    send_status_ko(w->llid, w->tid, "deleted while it waited");
    }
  else
    w->redo_lan(w->llid, w->tid, w->name, w->num, w->lan);
  return 1;
}

void del_when_free(int llid, int tid, char *name, char *kind,
                   t_del_busy busy, t_del_redo redo)
{
  char what[MAX_PATH_LEN];
  t_wait *w;
  snprintf(what, MAX_PATH_LEN-1, "del %s %s", kind, name);
  w = wait_alloc(llid, tid, BUSY_WAIT_MS, what, look_del);
  strncpy(w->name, name, MAX_NAME_LEN-1);
  w->busy = busy;
  w->redo = redo;
  wait_add(w);
}

void lan_when_free(int llid, int tid, char *name, int num, char *lan,
                   char *what, int unplug, t_lan_busy busy, t_lan_redo redo)
{
  t_wait *w = wait_alloc(llid, tid, BUSY_WAIT_MS, what, look_lan);
  strncpy(w->name, name, MAX_NAME_LEN-1);
  strncpy(w->lan, lan, MAX_NAME_LEN-1);
  w->num = num;
  w->unplug = unplug;
  w->busy_lan = busy;
  w->redo_lan = redo;
  wait_add(w);
}

typedef struct t_gone
{
  char name[MAX_NAME_LEN];
  char kind[MAX_NAME_LEN];
  t_exists exists;
} t_gone;

static int gone_test(void *ctx, char *err)
{
  t_gone *g = (t_gone *) ctx;
  if (g->exists(g->name))
    {
    snprintf(err, MAX_PATH_LEN-1, "%s %s is still being destroyed",
             g->kind, g->name);
    return 0;
    }
  return 1;
}

void ack_when_gone(int *llid, int *tid, char *kind, char *name,
                   t_exists exists)
{
  t_gone *g;
  char what[MAX_NAME_LEN];
  if (msg_exist_channel(*llid))
    {
    g = (t_gone *) malloc(sizeof(t_gone));
    memset(g, 0, sizeof(t_gone));
    strncpy(g->name, name, MAX_NAME_LEN-1);
    strncpy(g->kind, kind, MAX_NAME_LEN-1);
    g->exists = exists;
    memset(what, 0, MAX_NAME_LEN);
    snprintf(what, MAX_NAME_LEN-1, "del %s %s", kind, name);
    ack_pending(*llid, *tid, 25000, what, gone_test, g);
    }
  *llid = 0;
  *tid = 0;
}

/* The requests of the clients until their answer, "cli:cnt_add",
   "cli:ko_cnt_add" when refused: the oldest of a client first. */
#define ASK_MAX 256
typedef struct t_asked
{
  int llid;
  int tid;
  uint64_t at;
  char what[MAX_CLOWNIX_BOUND_LEN];
} t_asked;

void ack_points(int llid, int is_tx, char *buf)
{
  static t_asked asked[ASK_MAX];
  static unsigned int in;
  char what[MAX_CLOWNIX_BOUND_LEN], name[MAX_CLOWNIX_BOUND_LEN + 3];
  int i, tid = 0;
  t_asked *a = &(asked[in % ASK_MAX]);
  /* those that no status answers */
  if (json_fctident(buf, what) || strstr(what, "_sub") ||
      (!strcmp(what, "c2c_ping")))
    return;
  json_get_int(buf, "tid", &tid);
  if (!is_tx)
    {
    a->llid = llid;
    a->tid = tid;
    a->at = point_now();
    strcpy(a->what, what);
    in += 1;
    }
  else if ((!strncmp(what, "status_", 7)) || strstr(what, "_resp"))
    for (i = 0; i < ASK_MAX; i++, a = &(asked[(in + i) % ASK_MAX]))
      if ((a->llid == llid) && (a->tid == tid))
        {
        snprintf(name, sizeof(name), "%s%s", strcmp(what, "status_ko") ? "" :
                 "ko_", a->what);
        point_note("cli", name, point_now() - a->at);
        a->llid = 0;
        break;
        }
}

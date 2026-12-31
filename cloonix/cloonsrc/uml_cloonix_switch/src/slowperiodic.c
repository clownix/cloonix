/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* bulk for the canvas and for dump images, read by a thread: a busy disk, */
/* a bulk on a slow or remote filesystem never holds the loop. The loop */
/* asks a walk, the thread fills g_scan, the loop looks for its end every */
/* 20 ms and reads g_scan only between two walks: no fd for it. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <pwd.h>
#include <signal.h>
#include <pthread.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "event_subscriber.h"
#include "llid_trace.h"
#include "bulk_scan.h"
#include "slowperiodic.h"
#include "uml_clownix_switch.h"

/* the beat of the waits, the walk every 10 beats, a dump images answered
   within SCAN_WAIT_MS by a walk begun after it; its end looked for each
   TAKE_BEAT */
#define SCAN_BEAT     100
#define SCAN_EVERY    10
#define SCAN_WAIT_MS  10000
#define TAKE_BEAT     2
#define OWNERS        16

typedef struct t_img_req
{
  int llid;
  int tid;
  int in_walk;
  unsigned long asked_ms;
  struct t_img_req *next;
} t_img_req;

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
/* under g_mx */
static int g_asked;
static int g_ready;
static t_bulk_scan g_scan;

static int g_thread_on;
static int g_take_on;
static int g_walking;
static unsigned long g_walk_ms;
static int g_stuck_said;
static t_img_req *g_head_req;
static char g_bulk[MAX_PATH_LEN];
static char g_bulk_host[MAX_PATH_LEN];
static char g_runner[MAX_NAME_LEN];
static int g_nb_said;
static char g_said[BULK_NOTES][MAX_PATH_LEN];

static void *walk_thread(void *unused)
{
  (void) unused;
  pthread_mutex_lock(&g_mx);
  for (;;)
    {
    while (!g_asked)
      pthread_cond_wait(&g_cv, &g_mx);
    g_asked = 0;
    pthread_mutex_unlock(&g_mx);
    bulk_scan(&g_scan, g_bulk, g_bulk_host);
    pthread_mutex_lock(&g_mx);
    g_ready = 1;
    }
  return NULL;
}

/* A fork keeps no thread: the next walk starts another, a walk lost is
   asked again. */
static void atfork_child(void)
{
  t_img_req *r;
  pthread_mutex_init(&g_mx, NULL);
  pthread_cond_init(&g_cv, NULL);
  g_asked = 0;
  g_ready = 0;
  g_thread_on = 0;
  g_walking = 0;
  for (r = g_head_req; r; r = r->next)
    r->in_walk = 0;
}

/* Said once while it lasts, again if it comes back. */
static void notes_say(t_bulk_scan *s)
{
  int i, j, known;
  for (i = 0; i < s->nb_notes; i++)
    {
    for (known = 0, j = 0; (!known) && (j < g_nb_said); j++)
      known = !strcmp(g_said[j], s->notes[i]);
    if (known)
      continue;
    if (s->note_level[i] == BULK_ERROR)
      KERR("ERROR reading bulk: %s", s->notes[i]);
    else if (s->note_level[i] == BULK_WARNING)
      KERR("WARNING reading bulk: %s", s->notes[i]);
    else
      KTRC("reading bulk: %s", s->notes[i]);
    }
  g_nb_said = s->nb_notes;
  for (i = 0; i < s->nb_notes; i++)
    memcpy(g_said[i], s->notes[i], MAX_PATH_LEN);
}

/* A list at its bound: said when it gets there, again once it was below. */
static void bound_said(int *said, int full, char *what)
{
  if (full && !(*said))
    KERR("WARNING bulk: %s, %d names listed, the most: the others are "
         "not shown", what, MAX_BULK_FILES-1);
  *said = full;
}

/* getpwuid in the loop, once for a uid that has a name */
static void owner_name(long uid, char *owner)
{
  static long uids[OWNERS];
  static char names[OWNERS][MAX_NAME_LEN];
  static int nb;
  struct passwd *pw;
  int i;
  for (i = 0; i < nb; i++)
    if (uids[i] == uid)
      {
      memcpy(owner, names[i], MAX_NAME_LEN);
      return;
      }
  memset(owner, 0, MAX_NAME_LEN);
  pw = getpwuid((uid_t) uid);
  if (!pw)
    {
    snprintf(owner, MAX_NAME_LEN, "uid%ld", uid);
    return;
    }
  strncpy(owner, pw->pw_name, MAX_NAME_LEN-1);
  if (nb < OWNERS)
    {
    uids[nb] = uid;
    memcpy(names[nb], owner, MAX_NAME_LEN);
    nb += 1;
    }
}

static void req_free(t_img_req *r)
{
  t_img_req **p;
  for (p = &g_head_req; *p && (*p != r); p = &((*p)->next));
  if (*p)
    *p = r->next;
  clownix_free(r, __FUNCTION__);
}

static void kick(void);

static void deliver(t_bulk_scan *s)
{
  static int said_qcow2, said_cnt, said_images;
  int i, llid, tid, prev_llid = 0;
  t_img_req *r, *next;
  if (g_stuck_said)
    KERR("WARNING the read of bulk ended after %lu ms",
         cloonix_get_msec() - g_walk_ms);
  g_stuck_said = 0;
  g_walking = 0;
  notes_say(s);
  bound_said(&said_qcow2, s->full_qcow2, "the kvm images of the canvas");
  bound_said(&said_cnt, s->full_cnt, "the cnt images of the canvas");
  bound_said(&said_images, s->full_images, "dump images");
  while (llid_get_event2llid(sub_evt_slowperiodic, prev_llid, &llid, &tid))
    {
    prev_llid = llid;
    if (!msg_exist_channel(llid))
      KERR("WARNING slowperiodic subscriber llid %d has no channel", llid);
    else
      {
      if (s->nb_qcow2)
        send_slowperiodic_qcow2(llid, tid, s->nb_qcow2, s->qcow2);
      if (s->nb_cnt)
        send_slowperiodic_cnt(llid, tid, s->nb_cnt, s->cnt);
      }
    }
  for (i = 0; i < s->nb_images; i++)
    if (s->owner_uid[i] >= 0)
      owner_name(s->owner_uid[i], s->images[i].owner);
  for (r = g_head_req; r; r = next)
    {
    next = r->next;
    if (!r->in_walk)
      continue;
    if (!msg_exist_channel(r->llid))
      KERR("WARNING dump images: its client left before bulk was read");
    else
      send_images_resp(r->llid, r->tid, g_runner, s->nb_images, s->images);
    req_free(r);
    }
  if (g_head_req)
    kick();
}

static void take(void)
{
  int ready;
  pthread_mutex_lock(&g_mx);
  ready = g_ready;
  g_ready = 0;
  pthread_mutex_unlock(&g_mx);
  if (ready)
    deliver(&g_scan);
}

static void timer_take(void *data);

/* one chain while a walk lasts */
static void take_arm(void)
{
  if (!g_take_on)
    {
    g_take_on = 1;
    clownix_timeout_add(TAKE_BEAT, timer_take, NULL, NULL, NULL);
    }
}

static void timer_take(void *data)
{
  (void) data;
  g_take_on = 0;
  take();
  if (g_walking)
    take_arm();
}

static int thread_start(void)
{
  pthread_attr_t attr;
  pthread_t th;
  sigset_t all, old;
  int err;
  /* every signal to the loop */
  sigfillset(&all);
  pthread_sigmask(SIG_BLOCK, &all, &old);
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  err = pthread_create(&th, &attr, walk_thread, NULL);
  pthread_attr_destroy(&attr);
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  if (err)
    {
    KERR("ERROR the thread of the bulk read: %s", strerror(err));
    return -1;
    }
  g_thread_on = 1;
  return 0;
}

/* The thread starts at the first walk, after the fork of the daemon. */
static void kick(void)
{
  t_img_req *r;
  if (g_walking || (!get_uml_cloonix_started()))
    return;
  if ((!g_thread_on) && thread_start())
    return;
  for (r = g_head_req; r; r = r->next)
    r->in_walk = 1;
  g_walking = 1;
  g_walk_ms = cloonix_get_msec();
  pthread_mutex_lock(&g_mx);
  g_asked = 1;
  pthread_cond_signal(&g_cv);
  pthread_mutex_unlock(&g_mx);
  take_arm();
}

static void timer_walk(void *data)
{
  static int beats;
  unsigned long now = cloonix_get_msec();
  t_img_req *r, *next;
  char err[MAX_PATH_LEN];
  (void) data;
  if (g_walking && (!g_stuck_said) && (now - g_walk_ms > SCAN_WAIT_MS))
    {
    g_stuck_said = 1;
    KERR("WARNING the read of %s has not ended in %d s: the canvas lists "
         "and dump images wait for it", g_bulk, SCAN_WAIT_MS / 1000);
    }
  for (r = g_head_req; r; r = next)
    {
    next = r->next;
    if (now - r->asked_ms <= SCAN_WAIT_MS)
      continue;
    snprintf(err, sizeof(err), "the read of %s has not ended in %d s",
             g_bulk, SCAN_WAIT_MS / 1000);
    if (msg_exist_channel(r->llid))
      {
      KERR("WARNING dump images refused: %s", err);
      send_status_ko(r->llid, r->tid, err);
      }
    req_free(r);
    }
  beats += 1;
  if ((beats >= SCAN_EVERY) || g_head_req)
    {
    beats = 0;
    kick();
    }
  clownix_timeout_every(SCAN_BEAT, timer_walk, NULL);
}

void slowperiodic_images_req(int llid, int tid)
{
  t_img_req *r = (t_img_req *) clownix_malloc(sizeof(t_img_req), 39);
  memset(r, 0, sizeof(t_img_req));
  r->llid = llid;
  r->tid = tid;
  r->asked_ms = cloonix_get_msec();
  r->next = g_head_req;
  g_head_req = r;
  kick();
}

void recv_slowperiodic_sub(int llid, int tid)
{
  event_subscribe(sub_evt_slowperiodic, llid, tid);
  kick();
}

/* Before the loop: the paths and the user, never read again. */
void slowperiodic_init(void)
{
  struct passwd *pw = getpwuid(getuid());
  memset(g_runner, 0, MAX_NAME_LEN);
  if (pw)
    strncpy(g_runner, pw->pw_name, MAX_NAME_LEN-1);
  else
    snprintf(g_runner, MAX_NAME_LEN, "uid%d", getuid());
  snprintf(g_bulk, MAX_PATH_LEN, "%s", cfg_get_bulk());
  snprintf(g_bulk_host, MAX_PATH_LEN, "%s", cfg_get_bulk_host());
  pthread_atfork(NULL, NULL, atfork_child);
  clownix_timeout_every(SCAN_BEAT, timer_walk, NULL);
}

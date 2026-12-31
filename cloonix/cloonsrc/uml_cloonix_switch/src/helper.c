/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "llid_trace.h"
#include "ack_pending.h"
#include "stall_detect.h"
#include "helper.h"

/* cs; the beats of a birth, of a silence and of an end */
#define BIRTH_BEAT 1
#define BEAT 20
#define BIRTH_MAX 50
#define SILENT_MAX 150
#define END_MAX 25

static t_helper *g_head_helper;
static int g_birth;

static void timer_birth(void *data);

static void birth_soon(void)
{
  if (!g_birth)
    clownix_timeout_add(BIRTH_BEAT, timer_birth, NULL, NULL, NULL);
  g_birth = 1;
}

/* until each new one answers at its socket: the beat gives it up */
static void timer_birth(void *data)
{
  t_helper *h;
  g_birth = 0;
  for (h = g_head_helper; h; h = h->next)
    {
    if (h->llid || h->lost || h->stopped)
      continue;
    h->llid = helper_connect(h->socket, h->type, h->name, h->suidroot);
    if (h->llid)
      h->count = 0;
    else
      birth_soon();
    }
}

void helper_init(t_helper *h, int type, char *suidroot, char *kind,
                 char *name, char *dir, int cli_llid, int cli_tid,
                 void (*end)(char *name))
{
  memset(h, 0, sizeof(t_helper));
  h->type = type;
  h->suidroot = suidroot;
  h->kind = kind;
  strncpy(h->name, name, MAX_NAME_LEN-1);
  if (snprintf(h->socket, MAX_PATH_LEN, "%s/c%s", dir, name) >= MAX_PATH_LEN)
    KOUT("ERROR the socket path of %s %s does not fit: %s", kind, name, dir);
  h->cli_llid = cli_llid;
  h->cli_tid = cli_tid;
  h->end = end;
  h->at_ms = stall_now_ms();
  CHAIN_IN(g_head_helper, h);
  birth_soon();
}

int helper_up(t_helper *h)
{
  return (h->llid && (!h->stopped));
}

static int still_there(char *name)
{
  t_helper *h = g_head_helper;
  while (h && strcmp(h->name, name))
    h = h->next;
  return (h != NULL);
}

void helper_stop(t_helper *h)
{
  ack_when_gone(&(h->cli_llid), &(h->cli_tid), h->kind, h->name, still_there);
  /* a second del waits for the end of the first */
  if (h->stopped)
    return;
  h->stopped = 1;
  h->count = 0;
  h->at_ms = stall_now_ms();
  if (h->llid)
    rpct_send_kil_req(h->llid, h->type);
  else
    {
    KERR("WARNING %s %s: no link to its process, gone already or ending at "
         "its watchdog", h->kind, h->name);
    h->end(h->name);
    }
}

void helper_free(t_helper *h)
{
  int llid = h->llid;
  if (h->cli_llid)
    KERR_KO(&(h->cli_llid), &(h->cli_tid), "%s %s was freed while a request "
            "of it was in flight", h->kind, h->name);
  CHAIN_OUT(g_head_helper, h);
  h->llid = 0;
  if (llid)
    llid_trace_free(llid, 0, __FUNCTION__);
}

t_helper *helper_of_llid(int llid)
{
  t_helper *h = g_head_helper;
  while (h && ((!llid) || (h->llid != llid)))
    h = h->next;
  return h;
}

void helper_root_ok(int llid)
{
  t_helper *h = helper_of_llid(llid);
  h->root = 1;
  h->count = 0;
  rpct_send_pid_req(llid, h->type, h->name, 0);
}

int helper_pid_resp(int llid, char *name, int pid)
{
  t_helper *h = helper_of_llid(llid);
  if (!h)
    {
    KERR("WARNING a pid %d arrived for %s, which has no record any more", pid,
         name);
    return 0;
    }
  h->silent = 0;
  if (h->pid && (h->pid != pid))
    KERR("ERROR %s %s: pid %d answered, %d known", h->kind, name, pid, h->pid);
  if (h->pid || (!h->root))
    return 0;
  h->pid = pid;
  KTRC("%s %s: ready in %lld ms, pid %d", h->kind, name,
       stall_now_ms() - h->at_ms, pid);
  return 1;
}

/* its process ended: as asked, or it is said at the next beat */
void helper_llid_closed(int llid, int from_clone)
{
  t_helper *h = from_clone ? NULL : helper_of_llid(llid);
  if (!h)
    return;
  h->llid = 0;
  h->lost = 1;
  if (h->stopped)
    {
    KTRC("%s %s: its process ended in %lld ms", h->kind, h->name,
         stall_now_ms() - h->at_ms);
    h->end(h->name);
    }
}

/* its birth, its silence or its end too long, its process lost: freed */
static void beat(t_helper *h)
{
  h->count += 1;
  h->silent += 1;
  if (h->stopped)
    {
    if (h->count < END_MAX)
      return;
    KERR("WARNING %s %s: its process did not end in %d s when told, its link "
         "is closed", h->kind, h->name, END_MAX * BEAT / 100);
    }
  else if (h->lost)
    KERR("WARNING %s %s: its channel closed, its record is freed", h->kind,
         h->name);
  else if (h->root && (h->silent >= SILENT_MAX))
    KERR_KO(&(h->cli_llid), &(h->cli_tid), "%s %s stopped answering on %s, "
            "its record is freed", h->kind, h->name, h->socket);
  else if ((!h->root) && (h->count >= BIRTH_MAX))
    KERR_KO(&(h->cli_llid), &(h->cli_tid), "%s %s %s on %s in 10 s, its "
            "record is freed", h->kind, h->name, h->llid ? "not ready" :
            "never answered", h->socket);
  else
    {
    if (h->llid && (!h->root))
      rpct_send_sigdiag_msg(h->llid, h->type, h->suidroot);
    else if (h->root && ((h->count % 5) == 0))
      rpct_send_pid_req(h->llid, h->type, h->name, 0);
    return;
    }
  h->end(h->name);
}

static void timer_beat(void *data)
{
  t_helper *next, *h = g_head_helper;
  while (h)
    {
    next = h->next;
    beat(h);
    h = next;
    }
  clownix_timeout_every(BEAT, timer_beat, NULL);
}

void helper_start_beat(void)
{
  clownix_timeout_every(BEAT, timer_beat, NULL);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The children of the server: a program started, or a work on a disk, which
   may block, done beside the loop. Their end is an event of the loop. */
#define _GNU_SOURCE
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <syslog.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "pid_clone.h"
#include "llid_trace.h"
#include "commun_daemon.h"
#include "ack_pending.h"

void cloonix_lock_fd_close(void);
extern int g_i_am_a_clone;

typedef struct t_clone
{
  int pid;
  int parent;
  int llid;
  t_launched_death death;
  void *data_end;
  char name[MAX_NAME_LEN];
  struct t_clone *prev;
  struct t_clone *next;
} t_clone;

static t_clone *g_head_clone;

static void clone_ended(t_clone *cur)
{
  int st = 0, status = -1;
  /* launched before the daemon() of the server: its end goes to init */
  if (cur->parent != getpid())
    status = 0;
  else if (waitpid(cur->pid, &st, 0) != cur->pid)
    KERR("ERROR clone %s pid %d is lost: %s", cur->name, cur->pid,
         strerror(errno));
  else
    status = WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st);
  KTRC("clone %s pid %d ended, status %d", cur->name, cur->pid, status);
  if (cur->llid)
    llid_trace_free(cur->llid, 0, __FUNCTION__);
  CHAIN_OUT(g_head_clone, cur);
  cur->death(cur->data_end, status, cur->name);
  clownix_free(cur, __FUNCTION__);
  ack_look_now();
}

static int clone_rx(int llid, int fd)
{
  t_clone *cur = g_head_clone;
  while (cur && (cur->llid != llid))
    cur = cur->next;
  if (cur)
    clone_ended(cur);
  return 1;
}

static void clone_err(int llid, int err, int from)
{
  KERR("ERROR the watch of a clone failed: llid %d, %d", llid, err);
}

/* no process left on the machine: the end of a child that failed */
static void timer_no_child(void *data)
{
  t_clone *cur = (t_clone *) data;
  cur->death(cur->data_end, 255, cur->name);
  clownix_free(cur, __FUNCTION__);
  ack_look_now();
}

/* nothing of the server is left in the child but its memory */
static void child_begin(void)
{
  closelog();
  g_i_am_a_clone = 1;
  /* the lines not logged by the server are told by it alone */
  g_kerr_gate_pending = NULL;
  openlog("forked_fct", 0, LOG_USER);
  signal(SIGURG, SIG_DFL);
  llid_free_all_llid();
  cloonix_lock_fd_close();
}

int pid_clone_launch(t_fct_to_launch fct, t_launched_death death,
                     void *data_start, void *data_end, char *name)
{
  int fd, pid;
  t_clone *cur = (t_clone *) clownix_malloc(sizeof(t_clone), 17);
  memset(cur, 0, sizeof(t_clone));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->death = death;
  cur->data_end = data_end;
  pid = fork();
  if (pid == 0)
    {
    child_begin();
    _exit(fct(data_start) ? 255 : 0);
    }
  if (pid == -1)
    {
    KERR("ERROR no process for %s: %s", name, strerror(errno));
    clownix_timeout_add(1, timer_no_child, (void *) cur, NULL, NULL);
    return 0;
    }
  cur->pid = pid;
  cur->parent = getpid();
  CHAIN_IN(g_head_clone, cur);
  fd = syscall(SYS_pidfd_open, pid, 0);
  if (fd >= 0)
    cur->llid = msg_watch_fd(fd, clone_rx, clone_err, "clone");
  if (!cur->llid)
    KOUT("ERROR clone %s pid %d not watched: %s", name, pid, strerror(errno));
  llid_trace_alloc(cur->llid);
  return pid;
}

void pid_clone_kill_single(int pid)
{
  t_clone *cur = g_head_clone;
  while (cur && (cur->pid != pid))
    cur = cur->next;
  if (cur)
    kill(pid, SIGKILL);
  else
    KERR("WARNING kill of pid %d: not a clone", pid);
}

void pid_clone_kill_all(void)
{
  t_clone *cur;
  for (cur = g_head_clone; cur; cur = cur->next)
    kill(cur->pid, SIGKILL);
}

void kerr_running_pids(void)
{
  t_clone *cur;
  for (cur = g_head_clone; cur; cur = cur->next)
    KERR("WARNING clone %s still running at the last step", cur->name);
}

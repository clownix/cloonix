/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The children of the server, by pid_clone.c of the server: one that ends
   after the daemon() of the server is no child of it any more, its end is no
   fault; those launched after it give their status. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "io_clownix.h"
#include "pid_clone.h"

void llid_trace_alloc(int llid) { (void) llid; }
void llid_trace_free(int llid, int is_clone, const char *fct)
{
  (void) is_clone; (void) fct;
  msg_delete_channel(llid);
}
void llid_free_all_llid(void) { }
void cloonix_lock_fd_close(void) { }
void ack_look_now(void) { }

static int g_seen, g_bad;

static int child(void *data)
{
  usleep(200000);
  return (data != NULL);
}

static void death(void *data, int status, char *name)
{
  int want = (int) (long) data;
  printf("clone_check: %s ended, status %d%s\n", name, status,
         (status == want) ? "" : ", NOT ITS OWN");
  if (status != want)
    g_bad = 1;
  if (++g_seen == 3)
    {
    fflush(stdout);
    _exit(g_bad);
    }
}

int main(void)
{
  int pid, status = 1;
  msg_mngt_init("clone_check", IO_MAX_BUF_LEN);
  pid_clone_launch(child, death, NULL, (void *) 0L, "one before the daemon");
  /* as daemon() does, its parent kept here to give the result */
  pid = fork();
  if (pid)
    {
    waitpid(pid, &status, 0);
    return (WIFEXITED(status) ? WEXITSTATUS(status) : 1);
    }
  channel_watch_start();
  pid_clone_launch(child, death, NULL, (void *) 0L, "one after");
  pid_clone_launch(child, death, (void *) 1L, (void *) 255L, "one that fails");
  msg_mngt_loop();
  return 1;
}

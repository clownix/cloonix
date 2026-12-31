/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A kvm that resets execs its program again from one of its threads: the
   server must not take that moment for its death. Looked at by the functions
   of suid_power.c, taken from it by check_io.sh, while this program does so
   again and again: never said dead; killed, said dead at once.
   exec_check <directory> [seconds] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "io_clownix.h"

#define DIR_UMID "umid"
static char g_dir[MAX_NAME_LEN];
static char **g_argv;

static char *get_work_vm_path(int vm_id)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/vm%d", g_dir, vm_id);
  return path;
}

#include "exec_check_look.h"

static void *again(void *arg)
{
  (void) arg;
  usleep(1000);
  execv("/proc/self/exe", g_argv);
  _exit(1);
}

int main(int argc, char **argv)
{
  char path[MAX_PATH_LEN];
  pthread_t thread;
  time_t end;
  long seen = 0, dead = 0;
  int pid, i;
  FILE *f;
  if (argc < 2)
    return 2;
  g_argv = argv;
  if (strstr(argv[1], "/vm1/"))
    {
    pthread_create(&thread, NULL, again, NULL);
    for (;;)
      pause();
    }
  snprintf(g_dir, sizeof(g_dir), "%s", argv[1]);
  mkdir(get_work_vm_path(1), 0700);
  snprintf(path, sizeof(path), "%s/%s", get_work_vm_path(1), DIR_UMID);
  mkdir(path, 0700);
  snprintf(path, sizeof(path), "%s/vm1/kvm", g_dir);
  pid = fork();
  if (pid == 0)
    {
    execl("/proc/self/exe", "exec_check", path, NULL);
    _exit(1);
    }
  snprintf(path, sizeof(path), "%s/%s/pid", get_work_vm_path(1), DIR_UMID);
  f = fopen(path, "w");
  if (!f)
    return 2;
  fprintf(f, "%d\n", pid);
  fclose(f);
  for (i = 0; (i < 1000) && (!read_umid_pid(1)); i++)
    usleep(1000);
  end = time(NULL) + ((argc > 2) ? atoi(argv[2]) : 4);
  while (time(NULL) < end)
    if (!read_umid_pid(1))
      {
      seen += 1;
      if (!is_in_exec(pid, 1))
        dead += 1;
      }
  kill(pid, SIGKILL);
  for (i = 0; (i < 1000) && is_in_exec(pid, 1); i++)
    usleep(1000);
  printf("exec_check: a program that starts itself again, %ld times with no "
         "line of its own, %ld times said dead; killed, %s\n", seen, dead,
         (i < 1000) ? "said dead" : "STILL SAID ALIVE");
  waitpid(pid, NULL, 0);
  return (dead || (!seen) || (i == 1000));
}

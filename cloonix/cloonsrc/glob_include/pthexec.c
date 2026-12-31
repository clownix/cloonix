/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <libgen.h>

#include "glob_common.h"

static int g_init_done=0;
static int g_is_in_toy;

#define PTHEXEC_LIST \
  X(pthexec_agent_iso_amd64,      "/insider_agents/insider_agent_x86_64.iso") \
  X(pthexec_agent_dir_cnt,        "/insider_agents/insider_agent_cnt") \
  X(pthexec_box_bin,              "/cloonfs/bin/cloonix-box") \
  X(pthexec_cloonix_cfg,          "/cloonfs/etc/cloonix.cfg") \
  X(pthexec_cxp_cli,              "/cloonfs/bin/cloonix-cxp-cli") \
  X(pthexec_dtach_bin,            "/cloonfs/bin/cloonix-dtach") \
  X(pthexec_usr_libexec_cloonix,  "") \
  X(pthexec_cloonfs_suid_power,   "/cloonfs/bin/cloonix-suid-power") \
  X(pthexec_cloonfs_lan,          "/cloonfs/bin/cloonix-lan") \
  X(pthexec_cloonfs_doorways,     "/cloonfs/bin/cloonix-doorways") \
  X(pthexec_cloonfs_gui_server,   "/cloonfs/bin/jscloonix/cloonix-gui-server") \
  Y(pthexec_kvm_bin,              "/cloonfs/bin/cloonix-kvm")

enum {
#define X(fn, rel) idx_##fn,
#define Y(fn, rel) idx_##fn,
PTHEXEC_LIST
#undef X
#undef Y
  pthexec_nb_paths
};

static const char *g_rel[] = {
#define X(fn, rel) rel,
#define Y(fn, rel) rel,
PTHEXEC_LIST
#undef X
#undef Y
};

static char g_path[pthexec_nb_paths][MAX_PATH_LEN];

int pthexec_running_in_toy(char *name)
{
  int result = 0;
  int fd, len, i, start, last = -1;
  char buf[2*MAX_PATH_LEN];

  fd = open("/proc/1/cmdline", O_RDONLY);
  if (fd < 0)
    return 0;
  memset(buf, 0, 2*MAX_PATH_LEN);
  len = read(fd, buf, 2*MAX_PATH_LEN - 1);
  close(fd);
  if (len <= 0)
    return 0;

  start = 0;
  for (i = 0; i < len; i++)
    {
    if (buf[i])
      continue;
    if (strstr(buf + start, CLOONIX_TOY_INIT))
      result = 1;
    if (buf[start])
      last = start;
    start = i + 1;
    }
  if ((result) && (name))
    {
    memset(name, 0, MAX_NAME_LEN);
    if (last < 0)
      KERR("ERROR pid 1 is %s with no net name after it", buf);
    else if (strstr(buf + last, "__"))
      {
      KERR("ERROR pid 1 gives the net as %s: setup.sh left a placeholder "
           "unsubstituted", buf + last);
      result = 0;
      }
    else
      strncpy(name, buf + last, MAX_NAME_LEN-1);
    }
  return result;
}

static int g_rank = -1;

void pthexec_set_rank(int rank)
{
  g_rank = rank;
}

char *pthexec_lan_port(int vm_id, int eth)
{
  static char name[MAX_NAME_LEN];
  if (g_rank < 0)
    KOUT("ERROR pthexec_set_rank not called");
  memset(name, 0, MAX_NAME_LEN);
  snprintf(name, MAX_NAME_LEN-1, "%s%d_%d_%d",
           LAN_PORT, g_rank, vm_id, eth);
  return name;
}

static char *readable(char *path)
{
  return (access(path, R_OK) == 0) ? path : NULL;
}

#define X(fn, rel) \
char *fn(void) \
{ \
  if (g_init_done != 1) \
    KOUT("ERROR pthexec path asked before its init"); \
  return g_path[idx_##fn]; \
}
#define Y(fn, rel) \
char *fn(void) \
{ \
  if (g_init_done != 1) \
    KOUT("ERROR pthexec path asked before its init"); \
  return readable(g_path[idx_##fn]); \
}
PTHEXEC_LIST
#undef X
#undef Y

/* The directory of the running binary: a helper the toy carries beside */
/* proxymous is found there, in the bundle it is cloonfs/bin. */
char *pthexec_self_bin_dir(void)
{
  static char dir[MAX_PATH_LEN];
  char path[MAX_PATH_LEN];
  int len;
  memset(dir, 0, MAX_PATH_LEN);
  len = (int) readlink("/proc/self/exe", path, MAX_PATH_LEN - 1);
  if (len <= 0)
    KERR("ERROR readlink /proc/self/exe %s", strerror(errno));
  else
    {
    path[len] = 0;
    snprintf(dir, MAX_PATH_LEN-1, "%s", dirname(path));
    }
  return dir;
}

void pthexec_init(void)
{
  const char *prefix;
  int i;
  if (g_init_done == 0)
    {
    g_init_done = 1;
    g_is_in_toy = pthexec_running_in_toy(NULL) ? 1 : 0;
    prefix = g_is_in_toy ? "/cloonix" : "/usr/libexec/cloonix";
    for (i = 0; i < pthexec_nb_paths; i++)
      snprintf(g_path[i], MAX_PATH_LEN-1, "%s%s", prefix, g_rel[i]);
    }
}

/* The words of line, cut in it, NULL after the last: a program is run by
   its words, no shell reads them. 0: none, or more than max - 1. */
int pthexec_words(char *line, char **argv, int max)
{
  char *save, *w = strtok_r(line, " ", &save);
  int nb = 0;
  for (; w; w = strtok_r(NULL, " ", &save))
    {
    if (nb == max - 1)
      {
      KERR("ERROR command of more than %d words, from %s", max - 1, argv[0]);
      return 0;
      }
    argv[nb++] = w;
    }
  argv[nb] = NULL;
  return nb;
}

FILE *pthexec_popen(char *cmd, int *child_pid)
{
  int pdes[2], pid;
  FILE *iop;
  char words[MAX_PATH_LEN], *argv[10];
  if ((!cmd) || (!cmd[0]) || (!child_pid))
    KOUT("ERROR popen with no command or no pid");
  *child_pid = 0;
  snprintf(words, sizeof(words), "%s", cmd);
  if (!pthexec_words(words, argv, 10))
    return NULL;
  if (pipe(pdes))
    {
    KERR("ERROR pipe %s", strerror(errno));
    return NULL;
    }
  if ((pid = fork()) < 0)
    {
    KERR("ERROR fork %s", strerror(errno));
    close(pdes[0]);
    close(pdes[1]);
    return NULL;
    }
  if (pid == 0)
    {
    close(pdes[0]);
    if (pdes[1] != STDOUT_FILENO)
      {
      if (dup2(pdes[1], STDOUT_FILENO) < 0)
        KOUT("ERROR dup2 %s", strerror(errno));
      close(pdes[1]);
      }
    execv(argv[0], argv);
    KOUT("ERROR execv %s %s", argv[0], strerror(errno));
    }
  close(pdes[1]);
  fcntl(pdes[0], F_SETFD, FD_CLOEXEC);
  iop = fdopen(pdes[0], "r");
  if (iop == NULL)
    {
    KERR("ERROR fdopen %s", strerror(errno));
    close(pdes[0]);
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return NULL;
    }
  *child_pid = pid;
  return iop;
}

int pthexec_pclose(FILE *iop, int child_pid)
{
  int wstatus = 0;
  if (iop)
    fclose(iop);
  if (child_pid <= 0)
    {
    KERR("WARNING pclose of a popen that never forked");
    return -1;
    }
  while (waitpid(child_pid, &wstatus, 0) < 0)
    {
    if (errno != EINTR)
      {
      KERR("ERROR waitpid %d %s", child_pid, strerror(errno));
      return -1;
      }
    }
  return wstatus;
}

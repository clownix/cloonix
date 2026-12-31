/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/syscall.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "pthexec.h"
#include "guard.h"

/* The rule of this file: a request reaching suid_power comes from the net
   owner, and the net owner is not root. */

static uid_t g_uid;
static gid_t g_gid;
static char  g_root[MAX_PATH_LEN];
static char  g_net[MAX_NAME_LEN];

void guard_init(uid_t uid, gid_t gid, char *net, char *root_path)
{
  g_uid = uid;
  g_gid = gid;
  memset(g_net, 0, MAX_NAME_LEN);
  memset(g_root, 0, MAX_PATH_LEN);
  strncpy(g_net, net, MAX_NAME_LEN-1);
  strncpy(g_root, root_path, MAX_PATH_LEN-1);
}

int guard_group_allows(uid_t uid)
{
  struct group *gr;
  struct passwd *pw;
  gid_t *list;
  int i, n = 64, ok = 0;
  if (uid == 0)
    return 1;
  gr = getgrnam(CLOONIX_GROUP);
  if (gr == NULL)
    return 1;
  pw = getpwuid(uid);
  if (pw == NULL)
    return 0;
  if (pw->pw_gid == gr->gr_gid)
    return 1;
  list = (gid_t *) malloc(n * sizeof(gid_t));
  if (list == NULL)
    KOUT("ERROR out of memory for %d groups", n);
  if (getgrouplist(pw->pw_name, pw->pw_gid, list, &n) == -1)
    {
    free(list);
    list = (gid_t *) malloc(n * sizeof(gid_t));
    if (list == NULL)
      KOUT("ERROR out of memory for %d groups", n);
    if (getgrouplist(pw->pw_name, pw->pw_gid, list, &n) == -1)
      n = 0;
    }
  for (i=0; i<n; i++)
    if (list[i] == gr->gr_gid)
      ok = 1;
  free(list);
  return ok;
}

int guard_path_in_root(char *path)
{
  int len = strlen(g_root);
  if ((!path) || (path[0] != '/'))
    return 0;
  if (strstr(path, ".."))
    return 0;
  if (strncmp(path, g_root, len))
    return 0;
  if (path[len] != '/')
    return 0;
  return 1;
}

/* Can the caller reach this path with their own credentials? */
int guard_caller_can_access(char *path, int mode)
{
  struct stat st;
  char dir[MAX_PATH_LEN];
  char *ptr;
  int result;
  if ((!path) || (path[0] != '/') || (strstr(path, "..")))
    return 0;
  if (g_uid == 0)
    return 1;
  /* AT_EACCESS: access() asks for the real uid, root once suidroot is done */
  cloonix_as_caller(1);
  if (stat(path, &st) == 0)
    result = (faccessat(AT_FDCWD, path, mode, AT_EACCESS) == 0);
  else
    {
    memset(dir, 0, MAX_PATH_LEN);
    strncpy(dir, path, MAX_PATH_LEN-1);
    ptr = strrchr(dir, '/');
    if ((ptr) && (ptr != dir))
      *ptr = 0;
    else
      strcpy(dir, "/");
    result = (faccessat(AT_FDCWD, dir, W_OK | X_OK, AT_EACCESS) == 0);
    }
  cloonix_as_caller(0);
  return result;
}

/* A directory of the caller to mount on, by the path given in at: one opened
   here, a link put there meanwhile changes nothing. -1 for any other. */
int guard_mount_point(char *path, char *at, int len)
{
  struct stat st;
  int fd = open(path, O_PATH | O_DIRECTORY | O_CLOEXEC);
  if ((fd < 0) || fstat(fd, &st))
    KERR("ERROR no mount on %s: %s", path, strerror(errno));
  else if (st.st_uid == g_uid)
    {
    snprintf(at, len, "/proc/self/fd/%d", fd);
    return fd;
    }
  else
    KERR("ERROR REFUSED mount on %s, of uid %d", path, (int) st.st_uid);
  if (fd >= 0)
    close(fd);
  return -1;
}

/* what a word of the launch of a machine may say: a file the caller can
   open, one of the net, or no file at all */
enum { of_caller_r = 1, of_caller_w, of_net, second_of_net, no_file };
static struct { char *key; int is; } g_words[] = {
  { "mem=", no_file }, { "cpus=", no_file }, { "noreboot", no_file },
  { "eth=", no_file }, { "disk=", of_caller_w }, { "kept=", of_caller_w },
  { "more=", of_caller_w }, { "read=", of_caller_r }, { "log=", of_net },
  { "pid=", of_net }, { "order=", of_net }, { "screen=", of_net },
  { "port=", second_of_net }, { NULL, 0 } };

static int guard_kvm_word(char *w)
{
  char *v;
  int i, ok = 0;
  for (i = 0; g_words[i].key; i++)
    if (!strncmp(w, g_words[i].key, strlen(g_words[i].key)))
      break;
  v = w + (g_words[i].key ? strlen(g_words[i].key) : 0);
  switch (g_words[i].is)
    {
    case of_caller_r: ok = guard_caller_can_access(v, R_OK); break;
    case of_caller_w: ok = guard_caller_can_access(v, W_OK); break;
    case second_of_net: v = strchr(v, ','); v = v ? v + 1 : w;
    /* fall through */
    case of_net: ok = guard_path_in_root(v); break;
    case no_file: ok = !strchr(v, '/'); break;
    }
  return ok;
}

/* dtach -n <socket> cloonix-kvm <vm> net= run= ...: the programs of cloonix,
   the namespace of the net, the caller as user, then what it may name. */
int guard_launch_line(char *line)
{
  char copy[MAX_PRINT_LEN], net[MAX_PATH_LEN], run[MAX_NAME_LEN];
  char *t, *save;
  int nb = 0, has_net = 0, has_run = 0, ok;
  snprintf(copy, sizeof(copy), "%s", line);
  snprintf(net, sizeof(net), "net=%s%s_%s", PATH_NAMESPACE, BASE_NAMESPACE,
           g_net);
  snprintf(run, sizeof(run), "run=%d:%d", (int) g_uid, (int) g_gid);
  for (t = strtok_r(copy, " ", &save); t; t = strtok_r(NULL, " ", &save))
    {
    if (nb == 0)
      ok = !strcmp(t, pthexec_dtach_bin());
    else if (nb == 1)
      ok = !strcmp(t, "-n");
    else if (nb == 2)
      ok = guard_path_in_root(t);
    else if (nb == 3)
      ok = !strcmp(t, pthexec_kvm_bin());
    else if (nb == 4)
      ok = !strchr(t, '/') && !strchr(t, '=');
    else if (!strcmp(t, net))
      ok = has_net = 1;
    else if (!strcmp(t, run))
      ok = has_run = 1;
    else
      ok = guard_kvm_word(t);
    nb++;
    if (!ok)
      {
      KERR("ERROR REFUSED launch line of uid %d, its word %d: %s",
           (int) g_uid, nb, t);
      return 0;
      }
    }
  if (has_net && has_run)
    return 1;
  KERR("ERROR REFUSED launch line without %s", has_net ? run : net);
  return 0;
}

/* a file of /proc/<pid>, its zeros made spaces: its length */
static int proc_read(int pid, char *name, char *buf, int max)
{
  char path[MAX_NAME_LEN];
  int fd, len, i;
  snprintf(path, sizeof(path), "/proc/%d/%s", pid, name);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  len = (fd < 0) ? 0 : read(fd, buf, max - 1);
  if (fd >= 0)
    close(fd);
  if (len < 0)
    len = 0;
  for (i = 0; i < len; i++)
    if (buf[i] == 0)
      buf[i] = ' ';
  buf[len] = 0;
  return len;
}

/* Killable: a process of the caller, one of a container of his, or a root
   process of this net (its work directory is on the command line). */
int guard_pid_is_callers(int pid)
{
  char buf[MAX_BIG_BUF], *ptr;
  int l = strlen(g_root);
  unsigned int uid;
  if (pid <= 1)
    return 0;
  proc_read(pid, "status", buf, sizeof(buf));
  ptr = strstr(buf, "\nUid:");
  if (ptr && (sscanf(ptr, "\nUid: %u", &uid) == 1) && (uid == g_uid))
    return 1;
  proc_read(pid, "uid_map", buf, sizeof(buf));
  if ((sscanf(buf, "%*u %u", &uid) == 1) && (uid == g_uid))
    return 1;
  proc_read(pid, "cmdline", buf, sizeof(buf));
  /* that of net1 is not that of net10 */
  for (ptr = strstr(buf, g_root); ptr; ptr = strstr(ptr + l, g_root))
    if (strchr(" /", ptr[l]))
      return 1;
  return 0;
}

/* sig to pid, 0 when sent. The number of a process that ended goes to
   another, of root maybe: the one looked at is the one that gets it. */
int guard_kill(int pid, int sig)
{
  int err = 0, fd = syscall(SYS_pidfd_open, pid, 0);
  if (fd < 0)
    return -1;
  if (!guard_pid_is_callers(pid))
    {
    KERR("ERROR REFUSED signal %d to pid %d, not a process of uid %d", sig,
         pid, (int) g_uid);
    err = EPERM;
    }
  else if (syscall(SYS_pidfd_send_signal, fd, sig, NULL, 0))
    err = errno;
  close(fd);
  errno = err;
  return err ? -1 : 0;
}

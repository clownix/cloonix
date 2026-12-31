/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>

#include "io_clownix.h"
#include "netns_file.h"

/* the mounts of the directory are seen from the other namespaces of mounts;
   the lock is held until the end of the make. That of ip netns and of the
   other nets too: a wait is said after LOCK_S. */
#define LOCK_S 10
static int dir_shared(void)
{
  int i, lock, bound = 0;
  mkdir(PATH_NAMESPACE, 0755);
  lock = open(PATH_NAMESPACE, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  for (i = 0; (i < LOCK_S * 1000) && flock(lock, LOCK_EX | LOCK_NB) &&
       (errno == EWOULDBLOCK); i++)
    usleep(1000);
  if (i == LOCK_S * 1000)
    KERR("WARNING %s locked for %d s by another program, waited for",
         PATH_NAMESPACE, LOCK_S);
  if ((lock < 0) || flock(lock, LOCK_EX))
    KERR("WARNING %s not locked: %s", PATH_NAMESPACE, strerror(errno));
  while (mount("", PATH_NAMESPACE, "none", MS_SHARED | MS_REC, NULL))
    {
    if ((errno != EINVAL) || bound ||
        mount(PATH_NAMESPACE, PATH_NAMESPACE, "none", MS_BIND | MS_REC, NULL))
      {
      KERR("ERROR the mount of %s: %s", PATH_NAMESPACE, strerror(errno));
      break;
      }
    bound = 1;
    }
  return lock;
}

int netns_file_del(char *name)
{
  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, name);
  umount2(path, MNT_DETACH);
  return unlink(path);
}

int netns_file_make(char *name, char *from)
{
  char path[MAX_PATH_LEN];
  int fd, err = 0, lock = dir_shared();
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, name);
  netns_file_del(name);
  fd = open(path, O_RDONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0);
  if ((fd < 0) || mount(from, path, "none", MS_BIND, NULL))
    {
    KERR("ERROR %s does not hold %s: %s", path, from, strerror(errno));
    err = -1;
    }
  if (fd >= 0)
    close(fd);
  if (lock >= 0)
    close(lock);
  return err;
}

int netns_enter(char *name)
{
  char path[MAX_PATH_LEN];
  int fd, err;
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, name);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  err = (fd < 0) || setns(fd, CLONE_NEWNET);
  if (err)
    KERR("ERROR namespace %s not entered: %s", path, strerror(errno));
  if (fd >= 0)
    close(fd);
  return err ? -1 : 0;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* An idmapped mount of a container image: every user sees it as his own. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <poll.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <sched.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/mount.h>

#include "io_clownix.h"
#include "guard.h"
#include "box_utils.h"
#include "tar_img.h"
#include "idmap.h"

#ifndef MOUNT_ATTR_IDMAP
#define MOUNT_ATTR_IDMAP 0x00100000
#endif
#ifndef MOUNT_ATTR_RDONLY
#define MOUNT_ATTR_RDONLY 0x00000001
#endif
#ifndef MOUNT_ATTR_NODEV
#define MOUNT_ATTR_NODEV 0x00000004
#endif
#ifndef OPEN_TREE_CLONE
#define OPEN_TREE_CLONE 1
#endif
#ifndef OPEN_TREE_CLOEXEC
#define OPEN_TREE_CLOEXEC O_CLOEXEC
#endif
#ifndef MOVE_MOUNT_F_EMPTY_PATH
#define MOVE_MOUNT_F_EMPTY_PATH 0x00000004
#endif
#ifndef MOVE_MOUNT_T_SYMLINKS
#define MOVE_MOUNT_T_SYMLINKS 0x00000010
#endif
#ifndef MOUNT_ATTR_SIZE_VER0
struct mount_attr {
  uint64_t attr_set;
  uint64_t attr_clr;
  uint64_t propagation;
  uint64_t userns_fd;
};
#define MOUNT_ATTR_SIZE_VER0 32
#endif

static char *g_why = "";

/* what the user can mend, "" for the rest */
char *idmap_why(void)
{
  return g_why;
}

static int write_map(int pid, char *kind, char *file, int owner, int me,
                     int me_start, int me_qty)
{
  int fd, len, o_start, o_qty, qty;
  char path[MAX_PATH_LEN];
  char txt[MAX_PATH_LEN];
  if (owner == 0)
    {
    o_start = 1;
    o_qty = me_qty;
    }
  else if (!tar_img_subid(file, owner, &o_start, &o_qty))
    {
    KERR("WARNING image owner %d has no range in %s, assuming %d:%d",
         owner, file, SUBID_FIRST, SUBID_QTY);
    o_start = SUBID_FIRST;
    o_qty = SUBID_QTY;
    }
  qty = (o_qty < me_qty) ? o_qty : me_qty;
  memset(txt, 0, MAX_PATH_LEN);
  len = snprintf(txt, MAX_PATH_LEN-1, "%d %d 1\n%d %d %d\n",
                 owner, me, o_start, me_start, qty);
  snprintf(path, MAX_PATH_LEN-1, "/proc/%d/%s", pid, kind);
  fd = open(path, O_WRONLY);
  if (fd < 0)
    {
    KERR("ERROR open %s: %s", path, strerror(errno));
    return -1;
    }
  if (write(fd, txt, len) != len)
    {
    KERR("ERROR write \"%s\" to %s: %s", txt, path, strerror(errno));
    close(fd);
    return -1;
    }
  close(fd);
  return 0;
}

static int make_userns(int owner_uid, int owner_gid, int uid, int gid,
                       int subuid_start, int subuid_qty,
                       int subgid_start, int subgid_qty)
{
  int pid, rc, fd = -1, sync[2], parent = getpid();
  char path[MAX_PATH_LEN];
  char ok = 0;
  struct pollfd pfd;
  if (pipe(sync))
    {
    KERR("ERROR pipe: %s", strerror(errno));
    return -1;
    }
  pid = fork();
  if (pid < 0)
    {
    KERR("ERROR fork: %s", strerror(errno));
    close(sync[0]);
    close(sync[1]);
    return -1;
    }
  if (pid == 0)
    {
    close(sync[0]);
    ok = unshare(CLONE_NEWUSER) ? 'k' : 'u';
    /* a stop kills its parent: left, it would refuse the next start */
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if ((getppid() != parent) || (write(sync[1], &ok, 1) != 1) ||
        (ok != 'u'))
      _exit(1);
    for (;;)
      pause();
    }
  /* the maps only once the child is in its new user namespace: a fixed
     sleep lost that race under load, the map then refused with EPERM */
  close(sync[1]);
  pfd.fd = sync[0];
  pfd.events = POLLIN;
  do
    rc = poll(&pfd, 1, 10000);
  while ((rc < 0) && (errno == EINTR));
  if ((rc != 1) || (read(sync[0], &ok, 1) != 1) ||
      (ok != 'u'))
    KERR("ERROR the child %d did not enter a new user namespace (%c)",
         pid, ok ? ok : '-');
  else if ((write_map(pid, "uid_map", "/etc/subuid", owner_uid, uid,
                 subuid_start, subuid_qty) == 0) &&
      (write_map(pid, "gid_map", "/etc/subgid", owner_gid, gid,
                 subgid_start, subgid_qty) == 0))
    {
    snprintf(path, MAX_PATH_LEN-1, "/proc/%d/ns/user", pid);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
      KERR("ERROR open %s: %s", path, strerror(errno));
    }
  close(sync[0]);
  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);
  return fd;
}

/* The owner whose ids get translated is the owner of the TREE, not of the
   directory holding it */
static int tree_owner(char *image, char *at, struct stat *st)
{
  struct stat top;
  char path[MAX_PATH_LEN];
  char *sub[] = {"usr", "etc", NULL};
  int i;
  if (stat(at, &top))
    {
    KERR("ERROR stat %s: %s", image, strerror(errno));
    return -1;
    }
  *st = top;
  for (i=0; sub[i]; i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "%s/%s", at, sub[i]);
    if (stat(path, st) == 0)
      break;
    }
  if (st->st_uid != top.st_uid)
    KERR("WARNING %s: top owned by %d, the tree under it by %d, mapping "
         "the tree's owner", image, top.st_uid, st->st_uid);
  return 0;
}

/* The files of a mounted image are those of the user: a tree of the bulk, of
   whom it is, else his own. at: where it is, opened. */
static int image_allowed(char *image, char *at, uid_t uid, struct stat *st)
{
  char bulk[PATH_MAX], real[PATH_MAX] = "?";
  struct stat top;
  int len;
  if (tree_owner(image, at, st))
    return 0;
  if ((stat(at, &top) == 0) && (top.st_uid == uid) && (st->st_uid == uid))
    return 1;
  if (realpath("/var/lib/cloonix/bulk", bulk) && realpath(at, real))
    {
    len = strlen(bulk);
    if ((!strncmp(real, bulk, len)) && (real[len] == '/'))
      return 1;
    }
  KERR("ERROR REFUSED image %s: it leads to %s, neither in the bulk nor of "
       "uid %d", image, real, (int) uid);
  g_why = "its image is a link out of the bulk, to a tree that is not yours: "
          "move it in the bulk, or chown it";
  return 0;
}

static int mount_with(unsigned long long attr_set, char *image, char *target,
                      int uid, int gid, int subuid_start, int subuid_qty,
                      int subgid_start, int subgid_qty)
{
  struct stat st;
  struct mount_attr attr;
  char at[MAX_NAME_LEN], on[MAX_NAME_LEN];
  int nsfd = -1, tree, result = -1, place;
  int dir = open(image, O_PATH | O_DIRECTORY | O_CLOEXEC);
  snprintf(at, sizeof(at), "/proc/self/fd/%d", dir);
  if (image_allowed(image, at, uid, &st))
    nsfd = make_userns(st.st_uid, st.st_gid, uid, gid, subuid_start,
                       subuid_qty, subgid_start, subgid_qty);
  if (nsfd < 0)
    {
    if (dir >= 0)
      close(dir);
    return -1;
    }
  place = guard_mount_point(target, on, sizeof(on));
  tree = syscall(SYS_open_tree, dir, "", AT_EMPTY_PATH |
                 OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC);
  if (tree < 0)
    KERR("ERROR open_tree %s: %s", image, strerror(errno));
  else
    {
    memset(&attr, 0, sizeof(attr));
    attr.attr_set = attr_set;
    attr.userns_fd = nsfd;
    if (syscall(SYS_mount_setattr, tree, "", AT_EMPTY_PATH, &attr,
                MOUNT_ATTR_SIZE_VER0))
      KERR("ERROR mount_setattr idmap on %s: %s (kernel 5.12 or later "
           "needed, 5.19 for an overlay on it)", image, strerror(errno));
    else if ((place < 0) || syscall(SYS_move_mount, tree, "", AT_FDCWD, on,
                          MOVE_MOUNT_F_EMPTY_PATH | MOVE_MOUNT_T_SYMLINKS))
      KERR("ERROR move_mount %s onto %s: %s", image, target, strerror(errno));
    else
      {
      KTRC("%s idmapped onto %s%s: owner %d:%d seen as %d:%d", image, target,
           (attr_set & MOUNT_ATTR_RDONLY) ? " read only" : "",
           st.st_uid, st.st_gid, uid, gid);
      result = 0;
      }
    close(tree);
    }
  if (place >= 0)
    close(place);
  close(dir);
  close(nsfd);
  return result;
}

/* Persistent: the mount is the root file-system, written. Without devices, a
   node in an image is of whom made the disk it is on. */
int idmap_mount(char *image, char *target, int uid, int gid,
                int subuid_start, int subuid_qty,
                int subgid_start, int subgid_qty)
{
  return mount_with(MOUNT_ATTR_IDMAP | MOUNT_ATTR_NODEV, image, target,
                    uid, gid, subuid_start, subuid_qty,
                    subgid_start, subgid_qty);
}

/* Lower of an overlay: the kernel refuses any write through the mount. */
int idmap_mount_ro(char *image, char *target, int uid, int gid,
                   int subuid_start, int subuid_qty,
                   int subgid_start, int subgid_qty)
{
  return mount_with(MOUNT_ATTR_IDMAP | MOUNT_ATTR_RDONLY, image, target,
                    uid, gid, subuid_start, subuid_qty,
                    subgid_start, subgid_qty);
}

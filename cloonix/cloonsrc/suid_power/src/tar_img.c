/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <stdint.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include "io_clownix.h"
#include "box_utils.h"
#include "box.h"
#include "utils.h"
#include "tar_img.h"

/* the name of a uid, out of /etc/passwd: 1 when it has one */
static int user_of(int id, char *user)
{
  char line[MAX_PATH_LEN], *name_end, *uid_at;
  int uid, found = 0;
  FILE *fh = fopen("/etc/passwd", "r");
  if (!fh)
    KERR("ERROR /etc/passwd: %s", strerror(errno));
  while (fh && (!found) && fgets(line, MAX_PATH_LEN-1, fh))
    {
    name_end = strchr(line, ':');
    uid_at = name_end ? strchr(name_end + 1, ':') : NULL;
    if (uid_at && (sscanf(uid_at, ":%d", &uid) == 1) && (uid == id))
      {
      *name_end = 0;
      strcpy(user, line);
      found = 1;
      }
    }
  if (fh)
    fclose(fh);
  return found;
}

/* the range of user_name, 1 when it has one; top, past the last of all */
static int read_subid(char *file, char *user_name, int *start, int *qty,
                      int *top)
{
  int s, q, found = 0;
  char line[MAX_PATH_LEN], name[MAX_PATH_LEN];
  FILE *fh = fopen(file, "r");
  *top = SUBID_FIRST;
  while (fh && fgets(line, sizeof(line), fh))
    {
    if (sscanf(line, "%299[^:]:%d:%d", name, &s, &q) != 3)
      continue;
    if (s + q > *top)
      *top = s + q;
    if ((!found) && (!strcmp(name, user_name)))
      {
      found = 1;
      *start = s;
      *qty = q;
      }
    }
  if (fh)
    fclose(fh);
  return found;
}

int tar_img_subid(char *file, int id, int *start, int *qty)
{
  char user[MAX_PATH_LEN];
  int top;
  return (user_of(id, user) && read_subid(file, user, start, qty, &top));
}

static int add_subid(char *file, char *user_name, int top, int *start,
                     int *qty)
{
  FILE *fh = fopen(file, "a");
  if (fh == NULL)
    {
    KERR("ERROR cannot write %s to give %s a range", file, user_name);
    return -1;
    }
  fprintf(fh, "%s:%d:%d\n", user_name, top, SUBID_QTY);
  fclose(fh);
  KERR("WARNING %s had no range in %s, added %s:%d:%d",
       user_name, file, user_name, top, SUBID_QTY);
  *start = top;
  *qty = SUBID_QTY;
  return 0;
}

static int range_of(char *file, char *user_name, int *start, int *qty)
{
  int top;
  if (read_subid(file, user_name, start, qty, &top))
    return 0;
  return add_subid(file, user_name, top, start, qty);
}

/* Follows the links of path inside root, an absolute target stays in root. */
static int rootfs_resolve(char *root, char *path, char *out, struct stat *sb)
{
  int hops = 0, len;
  char cur[MAX_PATH_LEN], done[MAX_PATH_LEN], link[MAX_PATH_LEN];
  char next[2*MAX_PATH_LEN];
  char *rest, *comp, *slash;
  memset(cur, 0, MAX_PATH_LEN);
  strncpy(cur, path, MAX_PATH_LEN-1);
  while (1)
    {
    memset(done, 0, MAX_PATH_LEN);
    rest = cur;
    while ((comp = strsep(&rest, "/")) != NULL)
      {
      if ((comp[0] == 0) || (!strcmp(comp, ".")))
        continue;
      if (!strcmp(comp, ".."))
        {
        slash = strrchr(done, '/');
        if (slash)
          *slash = 0;
        continue;
        }
      if (strlen(done) + strlen(comp) + 2 >= MAX_PATH_LEN)
        return -1;
      strcat(done, "/");
      strcat(done, comp);
      snprintf(out, MAX_PATH_LEN-1, "%s%s", root, done);
      if (lstat(out, sb))
        return -1;
      if ((sb->st_mode & S_IFMT) != S_IFLNK)
        continue;
      if (++hops > 40)
        return -1;
      len = readlink(out, link, MAX_PATH_LEN-2);
      if (len <= 0)
        return -1;
      link[len] = 0;
      if (link[0] != '/')
        {
        slash = strrchr(done, '/');
        *(slash+1) = 0;
        }
      else
        done[0] = 0;
      snprintf(next, 2*MAX_PATH_LEN-1, "%s%s/%s", done, link, rest ? rest : "");
      if (strlen(next) >= MAX_PATH_LEN)
        return -1;
      strcpy(cur, next);
      break;
      }
    if (comp == NULL)
      return 0;
    }
}

static unsigned long le_num(unsigned char *p, int nb)
{
  unsigned long v = 0;
  while (nb--)
    v = (v << 8) | p[nb];
  return v;
}

/* PT_INTERP of a little-endian elf: 1 found, 0 none, -1 not an elf. */
static int elf_interp(char *file, char *interp)
{
  unsigned char h[64], p[56];
  unsigned long phoff, off, sz;
  int i, phnum, phsz, rd, is64, result = 0;
  /* a plain file and nothing else is opened, whatever took its name since */
  char at[MAX_NAME_LEN];
  struct stat st;
  FILE *fh = NULL;
  int fd = open(file, O_PATH | O_NOFOLLOW | O_CLOEXEC);
  memset(interp, 0, MAX_PATH_LEN);
  snprintf(at, sizeof(at), "/proc/self/fd/%d", fd);
  if ((fd >= 0) && (!fstat(fd, &st)))
    {
    errno = EINVAL;
    if (S_ISREG(st.st_mode))
      fh = fopen(at, "r");
    }
  if (fd >= 0)
    close(fd);
  if (fh == NULL)
    {
    if (errno != ENOENT)
      KERR("WARNING open %s: %s", file, strerror(errno));
    return -1;
    }
  if ((fread(h, 1, 64, fh) != 64) || (memcmp(h, "\x7f" "ELF", 4)) ||
      (h[5] != 1))
    {
    fclose(fh);
    return -1;
    }
  is64 = (h[4] == 2);
  phoff = is64 ? le_num(h+32, 8) : le_num(h+28, 4);
  phsz  = is64 ? le_num(h+54, 2) : le_num(h+42, 2);
  phnum = is64 ? le_num(h+56, 2) : le_num(h+44, 2);
  rd = (phsz < 56) ? phsz : 56;
  for (i=0; (result == 0) && (i<phnum); i++)
    {
    if ((fseek(fh, phoff + i*phsz, SEEK_SET)) ||
        (fread(p, 1, rd, fh) != (size_t) rd))
      break;
    if (le_num(p, 4) != 3)
      continue;
    off = is64 ? le_num(p+8, 8)  : le_num(p+4, 4);
    sz  = is64 ? le_num(p+32, 8) : le_num(p+16, 4);
    if ((sz == 0) || (sz >= MAX_PATH_LEN) || (fseek(fh, off, SEEK_SET)) ||
        (fread(interp, 1, sz, fh) != sz))
      break;
    interp[sz] = 0;
    result = 1;
    }
  fclose(fh);
  return result;
}

/* The files a container needs to start, a copy without tar loses the links */
static int check_rootfs_start_files(char *root, char *image, char *why)
{
  static char *dirs[] = {"/usr", "/etc", "/bin", "/sbin", "/lib", "/lib64", NULL};
  struct stat sb;
  char path[MAX_PATH_LEN], resolved[MAX_PATH_LEN], interp[MAX_PATH_LEN];
  char *bad = NULL, *what = "";
  int i;
  for (i=0; (bad == NULL) && (dirs[i] != NULL); i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "%s%s", root, dirs[i]);
    if (lstat(path, &sb))
      {
      if (i < 3)
        {
        bad = dirs[i];
        what = "is missing";
        }
      }
    else if ((sb.st_mode & S_IFMT) == S_IFREG)
      {
      bad = dirs[i];
      what = "is a plain file where a directory or a link is expected";
      }
    else if ((rootfs_resolve(root, dirs[i], resolved, &sb)) ||
             ((sb.st_mode & S_IFMT) != S_IFDIR))
      {
      bad = dirs[i];
      what = "is a link that leads to no directory";
      }
    }
  if (bad == NULL)
    {
    if ((rootfs_resolve(root, "/bin/sh", resolved, &sb)) ||
        ((sb.st_mode & S_IFMT) != S_IFREG))
      {
      bad = "/bin/sh";
      what = "leads to no file";
      }
    else if (!(sb.st_mode & S_IXUSR))
      {
      bad = "/bin/sh";
      what = "is not executable";
      }
    else if ((elf_interp(resolved, interp) == 1) &&
             ((rootfs_resolve(root, interp, resolved, &sb)) ||
              ((sb.st_mode & S_IFMT) != S_IFREG)))
      {
      bad = interp;
      what = "(the loader of /bin/sh) leads to no file";
      }
    }
  if (bad)
    {
    snprintf(why, MAX_PATH_LEN-1, "image %s: %s %s, the root file-system is "
             "damaged (copied without tar?), re-extract it from its tar.gz",
             image, bad, what);
    return -1;
    }
  return 0;
}

/* the user of the container and the ranges of its users */
static int users_of(t_box *cur, char *why)
{
  struct stat st;
  char user_name[MAX_PATH_LEN], host[MAX_PATH_LEN], *rel;
  int gone, uid = (int) get_caller_uid();
  cur->uid_image = uid;
  /* as the caller: no answer about the files he cannot see */
  cloonix_as_caller(1);
  gone = stat(cur->lower, &st);
  cloonix_as_caller(0);
  if (gone)
    {
    snprintf(why, MAX_PATH_LEN-1, "image %s: %s", cur->lower,
             strerror(errno));
    return -1;
    }
  if (uid == 0)
    {
    if ((st.st_uid == 0) || (!cur->is_persistent))
      return 0;
    rel = strstr(cur->lower, "/bulk_host/");
    if (rel)
      snprintf(host, MAX_PATH_LEN-1, "/var/lib/cloonix/bulk/%s", rel+11);
    else
      snprintf(host, MAX_PATH_LEN-1, "%s (its path on the host)", cur->lower);
    /* chown -R would clear the setuid bits: a copy by tar keeps them */
    snprintf(why, MAX_PATH_LEN-1, "image %s is owned by another user "
             "and this toy cannot write to it (persistent), a copy of "
             "your own on the host: d=%s; mkdir $d.mine && sudo tar -C $d "
             "-cf - . | tar -C $d.mine -xpf -", cur->lower, host);
    return -1;
    }
  if (!user_of(uid, user_name))
    {
    snprintf(why, MAX_PATH_LEN-1, "uid %d has no name in /etc/passwd, its "
             "containers no subuid range", uid);
    return -1;
    }
  snprintf(why, MAX_PATH_LEN-1, "no range of users for %s in /etc/subuid or "
           "/etc/subgid", user_name);
  if (range_of("/etc/subuid", user_name, &(cur->subuid_start),
               &(cur->subuid_qty)) ||
      range_of("/etc/subgid", user_name, &(cur->subgid_start),
               &(cur->subgid_qty)))
    return -1;
  return 0;
}

/* Of every net of the machine: the image held by its container, alone when
   it is persistent. A file-system without locks holds nothing. */
static int held_by_another(t_box *cur)
{
  cur->image_fd = open(cur->lower, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  return (flock(cur->image_fd, LOCK_NB | (cur->is_persistent ? LOCK_EX :
                                          LOCK_SH)) &&
          (errno == EWOULDBLOCK));
}

int tar_img_check(t_box *cur, char *why)
{
  struct stat st;
  int user = box_image_user(cur->lower);
  if (users_of(cur, why))
    return -1;
  /* Run as root, access() answers W_OK for anything: the mode bit of
     the owner is the test, a tree left read only is not persistent. */
  if (access(cur->lower, R_OK) ||
      (cur->is_persistent && (stat(cur->lower, &st) ||
                              (!(st.st_mode & S_IWUSR)))))
    snprintf(why, MAX_PATH_LEN-1, "image %s is not %s", cur->lower,
             cur->is_persistent ? "writable, --persistent needs to write in "
             "it" : "readable");
  else if (check_rootfs_start_files(cur->lower, cur->image, why))
    return -1;
  else if (cur->is_persistent && (!strcmp(cur->image, "self_rootfs")))
    snprintf(why, MAX_PATH_LEN-1, "self_rootfs cannot be persistent");
  else if (user && (user != (cur->is_persistent ? 2 : 1)))
    snprintf(why, MAX_PATH_LEN-1, "image %s is in use by a %s container: "
             "an image in use is either persistent or not, delete that "
             "container first", cur->lower,
             (user == 2) ? "--persistent" : "non persistent");
  else if (user == 2)
    snprintf(why, MAX_PATH_LEN-1, "image %s is in use by a --persistent "
             "container: a persistent image takes one container at a time",
             cur->lower);
  else if (held_by_another(cur))
    snprintf(why, MAX_PATH_LEN-1, "image %s is in use by a container of "
             "another net of this machine: a persistent image takes one "
             "container at a time", cur->lower);
  else
    return 0;
  return -1;
}

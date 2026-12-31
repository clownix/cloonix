/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The walk of bulk, run by a thread: no malloc, no stdio, no getpwuid, no */
/* strerror, whose locks a clone of the loop could inherit held. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/syscall.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "targz.h"
#include "bulk_scan.h"

/* a seqlock: g_fd_seq odd while a walk opens or closes its fd */
static unsigned long g_fd_seq;
static int g_fd_held;

static void fd_seq(void)
{
  __atomic_add_fetch(&g_fd_seq, 1, __ATOMIC_SEQ_CST);
}

int bulk_scan_fds_less(int (*count)(void))
{
  unsigned long s1, s2;
  int i, nb, held;
  for (i = 0; i < 3; i++)
    {
    s1 = __atomic_load_n(&g_fd_seq, __ATOMIC_SEQ_CST);
    held = __atomic_load_n(&g_fd_held, __ATOMIC_SEQ_CST);
    nb = count();
    if (nb < 0)
      return -1;
    s2 = __atomic_load_n(&g_fd_seq, __ATOMIC_SEQ_CST);
    if ((!(s1 & 1)) && (s1 == s2))
      return nb - held;
    }
  return -1;
}

/* once per walk: bulk is gone through for each list */
static void note(t_bulk_scan *s, int level, char *fmt, ...)
{
  va_list ap;
  int i;
  if (s->nb_notes >= BULK_NOTES)
    return;
  va_start(ap, fmt);
  vsnprintf(s->notes[s->nb_notes], MAX_PATH_LEN, fmt, ap);
  va_end(ap);
  for (i = 0; i < s->nb_notes; i++)
    if (!strcmp(s->notes[i], s->notes[s->nb_notes]))
      return;
  s->note_level[s->nb_notes] = level;
  s->nb_notes += 1;
}

static const char *err_name(int err)
{
#ifdef __GLIBC__
  const char *name = strerrorname_np(err);
#else
  const char *name = strerror(err);
#endif
  return name ? name : "an unknown error";
}

static void name_set(char *dst, char *src)
{
  memset(dst, 0, MAX_NAME_LEN);
  strncpy(dst, src, MAX_NAME_LEN-1);
}

static int ends_with_suffix(char *str, char *suffix)
{
  size_t lenstr = strlen(str), lensuffix = strlen(suffix);
  return ((lensuffix < lenstr) &&
          (strcmp(str + lenstr - lensuffix, suffix) == 0));
}

static int is_duplicate(t_slowperiodic *lst, char *name, int max)
{
  int i;
  for (i=0; i<max; i++)
    if (!strcmp(lst[i].name, name))
      return 1;
  return 0;
}

/* A cnt rootfs is a directory with the shell box starts. */
static int has_cnt_rootfs(t_bulk_scan *s, char *bulk, char *image)
{
  struct stat sb;
  char target[MAX_PATH_LEN];
  char *shell[2] = {"bin/sh", "usr/bin/sh"};
  int i;
  if (!strcmp(image, "self_rootfs"))
    return 1;
  for (i=0; i<2; i++)
    {
    snprintf(target, MAX_PATH_LEN, "%s/%s/%s", bulk, image, shell[i]);
    if (lstat(target, &sb))
      continue;
    if (((sb.st_mode & S_IFMT) == S_IFLNK) ||
        ((sb.st_mode & S_IFMT) == S_IFREG))
      return 1;
    note(s, BULK_ERROR, "image %s/%s: %s is neither a link nor a file",
         bulk, image, shell[i]);
    }
  note(s, BULK_TRACE, "%s/%s has no /bin/sh, not a container rootfs",
       bulk, image);
  return 0;
}

static int entry_is(char *dir, struct dirent *ent, int dtype, mode_t mode)
{
  struct stat sb;
  char full[MAX_PATH_LEN];
  if (ent->d_type == dtype)
    return 1;
  if (ent->d_type != DT_UNKNOWN)
    return 0;
  snprintf(full, MAX_PATH_LEN, "%s/%s", dir, ent->d_name);
  return ((lstat(full, &sb) == 0) && ((sb.st_mode & S_IFMT) == mode));
}

/* One entry: a cnt rootfs tree, or a file with the suffix. */
static void list_entry(t_bulk_scan *s, char *path, char *suffix,
                       struct dirent *ent, t_slowperiodic *lst, int *nb)
{
  int keep;
  if (ent->d_name[0] == 0)
    {
    note(s, BULK_ERROR, "dir %s: an entry with an empty name", path);
    return;
    }
  /* a hidden tree is no image; a hidden file of the suffix is */
  if ((!strcmp(ent->d_name, ".")) || (!strcmp(ent->d_name, "..")) ||
      ((!suffix) && (ent->d_name[0] == '.')))
    return;
  if (suffix)
    keep = (entry_is(path, ent, DT_REG, S_IFREG) &&
            ends_with_suffix(ent->d_name, suffix));
  else
    keep = (entry_is(path, ent, DT_DIR, S_IFDIR) &&
            has_cnt_rootfs(s, path, ent->d_name));
  if (keep && !is_duplicate(lst, ent->d_name, *nb))
    {
    name_set(lst[*nb].name, ent->d_name);
    *nb += 1;
    }
}

static void list_dir(t_bulk_scan *s, char *path, char *suffix,
                     t_slowperiodic *lst, int *nb)
{
  char buf[32768];
  struct dirent *ent;
  ssize_t len, pos;
  int fd, err;
  fd_seq();
  fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  err = errno;
  if (fd >= 0)
    __atomic_add_fetch(&g_fd_held, 1, __ATOMIC_SEQ_CST);
  fd_seq();
  if (fd < 0)
    {
    /* bulk_host is there in a toy only */
    if (err != ENOENT)
      note(s, BULK_ERROR, "open of %s: %s", path, err_name(err));
    return;
    }
  while (*nb < BULK_LIST)
    {
    len = syscall(SYS_getdents64, fd, buf, sizeof(buf));
    if (len < 0)
      note(s, BULK_ERROR, "read of %s: %s", path, err_name(errno));
    if (len <= 0)
      break;
    for (pos = 0; (pos < len) && (*nb < BULK_LIST); pos += ent->d_reclen)
      {
      ent = (struct dirent *) (buf + pos);
      list_entry(s, path, suffix, ent, lst, nb);
      }
    }
  fd_seq();
  err = close(fd) ? errno : 0;
  __atomic_sub_fetch(&g_fd_held, 1, __ATOMIC_SEQ_CST);
  fd_seq();
  if (err)
    note(s, BULK_ERROR, "close of %s: %s", path, err_name(err));
}

/* Owner of the tree: usr/ of a directory (its top may differ), the file. */
static long owner_of(t_bulk_scan *s, char *bulk, char *name, int is_dir)
{
  struct stat sb;
  char path[MAX_PATH_LEN];
  int rc = -1;
  if (is_dir)
    {
    snprintf(path, MAX_PATH_LEN, "%s/%s/usr", bulk, name);
    rc = stat(path, &sb);
    }
  if (rc)
    {
    snprintf(path, MAX_PATH_LEN, "%s/%s", bulk, name);
    rc = stat(path, &sb);
    }
  if (rc)
    {
    note(s, BULK_WARNING, "%s/%s: owner unreadable, %s", bulk, name,
         err_name(errno));
    return -1;
    }
  return (long) sb.st_uid;
}

static void owned_list(t_bulk_scan *s, char *bulk)
{
  static char *suffix[3] = {NULL, ".tar.gz", ".qcow2"};
  t_slowperiodic *lst = s->scratch;
  int i, k, n;
  t_image_item *it;
  for (k=0; k<3; k++)
    {
    n = 0;
    list_dir(s, bulk, suffix[k], lst, &n);
    for (i=0; (i<n) && (s->nb_images<BULK_LIST); i++)
      {
      it = &(s->images[s->nb_images]);
      if (k == 0)
        name_set(it->kind, targz_is_extracted_name(lst[i].name) ?
                           "targz" : "cnt");
      else
        name_set(it->kind, (k == 1) ? "tar.gz" : "qcow2");
      name_set(it->name, lst[i].name);
      s->owner_uid[s->nb_images] = owner_of(s, bulk, lst[i].name, (k == 0));
      name_set(it->owner, (s->owner_uid[s->nb_images] < 0) ? "?" : "");
      s->nb_images += 1;
      }
    }
}

void bulk_scan(t_bulk_scan *s, char *bulk, char *bulk_host)
{
  s->nb_qcow2 = 0;
  s->nb_cnt = 0;
  s->nb_images = 0;
  s->nb_notes = 0;
  list_dir(s, bulk, ".qcow2", s->qcow2, &(s->nb_qcow2));
  list_dir(s, bulk_host, ".qcow2", s->qcow2, &(s->nb_qcow2));
  list_dir(s, bulk, NULL, s->cnt, &(s->nb_cnt));
  list_dir(s, bulk_host, NULL, s->cnt, &(s->nb_cnt));
  owned_list(s, bulk);
  if (strcmp(bulk, bulk_host))
    owned_list(s, bulk_host);
  s->full_qcow2 = (s->nb_qcow2 >= BULK_LIST);
  s->full_cnt = (s->nb_cnt >= BULK_LIST);
  s->full_images = (s->nb_images >= BULK_LIST);
}

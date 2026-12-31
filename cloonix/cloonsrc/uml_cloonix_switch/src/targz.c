/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A cnt image given as bulk/<image>.tar.gz when bulk/<image>/ is absent. */
/* Extracted once into bulk/<image>_targz, shared by every net; the cnt is */
/* created on that directory. Never persistent, by its name. The tree stays */
/* what the tar.gz holds: its modes are the image's (untar.c), so they do */
/* not protect it; suid_power mounts it read only under the overlay. */
/* Top writable: a plain rm -rf removes it. */
#define _XOPEN_SOURCE 700
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <dirent.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "pid_clone.h"
#include "uml_clownix_switch.h"
#include "targz.h"
#include "untar.h"

#define TARGZ_SUFFIX "_targz"
/* Marker at the top of an extracted tree, holding the size and mtime of the
   tar.gz extracted; a tree without it, or naming another tar.gz, is redone.
   4: trees of 3 can lack their setuid bits. 5: a replaced tar.gz was not
   extracted again. */
#define TARGZ_MARKER ".cloonix_targz_5"

typedef struct t_pending
{
  int llid;
  int tid;
  t_topo_cnt cnt;
  struct t_pending *next;
} t_pending;

typedef struct t_job
{
  char image[MAX_NAME_LEN];
  char bulk[MAX_PATH_LEN];
  t_pending *head;
  struct t_job *next;
} t_job;

static t_job *g_head;

/* Host-side uid of this process (toy: uid 0 of a userns), via /proc/self/uid_map. */
static int host_uid(void)
{
  unsigned int in, out, len, me = getuid();
  char line[128];
  FILE *fp = fopen("/proc/self/uid_map", "r");
  if (fp)
    {
    while (fgets(line, sizeof(line), fp))
      {
      if ((sscanf(line, "%u %u %u", &in, &out, &len) == 3) &&
          (me >= in) && (me < in + len))
        {
        fclose(fp);
        return (int) (out + (me - in));
        }
      }
    fclose(fp);
    }
  return (int) me;
}

static int is_dir(char *path)
{
  struct stat sb;
  return ((stat(path, &sb) == 0) && S_ISDIR(sb.st_mode));
}

static int ends_with(char *name, char *suffix)
{
  int ln = strlen(name), ls = strlen(suffix);
  return ((ln > ls) && (!strcmp(name + ln - ls, suffix)));
}

/* The bulk holding <image>.tar.gz, when no bulk holds <image>/. */
static char *targz_bulk(char *image)
{
  static char bulk[MAX_PATH_LEN];
  char path[MAX_PATH_LEN];
  char *cand[2];
  int i, nb = 1;
  cand[0] = cfg_get_bulk();
  if (get_running_in_toy())
    cand[nb++] = cfg_get_bulk_host();
  for (i=0; i<nb; i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "%s/%s", cand[i], image);
    if (is_dir(path))
      return NULL;
    }
  for (i=0; i<nb; i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "%s/%s.tar.gz", cand[i], image);
    if (access(path, R_OK) == 0)
      {
      strncpy(bulk, cand[i], MAX_PATH_LEN-1);
      return bulk;
      }
    }
  return NULL;
}

/* Why the directory of the image, in whichever bulk, is not persistent: a */
/* tree chmoded read only by its owner, a disk mounted read only; or NULL. */
static char *dir_read_only(char *image, char *found)
{
  struct stat sb;
  struct statvfs disk;
  char path[MAX_PATH_LEN];
  char *cand[2];
  int i, nb = 1;
  cand[0] = cfg_get_bulk();
  if (get_running_in_toy())
    cand[nb++] = cfg_get_bulk_host();
  for (i=0; i<nb; i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "%s/%s", cand[i], image);
    if ((stat(path, &sb) == 0) && S_ISDIR(sb.st_mode))
      {
      strncpy(found, path, MAX_PATH_LEN-1);
      if ((sb.st_mode & S_IWUSR) == 0)
        return "no write bit for its owner";
      if ((!statvfs(path, &disk)) && (disk.f_flag & ST_RDONLY))
        return "Read-only file system";
      return NULL;
      }
    }
  return NULL;
}

static int rw_dir_cb(const char *path, const struct stat *sb, int flag,
                     struct FTW *ftw)
{
  if ((flag == FTW_D) || (flag == FTW_DNR))
    chmod(path, 0700);
  return 0;
}

/* the entries a rm_tree left, the first named */
static int g_rm_nb, g_rm_err;
static char g_rm_first[MAX_PATH_LEN];

static int rm_cb(const char *path, const struct stat *sb, int flag,
                 struct FTW *ftw)
{
  if ((flag == FTW_DP) ? rmdir(path) : ((flag != FTW_D) && unlink(path)))
    {
    if (!g_rm_nb++)
      {
      snprintf(g_rm_first, MAX_PATH_LEN, "%s", path);
      g_rm_err = errno;
      }
    }
  return 0;
}

/* Directories without a write bit are made writable first; a failed chmod
   shows as the entries left. */
static void rm_tree(char *path)
{
  g_rm_nb = 0;
  nftw(path, rw_dir_cb, 16, FTW_PHYS);
  nftw(path, rm_cb, 16, FTW_DEPTH|FTW_PHYS);
  if (g_rm_nb)
    KERR("WARNING %s: %d entries not erased, the first %s: %s", path,
         g_rm_nb, g_rm_first, strerror(g_rm_err));
}

/* A tree a container stands on: another mount of its device whose root is
   the tree or below, in the mount table. Unreadable table: in use. */
static int tree_in_use(char *dir)
{
  FILE *fp = fopen("/proc/self/mountinfo", "r");
  char line[3*MAX_PATH_LEN], root[MAX_PATH_LEN], mnt[MAX_PATH_LEN];
  char best[MAX_PATH_LEN] = "", broot[MAX_PATH_LEN] = "/";
  char rel[2*MAX_PATH_LEN];
  unsigned int maj, min, bmaj = 0, bmin = 0;
  size_t len;
  int used = 0;
  if (fp == NULL)
    return 1;
  while (fgets(line, sizeof(line), fp))
    {
    if (sscanf(line, "%*d %*d %u:%u %299s %299s", &maj, &min, root, mnt) != 4)
      continue;
    len = strlen(mnt);
    if ((!strncmp(dir, mnt, len)) &&
        ((len == 1) || (dir[len] == '/') || (dir[len] == 0)) &&
        (len >= strlen(best)))
      {
      strcpy(best, mnt);
      strcpy(broot, root);
      bmaj = maj;
      bmin = min;
      }
    }
  snprintf(rel, sizeof(rel), "%s%s", strcmp(broot, "/") ? broot : "",
           strcmp(best, "/") ? dir + strlen(best) : dir);
  rewind(fp);
  len = strlen(rel);
  while ((!used) && fgets(line, sizeof(line), fp))
    if ((sscanf(line, "%*d %*d %u:%u %299s", &maj, &min, root) == 3) &&
        (maj == bmaj) && (min == bmin) && (!strncmp(root, rel, len)) &&
        ((root[len] == 0) || (root[len] == '/')))
      used = 1;
  fclose(fp);
  return used;
}

/* The trees set aside while in use, erased once nothing stands on them. */
static void retired_cleanup(char *bulk, char *image)
{
  char prefix[MAX_PATH_LEN], path[2*MAX_PATH_LEN];
  struct dirent *ent;
  size_t len, n;
  DIR *d = opendir(bulk);
  if (d == NULL)
    {
    KERR("ERROR opendir of %s: %s", bulk, strerror(errno));
    return;
    }
  snprintf(prefix, MAX_PATH_LEN-1, ".%s%s.", image, TARGZ_SUFFIX);
  len = strlen(prefix);
  while ((ent = readdir(d)) != NULL)
    {
    n = strlen(ent->d_name);
    if (strncmp(ent->d_name, prefix, len) || (n < len + 4) ||
        strcmp(ent->d_name + n - 4, ".old"))
      continue;
    snprintf(path, sizeof(path), "%s/%s", bulk, ent->d_name);
    if (!tree_in_use(path))
      rm_tree(path);
    }
  closedir(d);
}

/* What the marker holds for this tar.gz. */
static int targz_ident(char *targz, char *ident, int len)
{
  struct stat sb;
  if (stat(targz, &sb))
    return -1;
  snprintf(ident, len, "%lld %lld.%09ld\n", (long long) sb.st_size,
           (long long) sb.st_mtim.tv_sec, (long) sb.st_mtim.tv_nsec);
  return 0;
}

static int tree_is_current(char *dir, char *targz)
{
  char marker[MAX_PATH_LEN], want[MAX_NAME_LEN], got[MAX_NAME_LEN];
  FILE *fp;
  int current = 0;
  if ((!is_dir(dir)) || targz_ident(targz, want, MAX_NAME_LEN))
    return 0;
  snprintf(marker, MAX_PATH_LEN-1, "%s/%s", dir, TARGZ_MARKER);
  fp = fopen(marker, "r");
  if (fp)
    {
    memset(got, 0, MAX_NAME_LEN);
    current = ((fgets(got, MAX_NAME_LEN, fp) != NULL) && (!strcmp(got, want)));
    fclose(fp);
    }
  return current;
}

/* What was wrong is for the client too: left in why, read by why_of(), once
   what was extracted is erased, the disk may be full. */
static int extract(char *targz, char *dir, char *why)
{
  char said[MAX_PATH_LEN];
  FILE *fp;
  if (untar(targz, dir, said, sizeof(said)) == 0)
    {
    if (said[0])
      KERR("WARNING %s: %s", targz, said);
    return 0;
    }
  KERR("ERROR %s: %s", targz, said);
  rm_tree(dir);
  fp = fopen(why, "w");
  if (fp)
    {
    fprintf(fp, "%s", said);
    fclose(fp);
    }
  return -1;
}

static void why_path(t_job *job, char *why)
{
  snprintf(why, MAX_PATH_LEN-1, "%s/.%s%s.%d.why", job->bulk, job->image,
           TARGZ_SUFFIX, host_uid());
}

static void why_of(t_job *job, char *said, int len)
{
  char why[MAX_PATH_LEN];
  FILE *fp;
  why_path(job, why);
  fp = fopen(why, "r");
  if ((!fp) || !fgets(said, len, fp))
    snprintf(said, len, "the reason is in the syslog of the net");
  if (fp)
    {
    fclose(fp);
    unlink(why);
    }
}

/* In the clone. The lock serialises every net of the machine on one tar. */
static int extract_clone(void *data)
{
  t_job *job = (t_job *) data;
  char targz[MAX_PATH_LEN], dir[MAX_PATH_LEN], tmp[MAX_PATH_LEN];
  char lock[MAX_PATH_LEN], why[MAX_PATH_LEN], marker[MAX_PATH_LEN];
  char old[MAX_PATH_LEN], ident[MAX_NAME_LEN];
  struct stat sb;
  int fd, fd_marker, len, result = -1;
  snprintf(targz, MAX_PATH_LEN-1, "%s/%s.tar.gz", job->bulk, job->image);
  snprintf(dir, MAX_PATH_LEN-1, "%s/%s%s", job->bulk, job->image,
           TARGZ_SUFFIX);
  /* Per uid: a leftover of another user's killed net is not ours to erase. */
  snprintf(tmp, MAX_PATH_LEN-1, "%s/.%s%s.%d.tmp", job->bulk, job->image,
           TARGZ_SUFFIX, host_uid());
  snprintf(lock, MAX_PATH_LEN-1, "%s/.%s%s.lock", job->bulk, job->image,
           TARGZ_SUFFIX);
  why_path(job, why);
  /* 0666 by the user who made it, another one cannot change it; one who
     cannot write it locks it read only */
  fd = open(lock, O_RDWR|O_CREAT, 0666);
  if (fd >= 0)
    {
    if ((!fstat(fd, &sb)) && (sb.st_uid == getuid()) && fchmod(fd, 0666))
      KERR("WARNING %s: chmod 0666: %s, another user cannot take it", lock,
           strerror(errno));
    }
  else
    fd = open(lock, O_RDONLY);
  if ((fd < 0) || (flock(fd, LOCK_EX)))
    {
    KERR("ERROR %s: cannot lock: %s", lock, strerror(errno));
    if (fd >= 0)
      close(fd);
    return -1;
    }
  retired_cleanup(job->bulk, job->image);
  if (tree_is_current(dir, targz))
    result = 0;
  else
    {
    if (is_dir(dir) && tree_in_use(dir))
      {
      /* never erased under a container: set aside, erased once unused */
      snprintf(old, MAX_PATH_LEN-1, "%s/.%s%s.%d.old", job->bulk,
               job->image, TARGZ_SUFFIX, (int) getpid());
      if (rename(dir, old))
        KERR("ERROR %s: in use by a container, cannot be set aside: %s",
             dir, strerror(errno));
      else
        KERR("WARNING %s: tree of an earlier extraction, in use by a "
             "container: set aside as %s, extracted again", dir, old);
      }
    else if (is_dir(dir))
      {
      KERR("WARNING %s: tree of an earlier extraction, erased and "
           "extracted again", dir);
      rm_tree(dir);
      }
    rm_tree(tmp);
    /* Taken before: a tar.gz replaced meanwhile is redone at next add. */
    if (targz_ident(targz, ident, MAX_NAME_LEN))
      KERR("ERROR image %s: %s", targz, strerror(errno));
    else if (mkdir(tmp, 0755) || chmod(tmp, 0755))
      KERR("ERROR %s: cannot be made to extract %s in: %s", tmp, targz,
           strerror(errno));
    else if (!extract(targz, tmp, why))
      {
      snprintf(marker, MAX_PATH_LEN-1, "%s/%s", tmp, TARGZ_MARKER);
      fd_marker = open(marker, O_WRONLY|O_CREAT|O_TRUNC, 0644);
      len = strlen(ident);
      if ((fd_marker < 0) || (write(fd_marker, ident, len) != len))
        KERR("ERROR %s: %s, the tree will be extracted at every add",
             marker, strerror(errno));
      if (fd_marker >= 0)
        close(fd_marker);
      if (rename(tmp, dir) == 0)
        result = 0;
      else
        {
        KERR("ERROR %s: could not be put in place: %s (a tree of another "
             "user in the way? erase it on the host)", dir, strerror(errno));
        rm_tree(tmp);
        }
      }
    }
  flock(fd, LOCK_UN);
  close(fd);
  return result;
}

static void extract_death(void *data, int status, char *nm)
{
  t_job *job = (t_job *) data, *cur, *prev = NULL;
  t_pending *p, *next;
  char err[2*MAX_PATH_LEN], said[MAX_PATH_LEN];
  for (cur = g_head; cur && (cur != job); prev = cur, cur = cur->next);
  if (cur == NULL)
    KOUT("ERROR targz job %s ended, not in the job list", job->image);
  if (prev)
    prev->next = job->next;
  else
    g_head = job->next;
  if (status)
    why_of(job, said, sizeof(said));
  for (p = job->head; p; p = next)
    {
    next = p->next;
    if (!msg_exist_channel(p->llid))
      KERR("WARNING %s: client gone during the extraction", p->cnt.name);
    else if (status)
      {
      snprintf(err, sizeof(err), "%s/%s.tar.gz could not be extracted: %s",
               job->bulk, job->image, said);
      send_status_ko(p->llid, p->tid, err);
      }
    else
      recv_cnt_add(p->llid, p->tid, &(p->cnt));
    clownix_free(p, __FUNCTION__);
    }
  clownix_free(job, __FUNCTION__);
}

static void park(t_job *job, int llid, int tid, t_topo_cnt *cnt)
{
  t_pending *p, *last;
  p = (t_pending *) clownix_malloc(sizeof(t_pending), 7);
  memset(p, 0, sizeof(t_pending));
  p->llid = llid;
  p->tid = tid;
  memcpy(&(p->cnt), cnt, sizeof(t_topo_cnt));
  for (last = job->head; last && last->next; last = last->next);
  if (last)
    last->next = p;
  else
    job->head = p;
}

int targz_resolve(int llid, int tid, t_topo_cnt *cnt, char *err)
{
  char dir[MAX_PATH_LEN], targz[MAX_PATH_LEN];
  char *bulk, *why;
  t_job *job;
  if (ends_with(cnt->image, TARGZ_SUFFIX))
    {
    if (cnt->is_persistent)
      {
      snprintf(err, MAX_PATH_LEN-1, "%s comes from a tar.gz and is read "
               "only: --persistent needs the directory form, untar the "
               "tar.gz yourself in %s", cnt->image, cfg_get_bulk());
      return -1;
      }
    return 0;
    }
  bulk = targz_bulk(cnt->image);
  if (bulk == NULL)
    {
    if (cnt->is_persistent && (why = dir_read_only(cnt->image, dir)))
      {
      snprintf(err, MAX_PATH_LEN-1, "%s is read only, %s on %s: --persistent "
               "needs a writable directory", cnt->image, why, dir);
      return -1;
      }
    return 0;
    }
  if (cnt->is_persistent)
    {
    snprintf(err, MAX_PATH_LEN-1, "%s is in %s as a tar.gz, read only: "
             "--persistent needs the directory form, untar %s.tar.gz "
             "yourself there", cnt->image, bulk, cnt->image);
    return -1;
    }
  snprintf(dir, MAX_PATH_LEN-1, "%s/%s%s", bulk, cnt->image, TARGZ_SUFFIX);
  snprintf(targz, MAX_PATH_LEN-1, "%s/%s.tar.gz", bulk, cnt->image);
  if (tree_is_current(dir, targz))
    {
    /* image is MAX_PATH_LEN: the room left, never a negative turned huge. */
    if (strlen(cnt->image) + strlen(TARGZ_SUFFIX) < MAX_PATH_LEN)
      strncat(cnt->image, TARGZ_SUFFIX,
              MAX_PATH_LEN - 1 - strlen(cnt->image));
    return 0;
    }
  for (job = g_head; job; job = job->next)
    if (!strcmp(job->image, cnt->image))
      break;
  if (job == NULL)
    {
    job = (t_job *) clownix_malloc(sizeof(t_job), 7);
    memset(job, 0, sizeof(t_job));
    strncpy(job->image, cnt->image, MAX_NAME_LEN-1);
    strncpy(job->bulk, bulk, MAX_PATH_LEN-1);
    job->next = g_head;
    g_head = job;
    pid_clone_launch(extract_clone, extract_death, job, job, cnt->name);
    }
  park(job, llid, tid, cnt);
  return 1;
}

/* The adds of that name that wait for their image, or all by NULL, are
   refused, deleted before they are made: their number. */
int targz_forget(char *name)
{
  t_job *job;
  t_pending **at, *p;
  int nb = 0;
  for (job = g_head; job; job = job->next)
    for (at = &(job->head); (p = *at) != NULL; )
      {
      if (name && strcmp(name, p->cnt.name))
        {
        at = &(p->next);
        continue;
        }
      KERR("WARNING %s: deleted, its create refused", p->cnt.name);
      if (msg_exist_channel(p->llid))
        send_status_ko(p->llid, p->tid, "deleted");
      *at = p->next;
      clownix_free(p, __FUNCTION__);
      nb += 1;
      }
  return nb;
}

int targz_is_extracted_name(char *name)
{
  return ends_with(name, TARGZ_SUFFIX);
}

/* The length of the name an add takes: no _targz when its archive is there. */
int targz_name_len(char *image)
{
  char name[MAX_PATH_LEN];
  int len = strlen(image);
  if (ends_with(image, TARGZ_SUFFIX))
    {
    snprintf(name, MAX_PATH_LEN-1, "%.*s",
             (int) (len - strlen(TARGZ_SUFFIX)), image);
    if (targz_bulk(name))
      len -= strlen(TARGZ_SUFFIX);
    }
  return len;
}

void targz_init(void)
{
  g_head = NULL;
}

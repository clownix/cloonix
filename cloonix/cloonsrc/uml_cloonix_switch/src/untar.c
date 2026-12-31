/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Every path is resolved with dir as its root: no name and no link of the
   archive leads out of it. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>

#include "gz.h"
#include "untar.h"

#define BLOCK 512
#define PAX_MAX (1 << 20)

/* its mode and its date come last, once its files are in */
typedef struct t_dir
{
  char *name;
  mode_t mode;
  struct timespec date;
} t_dir;

typedef struct t_tar
{
  t_gz *gz;
  int root;
  int64_t at;
  char *said;
  int said_len;
  /* the directory of the last file */
  char parent[PATH_MAX];
  int parent_fd;
  t_dir *dirs;
  int nb_dirs, max_dirs;
  /* of the entry: name and link are empty when no header before gave them */
  char name[PATH_MAX], link[PATH_MAX];
  int64_t size;
  struct timespec date;
  int has_size, has_date;
  mode_t mode;
  /* the devices this user cannot make */
  int no_dev;
  char no_dev_name[256];
  char buf[1 << 18];
} t_tar;

static int wrong(t_tar *t, const char *fmt, ...)
     __attribute__ ((format (printf, 2, 3)));
static int wrong(t_tar *t, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  if (!t->said[0])
    vsnprintf(t->said, t->said_len, fmt, ap);
  va_end(ap);
  return -1;
}

/* len bytes, or what is left of the file */
static int fill(t_tar *t, void *buf, int len)
{
  int n, got = 0;
  while (got < len)
    {
    n = gz_read(t->gz, (char *) buf + got, len - got);
    if (n < 0)
      return wrong(t, "%s", gz_said(t->gz));
    if (n == 0)
      break;
    got += n;
    }
  t->at += got;
  return got;
}

static int all(t_tar *t, void *buf, int len)
{
  int got = fill(t, buf, len);
  if (got < 0)
    return -1;
  return (got == len) ? 0 : wrong(t, "it ends too early, at byte %lld",
                                  (long long) t->at);
}

static int skip(t_tar *t, int64_t len)
{
  int n;
  for (; len > 0; len -= n)
    {
    n = (len > (int) sizeof(t->buf)) ? (int) sizeof(t->buf) : (int) len;
    if (all(t, t->buf, n))
      return -1;
    }
  return 0;
}

static int64_t padded(int64_t len)
{
  return (len + BLOCK - 1) & ~(int64_t) (BLOCK - 1);
}

/* octal, or binary when the first bit is set */
static int64_t number(uint8_t *p, int len)
{
  uint64_t v = 0;
  int i;
  if (p[0] & 0x80)
    {
    v = (p[0] & 0x40) ? ~0ull : 0;
    v = (v << 6) | (p[0] & 0x3f);
    for (i = 1; i < len; i++)
      v = (v << 8) | p[i];
    return (int64_t) v;
    }
  for (i = 0; (i < len) && (p[i] == ' '); i++);
  for (; (i < len) && (p[i] >= '0') && (p[i] <= '7'); i++)
    v = (v << 3) | (p[i] - '0');
  return (int64_t) v;
}

static int is_header(uint8_t *h)
{
  int i, sum = 0, ssum = 0, want = number(h + 148, 8);
  for (i = 0; i < BLOCK; i++)
    {
    sum += ((i >= 148) && (i < 156)) ? ' ' : h[i];
    ssum += ((i >= 148) && (i < 156)) ? ' ' : (signed char) h[i];
    }
  return (want == sum) || (want == ssum);
}

/* The name without what is before or after it: "" is the root. */
static int clean(t_tar *t, char *name)
{
  char *p = name, *q;
  int len;
  while ((p[0] == '/') || ((p[0] == '.') && ((p[1] == '/') || !p[1])))
    p++;
  memmove(name, p, strlen(p) + 1);
  for (len = strlen(name); len && (name[len-1] == '/'); name[--len] = 0);
  for (q = name; q; q = strchr(q, '/'))
    {
    q += (*q == '/');
    if ((q[0] == '.') && (q[1] == '.') && ((q[2] == '/') || !q[2]))
      return wrong(t, "the name %s goes up", name);
    }
  return 0;
}

static int in_root(t_tar *t, char *path, int flags)
{
  struct open_how how = { .flags = flags | O_CLOEXEC,
                          .resolve = RESOLVE_IN_ROOT };
  return syscall(SYS_openat2, t->root, path[0] ? path : ".", &how,
                 sizeof(how));
}

/* was: it may be there already, given twice. */
static int dir_keep(t_tar *t, int was)
{
  t_dir *d;
  int i = was ? t->nb_dirs - 1 : -1;
  while ((i >= 0) && strcmp(t->dirs[i].name, t->name))
    i--;
  if (i < 0)
    {
    if (t->nb_dirs == t->max_dirs)
      {
      d = (t_dir *) realloc(t->dirs, (2*t->max_dirs + 512) * sizeof(t_dir));
      if (!d)
        return wrong(t, "no memory");
      t->dirs = d;
      t->max_dirs = 2*t->max_dirs + 512;
      }
    i = t->nb_dirs;
    t->dirs[i].name = strdup(t->name);
    if (!t->dirs[i].name)
      return wrong(t, "no memory");
    t->nb_dirs += 1;
    }
  t->dirs[i].mode = t->mode;
  t->dirs[i].date = t->date;
  return 0;
}

/* The directory of a name, open, made if the archive did not give it; leaf
   its last word. */
static int parent_of(t_tar *t, char *name, char **leaf)
{
  char path[PATH_MAX], *p;
  int fd, made = 0;
  p = strrchr(name, '/');
  *leaf = p ? p + 1 : name;
  snprintf(path, sizeof(path), "%.*s", p ? (int) (p - name) : 0, name);
  if ((t->parent_fd >= 0) && !strcmp(path, t->parent))
    return t->parent_fd;
  while ((fd = in_root(t, path, O_PATH | O_DIRECTORY)) < 0)
    {
    if ((errno != ENOENT) || made)
      return wrong(t, "%s: %s", path, strerror(errno));
    for (p = strchr(path, '/'); ; p = strchr(p + 1, '/'))
      {
      if (p)
        *p = 0;
      fd = in_root(t, path, O_PATH | O_DIRECTORY);
      if (fd >= 0)
        close(fd);
      else if (mkdirat(t->root, path, 0755))
        return wrong(t, "%s: %s", path, strerror(errno));
      if (!p)
        break;
      *p = '/';
      }
    made = 1;
    }
  if (t->parent_fd >= 0)
    close(t->parent_fd);
  t->parent_fd = fd;
  strcpy(t->parent, path);
  return fd;
}

/* What an earlier entry left under this name. */
static int make_room(t_tar *t, int dir, char *leaf)
{
  if (unlinkat(dir, leaf, 0) && unlinkat(dir, leaf, AT_REMOVEDIR))
    return wrong(t, "%s: in the way, %s", t->name, strerror(errno));
  if (t->parent_fd >= 0)
    close(t->parent_fd);
  t->parent_fd = -1;
  return 0;
}

static int dir_make(t_tar *t)
{
  struct stat sb;
  char *leaf;
  int dir, tries;
  /* the root of the image: made by who asked */
  if (!t->name[0])
    return 0;
  for (tries = 0; tries < 2; tries++)
    {
    dir = parent_of(t, t->name, &leaf);
    if (dir < 0)
      return -1;
    if (mkdirat(dir, leaf, 0700) == 0)
      return dir_keep(t, tries);
    if (errno != EEXIST)
      break;
    if ((!fstatat(dir, leaf, &sb, AT_SYMLINK_NOFOLLOW)) &&
        S_ISDIR(sb.st_mode))
      return dir_keep(t, 1);
    if (make_room(t, dir, leaf))
      return -1;
    }
  return wrong(t, "%s: %s", t->name, strerror(errno));
}

static int file_data(t_tar *t, int fd, int64_t len)
{
  int n, put;
  for (; len > 0; len -= n)
    {
    n = (len > (int) sizeof(t->buf)) ? (int) sizeof(t->buf) : (int) len;
    if (all(t, t->buf, padded(n)))
      return -1;
    put = write(fd, t->buf, n);
    /* less than asked: the last room of the disk */
    if (put != n)
      return wrong(t, "%s: %s", t->name,
                   strerror((put < 0) ? errno : ENOSPC));
    }
  return 0;
}

/* The holes of a file of tar -S: where its data are, four pairs in its
   header, 21 in each block after it. */
static int file_holes(t_tar *t, int fd, uint8_t *h)
{
  uint8_t block[BLOCK], *map = h + 386;
  int64_t left = t->size, real = number(h + 483, 12), (*pair)[2] = NULL, *p;
  int i, j, nb = 0, room = 4, next = h[482], result = -1;
  while (1)
    {
    pair = realloc(p = (int64_t *) pair, (nb + room) * sizeof(*pair));
    if (!pair)
      {
      free(p);
      return wrong(t, "no memory");
      }
    for (i = 0; (i < room) && map[24*i]; i++, nb++)
      {
      pair[nb][0] = number(map + 24*i, 12);
      pair[nb][1] = number(map + 24*i + 12, 12);
      }
    if (!next)
      break;
    if (all(t, block, BLOCK))
      goto end;
    map = block;
    room = 21;
    next = block[504];
    }
  for (i = 0; i < nb; i++)
    {
    if ((pair[i][0] < 0) || (pair[i][1] < 0) || (pair[i][1] > left))
      {
      wrong(t, "%s: damaged, its holes", t->name);
      goto end;
      }
    left -= pair[i][1];
    if ((lseek(fd, pair[i][0], SEEK_SET) < 0) ||
        file_data(t, fd, pair[i][1]))
      {
      wrong(t, "%s: %s", t->name, strerror(errno));
      goto end;
      }
    }
  j = ftruncate(fd, real);
  if (left || j)
    wrong(t, "%s: damaged, its size", t->name);
  else
    result = 0;
end:
  free(pair);
  return result;
}

static int file_make(t_tar *t, uint8_t *h)
{
  struct timespec date[2] = {{0, UTIME_NOW}, t->date};
  char *leaf;
  int dir = parent_of(t, t->name, &leaf), fd, result;
  if (dir < 0)
    return -1;
  fd = openat(dir, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
              t->mode & 0777);
  if ((fd < 0) && (errno == EEXIST))
    {
    if (make_room(t, dir, leaf) || ((dir = parent_of(t, t->name, &leaf)) < 0))
      return -1;
    fd = openat(dir, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW |
                O_CLOEXEC, t->mode & 0777);
    }
  if (fd < 0)
    return wrong(t, "%s: %s", t->name, strerror(errno));
  errno = 0;
  result = (h[156] == 'S') ? file_holes(t, fd, h) : file_data(t, fd, t->size);
  /* after the data: a write takes the setuid bit away */
  if ((!result) && (t->mode & 07000) && fchmod(fd, t->mode))
    result = wrong(t, "%s: mode %o: %s", t->name, t->mode, strerror(errno));
  futimens(fd, date);
  if (close(fd) && !result)
    result = wrong(t, "%s: %s", t->name, strerror(errno));
  return result;
}

static int link_make(t_tar *t)
{
  char *leaf, *was, from[PATH_MAX];
  int dir, old, tries, result = -1;
  snprintf(from, sizeof(from), "%s", t->link);
  if (clean(t, from))
    return -1;
  if (!strcmp(from, t->name))
    return 0;
  for (tries = 0; result && (tries < 2); tries++)
    {
    dir = parent_of(t, t->name, &leaf);
    if ((dir < 0) || ((dir = dup(dir)) < 0))
      return -1;
    old = parent_of(t, from, &was);
    result = (old < 0) ? -1 : linkat(old, was, dir, leaf, 0);
    if (result && ((errno != EEXIST) || tries || make_room(t, dir, leaf)))
      tries = wrong(t, "%s, a link to %s: %s", t->name, from,
                    strerror(errno)) + 3;
    close(dir);
    }
  return result;
}

/* A symbolic link, a pipe or a device. */
static int node_make(t_tar *t, uint8_t *h)
{
  struct timespec date[2] = {{0, UTIME_NOW}, t->date};
  dev_t dev = makedev(number(h + 329, 8), number(h + 337, 8));
  mode_t kind = (h[156] == '3') ? S_IFCHR : (h[156] == '4') ? S_IFBLK : S_IFIFO;
  char *leaf;
  int dir, tries;
  for (tries = 0; tries < 2; tries++)
    {
    dir = parent_of(t, t->name, &leaf);
    if (dir < 0)
      return -1;
    if (((h[156] == '2') ? symlinkat(t->link, dir, leaf) :
         mknodat(dir, leaf, kind | (t->mode & 0777), dev)) == 0)
      {
      utimensat(dir, leaf, date, AT_SYMLINK_NOFOLLOW);
      return 0;
      }
    if ((errno == EPERM) && ((h[156] == '3') || (h[156] == '4')))
      {
      if (!t->no_dev++)
        snprintf(t->no_dev_name, sizeof(t->no_dev_name), "%.255s", t->name);
      return 0;
      }
    if ((errno != EEXIST) || tries || make_room(t, dir, leaf))
      break;
    }
  return wrong(t, "%s: %s", t->name, strerror(errno));
}

static void date_of(t_tar *t, char *p)
{
  char *end;
  long ns = 0, unit = 100000000;
  t->date.tv_sec = strtoll(p, &end, 10);
  if ((*end == '.') && (p[0] != '-'))
    for (end++; (*end >= '0') && (*end <= '9') && unit; end++, unit /= 10)
      ns += (*end - '0') * unit;
  t->date.tv_nsec = ns;
  t->has_date = 1;
}

/* The records "<length> <key>=<value>\n" of the entry after them. */
static int pax_read(t_tar *t, int64_t size)
{
  char *buf, *p, *key, *val, *end;
  long len;
  int result = -1;
  if ((size < 0) || (size > PAX_MAX) || !(buf = malloc(padded(size) + 1)))
    return wrong(t, "a pax header of %lld bytes", (long long) size);
  if (all(t, buf, padded(size)))
    goto end;
  buf[size] = 0;
  for (p = buf; p < buf + size; p = end)
    {
    len = strtol(p, &key, 10);
    end = p + len;
    val = (*key == ' ') ? strchr(key, '=') : NULL;
    if ((len < 5) || (len > buf + size - p) || (!val) || (val >= end) ||
        (end[-1] != '\n'))
      {
      wrong(t, "a damaged pax header, at byte %lld", (long long) t->at);
      goto end;
      }
    end[-1] = 0;
    *val++ = 0;
    key++;
    if ((!strcmp(key, "path")) || (!strcmp(key, "linkpath")))
      {
      if (strlen(val) >= PATH_MAX)
        {
        wrong(t, "a name of %d bytes", (int) strlen(val));
        goto end;
        }
      strcpy((key[0] == 'p') ? t->name : t->link, val);
      }
    else if (!strcmp(key, "size"))
      {
      t->size = strtoll(val, NULL, 10);
      t->has_size = 1;
      }
    else if (!strcmp(key, "mtime"))
      date_of(t, val);
    else if (!strncmp(key, "GNU.sparse.", 11))
      {
      wrong(t, "a file with holes in the pax format: make the archive again "
            "without --sparse");
      goto end;
      }
    }
  result = 0;
end:
  free(buf);
  return result;
}

/* A name too long for a header, given before it. */
static int long_name(t_tar *t, char *name, int64_t size)
{
  if ((size < 1) || (size > PATH_MAX))
    return wrong(t, "a name of %lld bytes", (long long) size);
  if (all(t, t->buf, padded(size)))
    return -1;
  t->buf[size - 1] = 0;
  strcpy(name, t->buf);
  return 0;
}

static int entry(t_tar *t, uint8_t *h)
{
  int is_dir;
  if (!t->name[0])
    {
    /* the prefix is of posix, gnu puts dates there */
    if ((!memcmp(h + 257, "ustar\0", 6)) && h[345])
      snprintf(t->name, PATH_MAX, "%.155s/%.100s", (char *) h + 345,
               (char *) h);
    else
      snprintf(t->name, PATH_MAX, "%.100s", (char *) h);
    }
  if (!t->link[0])
    snprintf(t->link, PATH_MAX, "%.100s", (char *) h + 157);
  if (!t->has_size)
    t->size = number(h + 124, 12);
  if (!t->has_date)
    {
    t->date.tv_sec = number(h + 136, 12);
    t->date.tv_nsec = 0;
    }
  if (t->size < 0)
    return wrong(t, "%s: damaged, its size", t->name);
  t->mode = number(h + 100, 8) & 07777;
  is_dir = t->name[0] && (t->name[strlen(t->name) - 1] == '/');
  if (clean(t, t->name))
    return -1;
  /* its /dev is given to each container */
  if ((!strncmp(t->name, "dev/", 4)) || (h[156] == 'V'))
    return skip(t, padded(t->size));
  if ((h[156] == '5') || (is_dir && ((!h[156]) || (h[156] == '0'))))
    return (dir_make(t) || skip(t, padded(t->size))) ? -1 : 0;
  if (!t->name[0])
    return wrong(t, "a file with no name, at byte %lld", (long long) t->at);
  if (h[156] == '1')
    return (link_make(t) || skip(t, padded(t->size))) ? -1 : 0;
  if ((h[156] >= '2') && (h[156] <= '6'))
    return (node_make(t, h) || skip(t, padded(t->size))) ? -1 : 0;
  return file_make(t, h);
}

static int entries(t_tar *t)
{
  static const uint8_t zeros[BLOCK];
  uint8_t h[BLOCK];
  int64_t from;
  int got, result = 0;
  while (!result)
    {
    from = t->at;
    got = fill(t, h, BLOCK);
    if ((got < 0) || ((got == 0) && from))
      return got;
    if (got && (got < BLOCK))
      return wrong(t, "it ends too early, at byte %lld", (long long) t->at);
    if (got && !memcmp(h, zeros, BLOCK))
      break;
    if ((!got) || !is_header(h))
      return from ? wrong(t, "damaged at byte %lld", (long long) from) :
             wrong(t, "neither a tar.gz nor a tar%s",
                   memcmp(h, "\xfd" "7zXZ", 5) ?
                   memcmp(h, "\x28\xb5\x2f\xfd", 4) ? "" : " but a zstd" :
                   " but a xz");
    if (h[156] == 'L')
      result = long_name(t, t->name, number(h + 124, 12));
    else if (h[156] == 'K')
      result = long_name(t, t->link, number(h + 124, 12));
    else if (h[156] == 'x')
      result = pax_read(t, number(h + 124, 12));
    else if (h[156] == 'g')
      result = skip(t, padded(number(h + 124, 12)));
    else
      {
      result = entry(t, h);
      t->name[0] = t->link[0] = 0;
      t->has_size = t->has_date = 0;
      }
    }
  /* to its end: the sum of the gzip is there */
  while ((!result) && ((got = fill(t, t->buf, sizeof(t->buf))) != 0))
    result = (got < 0) ? -1 : 0;
  return result;
}

static int dirs_end(t_tar *t)
{
  struct timespec date[2] = {{0, UTIME_NOW}, {0, 0}};
  int i, fd, result = 0;
  for (i = t->nb_dirs - 1; i >= 0; i--)
    {
    fd = in_root(t, t->dirs[i].name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    date[1] = t->dirs[i].date;
    /* a later entry took its place */
    if ((fd < 0) && ((errno == ENOENT) || (errno == ENOTDIR) ||
                     (errno == ELOOP)))
      continue;
    if ((fd < 0) || fchmod(fd, t->dirs[i].mode))
      result = wrong(t, "%s: %s", t->dirs[i].name, strerror(errno));
    else
      futimens(fd, date);
    if (fd >= 0)
      close(fd);
    }
  return result;
}

int untar(char *targz, char *dir, char *said, int len)
{
  mode_t mask = umask(0);
  int i, result = -1;
  t_tar *t = (t_tar *) calloc(1, sizeof(t_tar));
  said[0] = 0;
  if (t)
    {
    t->said = said;
    t->said_len = len;
    t->parent_fd = -1;
    t->root = open(dir, O_PATH | O_DIRECTORY | O_CLOEXEC);
    t->gz = gz_open(targz);
    if ((t->root < 0) || !t->gz)
      wrong(t, "%s: %s", (t->root < 0) ? dir : targz, strerror(errno));
    else
      {
      result = entries(t);
      if (dirs_end(t))
        result = -1;
      if (t->no_dev && !result)
        wrong(t, "left out, only root makes a device: %s, %d in all",
              t->no_dev_name, t->no_dev);
      }
    if (t->gz)
      gz_close(t->gz);
    if (t->root >= 0)
      close(t->root);
    if (t->parent_fd >= 0)
      close(t->parent_fd);
    for (i = 0; i < t->nb_dirs; i++)
      free(t->dirs[i].name);
    free(t->dirs);
    }
  else
    snprintf(said, len, "no memory");
  free(t);
  umask(mask);
  return result;
}

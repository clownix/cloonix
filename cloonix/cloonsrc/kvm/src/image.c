/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A disk: raw, or qcow2 with what lies under it. The l2 tables read stay in
   memory, 64 KB for 512 MB of disk; each change is written at once, so that
   the file is always whole. A save freezes the clusters there are: a write
   on one of them takes a new one until the copy is done. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <endian.h>
#include <limits.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include "kvm.h"

#define QFI 0x514649fbU
#define COPIED (1ULL << 63)
#define PACKED (1ULL << 62)
#define ZERO 1ULL
#define WHERE 0x00fffffffffffe00ULL
#define DEPTH_MAX 8
#define VEC_MAX 64
#define OPEN_MAX 32
/* the bytes of a table of refcounts, of l1; of the l2 tables, in memory */
#define RT_MAX (8ULL << 20)
#define L1_MAX (32ULL << 20)
#define L2_MAX (4ULL << 30)

/* a compressed cluster read, kept for the reads that follow; its lock is held
   while it is inflated, the others go on */
typedef struct t_open { pthread_mutex_t lock; uint64_t e; uint8_t *is; } t_open;

struct t_image {
  char path[PATH_MAX];
  int fd, rw, keep, qcow2;             /* qcow2: its version, 0 for a raw */
  uint64_t size;
  t_image *under;
  int bits;                            /* of a cluster */
  uint64_t cs;
  uint32_t l1_nb;
  uint64_t l1_at, *l1;                 /* as in the file, big endian */
  uint64_t **l2;
  uint64_t rt_at, *rt;
  uint32_t rt_nb;
  uint64_t end;                        /* the next new cluster */
  uint64_t frozen;                     /* clusters below are being copied */
  uint64_t *left;                      /* those replaced meanwhile */
  uint32_t left_nb, left_max;
  pthread_mutex_t lock;                /* the tables */
  t_open open[OPEN_MAX];
  pthread_rwlock_t flow;               /* held by what goes on, taken whole at
                                          the two ends of a save */
};

static int whole_read(int fd, void *buf, uint64_t len, uint64_t off)
{
  uint8_t *p = buf;
  ssize_t n;
  while (len)
    {
    n = pread(fd, p, len, off);
    if ((n < 0) && (errno == EINTR))
      continue;
    if (n < 0)
      return -1;
    if (n == 0)
      {
      /* past the end of a file: zeros */
      memset(p, 0, len);
      return 0;
      }
    p += n;
    off += n;
    len -= n;
    }
  return 0;
}

static int whole_write(int fd, const void *buf, uint64_t len, uint64_t off)
{
  const uint8_t *p = buf;
  ssize_t n;
  while (len)
    {
    n = pwrite(fd, p, len, off);
    if ((n < 0) && (errno == EINTR))
      continue;
    if (n <= 0)
      return -1;
    p += n;
    off += n;
    len -= n;
    }
  return 0;
}

static t_image *open_at(char *path, int fd, int rw, int keep, int depth,
                        char *why, int len);

/* the header and its tables; -1 and why */
static int qcow2_in(t_image *img, int depth, char *why, int len)
{
  uint8_t h[112];
  uint32_t version, blen, order, rt_cl;
  uint64_t boff, incompat = 0;
  char name[PATH_MAX], full[PATH_MAX], *slash;
  if (whole_read(img->fd, h, sizeof(h), 0))
    {
    snprintf(why, len, "%s: %s", img->path, strerror(errno));
    return -1;
    }
  version = be32toh(*(uint32_t *) (h + 4));
  boff = be64toh(*(uint64_t *) (h + 8));
  blen = be32toh(*(uint32_t *) (h + 16));
  img->qcow2 = version;
  img->bits = be32toh(*(uint32_t *) (h + 20));
  img->size = be64toh(*(uint64_t *) (h + 24));
  img->l1_nb = be32toh(*(uint32_t *) (h + 36));
  img->l1_at = be64toh(*(uint64_t *) (h + 40));
  img->rt_at = be64toh(*(uint64_t *) (h + 48));
  rt_cl = be32toh(*(uint32_t *) (h + 56));
  order = 4;
  if (version == 3)
    {
    incompat = be64toh(*(uint64_t *) (h + 72));
    order = be32toh(*(uint32_t *) (h + 96));
    }
  /* bit 0: refcounts not up to date, of no matter to a reader */
  if ((version < 2) || (version > 3) || (img->bits < 9) || (img->bits > 21) ||
      be32toh(*(uint32_t *) (h + 32)) || (incompat & ~1ULL) ||
      (img->rw && (incompat || (order != 4) || be32toh(*(uint32_t *) (h + 60)))))
    {
    snprintf(why, len, "%s: a qcow2 of a kind not managed (version %u, "
             "features %llx, encrypted, with snapshots or not of 16 bit "
             "refcounts)",
             img->path, version, (unsigned long long) incompat);
    return -1;
    }
  img->cs = 1ULL << img->bits;
  if ((img->l1_nb * 8ULL > L1_MAX) || (img->l1_nb * img->cs > L2_MAX) ||
      (rt_cl * img->cs > RT_MAX))
    {
    snprintf(why, len, "%s: its tables are too large for the memory of this "
             "host", img->path);
    return -1;
    }
  if ((uint64_t) img->l1_nb * (img->cs / 8) * img->cs < img->size)
    {
    snprintf(why, len, "%s: its l1 table is too short", img->path);
    return -1;
    }
  img->l1 = malloc(img->l1_nb * 8ULL + 8);
  img->l2 = calloc(img->l1_nb + 1, sizeof(uint64_t *));
  if ((!img->l1) || (!img->l2) ||
      whole_read(img->fd, img->l1, img->l1_nb * 8ULL, img->l1_at))
    {
    snprintf(why, len, "%s: its l1 table is not readable", img->path);
    return -1;
    }
  if (img->rw)
    {
    img->rt_nb = rt_cl * (img->cs / 8);
    img->rt = malloc(img->rt_nb * 8ULL + 8);
    if ((!img->rt) ||
        whole_read(img->fd, img->rt, img->rt_nb * 8ULL, img->rt_at))
      {
      snprintf(why, len, "%s: its refcounts are not readable", img->path);
      return -1;
      }
    }
  if (!boff)
    return 0;
  if ((blen == 0) || (blen >= PATH_MAX) ||
      whole_read(img->fd, name, blen, boff))
    {
    snprintf(why, len, "%s: the name of its backing file", img->path);
    return -1;
    }
  name[blen] = 0;
  /* a relative name is from the directory of the file */
  slash = strrchr(img->path, '/');
  if ((name[0] == '/') || (!slash))
    snprintf(full, sizeof(full), "%s", name);
  else
    snprintf(full, sizeof(full), "%.*s/%s", (int) (slash - img->path),
             img->path, name);
  img->under = open_at(full, -1, 0, 0, depth + 1, why, len);
  return img->under ? 0 : -1;
}

static uint64_t *l2_get(t_image *img, uint32_t i);

/* the place of a compressed cluster, the sectors that follow over it */
static uint64_t packed_at(t_image *img, uint64_t e)
{
  return e & ((1ULL << (70 - img->bits)) - 1);
}

/* the next new cluster is past the one of that entry */
static void end_over(t_image *img, uint64_t entry)
{
  uint64_t e = be64toh(entry);
  if ((!(e & PACKED)) && ((e & WHERE) >= img->end))
    img->end = ((e & WHERE) | (img->cs - 1)) + 1;
}

/* A host that lost its power may have kept an entry and not the end of the
   file it names: that place is not given to another. */
static int end_find(t_image *img)
{
  uint64_t *t, k;
  uint32_t i;
  for (i = 0; i < img->rt_nb; i++)
    end_over(img, img->rt[i]);
  for (i = 0; i < img->l1_nb; i++)
    {
    end_over(img, img->l1[i]);
    t = l2_get(img, i);
    if ((!t) && errno)
      return -1;
    for (k = 0; t && (k < img->cs / 8); k++)
      end_over(img, t[k]);
    }
  return 0;
}

/* A copy that stopped on its way: a table of clusters, or what the last one
   names, is past the end of the file, that would be read as zeros. */
static int cut_short(t_image *img, uint64_t len)
{
  uint64_t *t = NULL, e, k;
  uint32_t i, last = img->l1_nb;
  for (i = 0; i < img->l1_nb; i++)
    {
    e = be64toh(img->l1[i]) & WHERE;
    if (e >= len)
      return 1;
    if (e)
      last = i;
    }
  if (last < img->l1_nb)
    t = l2_get(img, last);
  for (k = 0; t && (k < img->cs / 8); k++)
    {
    e = be64toh(t[k]);
    if (((e & PACKED) ? packed_at(img, e) : (e & WHERE)) >= len)
      return 1;
    }
  return 0;
}

/* An image names what lies under it: a disk, by what it begins with, blank
   for a lvm or a btrfs. Any other file of who starts the machine, a key, would
   be read by a guest somebody else made. */
static int is_disk(int fd, struct stat *st)
{
  static const uint8_t blank[512];
  uint8_t b[2048];
  return S_ISREG(st->st_mode) && (!whole_read(fd, b, sizeof(b), 0)) &&
         ((be32toh(g32(b)) == QFI) || (g16(b + 510) == 0xAA55) ||
          (g16(b + 1080) == 0xEF53) || (!memcmp(b, "XFSB", 4)) ||
          (!memcmp(b, blank, sizeof(blank))));
}

/* kept over the resets, as the disks of the line */
static int under_open(char *path)
{
  static int nb;
  char key[16];
  int fd;
  snprintf(key, sizeof(key), "under%d", nb++);
  fd = fd_kept(key);
  if (fd < 0)
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd >= 0)
    fd_keep(key, fd);
  return fd;
}

static t_image *open_at(char *path, int fd, int rw, int keep, int depth,
                        char *why, int len)
{
  t_image *img;
  struct stat st;
  uint32_t magic = 0;
  int i;
  if (depth > DEPTH_MAX)
    {
    snprintf(why, len, "%s: more than %d files one under the other", path,
             DEPTH_MAX);
    return NULL;
    }
  img = calloc(1, sizeof(t_image));
  if (!img)
    {
    snprintf(why, len, "%s: no memory", path);
    return NULL;
    }
  pthread_mutex_init(&img->lock, NULL);
  for (i = 0; i < OPEN_MAX; i++)
    pthread_mutex_init(&img->open[i].lock, NULL);
  pthread_rwlock_init(&img->flow, NULL);
  snprintf(img->path, sizeof(img->path), "%s", path);
  img->rw = rw;
  img->keep = keep;
  img->fd = (fd >= 0) ? fd : depth ? under_open(path) :
            open(path, (rw ? O_RDWR : O_RDONLY) | O_CLOEXEC);
  if ((img->fd < 0) || fstat(img->fd, &st) ||
      whole_read(img->fd, &magic, 4, 0))
    {
    snprintf(why, len, "%s: %s", path, strerror(errno));
    if (img->fd >= 0)
      close(img->fd);
    free(img);
    return NULL;
    }
  if (depth && (!is_disk(img->fd, &st)))
    {
    snprintf(why, len, "%s: named by the image over it, it is no disk", path);
    close(img->fd);
    free(img);
    return NULL;
    }
  /* one writer alone, or readers; a file-system without locks has none */
  if (flock(img->fd, (rw ? LOCK_EX : LOCK_SH) | LOCK_NB) &&
      (errno == EWOULDBLOCK))
    {
    snprintf(why, len, "%s: another machine %s", path,
             rw ? "has it" : "writes in it");
    close(img->fd);
    free(img);
    return NULL;
    }
  if (be32toh(magic) == QFI)
    {
    if (qcow2_in(img, depth, why, len))
      {
      close(img->fd);
      free(img);
      return NULL;
      }
    img->end = (st.st_size + img->cs - 1) & ~(img->cs - 1);
    if ((!rw) && cut_short(img, st.st_size))
      {
      snprintf(why, len, "%s: its file is cut short, %llu MB of it are there: "
               "copy it again", path, (unsigned long long) st.st_size >> 20);
      close(img->fd);
      free(img);
      return NULL;
      }
    if (rw && keep && end_find(img))
      {
      snprintf(why, len, "%s: its l2 tables are not readable", path);
      close(img->fd);
      free(img);
      return NULL;
      }
    }
  else
    {
    /* read by as much as the clusters of a copy */
    img->size = st.st_size;
    img->bits = 16;
    img->cs = 1 << 16;
    }
  return img;
}

t_image *image_open(char *path, int fd, int rw, int keep, char *why, int len)
{
  return open_at(path, fd, rw, keep, 0, why, len);
}

uint64_t image_size(t_image *img)
{
  return img->size;
}

uint32_t image_grain(t_image *img)
{
  return img->cs;
}

/* the l2 table of an l1 entry, NULL and errno 0 when there is none */
static uint64_t *l2_get(t_image *img, uint32_t i)
{
  uint64_t at;
  uint64_t *t = __atomic_load_n(&img->l2[i], __ATOMIC_ACQUIRE);
  if (t)
    return t;
  errno = 0;
  at = be64toh(img->l1[i]) & WHERE;
  if (!at)
    return NULL;
  t = malloc(img->cs);
  if ((!t) || whole_read(img->fd, t, img->cs, at))
    {
    free(t);
    errno = EIO;
    return NULL;
    }
  __atomic_store_n(&img->l2[i], t, __ATOMIC_RELEASE);
  return t;
}

/* The entry of the cluster of off. The lock is held. */
static int entry_get(t_image *img, uint64_t off, uint64_t *e)
{
  uint64_t c = off >> img->bits, per = img->cs / 8;
  uint64_t *t = l2_get(img, c / per);
  if ((!t) && errno)
    return -1;
  *e = t ? be64toh(t[c % per]) : 0;
  return 0;
}

/* The cluster of a compressed entry, held, to be let go by its lock; NULL when
   it is not readable. The entry: a place in the file at any byte, over it the
   number of sectors that follow. */
static t_open *packed_hold(t_image *img, uint64_t e)
{
  int x = 70 - img->bits;
  uint64_t at = packed_at(img, e);
  uint64_t len = (((e & ~(COPIED | PACKED)) >> x) + 1) * 512 - (at & 511);
  t_open *o = &img->open[(at >> 9) % OPEN_MAX];
  uint8_t *z;
  pthread_mutex_lock(&o->lock);
  if (o->e == e)
    return o;
  o->e = 0;
  z = malloc(len);
  if (!o->is)
    o->is = malloc(img->cs);
  if (z && o->is && (!whole_read(img->fd, z, len, at)) &&
      (!inflated(z, len, o->is, img->cs)))
    o->e = e;
  free(z);
  if (o->e)
    return o;
  pthread_mutex_unlock(&o->lock);
  KERR("ERROR %s: its compressed cluster at %llu is not readable", img->path,
       (unsigned long long) at);
  errno = EIO;
  return NULL;
}

static int packed_read(t_image *img, uint64_t e, uint8_t *buf)
{
  t_open *o = packed_hold(img, e);
  if (!o)
    return -1;
  memcpy(buf, o->is, img->cs);
  pthread_mutex_unlock(&o->lock);
  return 0;
}

/* Where the n first bytes of len at off are, in one piece: the file and its
   place, NULL when they are zeros; -1 when an entry cannot be read; 1 when
   they are in a compressed cluster, whose entry is at. */
static int run_get(t_image *img, uint64_t off, uint64_t len, t_image **from,
                   uint64_t *at, uint64_t *n)
{
  uint64_t in, e, first, have;
  *from = NULL;
  *n = len;
  if (off >= img->size)
    return 0;
  if (len > img->size - off)
    *n = len = img->size - off;
  if (!img->qcow2)
    {
    *from = img;
    *at = off;
    return 0;
    }
  in = off & (img->cs - 1);
  pthread_mutex_lock(&img->lock);
  if (entry_get(img, off, &first))
    goto bad;
  if (first & PACKED)
    {
    pthread_mutex_unlock(&img->lock);
    *from = img;
    *at = first;
    *n = (img->cs - in < len) ? img->cs - in : len;
    return 1;
    }
  /* the next clusters while they follow */
  for (have = img->cs - in; have < len; have += img->cs)
    {
    if (entry_get(img, off + have, &e))
      goto bad;
    if (e & PACKED)
      break;
    if (((first & ZERO) && (e & ZERO)) || ((!first) && (!e)))
      continue;
    if ((first & ZERO) || (e & ZERO) || (!first) || (!e) ||
        ((e & WHERE) != (first & WHERE) + in + have))
      break;
    }
  pthread_mutex_unlock(&img->lock);
  *n = (have < len) ? have : len;
  if (first & ZERO)
    return 0;
  if (first & WHERE)
    {
    *from = img;
    *at = (first & WHERE) + in;
    return 0;
    }
  if (img->under)
    return run_get(img->under, off, *n, from, at, n);
  return 0;
bad:
  pthread_mutex_unlock(&img->lock);
  return -1;
}

/* n bytes of the buffers are done, those of no length passed */
static void vec_on(struct iovec **v, int *nb, uint64_t n)
{
  uint64_t k;
  while (*nb && (n || ((**v).iov_len == 0)))
    {
    k = ((**v).iov_len < n) ? (**v).iov_len : n;
    (**v).iov_base = (char *) (**v).iov_base + k;
    (**v).iov_len -= k;
    n -= k;
    if ((**v).iov_len == 0)
      {
      *v += 1;
      *nb -= 1;
      }
    }
}

/* n bytes put in the buffers, or taken from them, which go on */
static void vec_copy(uint8_t *p, uint64_t n, int out, struct iovec **v, int *nb)
{
  uint64_t k;
  for (; n && *nb; p += k, n -= k)
    {
    k = ((**v).iov_len < n) ? (**v).iov_len : n;
    if (out)
      memcpy(p, (**v).iov_base, k);
    else
      memcpy((**v).iov_base, p, k);
    vec_on(v, nb, k);
    }
}

/* n bytes of the buffers: read or written at at, or zeros; the buffers go on */
static int vec_io(int fd, int out, uint64_t at, uint64_t n, struct iovec **v,
                  int *nb)
{
  struct iovec w[VEC_MAX];
  uint64_t have;
  ssize_t done;
  int k;
  while (n)
    {
    for (k = 0, have = 0; (k < VEC_MAX) && (k < *nb) && (have < n); k++)
      {
      w[k] = (*v)[k];
      if (w[k].iov_len > n - have)
        w[k].iov_len = n - have;
      have += w[k].iov_len;
      }
    if (!have)
      {
      errno = EINVAL;
      return -1;
      }
    if (fd < 0)
      {
      done = 0;
      while (k--)
        {
        memset(w[k].iov_base, 0, w[k].iov_len);
        done += w[k].iov_len;
        }
      }
    else
      {
      done = out ? pwritev(fd, w, k, at) : preadv(fd, w, k, at);
      if ((done < 0) && (errno == EINTR))
        continue;
      if (done < 0)
        return -1;
      /* past the end of the file: zeros */
      if (done == 0)
        {
        if (out)
          return -1;
        fd = -1;
        continue;
        }
      }
    n -= done;
    at += done;
    vec_on(v, nb, done);
    }
  return 0;
}

static int vec_read(t_image *img, uint64_t off, struct iovec *v, int nb,
                    uint64_t len)
{
  t_image *from;
  t_open *o;
  uint64_t at, n;
  int bad = 0;
  while (len && (!bad))
    {
    bad = run_get(img, off, len, &from, &at, &n);
    if (bad == 1)
      {
      o = packed_hold(from, at);
      bad = !o;
      if (o)
        {
        vec_copy(o->is + (off & (from->cs - 1)), n, 0, &v, &nb);
        pthread_mutex_unlock(&o->lock);
        }
      }
    else if (!bad)
      bad = vec_io(from ? from->fd : -1, 0, at, n, &v, &nb);
    off += n;
    len -= n;
    }
  return bad ? -1 : 0;
}

int image_read(t_image *img, uint64_t off, void *buf, uint32_t len)
{
  struct iovec v = { buf, len };
  return vec_read(img, off, &v, 1, len);
}

static int count_set(t_image *img, uint64_t at, int nb);

/* a new cluster at the end of the file, 0 when it cannot be */
static uint64_t cluster_new(t_image *img)
{
  uint64_t at = img->end;
  int again = img->left_nb && (!img->frozen);
  if (again)
    at = img->left[--(img->left_nb)];
  else
    img->end += img->cs;
  if (!count_set(img, at, 1))
    return at;
  /* refused, a disk of the host that is full: its place is not lost */
  if (again)
    img->left_nb += 1;
  else if (img->end == at + img->cs)
    img->end = at;
  return 0;
}

/* a cluster replaced, or never filled, of use again, once a copy is done */
static void cluster_left(t_image *img, uint64_t at)
{
  uint64_t *more;
  int err = errno;
  if (img->left_nb == img->left_max)
    {
    more = realloc(img->left, (img->left_max + 1024) * sizeof(uint64_t));
    if (more)
      {
      img->left = more;
      img->left_max += 1024;
      }
    }
  if ((img->left_nb < img->left_max) && (!count_set(img, at, 0)))
    img->left[img->left_nb++] = at;
  errno = err;
}

/* the refcount of the cluster at at: 1, or 0 when it is free */
static int count_set(t_image *img, uint64_t at, int nb)
{
  uint64_t c = at >> img->bits, per = img->cs / 2, block, be;
  uint32_t i = c / per;
  uint16_t one = htobe16(nb);
  if (i >= img->rt_nb)
    {
    errno = EFBIG;
    return -1;
    }
  block = be64toh(img->rt[i]) & WHERE;
  if (!block)
    {
    /* the block, of zeros, counts itself, or is counted by the next one */
    block = img->end;
    if (ftruncate(img->fd, block + img->cs))
      return -1;
    img->end += img->cs;
    be = htobe64(block);
    if (whole_write(img->fd, &be, 8, img->rt_at + i * 8ULL))
      return -1;
    img->rt[i] = be;
    if (count_set(img, block, 1))
      return -1;
    }
  return whole_write(img->fd, &one, 2, block + (c % per) * 2);
}

/* the l2 table to write in, made when there is none */
static uint64_t *l2_make(t_image *img, uint32_t i, uint64_t *at)
{
  uint64_t *t = l2_get(img, i), be;
  *at = be64toh(img->l1[i]) & WHERE;
  if (t || errno)
    return t;
  t = calloc(1, img->cs);
  *at = cluster_new(img);
  if ((!t) || (!*at) || whole_write(img->fd, t, img->cs, *at))
    {
    if (*at)
      cluster_left(img, *at);
    free(t);
    return NULL;
    }
  be = htobe64(*at | COPIED);
  if (whole_write(img->fd, &be, 8, img->l1_at + i * 8ULL))
    {
    free(t);
    return NULL;
    }
  img->l1[i] = be;
  __atomic_store_n(&img->l2[i], t, __ATOMIC_RELEASE);
  return t;
}

/* A write in one cluster, that is not in this file yet or is frozen: the
   whole cluster, with what was there around. */
static int cluster_write(t_image *img, uint64_t off, const uint8_t *p,
                         uint32_t n, uint64_t e)
{
  uint64_t c = off >> img->bits, per = img->cs / 8, at, l2_at, be;
  uint64_t in = off & (img->cs - 1), start = off - in;
  uint8_t *whole = NULL;
  uint64_t *t = l2_make(img, c / per, &l2_at);
  int bad = 0;
  if (!t)
    return -1;
  if (n < img->cs)
    {
    whole = malloc(img->cs);
    if (!whole)
      return -1;
    if (e & PACKED)
      bad = packed_read(img, e, whole);
    else if (e & ZERO)
      memset(whole, 0, img->cs);
    else if (e & WHERE)
      bad = whole_read(img->fd, whole, img->cs, e & WHERE);
    else if (img->under)
      bad = image_read(img->under, start, whole, img->cs);
    else
      memset(whole, 0, img->cs);
    if (bad)
      {
      free(whole);
      return -1;
      }
    memcpy(whole + in, p, n);
    }
  /* a cluster of zeros may have its place already */
  at = ((e & WHERE) && (!(e & PACKED)) && ((e & WHERE) >= img->frozen)) ?
       (e & WHERE) : cluster_new(img);
  bad = (!at) || whole_write(img->fd, whole ? whole : p, img->cs, at);
  /* what was there is in the file before the entry that leaves its old place */
  if ((!bad) && whole && img->keep && (!(e & ZERO)) && (e || img->under))
    bad = fdatasync(img->fd);
  free(whole);
  if (bad)
    {
    if (at && (at != (e & WHERE)))
      cluster_left(img, at);
    return -1;
    }
  be = htobe64(at | COPIED);
  if (whole_write(img->fd, &be, 8, l2_at + (c % per) * 8))
    return -1;
  t[c % per] = be;
  if ((e & WHERE) && (!(e & PACKED)) && ((e & WHERE) != at))
    cluster_left(img, e & WHERE);
  return 0;
}

static int vec_write(t_image *img, uint64_t off, struct iovec *v, int nb,
                     uint64_t len)
{
  uint64_t e, n, in, at;
  t_image *from;
  uint8_t *b = NULL;
  int bad = 0;
  if ((!img->rw) || (off + len > img->size) || (off + len < off))
    {
    errno = EROFS;
    return -1;
    }
  if (!img->qcow2)
    return vec_io(img->fd, 1, off, len, &v, &nb);
  while (len && (!bad))
    {
    in = off & (img->cs - 1);
    pthread_mutex_lock(&img->lock);
    bad = entry_get(img, off, &e);
    if ((!bad) && (!(e & (ZERO | PACKED))) && (e & WHERE) &&
        ((e & WHERE) >= img->frozen))
      {
      /* its own clusters, that follow: in place */
      pthread_mutex_unlock(&img->lock);
      n = img->frozen ? img->cs - in : len;
      if (n > len)
        n = len;
      bad = run_get(img, off, n, &from, &at, &n) ||
            vec_io(img->fd, 1, at, n, &v, &nb);
      }
    else
      {
      n = (img->cs - in < len) ? img->cs - in : len;
      if ((!bad) && (nb > 0) && (v->iov_len >= n))
        {
        bad = cluster_write(img, off, v->iov_base, n, e);
        vec_on(&v, &nb, n);
        }
      else if (!bad)
        {
        if (!b)
          b = malloc(img->cs);
        if (b)
          vec_copy(b, n, 1, &v, &nb);
        bad = (!b) || cluster_write(img, off, b, n, e);
        }
      pthread_mutex_unlock(&img->lock);
      }
    off += n;
    len -= n;
    }
  free(b);
  return bad ? -1 : 0;
}

int image_io(t_image *img, int out, uint64_t off, struct iovec *v, int nb)
{
  uint64_t len = 0;
  int i, bad;
  for (i = 0; i < nb; i++)
    len += v[i].iov_len;
  pthread_rwlock_rdlock(&img->flow);
  bad = out ? vec_write(img, off, v, nb, len) : vec_read(img, off, v, nb, len);
  pthread_rwlock_unlock(&img->flow);
  return bad;
}

static int punched(t_image *img, uint64_t at, uint64_t len)
{
  return fallocate(img->fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, at,
                   len);
}

/* The place in this file of a cluster of no use any more. A copy being made
   reads it yet; of a disk that is kept it goes to no other: a host that stops
   may find again the entry that named it. */
static void cluster_gone(t_image *img, uint64_t at)
{
  /* not every file-system makes holes: it stays, no harm */
  if ((at >= img->frozen) && punched(img, at, img->cs) &&
      (errno != EOPNOTSUPP))
    KERR("WARNING %s: the place of a cluster not given back: %s", img->path,
         strerror(errno));
  if ((at < img->frozen) || (!img->keep))
    cluster_left(img, at);
  else
    count_set(img, at, 0);
}

/* A cluster given back, read as zeros from there when it was in this file:
   what lies under stays, and is seen unless must. 0 when it is done, 1 when
   zeros are to be written, -1. The lock is held. */
static int cluster_zero(t_image *img, uint64_t off, int whole, int must)
{
  uint64_t c = off >> img->bits, per = img->cs / 8, e, l2_at, *t, be;
  if (entry_get(img, off, &e))
    return -1;
  if ((e & ZERO) || ((!e) && ((!img->under) || (!must))))
    return 0;
  /* an entry of zeros is of the version 3 */
  if ((!whole) || (img->under && (img->qcow2 < 3)))
    return must;
  be = img->under ? htobe64(ZERO) : 0;
  t = l2_make(img, c / per, &l2_at);
  if ((!t) || whole_write(img->fd, &be, 8, l2_at + (c % per) * 8))
    return -1;
  t[c % per] = be;
  if ((e & WHERE) && (!(e & PACKED)))
    cluster_gone(img, e & WHERE);
  return 0;
}

int image_zero(t_image *img, uint64_t off, uint64_t len, int must)
{
  uint64_t in, n;
  uint8_t *zeros = NULL;
  struct iovec v;
  int bad = 0;
  if ((!img->rw) || (off + len > img->size) || (off + len < off))
    {
    errno = EROFS;
    return -1;
    }
  pthread_rwlock_rdlock(&img->flow);
  if ((!img->qcow2) && ((!punched(img, off, len)) || (!must)))
    len = 0;
  for (; len && (bad >= 0); off += n, len -= n)
    {
    in = off & (img->cs - 1);
    n = (img->cs - in < len) ? img->cs - in : len;
    bad = 1;
    if (img->qcow2)
      {
      pthread_mutex_lock(&img->lock);
      bad = cluster_zero(img, off, (!in) && ((n == img->cs) ||
                         (off + n == img->size)), must);
      pthread_mutex_unlock(&img->lock);
      }
    if (bad != 1)
      continue;
    if ((!zeros) && (!(zeros = calloc(1, img->cs))))
      bad = -1;
    v.iov_base = zeros;
    v.iov_len = n;
    if (zeros)
      bad = vec_write(img, off, &v, 1, n);
    }
  free(zeros);
  pthread_rwlock_unlock(&img->flow);
  return (bad < 0) ? -1 : 0;
}

static int image_write(t_image *img, uint64_t off, void *buf, uint32_t len)
{
  struct iovec v = { buf, len };
  return image_io(img, 1, off, &v, 1);
}

/* a disk that goes with its machine is not waited for */
int image_flush(t_image *img)
{
  return (img->rw && img->keep) ? fdatasync(img->fd) : 0;
}

/* The tables as they are at the freeze, for the copy. */
typedef struct t_view {
  t_image *img;
  uint64_t **l2;
} t_view;

/* cluster c as the view has it: 0 nothing but zeros, 1 in buf, -1 */
static int view_read(t_view *v, uint64_t c, uint8_t *buf)
{
  t_image *img = v->img;
  uint64_t per = img->cs / 8, off = c << img->bits, e, *t, i;
  off_t data;
  int bad = 0;
  if (!img->qcow2)
    {
    /* the holes of a raw image are not read */
    data = lseek(img->fd, off, SEEK_DATA);
    if ((data < 0) ? (errno == ENXIO) : ((uint64_t) data >= off + img->cs))
      return 0;
    bad = whole_read(img->fd, buf, img->cs, off);
    }
  else
    {
    t = v->l2[c / per];
    e = t ? be64toh(t[c % per]) : 0;
    if ((!(e & PACKED)) && ((e & ZERO) || ((!(e & WHERE)) && (!img->under))))
      return 0;
    if (e & PACKED)
      bad = packed_read(img, e, buf);
    else if (e & WHERE)
      bad = whole_read(img->fd, buf, img->cs, e & WHERE);
    else
      bad = image_read(img->under, off, buf, img->cs);
    }
  for (i = 0; (!bad) && (i < img->cs / 8); i++)
    if (((uint64_t *) buf)[i])
      return 1;
  return bad ? -1 : 0;
}

static void put32(uint8_t *h, int at, uint32_t v)
{
  v = htobe32(v);
  memcpy(h + at, &v, 4);
}

static void put64(uint8_t *h, int at, uint64_t v)
{
  v = htobe64(v);
  memcpy(h + at, &v, 8);
}

/* A file with no name until it is whole; with it at once, named, where the
   file-system has no such files: cut short it is emptied, jail.c lets no name
   be removed. */
static int file_new(char *path, int *named)
{
  char dir[PATH_MAX], *slash;
  int fd;
  *named = 0;
  if (!access(path, F_OK))
    {
    errno = EEXIST;
    return -1;
    }
  snprintf(dir, sizeof(dir), "%s", path);
  slash = strrchr(dir, '/');
  if (slash)
    slash[1] = 0;
  fd = open(slash ? dir : ".", O_TMPFILE | O_WRONLY | O_CLOEXEC, 0644);
  if (fd < 0)
    {
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    *named = (fd >= 0);
    }
  return fd;
}

static int file_named(int fd, char *path)
{
  char at[32];
  snprintf(at, sizeof(at), "/proc/self/fd/%d", fd);
  return linkat(AT_FDCWD, at, AT_FDCWD, path, AT_SYMLINK_FOLLOW);
}

static void image_free(t_image *img)
{
  uint32_t i;
  for (i = 0; img->l2 && (i < img->l1_nb); i++)
    free(img->l2[i]);
  free(img->l1);
  free(img->l2);
  free(img->rt);
  free(img->left);
  if (img->fd >= 0)
    close(img->fd);
  free(img);
}

/* a qcow2 of that size, empty, with nothing under it; written only, its tables
   known here; bad -1 and errno when it is not */
static t_image *qcow2_make(char *path, uint64_t size, int *named, int *bad)
{
  t_image *img = calloc(1, sizeof(t_image));
  uint64_t cs = 65536, l2_cover = cs / 8 * cs, i;
  uint8_t *h = calloc(1, cs);
  uint16_t one = htobe16(1);
  if ((!img) || (!h))
    KOUT("ERROR no memory");
  pthread_mutex_init(&img->lock, NULL);
  pthread_rwlock_init(&img->flow, NULL);
  img->rw = img->keep = 1;
  img->qcow2 = 3;
  img->bits = 16;
  img->cs = cs;
  img->size = size;
  img->l1_nb = size ? (size + l2_cover - 1) / l2_cover : 1;
  img->l1_at = 3 * cs;
  img->rt_at = cs;
  img->rt_nb = cs / 8;
  img->end = (3 + (img->l1_nb * 8 + cs - 1) / cs) * cs;
  img->l1 = calloc(img->l1_nb, 8);
  img->l2 = calloc(img->l1_nb, sizeof(uint64_t *));
  img->rt = calloc(img->rt_nb, 8);
  if ((!img->l1) || (!img->l2) || (!img->rt))
    KOUT("ERROR no memory");
  img->rt[0] = htobe64(2 * cs);
  img->fd = file_new(path, named);
  put32(h, 0, QFI);
  put32(h, 4, 3);
  put32(h, 20, 16);
  put64(h, 24, size);
  put32(h, 36, img->l1_nb);
  put64(h, 40, img->l1_at);
  put64(h, 48, img->rt_at);
  put32(h, 56, 1);
  put32(h, 96, 4);
  put32(h, 100, 104);
  if ((img->fd < 0) || whole_write(img->fd, h, cs, 0) ||
      whole_write(img->fd, img->rt, cs, cs))
    *bad = -1;
  memset(h, 0, cs);
  for (i = 0; i < img->end / cs; i++)
    memcpy(h + 2 * i, &one, 2);
  if ((*bad == 0) && (whole_write(img->fd, h, cs, 2 * cs) ||
                      ftruncate(img->fd, img->end)))
    *bad = -1;
  free(h);
  return img;
}

int image_save(t_image *img, char *path, char *why, int len)
{
  t_view v = { .img = img };
  t_image *to;
  uint8_t *buf;
  uint64_t c, nb;
  uint32_t i;
  int got = 0, named;
  to = qcow2_make(path, img->size, &named, &got);
  v.l2 = calloc(img->l1_nb + 1, sizeof(uint64_t *));
  buf = malloc(img->cs);
  if ((!v.l2) || (!buf))
    got = -1;
  pthread_rwlock_wrlock(&img->flow);
  for (i = 0; (got >= 0) && (i < img->l1_nb); i++)
    {
    uint64_t *t = l2_get(img, i);
    if ((!t) && errno)
      got = -1;
    if (!t)
      continue;
    v.l2[i] = malloc(img->cs);
    if (v.l2[i])
      memcpy(v.l2[i], t, img->cs);
    else
      got = -1;
    }
  if (img->rw)
    img->frozen = img->end;
  /* a raw disk of the guest has nowhere else to write: it waits */
  if (img->qcow2 || (!img->rw))
    pthread_rwlock_unlock(&img->flow);
  nb = (img->size + img->cs - 1) >> img->bits;
  for (c = 0; (got >= 0) && (c < nb); c++)
    {
    got = view_read(&v, c, buf);
    if (got == 1)
      {
      uint64_t off = c << img->bits;
      uint64_t n = (img->size - off < img->cs) ? img->size - off : img->cs;
      if (image_write(to, off, buf, n))
        got = -1;
      }
    }
  if ((got >= 0) && (fsync(to->fd) || ((!named) && file_named(to->fd, path))))
    got = -1;
  if (got < 0)
    {
    snprintf(why, len, "%s: %s%s", path, strerror(errno),
             named ? ", an empty file is left there" : "");
    if (named && ftruncate(to->fd, 0))
      KERR("WARNING %s: not emptied: %s", path, strerror(errno));
    }
  if (img->qcow2 || (!img->rw))
    pthread_rwlock_wrlock(&img->flow);
  /* the clusters replaced meanwhile are named no more, then of use again */
  if (img->keep && image_flush(img))
    img->left_nb = 0;
  img->frozen = 0;
  pthread_rwlock_unlock(&img->flow);
  for (i = 0; v.l2 && (i < img->l1_nb); i++)
    free(v.l2[i]);
  free(v.l2);
  free(buf);
  image_free(to);
  return (got >= 0) ? 0 : -1;
}

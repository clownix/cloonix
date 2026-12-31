/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A file read in an ext2, ext3 or ext4, as grub does: no journal played, the
   links followed. For the kernel, its initrd and the menu that names them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "kvm.h"

#define ROOT_INODE 2
#define EXTENTS_FL 0x80000
#define INLINE_FL  0x10000000
#define LINKS_MAX  12

struct t_ext4 {
  t_image *img;
  uint64_t off;
  uint32_t bs, per_group, inode_len, desc_len, first;
};

typedef struct t_node {
  uint16_t mode;
  uint32_t flags;
  uint64_t size;
  uint8_t block[60];
} t_node;

static int rd(t_ext4 *fs, uint64_t at, void *buf, uint32_t len)
{
  return boot_read(fs->img, fs->off + at, buf, len);
}

t_ext4 *ext4_open(t_image *img, uint64_t off)
{
  uint8_t s[1024];
  t_ext4 *fs;
  if (boot_read(img, off + 1024, s, sizeof(s)) || (g16(s + 56) != 0xEF53) ||
      (g32(s + 24) > 6))
    return NULL;
  fs = calloc(1, sizeof(t_ext4));
  if (!fs)
    return NULL;
  fs->img = img;
  fs->off = off;
  fs->first = g32(s + 20);
  fs->bs = 1024 << g32(s + 24);
  fs->per_group = g32(s + 40);
  fs->inode_len = g32(s + 76) ? g16(s + 88) : 128;
  /* incompat 0x80: descriptors of 64 bits */
  fs->desc_len = (g32(s + 96) & 0x80) ? g16(s + 254) : 32;
  if ((!fs->per_group) || (fs->desc_len < 32) || (fs->inode_len < 128))
    {
    free(fs);
    return NULL;
    }
  return fs;
}

void ext4_close(t_ext4 *fs)
{
  free(fs);
}

static int node_get(t_ext4 *fs, uint32_t nb, t_node *n)
{
  uint8_t d[64], i[128];
  uint32_t g = (nb - 1) / fs->per_group, r = (nb - 1) % fs->per_group;
  uint64_t table;
  memset(d, 0, sizeof(d));
  if ((!nb) || rd(fs, (uint64_t) (fs->first + 1) * fs->bs +
                      (uint64_t) g * fs->desc_len, d,
                  fs->desc_len < 64 ? fs->desc_len : 64))
    return -1;
  table = g32(d + 8);
  if (fs->desc_len >= 64)
    table |= (uint64_t) g32(d + 40) << 32;
  if (rd(fs, table * fs->bs + (uint64_t) r * fs->inode_len, i, sizeof(i)))
    return -1;
  n->mode = g16(i);
  n->size = g32(i + 4) | ((uint64_t) g32(i + 108) << 32);
  n->flags = g32(i + 32);
  memcpy(n->block, i + 40, 60);
  return 0;
}

/* The part of the file from block nb that one extent holds, in buf. */
static int extents_read(t_ext4 *fs, const uint8_t *h, uint32_t room, int depth,
                        uint8_t *buf, uint64_t len)
{
  uint32_t i, nb = g16(h + 2), first, count;
  uint64_t at, off, n;
  uint8_t *b;
  int bad;
  if ((g16(h) != 0xF30A) || (depth > 6) || (12 + nb * 12 > room))
    return -1;
  for (i = 0; i < nb; i++)
    {
    const uint8_t *e = h + 12 + 12 * i;
    first = g32(e);
    if (g16(h + 6))
      {
      at = g32(e + 4) | ((uint64_t) g16(e + 8) << 32);
      b = malloc(fs->bs);
      bad = (!b) || rd(fs, at * fs->bs, b, fs->bs) ||
            extents_read(fs, b, fs->bs, depth + 1, buf, len);
      free(b);
      if (bad)
        return -1;
      continue;
      }
    count = g16(e + 4);
    /* over 32768: reserved and never written, zeros */
    if (count > 32768)
      continue;
    at = g32(e + 8) | ((uint64_t) g16(e + 6) << 32);
    off = (uint64_t) first * fs->bs;
    n = (uint64_t) count * fs->bs;
    if (off >= len)
      continue;
    if (n > len - off)
      n = len - off;
    if (rd(fs, at * fs->bs, buf + off, n))
      return -1;
    }
  return 0;
}

/* the blocks of an ext2: level 0 to 3 of indirection */
static int blocks_read(t_ext4 *fs, uint32_t at, int level, uint8_t *buf,
                       uint64_t len, uint64_t *off)
{
  uint32_t i, per = fs->bs / 4, n;
  uint64_t skip = fs->bs;
  uint8_t *b;
  int bad = 0;
  if (*off >= len)
    return 0;
  if (level == 0)
    {
    n = (len - *off < fs->bs) ? len - *off : fs->bs;
    if (at && rd(fs, (uint64_t) at * fs->bs, buf + *off, n))
      return -1;
    *off += fs->bs;
    return 0;
    }
  if (!at)
    {
    for (i = 0; i < (uint32_t) level; i++)
      skip *= per;
    *off += skip;
    return 0;
    }
  b = malloc(fs->bs);
  if ((!b) || rd(fs, (uint64_t) at * fs->bs, b, fs->bs))
    bad = 1;
  for (i = 0; (!bad) && (i < per); i++)
    bad = blocks_read(fs, g32(b + 4 * i), level - 1, buf, len, off);
  free(b);
  return bad ? -1 : 0;
}

static uint8_t *node_read(t_ext4 *fs, t_node *n, t_room *room)
{
  uint8_t *buf;
  uint64_t off = 0;
  int i, bad = 0;
  if (n->size > FILE_MAX)
    return NULL;
  buf = room ? room(n->size) : calloc(1, n->size + 1);
  if (!buf)
    return NULL;
  /* a short link, a small file: in the inode itself */
  if ((((n->mode & 0xF000) == 0xA000) || (n->flags & INLINE_FL)) &&
      (n->size < 60) && (!(n->flags & EXTENTS_FL)))
    memcpy(buf, n->block, n->size);
  else if (n->flags & INLINE_FL)
    bad = 1;
  else if (n->flags & EXTENTS_FL)
    bad = extents_read(fs, n->block, 60, 0, buf, n->size);
  else
    {
    for (i = 0; (!bad) && (i < 15); i++)
      bad = blocks_read(fs, g32(n->block + 4 * i), (i < 12) ? 0 : i - 11, buf,
                        n->size, &off);
    }
  if (bad && (!room))
    free(buf);
  return bad ? NULL : buf;
}

typedef void (*t_ls)(void *arg, const char *name);

/* The names of a directory: the inode of the one looked for, 0 when it is
   not there; or each of them given to ls. */
static uint32_t dir_read(t_ext4 *fs, t_node *dir, const char *name, int len,
                         t_ls ls, void *arg)
{
  uint8_t *b = node_read(fs, dir, NULL), *p, *end;
  uint32_t found = 0;
  uint16_t step;
  char one[256];
  if (!b)
    return 0;
  for (p = b, end = b + dir->size; (!found) && (p + 8 <= end); p += step)
    {
    step = g16(p + 4);
    if ((step < 8) || (p + step > end))
      break;
    if ((!g32(p)) || (p + 8 + p[6] > end))
      continue;
    if (ls)
      {
      snprintf(one, sizeof(one), "%.*s", p[6], (char *) p + 8);
      ls(arg, one);
      }
    else if ((p[6] == len) && (!memcmp(p + 8, name, len)))
      found = g32(p);
    }
  free(b);
  return found;
}

/* the inode a path leads to, the links followed; -1 when there is none */
static int walk(t_ext4 *fs, const char *path, t_node *n)
{
  char todo[2 * PATH_MAX], next[2 * PATH_MAX], *p, *e;
  uint32_t dir = ROOT_INODE, nb;
  uint8_t *link;
  int links = 0;
  snprintf(todo, sizeof(todo), "%s", path);
  p = todo;
  for (;;)
    {
    if (node_get(fs, dir, n))
      return -1;
    p += strspn(p, "/");
    if (*p == 0)
      return 0;
    e = p + strcspn(p, "/");
    if ((n->mode & 0xF000) != 0x4000)
      return -1;
    nb = dir_read(fs, n, p, e - p, NULL, NULL);
    if ((!nb) || node_get(fs, nb, n))
      return -1;
    if ((n->mode & 0xF000) != 0xA000)
      {
      dir = nb;
      p = e;
      continue;
      }
    if ((++links > LINKS_MAX) || (n->size >= PATH_MAX))
      return -1;
    link = node_read(fs, n, NULL);
    if (!link)
      return -1;
    if (link[0] == '/')
      dir = ROOT_INODE;
    snprintf(next, sizeof(next), "%s%s", (char *) link, e);
    free(link);
    strcpy(todo, next);
    p = todo;
    }
}

uint8_t *ext4_file(t_ext4 *fs, const char *path, uint64_t *len, t_room *room)
{
  t_node n;
  if (walk(fs, path, &n) || ((n.mode & 0xF000) != 0x8000))
    return NULL;
  *len = n.size;
  return node_read(fs, &n, room);
}

void ext4_list(t_ext4 *fs, const char *path, t_ls ls, void *arg)
{
  t_node n;
  if ((!walk(fs, path, &n)) && ((n.mode & 0xF000) == 0x4000))
    dir_read(fs, &n, NULL, 0, ls, arg);
}

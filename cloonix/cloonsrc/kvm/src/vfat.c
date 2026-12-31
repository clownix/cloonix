/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A file read in a vfat of 12, 16 or 32 bits, an efi partition that holds the
   kernel and its entry, as systemd-boot has them. The whole table of the
   clusters is in memory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "kvm.h"

#define ENTRY 32
#define DIR_BIT 0x10
#define LABEL_BIT 0x08
#define LONG_NAME 0x0F
#define NAME_MAX_ 260
#define TABLE_MAX (64u << 20)

struct t_vfat {
  t_image *img;
  uint64_t off, data;                  /* the cluster 2 */
  uint32_t cs, nb, bits;               /* of a cluster, their number */
  uint32_t root, root_len;             /* a cluster, or a place and its bytes */
  uint8_t *table;
};

typedef struct t_found { uint32_t first, len, dir; } t_found;

t_vfat *vfat_open(t_image *img, uint64_t off)
{
  uint8_t s[512];
  uint32_t sec, fats, len, all, at;
  t_vfat *f;
  if (boot_read(img, off, s, 512) || (g16(s + 510) != 0xAA55) ||
      (memcmp(s + 54, "FAT", 3) && memcmp(s + 82, "FAT32", 5)))
    return NULL;
  f = calloc(1, sizeof(t_vfat));
  if (!f)
    return NULL;
  sec = g16(s + 11);
  f->img = img;
  f->off = off;
  f->cs = sec * s[13];
  f->root_len = g16(s + 17) * ENTRY;
  fats = s[16];
  len = g16(s + 22) ? g16(s + 22) : g32(s + 36);
  all = g16(s + 19) ? g16(s + 19) : g32(s + 32);
  at = g16(s + 14) + fats * len;       /* in sectors */
  if ((sec != 512) || (!f->cs) || (len > TABLE_MAX / sec) || (at > all))
    {
    free(f);
    return NULL;
    }
  f->root = f->root_len ? at * sec : g32(s + 44);
  f->data = (uint64_t) at * sec + f->root_len;
  f->nb = (f->data < (uint64_t) all * sec) ?
          ((uint64_t) all * sec - f->data) / f->cs + 2 : 2;
  f->bits = (!g16(s + 22)) ? 32 : (f->nb < 4087) ? 12 : 16;
  f->table = malloc(len * sec + 4);
  if ((!f->table) || ((uint64_t) f->nb * f->bits / 8 > len * sec) ||
      boot_read(img, off + g16(s + 14) * sec, f->table, len * sec))
    {
    vfat_close(f);
    return NULL;
    }
  return f;
}

void vfat_close(t_vfat *f)
{
  free(f->table);
  free(f);
}

/* the cluster behind that one, 0 behind the last */
static uint32_t next_of(t_vfat *f, uint32_t c)
{
  uint32_t v;
  if (f->bits == 32)
    v = g32(f->table + 4 * c) & 0x0FFFFFFF;
  else if (f->bits == 16)
    v = g16(f->table + 2 * c);
  else
    v = (g16(f->table + c + c / 2) >> ((c & 1) ? 4 : 0)) & 0xFFF;
  return ((v < 2) || (v >= f->nb)) ? 0 : v;
}

/* len bytes from the cluster first on, a zero after them; NULL when the chain
   is shorter. A directory has no len: its whole chain, its length in *got. */
static uint8_t *chain_read(t_vfat *f, uint32_t first, uint32_t len,
                           uint64_t *got, t_room *room)
{
  uint32_t c = first, nb = 0, i, n;
  uint8_t *buf;
  if ((c >= f->nb) || ((c < 2) && len))
    return NULL;
  for (; c && (nb <= f->nb); c = next_of(f, c))
    nb++;
  *got = len ? len : (uint64_t) nb * f->cs;
  if ((nb > f->nb) || (*got > (uint64_t) nb * f->cs) || (*got > FILE_MAX))
    return NULL;
  buf = room ? room(*got) : calloc(1, *got + 1);
  for (c = first, i = 0; buf && (i < nb) && ((uint64_t) i * f->cs < *got);
       c = next_of(f, c), i++)
    {
    n = (*got - (uint64_t) i * f->cs < f->cs) ? *got - i * f->cs : f->cs;
    if (boot_read(f->img, f->off + f->data + (uint64_t) (c - 2) * f->cs,
                   buf + (uint64_t) i * f->cs, n))
      {
      if (!room)
        free(buf);
      return NULL;
      }
    }
  return buf;
}

/* the name of 8 and 3 of an entry */
static void short_name(const uint8_t *e, char *to)
{
  int i, n = 0;
  for (i = 0; i < 11; i++)
    {
    if ((i == 8) && (e[8] != ' '))
      to[n++] = '.';
    if (e[i] != ' ')
      to[n++] = ((e[i] >= 'A') && (e[i] <= 'Z')) ? e[i] + 32 : e[i];
    }
  to[n] = 0;
}

/* The names of a directory given to ls, or the one looked for in found, 0. */
static int dir_look(t_vfat *f, uint32_t first, const char *name, int len,
                    t_found *found, void (*ls)(void *, const char *), void *arg)
{
  static const uint8_t at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28,
                                  30 };
  char one[NAME_MAX_] = "";
  uint64_t size = f->root_len;
  uint8_t *b, *e;
  int i, k, bad = -1;
  if (first || (!f->root_len))
    b = chain_read(f, first ? first : f->root, 0, &size, NULL);
  else if ((b = malloc(size)) && boot_read(f->img, f->off + f->root, b, size))
    size = 0;
  for (e = b; b && bad && (e + ENTRY <= b + size) && *e; e += ENTRY)
    {
    if ((e[0] != 0xE5) && (e[11] == LONG_NAME))
      {
      /* a piece of a long name, the last one first */
      k = ((e[0] & 0x1F) - 1) * 13;
      if (e[0] & 0x40)
        memset(one, 0, sizeof(one));
      for (i = 0; (i < 13) && (k >= 0) && (k + i < NAME_MAX_ - 1); i++)
        one[k + i] = (e[at[i]] == 0xFF) ? 0 : e[at[i] + 1] ? '?' : e[at[i]];
      continue;
      }
    if ((e[0] != 0xE5) && (!(e[11] & LABEL_BIT)))
      {
      if (!one[0])
        short_name(e, one);
      if (ls)
        ls(arg, one);
      else if (((int) strlen(one) == len) && (!strncasecmp(one, name, len)))
        {
        found->first = g16(e + 26) | (g16(e + 20) << 16);
        found->len = g32(e + 28);
        found->dir = e[11] & DIR_BIT;
        bad = 0;
        }
      }
    one[0] = 0;
    }
  free(b);
  return bad;
}

static int find(t_vfat *f, const char *path, t_found *found)
{
  int n;
  memset(found, 0, sizeof(*found));
  found->dir = 1;
  for (path += strspn(path, "/"); *path; path += n, path += strspn(path, "/"))
    {
    n = strcspn(path, "/");
    if ((!found->dir) || dir_look(f, found->first, path, n, found, NULL, NULL))
      return -1;
    }
  return 0;
}

uint8_t *vfat_file(t_vfat *f, const char *path, uint64_t *len, t_room *room)
{
  t_found found;
  if (find(f, path, &found) || found.dir)
    return NULL;
  *len = 0;
  if (!found.len)
    return room ? room(0) : calloc(1, 1);
  return chain_read(f, found.first, found.len, len, room);
}

void vfat_list(t_vfat *f, const char *path,
               void (*ls)(void *arg, const char *name), void *arg)
{
  t_found found;
  if ((!find(f, path, &found)) && found.dir)
    dir_look(f, found.first, NULL, 0, NULL, ls, arg);
}

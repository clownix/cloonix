/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The kernel of the guest taken in its image, as grub finds it: the default
   entry of grub.cfg, or of loader/entries, else the first of the one and the
   newest of the other. No bios, no grub. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <ctype.h>
#include <fnmatch.h>
#include <asm/bootparam.h>
#include "kvm.h"

#define PARAMS_AT 0x7000
#define PAGES_AT  0x9000
#define LINE_AT   0x20000
#define LINE_MAX_ 4096
#define PARTS_MAX 128
#define KERNEL_AT 0x1000000ULL
/* submenus one in the other */
#define LEVELS 8

typedef struct t_entry {
  char linux_[512], initrd[512], line[LINE_MAX_], from[600], version[256];
} t_entry;

/* of grub.cfg and its grubenv: the entry wanted, by its number, its title or
   its id, "a>b" in the submenu a; what $kernelopts is for loader/entries */
static struct { int known; char want[512], saved[512], opts[LINE_MAX_]; } g_env;

/* what was read of the image before its start */
static uint64_t g_read;

/* An image somebody made may name the same blocks over and over: it is left
   when it would have four times the longest file read. */
int boot_read(t_image *img, uint64_t off, void *buf, uint32_t len)
{
  g_read += len;
  if (g_read > 4 * FILE_MAX)
    KOUT("ERROR what its image names would have more than %llu MB read before "
         "its start", (unsigned long long) (4 * FILE_MAX >> 20));
  return image_read(img, off, buf, len);
}

/* one of the two */
typedef struct t_fs { t_ext4 *ext4; t_vfat *vfat; } t_fs;

static uint8_t *file_of(t_fs *fs, const char *path, uint64_t *len, t_room *room)
{
  return fs->ext4 ? ext4_file(fs->ext4, path, len, room) :
                    vfat_file(fs->vfat, path, len, room);
}

static char *skip(char *p)
{
  return p + strspn(p, " \t");
}

/* The words of a line of grub, its quotes out; those with a variable of its
   own are dropped, as an unset one is empty, but for "($root)/x". */
static void words(char *from, char *to, int len)
{
  int n = 0, quote = 0, start, var;
  char *p = skip(from);
  while (*p && (*p != '\n'))
    {
    start = n;
    var = 0;
    while (*p && (*p != '\n') && (quote || ((*p != ' ') && (*p != '\t'))))
      {
      if ((*p == '"') || (*p == '\''))
        quote = (quote == *p) ? 0 : (quote ? quote : *p);
      else
        {
        if ((*p == '$') && ((n == start) || (to[start] != '(')))
          var = 1;
        if (n < len - 2)
          to[n++] = *p;
        }
      p++;
      }
    if (var)
      n = start;
    else if ((n < len - 2) && (n > start))
      to[n++] = ' ';
    p = skip(p);
    }
  while (n && (to[n - 1] == ' '))
    n--;
  to[n] = 0;
}

/* a line of an entry: what it names goes in e, 1 when it is one of these */
static int entry_word(t_entry *e, char *p, int bls)
{
  char all[LINE_MAX_ + 512], *args;
  int at, n = strcspn(p, " \t");
  /* linux16, linuxefi */
  if ((!strncmp(p, "linux", 5)) && ((n == 5) || (n == 7) || (n == 8)))
    {
    words(p + n, all, sizeof(all));
    args = strchr(all, ' ');
    if (args)
      *args++ = 0;
    snprintf(e->linux_, sizeof(e->linux_), "%s", all);
    if (!bls)
      snprintf(e->line, sizeof(e->line), "%s", args ? args : "");
    return 1;
    }
  if ((!strncmp(p, "initrd", 6)) && ((n == 6) || (n == 8) || (n == 9)))
    {
    /* a line for each piece */
    at = bls ? strlen(e->initrd) : 0;
    if (at && (at < (int) sizeof(e->initrd) - 1))
      e->initrd[at++] = ' ';
    words(p + n, e->initrd + at, sizeof(e->initrd) - at);
    return 1;
    }
  if (bls && (n == 7) && (!strncmp(p, "options", 7)))
    {
    words(p + n, e->line, sizeof(e->line));
    n = strlen(e->line);
    if (strstr(p, "$kernelopts"))
      snprintf(e->line + n, sizeof(e->line) - n, " %s", g_env.opts);
    return 0;
    }
  if (bls && (n == 7) && (!strncmp(p, "version", 7)))
    words(p + n, e->version, sizeof(e->version));
  return 0;
}

/* the next line of a text, cut from it, its blanks passed; NULL at the end */
static char *line_of(char **txt)
{
  char *p = *txt;
  if (!p)
    return NULL;
  *txt = strchr(p, '\n');
  if (*txt)
    *(*txt)++ = 0;
  return skip(p);
}

/* what grubenv keeps, beside that grub.cfg */
static void env_read(t_fs *fs, const char *cfg)
{
  char path[64], *txt, *all, *p;
  uint64_t len;
  snprintf(path, sizeof(path), "%.*s/grubenv", (int) (strrchr(cfg, '/') - cfg),
           cfg);
  txt = all = (char *) file_of(fs, path, &len, NULL);
  while ((p = line_of(&txt)))
    {
    if (!strncmp(p, "saved_entry=", 12))
      snprintf(g_env.saved, sizeof(g_env.saved), "%s", p + 12);
    if (!strncmp(p, "kernelopts=", 11))
      snprintf(g_env.opts, sizeof(g_env.opts), "%s", p + 11);
    }
  free(all);
}

/* A line of grub.cfg out of its entries. The first default is the one, but for
   that of next_entry, good for one start: nothing is written in the image. */
static void head_word(char *p)
{
  if ((!strncmp(p, "set default=", 12)) && (!g_env.known) &&
      (!strstr(p, "next_entry")))
    {
    g_env.known = 1;
    if (strstr(p, "saved_entry"))
      strcpy(g_env.want, g_env.saved);
    else
      words(p + 12, g_env.want, sizeof(g_env.want));
    }
  if ((!strncmp(p, "set kernelopts=", 15)) && (!g_env.opts[0]))
    words(p + 15, g_env.opts, sizeof(g_env.opts));
}

/* the entry of that line, number nb of its menu, is the one part names: by a
   number, or by one of the quoted words of the line, its title and its id */
static int is_named(char *p, int nb, const char *part, int len)
{
  char *end;
  if (!len)
    return 0;
  if ((strtol(part, &end, 10) == nb) && (end == part + len))
    return 1;
  for (p = strpbrk(p, "'\""); p; p = strpbrk(p + 1, "'\""))
    if ((!strncmp(p + 1, part, len)) && (p[len + 1] == *p))
      return 1;
  return 0;
}

/* the entry wanted, or the first; 1 when it is the one wanted */
static int menu_read(t_entry *e, char *txt)
{
  int nb[LEVELS] = { 0 }, level = 0, at = 0, in = 0, hit = 0, i, len, sub;
  const char *part = g_env.want;
  t_entry one, bare;
  char *p;
  memset(&bare, 0, sizeof(bare));
  while ((p = line_of(&txt)))
    {
    sub = (!strncmp(p, "submenu", 7)) && isblank(p[7]);
    if ((sub || ((!strncmp(p, "menuentry", 9)) && isblank(p[9]))) &&
        (level < LEVELS - 1))
      {
      i = nb[level]++;
      len = strcspn(part, ">");
      hit = (level == at) && is_named(p, i, part, len);
      if (!sub)
        {
        in = 1;
        hit = hit && (!part[len]);
        memset(&one, 0, sizeof(one));
        continue;
        }
      nb[++level] = 0;
      if (hit && part[len])
        {
        at++;
        part += len + 1;
        }
      }
    else if ((*p == '}') && in)
      {
      in = 0;
      if (one.linux_[0] && (hit || (!e->linux_[0])))
        *e = one;
      if (one.linux_[0] && hit)
        return 1;
      }
    else if ((*p == '}') && level)
      {
      /* the submenu wanted ends, without it */
      if (level-- == at)
        at = LEVELS;
      }
    else if (in)
      entry_word(&one, p, 0);
    else
      {
      head_word(p);
      if (!at)
        part = g_env.want;
      entry_word(&bare, p, 0);
      }
    }
  /* a grub.cfg with no menu */
  if (!e->linux_[0])
    *e = bare;
  return 0;
}

typedef struct t_bls { t_fs *fs; const char *dir; t_entry *best; int hit; }
        t_bls;

static void bls_one(void *arg, const char *name)
{
  t_bls *b = (t_bls *) arg;
  t_entry e;
  uint64_t len;
  char *txt, *all, *p;
  int n = strlen(name) - 5, hit, newer;
  if ((n < 1) || strcmp(name + n, ".conf") || b->hit)
    return;
  hit = ((n == (int) strlen(g_env.want)) && (!strncmp(name, g_env.want, n))) ||
        (!fnmatch(g_env.want, name, 0));
  if ((strstr(name, "rescue") || strstr(name, "fallback")) && (!hit))
    return;
  memset(&e, 0, sizeof(e));
  snprintf(e.from, sizeof(e.from), "%s/%s", b->dir, name);
  txt = all = (char *) file_of(b->fs, e.from, &len, NULL);
  while ((p = line_of(&txt)))
    entry_word(&e, p, 1);
  free(all);
  newer = strverscmp(e.version, b->best->version);
  if (e.linux_[0] && (hit || (newer > 0) ||
      ((!newer) && (strverscmp(e.from, b->best->from) > 0))))
    {
    *(b->best) = e;
    b->hit = hit;
    }
}

/* loader.conf of systemd-boot, beside its entries: "default arch-*.conf" */
static void loader_read(t_fs *fs, const char *dir)
{
  char path[64], *txt, *all, *p;
  uint64_t len;
  snprintf(path, sizeof(path), "%.*s/loader.conf",
           (int) (strrchr(dir, '/') - dir), dir);
  txt = all = (char *) file_of(fs, path, &len, NULL);
  while ((p = line_of(&txt)))
    if ((!g_env.known) && (!strncmp(p, "default", 7)) && isblank(p[7]))
      words(p + 7, g_env.want, sizeof(g_env.want));
  free(all);
}

/* the entry of a filesystem, 0 when it has one */
static int entry_find(t_fs *fs, t_entry *e)
{
  static const char *cfg[] = { "/boot/grub/grub.cfg", "/grub/grub.cfg",
                               "/boot/grub2/grub.cfg", "/grub2/grub.cfg" };
  static const char *dir[] = { "/boot/loader/entries", "/loader/entries" };
  t_bls b = { fs, NULL, e, 0 };
  uint32_t i;
  uint64_t len;
  char *txt;
  memset(e, 0, sizeof(*e));
  memset(&g_env, 0, sizeof(g_env));
  for (i = 0; (i < 4) && (!e->linux_[0]); i++)
    {
    txt = (char *) file_of(fs, cfg[i], &len, NULL);
    if (!txt)
      continue;
    env_read(fs, cfg[i]);
    b.hit = menu_read(e, txt);
    free(txt);
    snprintf(e->from, sizeof(e->from), "%s", cfg[i]);
    }
  for (i = 0; (i < 2) && (!e->linux_[0]); i++)
    {
    b.dir = dir[i];
    loader_read(fs, dir[i]);
    if (fs->ext4)
      ext4_list(fs->ext4, dir[i], bls_one, &b);
    else
      vfat_list(fs->vfat, dir[i], bls_one, &b);
    }
  if (e->linux_[0] && (!b.hit) && g_env.want[0] && strcmp(g_env.want, "0"))
    KERR("WARNING %s: its default entry \"%s\" is not found, the %s is "
         "started", e->from, g_env.want, b.dir ? "newest" : "first");
  return e->linux_[0] ? 0 : -1;
}

/* where the partitions of a disk begin: gpt, dos, or a disk with none */
static int parts(t_image *img, uint64_t *at)
{
  uint8_t s[512], h[512], e[128];
  uint64_t table;
  uint32_t nb, len, i;
  int k = 0;
  at[k++] = 0;
  if (image_read(img, 0, s, 512) || image_read(img, 512, h, 512))
    return k;
  if (!memcmp(h, "EFI PART", 8))
    {
    memcpy(&table, h + 72, 8);
    memcpy(&nb, h + 80, 4);
    memcpy(&len, h + 84, 4);
    for (i = 0; (i < nb) && (i < PARTS_MAX) && (k < PARTS_MAX); i++)
      {
      if (image_read(img, table * 512 + (uint64_t) i * len, e, 128))
        break;
      if (*(uint64_t *) e || *(uint64_t *) (e + 8))
        at[k++] = *(uint64_t *) (e + 32) * 512;
      }
    }
  else if ((s[510] == 0x55) && (s[511] == 0xAA))
    for (i = 0; i < 4; i++)
      {
      uint32_t lba;
      memcpy(&lba, s + 446 + 16 * i + 8, 4);
      if (s[446 + 16 * i + 4] && lba)
        at[k++] = (uint64_t) lba * 512;
      }
  return k;
}

/* a file named by an entry; a grub of its own partition for /boot names it
   from there, and "/boot/x" on a disk where /boot is a link to itself */
static uint8_t *named(t_fs *fs, char *path, uint64_t *len, t_room *room)
{
  uint8_t *f;
  char *p = path;
  /* (hd0,gpt2)/boot/x */
  if (*p == '(')
    p += strcspn(p, ")") + 1;
  *len = ~0ULL;
  f = file_of(fs, p, len, room);
  if ((*len == ~0ULL) && (!strncmp(p, "/boot/", 6)))
    f = file_of(fs, p + 5, len, room);
  return f;
}

/* the memory for the pieces of an initrd: where, and what is left there */
static uint64_t g_at, g_left;

static uint8_t *place(uint64_t len)
{
  return (len <= g_left) ? ram(g_at, len) : NULL;
}

/* An initrd may be in pieces, the microcode first: each on 4 bytes. Their
   length, then themselves in their place, as high as can be between floor and
   top; its address. */
static uint64_t pieces(t_fs *fs, t_entry *e, uint64_t floor, uint64_t top,
                       uint64_t *len)
{
  char names[sizeof(e->initrd)], *p, *sav;
  uint64_t n, at, all = 0, where = 0;
  int pass;
  for (pass = 0; pass < 2; pass++)
    {
    snprintf(names, sizeof(names), "%s", e->initrd);
    *len = 0;
    for (p = strtok_r(names, " ", &sav); p; p = strtok_r(NULL, " ", &sav))
      {
      at = (*len + 3) & ~3ULL;
      g_at = where + at;
      g_left = (pass && (at < all)) ? all - at : 0;
      if (((!named(fs, p, &n, place)) && pass) || (n == ~0ULL))
        KOUT("ERROR %s of its image names an initrd %s that is not there",
             e->from, p);
      if ((at > top) || (n > top - at) || (((top - at - n) & ~4095ULL) < floor))
        KOUT("ERROR its initrd of %llu MB does not hold in its memory, ram= "
             "larger", (unsigned long long) ((at + n) >> 20));
      *len = at + n;
      }
    all = *len;
    where = (top - all) & ~4095ULL;
    }
  return all ? where : 0;
}

static void e820(struct boot_params *bp, uint64_t at, uint64_t len, int type)
{
  int n = bp->e820_entries++;
  bp->e820_table[n].addr = at;
  bp->e820_table[n].size = len;
  bp->e820_table[n].type = type;
}

/* the first 4 GB where they are, by pages of 2 MB */
static void pages(void)
{
  uint64_t *t = ram(PAGES_AT, 6 * 4096);
  int i;
  memset(t, 0, 6 * 4096);
  t[0] = (PAGES_AT + 0x1000) | 3;
  for (i = 0; i < 4; i++)
    t[512 + i] = (PAGES_AT + 0x2000 + i * 0x1000) | 3;
  for (i = 0; i < 2048; i++)
    t[1024 + i] = ((uint64_t) i << 21) | 0x83;
}

static void loaded(uint8_t *kernel, uint64_t klen, t_fs *fs, t_entry *e)
{
  struct boot_params *bp = ram(PARAMS_AT, sizeof(*bp));
  struct setup_header *h = &bp->hdr;
  uint64_t setup, at = KERNEL_AT, top, ilen;
  memset(bp, 0, sizeof(*bp));
  if ((klen < 0x1000) || memcmp(kernel + 0x202, "HdrS", 4))
    KOUT("ERROR its kernel is not a linux of x86");
  memcpy(h, kernel + 0x1F1, (0x202 + kernel[0x201]) - 0x1F1);
  if ((h->version < 0x20C) || (!(h->xloadflags & XLF_KERNEL_64)))
    KOUT("ERROR its kernel, protocol %x, does not start in 64 bits",
         h->version);
  setup = ((h->setup_sects ? h->setup_sects : 4) + 1) * 512ULL;
  if (h->pref_address)
    at = h->pref_address;
  if ((setup >= klen) || (!ram(at, h->init_size)) || (!ram(at, klen - setup)))
    KOUT("ERROR its kernel needs %u MB of memory from %llu MB",
         h->init_size >> 20, (unsigned long long) (at >> 20));
  memcpy(ram(at, klen - setup), kernel + setup, klen - setup);
  top = h->initrd_addr_max ? h->initrd_addr_max + 1ULL : 0x38000000;
  h->ramdisk_image = pieces(fs, e, at + h->init_size,
                            (top > g_low) ? g_low : top, &ilen);
  h->type_of_loader = 0xFF;
  h->loadflags = (h->loadflags | LOADED_HIGH) & ~QUIET_FLAG;
  h->code32_start = at;
  h->ramdisk_size = ilen;
  h->cmd_line_ptr = LINE_AT;
  snprintf(ram(LINE_AT, LINE_MAX_), LINE_MAX_, "%s", e->line);
  bp->acpi_rsdp_addr = acpi_tables();
  e820(bp, 0, 0x9FC00, 1);
  e820(bp, 0x9FC00, 0x100000 - 0x9FC00, 2);
  e820(bp, 0x100000, g_low - 0x100000, 1);
  if (g_high)
    e820(bp, HIGH_BASE, g_high, 1);
  pages();
  stats_step(step_kernel);
  cpus_go(at + 0x200, PARAMS_AT, PAGES_AT);
}

void boot_linux(t_image *img)
{
  uint64_t at[PARTS_MAX + 4], klen;
  uint8_t *kernel = NULL;
  int i, nb = parts(img, at), seen = 0;
  t_entry *e = calloc(1, sizeof(t_entry));
  t_fs fs;
  if (!e)
    KOUT("ERROR no memory");
  g_read = 0;
  /* those of ext4, then those of vfat */
  for (i = 0; (i < 2 * nb) && (!kernel); i++)
    {
    fs.ext4 = (i < nb) ? ext4_open(img, at[i]) : NULL;
    fs.vfat = (i < nb) ? NULL : vfat_open(img, at[i - nb]);
    if ((!fs.ext4) && (!fs.vfat))
      continue;
    seen++;
    if (!entry_find(&fs, e))
      {
      kernel = named(&fs, e->linux_, &klen, NULL);
      if (!kernel)
        KOUT("ERROR %s of its image names a kernel %s that is not there",
             e->from, e->linux_);
      loaded(kernel, klen, &fs, e);
      }
    if (fs.ext4)
      ext4_close(fs.ext4);
    else
      vfat_close(fs.vfat);
    }
  if (!kernel)
    KOUT("ERROR no linux to start in its image: %d ext4 or vfat seen in %d "
         "places, no /boot/grub/grub.cfg nor /boot/loader/entries with one",
         seen, nb);
  free(kernel);
  free(e);
}

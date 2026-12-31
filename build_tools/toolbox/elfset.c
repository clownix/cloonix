/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* elfset <loader> <rpath> <file or directory>...
   Sets the loader and the library path of x86-64 programs and libraries, a
   directory standing for the files right in it. Their code does not move: a
   page added at the end holds the new strings, loaded by the program header
   of a note. Run again, it makes that page again. What is not an elf, and an
   elf that loads no library, is left as it is. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <elf.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

#define MAGIC "ELFSET1"
#define PAGE 4096
#define UP(x) (((x) + PAGE - 1) & ~((uint64_t) PAGE - 1))

/* the head of the page added, before its strings */
typedef struct t_page
{
  char magic[8];
  uint64_t strsz;
} t_page;

static const char *g_loader, *g_rpath;
static int g_set, g_left, g_failed;

static void failed(const char *path, const char *why)
{
  fprintf(stderr, "elfset ERROR %s: %s\n", path, why);
  g_failed += 1;
}

/* a table of the file: aligned, all of it there */
static int in(uint64_t off, uint64_t len, uint64_t size)
{
  return !(off & 7) && (off <= size) && (len <= size - off);
}

/* the bytes of the file behind an address, NULL when not all are there */
static uint8_t *at(uint8_t *f, uint64_t size, Elf64_Phdr *ph, int nb,
                   uint64_t addr, uint64_t len)
{
  uint64_t in_load;
  int i;
  for (i = 0; i < nb; i++)
    {
    in_load = addr - ph[i].p_vaddr;
    if ((ph[i].p_type == PT_LOAD) && (addr >= ph[i].p_vaddr) &&
        (in_load < ph[i].p_filesz) && (len <= ph[i].p_filesz - in_load) &&
        (ph[i].p_offset <= size) && (ph[i].p_filesz <= size - ph[i].p_offset))
      return f + ph[i].p_offset + in_load;
    }
  return NULL;
}

/* the header of a note becomes the load of the page, after the other loads;
   the note of the properties first, PT_GNU_PROPERTY says the same */
static Elf64_Phdr *load_header(Elf64_Phdr *ph, int nb, int last)
{
  int i, k, v = -1;
  for (i = 0; i < nb; i++)
    if (ph[i].p_type == PT_NOTE)
      {
      v = i;
      for (k = 0; k < nb; k++)
        if ((ph[k].p_type == PT_GNU_PROPERTY) &&
            (ph[k].p_offset == ph[i].p_offset))
          break;
      if (k < nb)
        break;
      }
  if (v < 0)
    return NULL;
  if (v > last)
    {
    last += 1;
    memmove(ph + last + 1, ph + last, (v - last) * sizeof(*ph));
    }
  else
    memmove(ph + v, ph + v + 1, (last - v) * sizeof(*ph));
  return ph + last;
}

static void section_move(uint8_t *f, uint64_t size, uint64_t old,
                         uint64_t addr, uint64_t off, uint64_t len)
{
  Elf64_Ehdr *eh = (Elf64_Ehdr *) f;
  Elf64_Shdr *sh;
  int i;
  if ((!eh->e_shoff) || !in(eh->e_shoff, eh->e_shnum * sizeof(*sh), size))
    return;
  sh = (Elf64_Shdr *) (f + eh->e_shoff);
  for (i = 0; i < eh->e_shnum; i++)
    if (sh[i].sh_size && sh[i].sh_addr && (sh[i].sh_addr == old))
      {
      sh[i].sh_addr = addr;
      sh[i].sh_offset = off;
      sh[i].sh_size = len;
      }
}

/* the file up to off, then the page */
static const char *put(const char *path, uint8_t *f, uint64_t size,
                       uint64_t off, uint8_t *page, uint64_t len)
{
  const char *err = NULL;
  int fd = open(path, O_RDWR | O_CLOEXEC);
  if (size > off)
    size = off;
  if ((fd < 0) || (pwrite(fd, f, size, 0) != (ssize_t) size) ||
      ftruncate(fd, off) || (pwrite(fd, page, len, off) != (ssize_t) len))
    err = strerror(errno);
  if (fd >= 0)
    close(fd);
  return err;
}

/* f: the file, mapped private; left: nothing to set in it */
static const char *elf_set(const char *name, uint8_t *f, uint64_t size,
                           int *left)
{
  Elf64_Ehdr *eh = (Elf64_Ehdr *) f;
  Elf64_Phdr *ph, *load = NULL, *dynh = NULL, *interp = NULL;
  Elf64_Dyn *dyn, *d, *w, *str = NULL, *strsz = NULL, *path = NULL, *new;
  uint64_t off, vaddr, end = 0, len, old_str, old_sz, lib, need;
  int i, nb = eh->e_phnum, last = -1, used = 0, needed = 0, room;
  const char *err;
  uint8_t *page, *s;
  t_page *own;

  if ((eh->e_ident[EI_CLASS] != ELFCLASS64) || (eh->e_machine != EM_X86_64) ||
      ((eh->e_type != ET_EXEC) && (eh->e_type != ET_DYN)))
    {
    *left = 1;
    return NULL;
    }
  if ((eh->e_phentsize != sizeof(*ph)) ||
      !in(eh->e_phoff, nb * sizeof(*ph), size))
    return "program headers out of the file";
  ph = (Elf64_Phdr *) (f + eh->e_phoff);
  for (i = 0; i < nb; i++)
    {
    if (ph[i].p_type == PT_LOAD)
      {
      last = i;
      if (ph[i].p_vaddr + ph[i].p_memsz > end)
        end = ph[i].p_vaddr + ph[i].p_memsz;
      }
    else if (ph[i].p_type == PT_DYNAMIC)
      dynh = &(ph[i]);
    else if (ph[i].p_type == PT_INTERP)
      interp = &(ph[i]);
    }
  if ((!dynh) || (last < 0))
    {
    *left = 1;
    return NULL;
    }
  if (!in(dynh->p_offset, dynh->p_filesz, size))
    return "dynamic section out of the file";
  dyn = (Elf64_Dyn *) (f + dynh->p_offset);
  room = dynh->p_filesz / sizeof(*dyn);
  for (d = w = dyn; (d < dyn + room) && (d->d_tag != DT_NULL); d++)
    {
    if ((d->d_tag == DT_RPATH) || (d->d_tag == DT_RUNPATH))
      {
      if (path)
        continue;
      path = w;
      d->d_tag = DT_RPATH;
      }
    else if (d->d_tag == DT_STRTAB)
      str = w;
    else if (d->d_tag == DT_STRSZ)
      strsz = w;
    else if (d->d_tag == DT_NEEDED)
      needed += 1;
    *w++ = *d;
    }
  used = w - dyn;
  while (w < d)
    *w++ = (Elf64_Dyn) { .d_tag = DT_NULL };
  /* the loader itself, a static pie */
  if ((!needed) && (!interp))
    {
    *left = 1;
    return NULL;
    }
  if ((!str) || (!strsz))
    return "no strings of the dynamic section";
  old_str = str->d_un.d_ptr;
  old_sz = strsz->d_un.d_val;
  s = at(f, size, ph, nb, old_str, old_sz);
  if (!s)
    return "strings of the dynamic section out of the file";

  if (in(ph[last].p_offset, ph[last].p_filesz, size) &&
      (ph[last].p_filesz > sizeof(*own)))
    {
    own = (t_page *) (f + ph[last].p_offset);
    if (!memcmp(own->magic, MAGIC, sizeof(own->magic)) &&
        (own->strsz <= old_sz))
      load = &(ph[last]);
    }
  if (load)
    {
    off = load->p_offset;
    vaddr = load->p_vaddr;
    old_sz = own->strsz;
    }
  else
    {
    load = load_header(ph, nb, last);
    if (!load)
      return "no note whose program header can load the new strings";
    for (i = 0, dynh = interp = NULL; i < nb; i++)
      if (ph[i].p_type == PT_DYNAMIC)
        dynh = &(ph[i]);
      else if (ph[i].p_type == PT_INTERP)
        interp = &(ph[i]);
    off = UP(size);
    vaddr = UP(end);
    }

  /* the page: its head, the strings, the path, the loader, the dynamic
     section when it has no room left or was already there */
  need = used + (path ? 0 : 1) + 1;
  lib = sizeof(*own) + old_sz;
  len = lib + strlen(g_rpath) + 1 + strlen(g_loader) + 1;
  len = (len + 15) & ~15ULL;
  page = calloc(1, len + need * sizeof(*dyn));
  if (!page)
    return "out of memory";
  own = (t_page *) page;
  memcpy(own->magic, MAGIC, sizeof(own->magic));
  own->strsz = old_sz;
  memcpy(page + sizeof(*own), s, old_sz);
  strcpy((char *) page + lib, g_rpath);
  strcpy((char *) page + lib + strlen(g_rpath) + 1, g_loader);

  if (!path)
    {
    path = dyn + used;
    if (need > (uint64_t) room)
      path = NULL;
    }
  str->d_un.d_ptr = vaddr + sizeof(*own);
  strsz->d_un.d_val = old_sz + strlen(g_rpath) + 1;
  if (path)
    *path = (Elf64_Dyn) { .d_tag = DT_RPATH, .d_un.d_val = old_sz };
  section_move(f, size, old_str, vaddr + sizeof(*own), off + sizeof(*own),
               strsz->d_un.d_val);
  load->p_flags = PF_R;
  if ((!path) || (dynh->p_offset >= off))
    {
    new = (Elf64_Dyn *) (page + len);
    memcpy(new, dyn, used * sizeof(*dyn));
    if (!path)
      new[used] = (Elf64_Dyn) { .d_tag = DT_RPATH, .d_un.d_val = old_sz };
    section_move(f, size, dynh->p_vaddr, vaddr + len, off + len,
                 need * sizeof(*dyn));
    dynh->p_offset = off + len;
    dynh->p_vaddr = dynh->p_paddr = vaddr + len;
    dynh->p_filesz = dynh->p_memsz = need * sizeof(*dyn);
    len += need * sizeof(*dyn);
    /* the loader writes in it */
    load->p_flags = PF_R | PF_W;
    }
  if (interp)
    {
    lib += strlen(g_rpath) + 1;
    section_move(f, size, interp->p_vaddr, vaddr + lib, off + lib,
                 strlen(g_loader) + 1);
    interp->p_offset = off + lib;
    interp->p_vaddr = interp->p_paddr = vaddr + lib;
    interp->p_filesz = interp->p_memsz = strlen(g_loader) + 1;
    }
  load->p_type = PT_LOAD;
  load->p_offset = off;
  load->p_vaddr = load->p_paddr = vaddr;
  load->p_filesz = load->p_memsz = len;
  load->p_align = PAGE;

  err = put(name, f, size, off, page, len);
  free(page);
  return err;
}

static void one_file(const char *path)
{
  struct stat st;
  const char *err = NULL;
  uint8_t *f;
  int left = 0, fd = open(path, O_RDONLY | O_CLOEXEC);
  if ((fd < 0) || fstat(fd, &st))
    failed(path, strerror(errno));
  else if (st.st_size > (off_t) sizeof(Elf64_Ehdr))
    {
    f = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    if (f == MAP_FAILED)
      failed(path, strerror(errno));
    else
      {
      if (!memcmp(f, ELFMAG, SELFMAG))
        {
        err = elf_set(path, f, st.st_size, &left);
        if (err)
          failed(path, err);
        else if (left)
          g_left += 1;
        else
          g_set += 1;
        }
      munmap(f, st.st_size);
      }
    }
  if (fd >= 0)
    close(fd);
}

int main(int argc, char **argv)
{
  struct stat st;
  struct dirent *e;
  char path[4096];
  DIR *d;
  int i;
  if (argc < 4)
    {
    fprintf(stderr, "usage: elfset <loader> <rpath> <file or directory>...\n");
    return 1;
    }
  g_loader = argv[1];
  g_rpath = argv[2];
  for (i = 3; i < argc; i++)
    {
    if (lstat(argv[i], &st))
      failed(argv[i], strerror(errno));
    else if (!S_ISDIR(st.st_mode))
      one_file(argv[i]);
    else if (!(d = opendir(argv[i])))
      failed(argv[i], strerror(errno));
    else
      {
      while ((e = readdir(d)))
        {
        snprintf(path, sizeof(path), "%s/%s", argv[i], e->d_name);
        if (!lstat(path, &st) && S_ISREG(st.st_mode))
          one_file(path);
        }
      closedir(d);
      }
    }
  printf("elfset: %d set, %d left as they are, %d failed\n", g_set, g_left,
         g_failed);
  return g_failed ? 1 : 0;
}

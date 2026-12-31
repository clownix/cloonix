/* the disk of a kvm, a file somebody gave: its qcow2, what lies under it
   (itself here), a compressed cluster, its partitions, the ext4, the menu of
   grub, the kernel put in the memory; then a write, and a save read again */
/* build: -Wno-unused-function -ICLOONSRC/kvm/src */
#define _GNU_SOURCE
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include "kvm.h"

#define KEPT_MAX 200000
#define RAM_LEN (32UL << 20)

/* what is allocated goes at the end of each input: a KOUT frees nothing */
static void *g_kept[KEPT_MAX];
static int g_nb, g_disk = -1, g_save = -1, g_fd[64], g_fds;
static jmp_buf g_out;

static void *kept(void *p)
{
  if (p && (g_nb < KEPT_MAX))
    g_kept[g_nb++] = p;
  return p;
}
static void *f_malloc(size_t n)
{
  return (n > (256UL << 20)) ? NULL : kept(malloc(n));
}
static void *f_calloc(size_t n, size_t s)
{
  return (s && (n > (256UL << 20) / s)) ? NULL : kept(calloc(n, s));
}
static void f_free(void *p)
{
  int i;
  for (i = g_nb - 1; p && (i >= 0); i--)
    if (g_kept[i] == p)
      {
      g_kept[i] = g_kept[--g_nb];
      free(p);
      return;
      }
}
static void *f_realloc(void *p, size_t n)
{
  void *q = f_malloc(n);
  int i;
  for (i = g_nb - 1; q && p && (i >= 0); i--)
    if (g_kept[i] == p)
      {
      g_kept[i] = NULL;
      f_free(q);
      q = realloc(p, n);
      g_kept[i] = q;
      break;
      }
  return q;
}
/* a machine never closes its images */
static int fd_noted(int fd)
{
  if ((fd >= 0) && (g_fds < 64))
    g_fd[g_fds++] = fd;
  return fd;
}
static int f_open(const char *path, int flags, ...)
{
  if (flags & O_CREAT)
    {
    g_save = memfd_create("save", MFD_CLOEXEC);
    return fd_noted(g_save);
    }
  if ((flags & O_TMPFILE) == O_TMPFILE)
    {
    errno = EOPNOTSUPP;
    return -1;
    }
  return fd_noted(dup(strstr(path, "save") ? g_save : g_disk));
}
static int f_close(int fd)
{
  int i;
  for (i = 0; i < g_fds; i++)
    if (g_fd[i] == fd)
      return 0;
  return close(fd);
}

uint8_t *g_ram;
uint64_t g_ram_len = RAM_LEN, g_low = RAM_LEN, g_high;
char *g_name = "fuzz";

void kvm_say(const char *file, const char *fct, int line, const char *fmt, ...)
{
  char txt[2000];
  va_list a;
  (void) file; (void) fct; (void) line;
  va_start(a, fmt);
  vsnprintf(txt, sizeof(txt), fmt, a);
  va_end(a);
}
void kvm_exit(int status)
{
  longjmp(g_out, status + 1);
}
void stats_step(int step) { (void) step; }
int fd_kept(const char *key) { (void) key; return -1; }
void fd_keep(const char *key, int fd) { (void) key; (void) fd; }
void *ram(uint64_t at, uint64_t len)
{
  return ((at > RAM_LEN) || (len > RAM_LEN - at)) ? NULL : g_ram + at;
}
uint64_t acpi_tables(void)
{
  return ACPI_AT;
}
void cpus_go(uint64_t entry, uint64_t params, uint64_t cr3)
{
  (void) entry; (void) params; (void) cr3;
}

#define malloc f_malloc
#define calloc f_calloc
#define realloc f_realloc
#define free f_free
#define open f_open
#define close f_close
#define unlink(p) 0
#include "image.c"
#include "inflate.c"
#include "ext4.c"
#include "vfat.c"
#include "boot.c"
#undef malloc
#undef calloc
#undef realloc
#undef free
#undef open
#undef close

const char *__asan_default_options(void)
{
  return "detect_leaks=0:allocator_may_return_null=1";
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static uint8_t buf[100000];
  char why[600];
  t_image *volatile img = NULL;
  uint64_t end;
  int i, keep;
  if (!g_ram)
    g_ram = calloc(1, RAM_LEN);
  if (size < 512)
    return 0;
  keep = data[size - 1] & 1;
  g_disk = memfd_create("disk", MFD_CLOEXEC);
  if ((g_disk < 0) || (write(g_disk, data, size) != (ssize_t) size))
    abort();
  if (!setjmp(g_out))
    {
    img = image_open("/x/disk", fd_noted(dup(g_disk)), 1, keep, why,
                     sizeof(why));
    if (img)
      {
      end = image_size(img);
      image_read(img, 0, buf, sizeof(buf));
      image_read(img, end / 2 + 511, buf, 5000);
      image_read(img, end - 700, buf, 3000);
      boot_linux(img);
      }
    }
  if (img && (img->size < (64UL << 20)) && (!setjmp(g_out)))
    {
    memset(buf, 0x5A, sizeof(buf));
    if (!image_write(img, end / 3, buf, 9000))
      image_read(img, end / 3, buf, 9000);
    /* given back by its guest: a part, whole clusters, what lies under */
    image_zero(img, end / 3 + 512, 70000, 1);
    image_zero(img, 0, end / 2, 0);
    image_write(img, 4096, buf, 9000);
    if (!image_save(img, "/x/save", why, sizeof(why)))
      image_open("/x/save", -1, 0, 0, why, sizeof(why));
    }
  for (i = g_nb - 1; i >= 0; i--)
    free(g_kept[i]);
  g_nb = 0;
  close(g_disk);
  while (g_fds)
    close(g_fd[--g_fds]);
  return 0;
}

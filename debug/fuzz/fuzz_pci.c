/* the bus of a kvm and the ports of its pc as a guest that lies drives them:
   its configuration space, the windows of its devices moved anywhere, the
   tables of its interrupts, its serial line, its power. An input is a list
   of accesses, of 1 to 8 bytes. */
/* build: -Wno-unused-function -ICLOONSRC/kvm/src */
#define _GNU_SOURCE
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "kvm.h"

#define RAM_LEN (1 << 20)

char *g_name = "fuzz";
int g_kvm, g_vm, g_cpus = 1, g_uid, g_gid;
uint8_t *g_ram;
uint64_t g_ram_len = RAM_LEN, g_low = RAM_LEN, g_high;
pthread_mutex_t g_dev = PTHREAD_MUTEX_INITIALIZER;
static jmp_buf g_out;

void kvm_say(const char *file, const char *fct, int line, const char *fmt, ...)
{
  char txt[2000];
  va_list a;
  (void) file; (void) fct; (void) line;
  va_start(a, fmt);
  vsnprintf(txt, sizeof(txt), fmt, a);
  va_end(a);
}
void kvm_exit(int status) { (void) status; abort(); }
void machine_reset(void) { longjmp(g_out, 1); }
void machine_off(void) { longjmp(g_out, 2); }
void *ram(uint64_t at, uint64_t len)
{
  return ((at > RAM_LEN) || (len > RAM_LEN - at)) ? NULL : g_ram + at;
}
void loop_add(int fd, void (*fn)(void *arg), void *arg)
{
  (void) fd; (void) fn; (void) arg;
}
void loop_del(int fd) { (void) fd; }
uint64_t now_us(void) { return 0; }
void stats_step(int step) { (void) step; }
void stats_line(const char *who, int nb) { (void) who; (void) nb; }
void stats_put(const char *what, uint64_t v) { (void) what; (void) v; }
static int f_ioctl(int fd, unsigned long what, ...)
{
  (void) fd; (void) what;
  return 0;
}
static ssize_t f_write(int fd, const void *p, size_t len)
{
  return (fd == 1) ? (ssize_t) len : write(fd, p, len);
}

#define ioctl f_ioctl
#define write f_write
#define g_nb pci_nb
#include "pci.c"
#undef g_nb
#include "virtio.c"
#include "legacy.c"

static void its_cfg(t_vdev *dev, uint32_t at, int size, uint8_t *data)
{
  if (at + size > (uint32_t) dev->cfg_len)
    abort();
  memcpy(dev->cfg + at, data, size);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static t_vdev dev[3];
  static uint8_t cfg[3][256];
  const uint8_t *p = data, *end = data + size;
  uint8_t word[8];
  int i, len, out;
  uint32_t at;
  if (!g_ram)
    {
    g_ram = malloc(RAM_LEN);
    pci_init();
    g_com_timer = -1;
    for (i = 0; i < 3; i++)
      {
      dev[i].name = "dev";
      dev[i].type = i + 1;
      dev[i].nq = i ? QUEUES_MAX : 1;
      dev[i].qsize = 128;
      dev[i].cfg_len = i ? 136 : 7;
      dev[i].cfg_out = its_cfg;
      virtio_add(&dev[i], 0xFF00, NEXT_SLOT);
      memcpy(cfg[i], dev[i].pci.cfg, 256);
      }
    }
  g_addr = 0;
  g_com.tx_nb = g_com.in = g_com.out = 0;
  for (i = 0; i < 3; i++)
    {
    common_out(&dev[i], 20, 0);
    memcpy(dev[i].pci.cfg, cfg[i], 256);
    }
  if (setjmp(g_out))
    return 0;
  while (end - p >= 5)
    {
    /* the access, its place by its kind, then its bytes */
    out = p[0] & 1;
    len = 1 + ((p[0] >> 1) & 7);
    at = p[1] | (p[2] << 8);
    memset(word, 0, sizeof(word));
    i = p[0] >> 4;
    p += 3;
    if (out)
      {
      memcpy(word, p, (end - p < len) ? end - p : len);
      p += (end - p < len) ? end - p : len;
      }
    if (i < 3)
      {
      /* the word of the address, then its data */
      uint32_t a = 0x80000000 | (((at >> 8) & 31) << 11) | (at & 0xFC);
      pio(0xCF8, 1, 4, (uint8_t *) &a);
      pio(0xCFC + (at & 3), out, 1 << (len % 3), word);
      }
    else if (i < 6)
      pio((i == 3) ? COM1 + (at & 7) : (i == 4) ? PM_EVT + (at & 7) : at, out,
          1 << (len % 3), word);
    else
      mmio(r32(dev[i % 3].pci.cfg + BAR1) + at, out, len, word);
    }
  return 0;
}

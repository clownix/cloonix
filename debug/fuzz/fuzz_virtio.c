/* the devices of a kvm as a guest that lies drives them: its rings, its
   commands to the display, its requests to the disk, what it says to the
   ports of its agent, its keyboard; and the page of vnc on the other side.
   An input is a list of moves: a chain for a queue, a word of a ring spoilt,
   bytes of the page or of the host, a reset. */
/* build: -Wno-unused-function -ICLOONSRC/kvm/src CLOONSRC/kvm/src/image.c CLOONSRC/kvm/src/inflate.c */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include "kvm.h"

#define RAM_LEN (1 << 20)
#define RING 0x2000
#define DATA 0x40000
#define DATA_LEN (RAM_LEN - DATA)
#define DISK (1 << 20)

char *g_name = "fuzz";
int g_kvm, g_vm, g_cpus = 1, g_uid, g_gid;
uint8_t *g_ram;
uint64_t g_ram_len = RAM_LEN, g_low = RAM_LEN, g_high;
pthread_mutex_t g_dev = PTHREAD_MUTEX_INITIALIZER;

void kvm_say(const char *file, const char *fct, int line, const char *fmt, ...)
{
  char txt[2000];
  va_list a;
  (void) file; (void) fct; (void) line;
  va_start(a, fmt);
  vsnprintf(txt, sizeof(txt), fmt, a);
  va_end(a);
}
/* no guest ends its machine by a device */
void kvm_exit(int status)
{
  (void) status;
  abort();
}
void *ram(uint64_t at, uint64_t len)
{
  return ((at > RAM_LEN) || (len > RAM_LEN - at)) ? NULL : g_ram + at;
}
uint64_t now_us(void) { return 0; }
void stats_step(int step) { (void) step; }
void stats_line(const char *who, int nb) { (void) who; (void) nb; }
void stats_put(const char *what, uint64_t v) { (void) what; (void) v; }
t_vdev *pci_dev(int i) { (void) i; return NULL; }
int  fd_kept(const char *key) { (void) key; return open("/dev/null", O_RDWR); }
void fd_keep(const char *key, int fd) { (void) key; (void) fd; }
void thread_go(const char *name, void *(*fn)(void *), void *arg)
{
  (void) name; (void) fn;
  free(arg);
}
/* in the order of their add: the disk, the display, the keyboard, the mouse,
   the ports, the randomness */
#define NB_DEV 6
static t_vdev *g_devs[NB_DEV];
void pci_add(t_vdev *dev, uint32_t c, int unit)
{
  static int nb;
  (void) c; (void) unit;
  g_devs[nb++] = dev;
}
void pci_vector(t_pci *pci, int v) { (void) pci; (void) v; }
void loop_add(int fd, void (*fn)(void *arg), void *arg)
{
  (void) fd; (void) fn; (void) arg;
}
void loop_del(int fd) { (void) fd; }
void loop_in(int fd, int on) { (void) fd; (void) on; }
void loop_out(int fd, int on) { (void) fd; (void) on; }

#include "virtio.c"
#include "v_blk.c"
#include "v_screen.c"
#include "v_input.c"
#define g_nb ports_nb
#include "v_ports.c"

static int g_disk, g_page = -1, g_host = -1;
static uint32_t g_bump;

#ifdef OTHER_CPU
/* another cpu of the guest: the rings and the data change at any time, while
   they are looked at */
static void *other_cpu(void *arg)
{
  uint32_t r = 1, i;
  (void) arg;
  for (;;)
    {
    r = r * 1664525 + 1013904223;
    i = r >> 12;
    if (i & 3)
      i = (i & 0x1FF0) | (((i >> 14) % 20) * RING) | ((i >> 8) & 0xE);
    __atomic_store_n((uint16_t *) (g_ram + (i % RAM_LEN & ~1)),
                     (r & 0x300) ? (r >> 4) & 0xFF : r >> 4, __ATOMIC_RELAXED);
    }
  return NULL;
}
#endif

/* its driver starts it, each queue in its place */
static void driver(int k)
{
  t_vdev *dev = g_devs[k];
  int i, base = 0;
  while (k--)
    base += g_devs[k]->nq;
  common_out(dev, 20, 0);
  for (i = 0; i < 2; i++)
    {
    common_out(dev, 8, i);
    common_out(dev, 12, dev->offers >> (32 * i));
    }
  for (i = 0; i < dev->nq; i++)
    {
    memset(g_ram + (base + i) * RING, 0, RING);
    common_out(dev, 22, i);
    common_out(dev, 32, (base + i) * RING);
    common_out(dev, 40, (base + i) * RING + 0x1000);
    common_out(dev, 48, (base + i) * RING + 0x1400);
    common_out(dev, 28, 1);
    }
  common_out(dev, 20, 15);
}

/* the queue i of a device is rung, as its thread takes it */
static void ring_bell(int k, int i)
{
  t_vdev *dev = g_devs[k];
  t_vq *q = &dev->q[i];
  t_seg s[SEGS_MAX];
  uint64_t one = 1;
  int head, nb;
  if ((k != 0) && (write(q->kick, &one, 8) != 8))
    abort();
  if (k == 0)
    {
    while ((head = vq_take(q, s, &nb)) >= 0)
      vq_give(q, head, request((t_blk *) dev, q, s, nb));
    vq_irq(dev, q);
    }
  else if (k == 1)
    queue(i);
  else if (k == 4)
    rung((void *) (intptr_t) i);
  else if (k == 5)
    rng_rung(NULL);
  else if (i)
    lights(dev->own);
  else
    room(dev->own);
}

/* a chain: nb out, nb in, a length each, the bytes of those out */
static const uint8_t *chain(int k, const uint8_t *p, const uint8_t *end)
{
  t_vdev *dev;
  t_vq *q;
  struct vring_desc *d;
  int i, nb, out, slot;
  uint32_t len, n;
  if (end - p < 2)
    return end;
  if ((k == 4) && (p[1] & 0x80))
    k = 5;
  dev = g_devs[k];
  i = p[0] % dev->nq;
  q = &dev->q[i];
  out = p[1] & 7;
  nb = out + ((p[1] >> 3) & 7);
  p += 2;
  if ((!q->on) || (!nb))
    return p;
  slot = q->a->idx % ((q->num + 15) / 16);
  for (n = 0; (n < (uint32_t) nb) && (end - p >= 2); n++, p += 2)
    {
    len = p[0] | ((p[1] & 0x1F) << 8);
    d = &q->d[slot * 16 + n];
    if (g_bump + len > DATA_LEN)
      g_bump = 0;
    d->addr = DATA + g_bump;
    d->len = len;
    d->flags = ((n >= (uint32_t) out) ? VRING_DESC_F_WRITE : 0) |
               ((n + 1 < (uint32_t) nb) ? VRING_DESC_F_NEXT : 0);
    d->next = slot * 16 + n + 1;
    if (n < (uint32_t) out)
      {
      uint32_t has = ((uint32_t) (end - p - 2) < len) ? end - p - 2 : len;
      memcpy(g_ram + DATA + g_bump, p + 2, has);
      p += has;
      }
    g_bump += len;
    }
  q->a->ring[q->a->idx % q->num] = slot * 16;
  q->a->idx++;
  ring_bell(k, i);
  return p;
}

static void both(int *mine, int *his)
{
  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sv))
    abort();
  *mine = sv[0];
  *his = sv[1];
}

static void drain(int fd)
{
  static uint8_t buf[1 << 16];
  while ((fd >= 0) && (read(fd, buf, sizeof(buf)) > 0))
    ;
}

static void page(const uint8_t *p, uint32_t len)
{
  t_view *v = &g_view[0];
  if (v->fd < 0)
    {
    close(g_page);
    both(&g_page, &v->fd);
    v->rs = 16;
    v->gs = 8;
    v->in = malloc(IN_MAX);
    out(v, "RFB 003.008\n", 12);
    }
  if (send(g_page, p, len, MSG_NOSIGNAL) > 0)
    view_in(v);
}

static void screen(void)
{
  t_view *v = &g_view[0];
  if ((v->fd >= 0) && (v->step == 3))
    update(v);
  if (v->fd >= 0)
    view_out(v);
  drain(g_page);
}

static void init(void)
{
  char why[200];
  int i;
  /* no byte more than its memory: past it, asan sees it */
  g_ram = malloc(RAM_LEN);
  g_disk = memfd_create("disk", 0);
  if ((!g_ram) || (g_disk < 0) || ftruncate(g_disk, DISK))
    abort();
  blk_add(image_open("disk", g_disk, 1, 0, why, sizeof(why)), 0, "root");
  screen_add("screen");
  port_add("agent", "agent");
  port_add("ga", "ga");
  ports_init();
  rng_add();
  for (i = 1; i <= ports_nb; i++)
    g_port[i].fd = -1;
#ifdef OTHER_CPU
  pthread_t t;
  if (pthread_create(&t, NULL, other_cpu, NULL))
    abort();
#endif
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  const uint8_t *p = data, *end = data + size;
  uint8_t word[8] = { 0 };
  uint32_t len;
  int i, k;
  if (!g_ram)
    init();
  g_bump = 0;
  memset(g_ram, 0, RAM_LEN);
  for (k = 0; k < NB_DEV; k++)
    driver(k);
  both(&g_host, &g_port[1].fd);
  while (end - p >= 4)
    {
    switch (*p++ % 12)
      {
      case 0: case 1: case 2: case 3: case 4:
        p = chain(p[-1] % 12, p, end);
        break;
      case 5: case 6:
        len = (p[0] | (p[1] << 8)) % 2048;
        p += 2;
        len = ((size_t) (end - p) < len) ? (uint32_t) (end - p) : len;
        if (p[-3] % 12 == 5)
          page(p, len);
        else if ((g_port[1].fd >= 0) && (send(g_host, p, len, MSG_NOSIGNAL) > 0))
          port_event(&g_port[1]);
        p += len;
        break;
      case 7:
        /* a word of the rings, or of the data, is another */
        if (end - p < 5)
          {
          p = end;
          break;
          }
        i = ((p[0] | (p[1] << 8)) * 4) % (RING * 20);
        memcpy(g_ram + i, p + 2, 2);
        p += 4;
        break;
      case 8:
        k = p[0] % NB_DEV;
        ring_bell(k, p[1] % g_devs[k]->nq);
        p += 2;
        break;
      case 9:
        driver(p[0] % NB_DEV);
        p++;
        break;
      case 10:
        memcpy(word, p + 1, 2);
        virtio_io(g_devs[p[0] % NB_DEV], ((p[0] / NB_DEV) % 3) * 0x1000 + p[1],
                  p[2] & 1, 1 + ((p[2] >> 1) & 7), word);
        p += 3;
        break;
      case 11:
        drain(g_host);
        if (g_port[1].fd >= 0)
          port_event(&g_port[1]);
        screen();
        break;
      }
    }
  screen();
  for (k = 0; k < NB_DEV; k++)
    common_out(g_devs[k], 20, 0);
  if (g_view[0].fd >= 0)
    view_end(&g_view[0]);
  if (g_port[1].fd >= 0)
    close(g_port[1].fd);
  g_port[1].fd = -1;
  g_port[1].full = 0;
  close(g_host);
  return 0;
}

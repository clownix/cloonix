/* cloonix-kvm whole, on a host with no kvm: /dev/kvm, vhost and the tap are
   played here, and a guest of a few lines drives the machine by the exits of
   its cpu. Linked with the sources of cloonix-kvm, --wrap=open,ioctl,mmap;
   run by check_kvm.py.

   The guest says on its serial line what it finds, waits there for the word
   of the test, then resets, triple faults, or powers off. At "try" a program
   that would have got hold of cloonix-kvm tries what a thief would.

   With -DREAL_TAP, for a net of cloonix, its taps are true ones. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <ucontext.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <linux/if_tun.h>
#include <linux/vhost.h>
#include <linux/virtio_blk.h>
#include <linux/virtio_ring.h>
#include "kvm.h"

#define RUN_LEN 12288
#define FDS 1024
#define BELLS 256
#define Q_AT(n) (0x2000000 + (n) * 0x10000)
#define DATA_AT 0x3000000

extern int __real_open(const char *path, int flags, ...);
extern int __real_ioctl(int fd, unsigned long what, ...);
extern void *__real_mmap(void *at, size_t len, int prot, int flags, int fd,
                         off_t off);
enum { K_KVM = 1, K_VM, K_CPU, K_VHOST, K_TAP };
static uint8_t g_kind[FDS], g_cpu_of[FDS];
static struct { uint16_t port; int fd; } g_bell[BELLS];
static struct kvm_run *g_run;            /* of the cpu 0 */
static ucontext_t g_host, g_guest;

int __wrap_open(const char *path, int flags, ...)
{
  int fd, mode = 0;
  va_list a;
  va_start(a, flags);
  if (flags & (O_CREAT | O_TMPFILE))
    mode = va_arg(a, int);
  va_end(a);
  int is = !strcmp(path, "/dev/kvm") ? K_KVM :
           !strcmp(path, "/dev/vhost-net") ? K_VHOST :
           !strcmp(path, "/dev/net/tun") ? K_TAP : 0;
#ifdef REAL_TAP
  if (is == K_TAP)
    is = 0;
#endif
  if (((flags & O_TMPFILE) == O_TMPFILE) && getenv("KVM_FAKE_NO_TMPFILE"))
    {
    errno = EOPNOTSUPP;
    return -1;
    }
  if (!is)
    return __real_open(path, flags, mode);
  fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  g_kind[fd] = is;
  return fd;
}

/* The accesses of the guest: an exit of its cpu each. */
static uint32_t access_do(int mm, uint64_t at, int out, int size, uint32_t v)
{
  uint8_t *data = (uint8_t *) g_run + 4096;
  if (mm)
    {
    g_run->exit_reason = KVM_EXIT_MMIO;
    g_run->mmio.phys_addr = at;
    g_run->mmio.is_write = out;
    g_run->mmio.len = size;
    data = g_run->mmio.data;
    }
  else
    {
    g_run->exit_reason = KVM_EXIT_IO;
    g_run->io.port = at;
    g_run->io.direction = out ? KVM_EXIT_IO_OUT : KVM_EXIT_IO_IN;
    g_run->io.size = size;
    g_run->io.count = 1;
    g_run->io.data_offset = 4096;
    }
  memcpy(data, &v, size);
  swapcontext(&g_guest, &g_host);
  if (!out)
    {
    v = 0;
    memcpy(&v, data, size);
    }
  return v;
}

static void outb(int port, int v) { access_do(0, port, 1, 1, v); }
static int inb(int port) { return access_do(0, port, 0, 1, 0); }
static void put(uint64_t at, int size, uint32_t v) { access_do(1, at, 1, size, v); }
static uint32_t get(uint64_t at, int size) { return access_do(1, at, 0, size, 0); }

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
  char txt[400], *p;
  va_list a;
  va_start(a, fmt);
  vsnprintf(txt, sizeof(txt), fmt, a);
  va_end(a);
  for (p = txt; *p; p++)
    outb(0x3F8, *p);
  outb(0x3F8, '\n');
}

/* a line of the terminal */
static void hears(char *to, int len)
{
  int n = 0, c = 0;
  while ((c != '\n') && (n < len - 1))
    {
    if (!(inb(0x3FD) & 1))
      {
      usleep(2000);
      continue;
      }
    c = inb(0x3F8);
    to[n++] = c;
    }
  to[n - (c == '\n')] = 0;
}

/* a word of a port that kvm turns into an eventfd */
static void bell(uint16_t port)
{
  uint64_t one = 1;
  int i;
  for (i = 0; i < BELLS; i++)
    if (g_bell[i].fd && (g_bell[i].port == port) &&
        (write(g_bell[i].fd, &one, 8) != 8))
      say("a bell that does not ring");
}

static uint32_t conf(int unit, int at, int out, uint32_t v)
{
  access_do(0, 0xCF8, 1, 4, 0x80000000 | (unit << 8) | at);
  return access_do(0, 0xCFC, out, 4, v);
}

typedef struct t_drv {
  uint64_t bar;
  uint16_t port;
  struct vring vr[4];
  uint16_t seen[4];
} t_drv;

/* the virtio device of that unit started, its nq first queues given; -1 when
   there is none */
static int driver(t_drv *d, int unit, int nq, int place)
{
  int i, num;
  uint32_t id = conf(unit, 0, 0, 0);
  uint64_t at;
  if ((id & 0xFFFF) != 0x1AF4)
    return -1;
  conf(unit, 4, 1, 7);
  d->bar = conf(unit, 0x14, 0, 0) & ~15U;
  d->port = conf(unit, 0x10, 0, 0) & 0xFFC0;
  put(d->bar + 20, 1, 0);
  put(d->bar + 20, 1, 3);
  for (i = 0; i < 2; i++)
    {
    put(d->bar, 4, i);
    id = get(d->bar + 4, 4);
    put(d->bar + 8, 4, i);
    put(d->bar + 12, 4, id);
    }
  put(d->bar + 20, 1, 11);
  for (i = 0; i < nq; i++)
    {
    at = Q_AT(place + i);
    put(d->bar + 22, 2, i);
    num = get(d->bar + 24, 2);
    vring_init(&d->vr[i], num, ram(at, 0x10000), 4096);
    memset(ram(at, 0x10000), 0, 0x10000);
    d->seen[i] = 0;
    put(d->bar + 32, 4, at);
    put(d->bar + 40, 4, at + ((uint8_t *) d->vr[i].avail -
                              (uint8_t *) d->vr[i].desc));
    put(d->bar + 48, 4, at + ((uint8_t *) d->vr[i].used -
                              (uint8_t *) d->vr[i].desc));
    put(d->bar + 28, 2, 1);
    }
  put(d->bar + 20, 1, 15);
  return 0;
}

/* nb buffers of one chain, their addresses and lengths, the bits of in: those
   the device writes; not waited for when wait is 0 */
static int chain(t_drv *d, int q, uint64_t *at, uint32_t *len, int in, int nb,
                 int wait)
{
  struct vring *v = &d->vr[q];
  int i, n = v->avail->idx % (v->num / 4) * 4;
  for (i = 0; i < nb; i++)
    {
    v->desc[n + i].addr = at[i];
    v->desc[n + i].len = len[i];
    v->desc[n + i].flags = ((in >> i) & 1 ? VRING_DESC_F_WRITE : 0) |
                           (i < nb - 1 ? VRING_DESC_F_NEXT : 0);
    v->desc[n + i].next = n + i + 1;
    }
  v->avail->ring[v->avail->idx % v->num] = n;
  __atomic_store_n(&v->avail->idx, v->avail->idx + 1, __ATOMIC_SEQ_CST);
  bell(d->port + 4 * q);
  for (i = 0; wait && (i < 1000); i++)
    {
    if (__atomic_load_n(&v->used->idx, __ATOMIC_SEQ_CST) != d->seen[q])
      return v->used->ring[d->seen[q]++ % v->num].len;
    usleep(1000);
    }
  return wait ? -1 : 0;
}

static int disk(t_drv *d, int out, uint64_t sector, uint8_t c)
{
  struct virtio_blk_outhdr *h = ram(DATA_AT, 16);
  uint8_t *data = ram(DATA_AT + 0x1000, 4096), *status = ram(DATA_AT + 512, 1);
  uint64_t at[] = { DATA_AT, DATA_AT + 0x1000, DATA_AT + 512 };
  uint32_t len[] = { 16, 4096, 1 };
  h->type = out;
  h->sector = sector;
  *status = 77;
  if (out)
    memset(data, c, 4096);
  if (chain(d, 0, at, len, out ? 4 : 6, 3, 1) < 0)
    return -1;
  return *status ? -(int) *status : data[100];
}

/* a request of another type: what is given back or made zeros, the name of the
   disk, one that is none; its status, the first byte it gave */
static void blk_other(t_drv *d, const char *txt)
{
  struct virtio_blk_outhdr *h = ram(DATA_AT, 16);
  struct virtio_blk_discard_write_zeroes *z = ram(DATA_AT + 0x1000, 4096);
  uint8_t *status = ram(DATA_AT + 512, 1);
  uint64_t at[] = { DATA_AT, DATA_AT + 0x1000, DATA_AT + 512 };
  uint32_t len[] = { 16, 4096, 1 };
  unsigned type, sector, nb;
  if (sscanf(txt, "%u %u %u", &type, &sector, &nb) != 3)
    say("blk what");
  h->type = type;
  h->sector = sector;
  memset(z, 0, 4096);
  z->sector = sector;
  z->num_sectors = nb;
  *status = 77;
  chain(d, 0, at, len, ((type == 11) || (type == 13)) ? 4 : 6, 3, 1);
  if (type == 8)
    say("status %d, %.20s", *status, (char *) z);
  else
    say("status %d, %d", *status, *(uint8_t *) z);
}

/* the serial line, as its driver finds out what it is */
static void uart(void)
{
  int scratch, loop, back, divisor;
  outb(0x3FF, 0x5A);
  scratch = inb(0x3FF);
  outb(0x3FC, 0x1A);
  loop = inb(0x3FE) & 0xF0;
  outb(0x3F8, 'k');
  back = inb(0x3F8);
  outb(0x3FC, 8);
  outb(0x3FB, 0x83);
  outb(0x3F8, 1);
  outb(0x3F9, 0);
  divisor = inb(0x3F8) | (inb(0x3F9) << 8);
  outb(0x3FB, 3);
  say("uart %x %x %c, divisor %d", scratch, loop, back, divisor);
}

/* an end of a cpu that is not one of its accesses */
static void ends(int why)
{
  g_run->exit_reason = why;
  swapcontext(&g_guest, &g_host);
}

/* bytes of the host; an order of an eth, its offloads put off; both answered */
static void others(void)
{
  t_drv rng, eth;
  uint8_t *order = ram(DATA_AT + 0x2000, 32);
  uint64_t at[] = { DATA_AT + 0x2000, DATA_AT + 0x2008, DATA_AT + 0x2010 };
  uint32_t len[] = { 2, 8, 1 }, room = 64;
  uint64_t given = DATA_AT + 0x3000;
  int nb = -1, ack = -1;
  /* a disk is there when it has three */
  if (((conf(24, 0, 0, 0) >> 16) == 0x1044) && (!driver(&rng, 24, 1, 5)))
    nb = chain(&rng, 0, &given, &room, 1, 1, 1);
  if (!driver(&eth, 128, 3, 6))
    {
    memset(order, 0, 32);
    order[0] = 5;
    order[16] = 77;
    chain(&eth, 2, at, len, 4, 3, 1);
    ack = order[16];
    }
  say("randomness: %d bytes, the order of an eth: %d", nb, ack);
}

/* its display, its keyboard, its tablet, their drivers started; the two that
   type have 16 places for an event each */
static t_drv g_gpu, g_typed[2];

static void screen(void)
{
  uint64_t at;
  uint32_t len = 8;
  int i, k;
  if (driver(&g_gpu, 32, 2, 10) || driver(&g_typed[0], 40, 2, 12) ||
      driver(&g_typed[1], 48, 2, 14))
    say("no display");
  for (i = 0; i < 2; i++)
    for (k = 0; k < 16; k++)
      {
      at = DATA_AT + 0x8000 + 0x1000 * i + 8 * k;
      chain(&g_typed[i], 0, &at, &len, 1, 1, 0);
      }
  say("a display, a keyboard and a tablet");
}

/* a command of the display in hex, on its queue q: what is answered */
static void gpu(int q, const char *hex)
{
  uint8_t *cmd = ram(DATA_AT + 0x5000, 4096);
  uint64_t at[] = { DATA_AT + 0x5000, DATA_AT + 0x6000 };
  uint32_t len[] = { strlen(hex) / 2, 1024 }, i, n;
  for (i = 0; i < len[0]; i++)
    {
    sscanf(hex + 2 * i, "%2x", &n);
    cmd[i] = n;
    }
  n = chain(&g_gpu, q, at, len, 2, q ? 1 : 2, 1);
  say("gpu %x, fence %d, %d bytes", q ? 0 : *(uint32_t *) ram(at[1], 4),
      q ? 0 : *(uint32_t *) ram(at[1] + 8, 4), n);
}

/* pixels in the memory: rows of n, stride bytes from one to the next, each
   more than the one before it by step */
static void paint(const char *txt)
{
  unsigned at, n, rows, stride, color, step, y, x;
  if (sscanf(txt, "%x %u %u %u %x %u", &at, &n, &rows, &stride, &color,
             &step) != 6)
    say("paint what");
  for (y = 0; y < rows; y++)
    for (x = 0; x < n; x++, color += step)
      ((uint32_t *) ram(at + y * stride, 4 * n))[x] = color;
  say("painted");
}

/* what was typed, up to nb reports, and its place given back */
static void typed(int i, int nb)
{
  t_drv *d = &g_typed[i];
  struct vring *v = &d->vr[0];
  uint32_t len = 8, k;
  uint64_t at;
  uint16_t *e;
  char txt[300] = "";
  int n = 0, wait;
  for (wait = 0; nb && (wait < 2000); wait++)
    {
    while (nb && (d->seen[0] != __atomic_load_n(&v->used->idx, __ATOMIC_SEQ_CST)))
      {
      k = v->used->ring[d->seen[0]++ % v->num].id;
      at = v->desc[k].addr;
      e = ram(at, 8);
      if (e[0] == 0)
        nb--;
      n += snprintf(txt + n, sizeof(txt) - n, e[0] ? " %d:%d:%d" : ";", e[0],
                    e[1], *(int *) (e + 2));
      chain(d, 0, &at, &len, 1, 1, 0);
      }
    usleep(1000);
    }
  say("typed%s", txt);
}

static const char *its(int bad)
{
  return bad ? strerror(errno) : "DONE";
}

/* how the libc of alpine opens, its large file flag, waits and makes its first
   thread */
static int musl_calls(void)
{
  struct epoll_event e;
  int fd = syscall(SYS_open, "/etc/passwd", O_RDONLY | O_CLOEXEC | 0100000, 0);
  int ep = epoll_create1(EPOLL_CLOEXEC);
  int bad = (fd < 0) || (ep < 0) ||
            (syscall(SYS_epoll_pwait, ep, &e, 1, 0, NULL, 0) != 0) ||
            (syscall(SYS_membarrier, 0, 0, 0) < 0);
  close(fd);
  close(ep);
  return bad;
}

/* what is asked of the kernel by who would be in the place of the machine */
static void thief(char *home)
{
  struct sockaddr_un a = { AF_UNIX, "" };
  char path[300];
  int fd, pid;
  snprintf(path, sizeof(path), "%s/key", home);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  say("reads a key: %s", its(fd < 0));
  fd = open(path, O_WRONLY | O_CLOEXEC);
  say("writes in a key: %s", its(fd < 0));
  fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  say("empties a key: %s", its(fd < 0));
  say("removes a key: %s", its(unlink(path)));
  say("puts another in its place: %s", its(rename(path, home)));
  say("makes it open to all: %s", its(chmod(path, 0777)));
  fd = open(home, O_RDONLY | O_DIRECTORY);
  say("lists a directory: %s", its(fd < 0));
  fd = open("/usr/bin", O_RDONLY | O_CLOEXEC);
  say("looks in the system: %s", its(fd < 0));
  close(fd);
  say("the calls of the libc of alpine: %s", its(musl_calls()));
  fd = socket(AF_UNIX, SOCK_STREAM, 0);
  say("a socket: %s", its(fd < 0));
  snprintf(a.sun_path, sizeof(a.sun_path), "%s/bus", home);
  say("calls the bus of the user: %s", its(connect(0, (void *) &a, sizeof(a))));
  say("signals another process: %s", its(kill(getppid(), 0)));
  say("holds another process: %s", its(ptrace(PTRACE_ATTACH, getppid(), 0, 0)));
  /* the libc holds the signals back in its own: the end of it all */
  pid = syscall(SYS_fork);
  say("a process of its own: %s", its(pid < 0));
  say("root again: %s", its(syscall(SYS_setuid, 0)));
}

/* The guest: its disk, its agent, then the word of the test. */
static void guest(void)
{
  t_drv blk, ports;
  char txt[300], *home = getenv("KVM_FAKE_HOME");
  uint64_t at = DATA_AT + 0x4000;
  uint32_t len = 4096;
  int i, n;
  outb(0x3FC, 8);
  if (driver(&blk, 8, 1, 0))
    say("no disk");
  say("disk: %02x at its first bytes, %d after a write of 7",
      disk(&blk, 0, 0, 0) & 0xFF,
      disk(&blk, 1, 2048, 7) < 0 ? -1 : disk(&blk, 0, 2048, 0));
  others();
  /* the ports, after the disk: a console, then the control, the port 1 */
  if (driver(&ports, 16, 4, 1))
    say("no ports");
  for (i = 0; i < 200; i++)
    {
    hears(txt, sizeof(txt));
    if (!strcmp(txt, "try") && home)
      thief(home);
    else if (!strcmp(txt, "screen"))
      screen();
    else if (!strncmp(txt, "gpu ", 4))
      gpu(txt[4] - '0', txt + 6);
    else if (!strncmp(txt, "paint ", 6))
      paint(txt + 6);
    else if (!strncmp(txt, "typed ", 6))
      typed(txt[6] - '0', atoi(txt + 8));
    else if (!strncmp(txt, "blk ", 4))
      blk_other(&blk, txt + 4);
    else if (!strcmp(txt, "uart"))
      uart();
    else if (!strcmp(txt, "reset"))
      access_do(0, 0xCF9, 1, 1, 6);
    else if (!strcmp(txt, "keyboard reset"))
      outb(0x64, 0xFE);
    else if (!strcmp(txt, "system reset"))
      {
      g_run->system_event.type = KVM_SYSTEM_EVENT_RESET;
      ends(KVM_EXIT_SYSTEM_EVENT);
      }
    else if (!strcmp(txt, "triple"))
      ends(KVM_EXIT_SHUTDOWN);
    else if (!strcmp(txt, "broken"))
      {
      g_run->internal.suberror = KVM_INTERNAL_ERROR_EMULATION;
      g_run->internal.ndata = 1;
      g_run->internal.data[0] = 0x29;
      ends(KVM_EXIT_INTERNAL_ERROR);
      }
    else if (!strcmp(txt, "off"))
      access_do(0, 0x604, 1, 2, 0x2000 | (5 << 10));
    else if (!strcmp(txt, "crash"))
      {
      /* the orders of the ports, at work already, laid again */
      put(ports.bar + 22, 2, 3);
      put(ports.bar + 32, 4, 0xFFFFF000);
      put(ports.bar + 28, 2, 1);
      n = chain(&ports, 3, &at, &len, 0, 1, 1);
      say("a queue laid out of the memory: %d", n);
      }
    else
      say("heard %s", txt);
    }
}

static void *fake_run(int cpu)
{
  static uint8_t stack[256 * 1024];
  if (cpu)
    for (;;)
      sleep(1000);
  if (!g_guest.uc_stack.ss_sp)
    {
    getcontext(&g_guest);
    g_guest.uc_stack.ss_sp = stack;
    g_guest.uc_stack.ss_size = sizeof(stack);
    makecontext(&g_guest, guest, 0);
    }
  swapcontext(&g_host, &g_guest);
  return NULL;
}

int __wrap_ioctl(int fd, unsigned long what, ...)
{
  static int cpus;
  va_list a;
  void *arg;
  int is = ((fd >= 0) && (fd < FDS)) ? g_kind[fd] : 0, i, made;
  va_start(a, what);
  arg = va_arg(a, void *);
  va_end(a);
  switch (what)
    {
    case KVM_GET_API_VERSION: return 12;
    case KVM_CREATE_VM:
    case KVM_CREATE_VCPU:
      made = eventfd(0, EFD_CLOEXEC);
      g_kind[made] = (what == KVM_CREATE_VM) ? K_VM : K_CPU;
      if (what == KVM_CREATE_VCPU)
        g_cpu_of[made] = cpus++;
      return made;
    case KVM_GET_VCPU_MMAP_SIZE: return RUN_LEN;
    case KVM_CHECK_EXTENSION: return 1;
    case KVM_GET_SUPPORTED_CPUID:
      ((struct kvm_cpuid2 *) arg)->nent = 1;
      return 0;
    case KVM_SET_MSRS: return ((struct kvm_msrs *) arg)->nmsrs;
    case KVM_IOEVENTFD:
      {
      struct kvm_ioeventfd *e = arg;
      int off = e->flags & KVM_IOEVENTFD_FLAG_DEASSIGN;
      for (i = 0; i < BELLS; i++)
        if (off ? (g_bell[i].fd == e->fd) : (!g_bell[i].fd))
          break;
      if (i < BELLS)
        {
        g_bell[i].fd = off ? 0 : e->fd;
        g_bell[i].port = e->addr;
        }
      return 0;
      }
    case VHOST_GET_FEATURES:
      *(uint64_t *) arg = 0;
      return 0;
    case KVM_RUN:
      fake_run(g_cpu_of[fd]);
      return 0;
    }
#ifdef REAL_TAP
  if ((what & ~0xFFUL) == (TUNSETIFF & ~0xFFUL))
    return __real_ioctl(fd, what, arg);
#endif
  /* a call of the family of kvm, vhost, the tap: nothing to do here, but the
     kernel sees it, as it would see the true one */
  if (is || ((what >> 8 & 0xFF) == KVMIO) || ((what >> 8 & 0xFF) == 0xAF) ||
      ((what & ~0xFFUL) == (TUNSETIFF & ~0xFFUL)))
    {
    __real_ioctl(fd, what & ~(uint64_t) IOCSIZE_MASK, 0);
    return 0;
    }
  return __real_ioctl(fd, what, arg);
}

void *__wrap_mmap(void *at, size_t len, int prot, int flags, int fd, off_t off)
{
  void *p;
  if ((fd < 0) || (fd >= FDS) || (g_kind[fd] != K_CPU))
    return __real_mmap(at, len, prot, flags, fd, off);
  p = __real_mmap(NULL, len, prot, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (g_cpu_of[fd] == 0)
    g_run = p;
  return p;
}

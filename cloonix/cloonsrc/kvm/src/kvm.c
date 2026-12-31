/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-kvm: a machine for a linux guest, by the kvm of the kernel.

   cloonix-kvm <vm> mem=<MB> cpus=<nb> [run=<uid>:<gid>] [pid=<file>]
               [net=<namespace>] [log=<file>] [order=<socket>] [noreboot]
               disk=<image>      its disk, that ends with it: no flush
               kept=<image>      or a disk of its own, flushed as it asks
               read=<image>      one more, read only
               screen=<socket>   a display, a keyboard, a mouse, by vnc
               more=<image>      one more
               eth=<tap>,<mac>[,plain]
               port=<name>,<socket>

   cloonix-kvm copy <image> <new qcow2>     whole, flat, no zeros

   The first disk starts it. A reset is this program again, on the same
   process, with the same taps and sockets. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <sched.h>
#include <signal.h>
#include <syslog.h>
#include <time.h>
#include <sys/epoll.h>
#include <sys/fsuid.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include "kerr_gate.h"
#include "kvm.h"

#define FDS_VAR "CLOONIX_KVM_FDS"
#define FDS_MAX 192
#define LOOP_FDS 4096
#define HUGE_LEN (2ULL << 20)
#define THREADS_MAX 1024

int g_kvm, g_vm, g_cpus = 1, g_uid, g_gid;
char *g_name = "kvm";
pthread_mutex_t g_dev = PTHREAD_MUTEX_INITIALIZER;
uint8_t *g_ram;
uint64_t g_ram_len, g_low, g_high;

typedef struct t_go {
  void *(*fn)(void *);
  void *arg;
  char name[16];
  int i;
  struct t_go *next;
} t_go;

static int g_noreboot, g_ep, g_log = -1;
static t_go *g_early;                    /* the threads not to run yet */
static int g_open;                       /* what is to be open is */
static char **g_argv;
static struct { char key[80]; int fd; } g_fds[FDS_MAX];
static int g_fds_nb;
static pid_t g_tids[THREADS_MAX];        /* the threads that run */
static struct { void (*fn)(void *); void *arg; uint32_t ev; } g_loop[LOOP_FDS];
static t_kerr_gate g_gates[KERR_GATE_FMT_MAX];

#ifndef LOG_SOCK
#define LOG_SOCK "/dev/log"              /* a test gives another */
#endif

/* as syslog() does, that would open its socket when it needs it */
void log_line(const char *txt)
{
  static const struct sockaddr_un to = { AF_UNIX, LOG_SOCK };
  char line[1200], when[32];
  time_t t = time(NULL);
  struct tm tm;
  int n;
  dprintf(2, "%s\n", txt);
  strftime(when, sizeof(when), "%b %e %T", localtime_r(&t, &tm));
  n = snprintf(line, sizeof(line), "<%d>%s cloonix-kvm: %s",
               LOG_USER | LOG_ERR, when, txt);
  sendto(g_log, line, n, MSG_NOSIGNAL, (const struct sockaddr *) &to,
         sizeof(to));
}

void kvm_say(const char *file, const char *fct, int line, const char *fmt, ...)
{
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  const char *net = getenv("CLOONIX_NET"), *base = strrchr(file, '/');
  char txt[1024], note[64], *p;
  t_kerr_gate *g;
  va_list ap;
  int pass, n;
  pthread_mutex_lock(&lock);
  g = kerr_gate_of_fmt(g_gates, fmt);
  pass = kerr_gate(g, note, sizeof(note));
  if (pass)
    {
    n = snprintf(txt, sizeof(txt), "KERR: %s %s:%s line:%d ", net ? net : "-",
                 base ? base + 1 : file, fct, line);
    /* the level first, then whose it is: "ERROR <vm>: ..." */
    n += snprintf(txt + n, sizeof(txt) - n, "%.*s%s: ",
                  (int) strcspn(fmt, " ") + 1, fmt, g_name);
    va_start(ap, fmt);
    n += vsnprintf(txt + n, sizeof(txt) - n, fmt + strcspn(fmt, " ") + 1, ap);
    va_end(ap);
    if (n < (int) sizeof(txt))
      snprintf(txt + n, sizeof(txt) - n, "%s", note);
    /* a name of a file of its guest, one line whatever is in it */
    for (p = txt; *p; p++)
      if ((*p > 0) && (*p < ' '))
        *p = '?';
    log_line(txt);
    }
  pthread_mutex_unlock(&lock);
}

void kvm_exit(int status)
{
  stats_end();
  dprintf(2, "kvm exit %d\n", status);
  _exit(status);
}

/* a fault of this program: said, as nobody waits for its status */
static void fault(int sig)
{
  static const char txt[] = "KERR: - cloonix-kvm ended by a signal\n";
  if (write(2, txt, sizeof(txt) - 1) > 0)
    kvm_exit(128 + sig);
  _exit(128 + sig);
}

int fd_kept(const char *key)
{
  char *v = getenv(FDS_VAR), *p, k[88];
  int fd;
  if (!v)
    return -1;
  snprintf(k, sizeof(k), ";%s=", key);
  p = strstr(v, k);
  fd = p ? atoi(p + strlen(k)) : -1;
  return (fcntl(fd, F_GETFD) < 0) ? -1 : fd;
}

void fd_keep(const char *key, int fd)
{
  if (g_fds_nb == FDS_MAX)
    KOUT("ERROR more than %d fds to keep", FDS_MAX);
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  snprintf(g_fds[g_fds_nb].key, sizeof(g_fds[0].key), "%s", key);
  g_fds[g_fds_nb++].fd = fd;
}

static void *thread_in(void *arg)
{
  t_go go = *(t_go *) arg;
  free(arg);
  prctl(PR_SET_NAME, go.name);
  g_tids[go.i] = syscall(SYS_gettid);
  go.fn(go.arg);
  g_tids[go.i] = 0;
  return NULL;
}

static void thread_run(t_go *go)
{
  pthread_attr_t a;
  pthread_t t;
  int err, i = 0;
  while ((i < THREADS_MAX) && g_tids[i])
    i++;
  if (i == THREADS_MAX)
    KOUT("ERROR thread %s: more than %d", go->name, THREADS_MAX);
  g_tids[i] = -1;
  go->i = i;
  pthread_attr_init(&a);
  pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&a, 256 * 1024);
  err = pthread_create(&t, &a, thread_in, go);
  if (err)
    KOUT("ERROR a thread: %s", strerror(err));
  pthread_attr_destroy(&a);
}

void thread_go(const char *name, void *(*fn)(void *), void *arg)
{
  t_go *go = malloc(sizeof(t_go));
  if (!go)
    KOUT("ERROR thread %s: no memory", name);
  go->fn = fn;
  go->arg = arg;
  snprintf(go->name, sizeof(go->name), "%s", name);
  go->next = g_early;
  if (g_open)
    thread_run(go);
  else
    g_early = go;
}

/* All is open: what is left to the program is cut, then its threads run. */
static void threads_open(void)
{
  t_go *go;
  if (!getenv(FDS_VAR))
    jail();
  stats_step(step_open);
  g_open = 1;
  while ((go = g_early))
    {
    g_early = go->next;
    thread_run(go);
    }
}

/* An end, whatever the thread, g_dev held by it: the save in progress first,
   then nothing more is written in the disk. */
static void last_words(const char *what)
{
  order_save_wait();
  net_stop_all();
  order_event(what);
}

void machine_off(void)
{
  last_words("off");
  kvm_exit(0);
}

static void thread_out(int sig)
{
  (void) sig;
  syscall(SYS_exit, 0);
}

/* The other threads, ended before the exec. Left to it, one that is slow to
   end may kill the new program: linux 6.4 to 6.9 miscounts them when vhost or
   kvm has a thread of its own in this process. */
static void threads_end(void)
{
  int i, n, me = syscall(SYS_gettid);
  signal(SIGUSR1, thread_out);
  for (i = 0; i < THREADS_MAX; i++)
    for (n = 0; (g_tids[i] > 0) && (g_tids[i] != me) && (n < 10000) &&
                (!syscall(SYS_tgkill, getpid(), g_tids[i], SIGUSR1)); n++)
      usleep(1000);
}

void machine_reset(void)
{
  char v[FDS_MAX * 32];
  int i, n = 0;
  if (g_noreboot)
    machine_off();
  last_words("reset");
  order_keep();
  ports_keep();
  v[0] = 0;
  for (i = 0; i < g_fds_nb; i++)
    {
    fcntl(g_fds[i].fd, F_SETFD, 0);
    n += snprintf(v + n, sizeof(v) - n, ";%s=%d", g_fds[i].key, g_fds[i].fd);
    }
  setenv(FDS_VAR, v, 1);
  threads_end();
  execv("/proc/self/exe", g_argv);
  KOUT("ERROR reset: %s", strerror(errno));
}

void *ram(uint64_t gpa, uint64_t len)
{
  if ((gpa < g_low) && (len <= g_low - gpa))
    return g_ram + gpa;
  if ((gpa >= HIGH_BASE) && (gpa - HIGH_BASE < g_high) &&
      (len <= g_high - (gpa - HIGH_BASE)))
    return g_ram + g_low + (gpa - HIGH_BASE);
  return NULL;
}

static void slot(int nb, uint64_t gpa, uint8_t *at, uint64_t len)
{
  struct kvm_userspace_memory_region r;
  memset(&r, 0, sizeof(r));
  r.slot = nb;
  r.guest_phys_addr = gpa;
  r.memory_size = len;
  r.userspace_addr = (uintptr_t) at;
  if (ioctl(g_vm, KVM_SET_USER_MEMORY_REGION, &r))
    KOUT("ERROR memory of %llu MB: %s", (unsigned long long) (len >> 20),
         strerror(errno));
}

void ram_init(uint64_t len)
{
  uint8_t *p = mmap(NULL, len + HUGE_LEN, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED)
    KOUT("ERROR memory of %llu MB: %s", (unsigned long long) (len >> 20),
         strerror(errno));
  g_ram = (uint8_t *) (((uintptr_t) p + HUGE_LEN - 1) & ~(HUGE_LEN - 1));
  g_ram_len = len;
  g_low = (len > LOW_MAX) ? LOW_MAX : len;
  g_high = len - g_low;
  madvise(g_ram, len, MADV_HUGEPAGE);
  madvise(g_ram, len, MADV_MERGEABLE);
  madvise(g_ram, len, MADV_DONTDUMP);
  slot(0, 0, g_ram, g_low);
  if (g_high)
    slot(1, HIGH_BASE, g_ram + g_low, g_high);
}

static void loop_set(int fd, uint32_t ev)
{
  struct epoll_event e = { .events = ev, .data.fd = fd };
  int op = (g_loop[fd].ev == 0) ? EPOLL_CTL_ADD :
           (ev == 0) ? EPOLL_CTL_DEL : EPOLL_CTL_MOD;
  if (g_loop[fd].ev == ev)
    return;
  if (epoll_ctl(g_ep, op, fd, &e) && (errno != EPERM))
    KERR("WARNING fd %d of the loop: %s", fd, strerror(errno));
  g_loop[fd].ev = ev;
}

void loop_add(int fd, void (*fn)(void *arg), void *arg)
{
  if (fd >= LOOP_FDS)
    KOUT("ERROR fd %d over %d", fd, LOOP_FDS);
  g_loop[fd].fn = fn;
  g_loop[fd].arg = arg;
  loop_set(fd, EPOLLIN);
}

void loop_del(int fd)
{
  loop_set(fd, 0);
}

/* EPOLLRDHUP: the end of the other side is seen even when not read */
void loop_in(int fd, int on)
{
  loop_set(fd, (g_loop[fd].ev & EPOLLOUT) | ((on >= 0) ? EPOLLRDHUP : 0) |
               ((on > 0) ? EPOLLIN : 0));
}

void loop_out(int fd, int on)
{
  loop_set(fd, (g_loop[fd].ev & ~EPOLLOUT) | (on ? EPOLLOUT : 0));
}

void loop_run(void)
{
  struct epoll_event e[32];
  int i, n;
  for (;;)
    {
    n = epoll_wait(g_ep, e, 32, 1000);
    if ((n < 0) && (errno != EINTR))
      KOUT("ERROR its loop: %s", strerror(errno));
    for (i = 0; i < n; i++)
      if (g_loop[e[i].data.fd].ev)
        g_loop[e[i].data.fd].fn(g_loop[e[i].data.fd].arg);
    stats_beat();
    }
}

static void vm_init(void)
{
  uint64_t identity = 0xFFFBC000ULL;
  struct kvm_pit_config pit;
  g_kvm = fd_kept("kvm");
  if (g_kvm < 0)
    g_kvm = open("/dev/kvm", O_RDWR | O_CLOEXEC);
  if (g_kvm < 0)
    KOUT("ERROR /dev/kvm: %s", strerror(errno));
  fd_keep("kvm", g_kvm);
  if (ioctl(g_kvm, KVM_GET_API_VERSION, 0) != 12)
    KOUT("ERROR a kvm of another version");
  do
    g_vm = ioctl(g_kvm, KVM_CREATE_VM, 0);
  while ((g_vm < 0) && (errno == EINTR));
  if (g_vm < 0)
    KOUT("ERROR KVM_CREATE_VM: %s", strerror(errno));
  fcntl(g_vm, F_SETFD, FD_CLOEXEC);
  /* the pages an intel takes for itself, away from ours */
  ioctl(g_vm, KVM_SET_IDENTITY_MAP_ADDR, &identity);
  ioctl(g_vm, KVM_SET_TSS_ADDR, identity + 0x1000);
  if (ioctl(g_vm, KVM_CREATE_IRQCHIP, 0))
    KOUT("ERROR KVM_CREATE_IRQCHIP: %s", strerror(errno));
  memset(&pit, 0, sizeof(pit));
  pit.flags = KVM_PIT_SPEAKER_DUMMY;
  if (ioctl(g_vm, KVM_CREATE_PIT2, &pit))
    KOUT("ERROR KVM_CREATE_PIT2: %s", strerror(errno));
}

static t_image *disk(char *path, int rw, int keep)
{
  static int nb;
  char why[2 * PATH_MAX], key[16];
  t_image *img;
  int fd;
  snprintf(key, sizeof(key), "disk%d", nb++);
  fd = fd_kept(key);
  if (fd < 0)
    fd = open(path, (rw ? O_RDWR : O_RDONLY) | O_CLOEXEC);
  if (fd < 0)
    KOUT("ERROR %s: %s", path, strerror(errno));
  fd_keep(key, fd);
  img = image_open(path, fd, rw, keep, why, sizeof(why));
  if (!img)
    KOUT("ERROR %s", why);
  return img;
}

/* the first time: its messages in log, a file of run=, its taps in the
   namespace net */
static void placed(char *log, char *net)
{
  int fd;
  if (log)
    {
    if (!getuid())
      {
      setfsgid(g_gid);
      setfsuid(g_uid);
      }
    fd = open(log, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    if ((fd < 0) || (dup2(fd, 2) < 0))
      KOUT("ERROR %s: %s", log, strerror(errno));
    close(fd);
    if (!getuid())
      {
      setfsuid(0);
      setfsgid(0);
      }
    }
  if (net)
    {
    fd = open(net, O_RDONLY | O_CLOEXEC);
    if ((fd < 0) || setns(fd, CLONE_NEWNET))
      KOUT("ERROR %s: %s", net, strerror(errno));
    close(fd);
    }
}

/* The files named on the line are opened after it: a link, or a file under a
   disk, gives nothing more than run= has. */
static void root_left(void)
{
  if (getuid() || (!g_uid))
    return;
  if (setgroups(0, NULL) || setresgid(g_gid, g_gid, g_gid) ||
      setresuid(g_uid, g_uid, g_uid))
    KOUT("ERROR run=%d:%d: %s", g_uid, g_gid, strerror(errno));
}

static void eth(int nb, char *v)
{
  uint8_t m[6];
  char *mac = strchr(v, ',');
  if ((!mac) || (sscanf(mac + 1, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &m[0], &m[1],
                        &m[2], &m[3], &m[4], &m[5]) != 6))
    KOUT("ERROR eth=<tap>,<mac>: %s", v);
  *mac = 0;
  net_add(nb, v, m, strstr(mac + 1, ",plain") != NULL);
  *mac = ',';
}

static char *val(char *arg, const char *key)
{
  int n = strlen(key);
  return ((!strncmp(arg, key, n)) && (arg[n] == '=')) ? arg + n + 1 : NULL;
}

/* a copy of a disk, for who makes images */
static int copy(char *from, char *to)
{
  char why[2 * PATH_MAX];
  t_image *img = image_open(from, -1, 0, 0, why, sizeof(why));
  jail_told();
  jail();
  if ((!img) || image_save(img, to, why, sizeof(why)))
    {
    fprintf(stderr, "cloonix-kvm: %s\n", why);
    return 1;
    }
  return 0;
}

int main(int argc, char **argv)
{
  char *a, *v, *order = NULL, *pid = NULL, *log = NULL, *net = NULL;
  char *screen = NULL;
  long long mem = 0;
  t_image *root = NULL, *img;
  char serial[16];
  int i, n, eths = 0, disks = 0;
  FILE *f;
  if ((argc == 4) && (!strcmp(argv[1], "copy")))
    return copy(argv[2], argv[3]);
  if (argc < 4)
    {
    fprintf(stderr, "cloonix-kvm <vm> mem=<MB> disk=<image> ...\n");
    return 1;
    }
  signal(SIGPIPE, SIG_IGN);
  signal(SIGSEGV, fault);
  signal(SIGBUS, fault);
  signal(SIGILL, fault);
  signal(SIGFPE, fault);
  signal(SIGABRT, fault);
  signal(SIGTERM, fault);
  prctl(PR_SET_NAME, "cloonix-kvm");
  stats_step(step_start);
  g_argv = argv;
  g_name = argv[1];
  jail_told();
  /* nothing that who started it had open */
  if (!getenv(FDS_VAR))
    syscall(SYS_close_range, 3, ~0U, 0);
  g_log = fd_kept("log");
  if (g_log < 0)
    g_log = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (g_log >= 0)
    fd_keep("log", g_log);
  for (i = 2; i < argc; i++)
    {
    a = argv[i];
    if ((v = val(a, "mem")))
      mem = atoll(v);
    else if ((v = val(a, "cpus")))
      g_cpus = atoi(v);
    else if ((v = val(a, "run")))
      sscanf(v, "%d:%d", &g_uid, &g_gid);
    else if ((v = val(a, "pid")))
      pid = v;
    else if ((v = val(a, "order")))
      order = v;
    else if ((v = val(a, "log")))
      log = v;
    else if ((v = val(a, "net")))
      net = v;
    else if ((v = val(a, "screen")))
      screen = v;
    else if (!strcmp(a, "noreboot"))
      g_noreboot = 1;
    }
  if (!getenv(FDS_VAR))
    placed(log, net);
  if ((mem < 32) || (g_cpus < 1) || (g_cpus > CPUS_MAX))
    KOUT("ERROR ram=%lld cpu=%d: at least 32 MB and 1 cpu, %d cpus at most",
         mem, g_cpus, CPUS_MAX);
  g_ep = epoll_create1(EPOLL_CLOEXEC);
  vm_init();
  pci_init();
  for (i = 2; i < argc; i++)
    if ((v = val(argv[i], "eth")))
      eth(eths++, v);
  root_left();
  ram_init((uint64_t) mem << 20);
  cpu_init();
  for (i = 2; i < argc; i++)
    {
    a = argv[i];
    img = NULL;
    if ((v = val(a, "disk")))
      img = disk(v, 1, 0);
    else if ((v = val(a, "kept")) || (v = val(a, "more")))
      img = disk(v, 1, 1);
    else if ((v = val(a, "read")))
      img = disk(v, 0, 0);
    else if ((v = val(a, "port")))
      {
      n = strcspn(v, ",");
      if (!v[n])
        KOUT("ERROR port=<name>,<socket>: %s", v);
      v[n] = 0;
      port_add(v, v + n + 1);
      v[n] = ',';
      }
    if (img)
      {
      if (!root)
        root = img;
      snprintf(serial, sizeof(serial), "disk%d", disks++);
      blk_add(img, val(a, "read") != NULL, serial);
      }
    }
  if (!root)
    KOUT("ERROR no disk");
  ports_init();
  rng_add();
  if (screen)
    screen_add(screen);
  if (order)
    {
    order_init(order, root);
    stats_open(order);
    }
  if (pid && (!getenv(FDS_VAR)))
    {
    f = fopen(pid, "w");
    if (f)
      {
      fprintf(f, "%d\n", getpid());
      fclose(f);
      }
    else
      KERR("WARNING %s: %s", pid, strerror(errno));
    }
  legacy_init();
  threads_open();
  boot_linux(root);
  loop_run();
}

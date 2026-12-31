/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */

#ifndef GLOB_COMMON_H
#define GLOB_COMMON_H

#include <stdio.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <poll.h>
#include <errno.h>
#include <stdarg.h>
#include <time.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <stdint.h>
#include <limits.h>
#include <linux/if.h>
#include <sys/socket.h>
#include <syslog.h>
#include <string.h>

#include "pthexec.h"
#include "kerr_gate.h"

uint64_t cloonix_get_msec(void);
/* a warning of a condition that repeats: due at once, then after 10 s, the
   gap doubling up to 60 s while it goes on, at once again after a minute
   without it; its line carries the count so far */
#define SAY_GAP_MS 10000
#define SAY_GAP_MAX_MS 60000
typedef struct t_say { uint64_t last; uint64_t seen; uint32_t gap; } t_say;
int say_due(t_say *s);
uint64_t cloonix_get_usec(void);
void cloonix_set_pid(int pid);
int cloonix_get_pid(void);

#define CLOONIX_SHARE_DIR "/usr/share/cloonix"

#define MAX_NAME_LEN 64

#define MAX_PATH_LEN 300
#define MAX_NAT_PUBLISHED 16
/* each tcp:255.255.255.255:65535:65535 and its comma */
#define NAT_PORTS_LEN (32 * MAX_NAT_PUBLISHED)
#define MAX_C2C 5
#include "agent_wire.h"
#define MAX_DOORWAYS_BUF_LEN 50000

#define MAX_VMOUNT 8
#define MAX_SIZE_VMOUNT (MAX_VMOUNT*MAX_PATH_LEN)

char *get_cloonix_name(void) __attribute__((weak));

int name_is_sane(char *name);
/* one published port of a nat as kept, proto:[addr:]host:guest: 0 and its
   parts, addr empty for all the addresses of the host, or -1 */
int nat_publish_parse(char *tok, char *proto, char *addr, int *host,
                      int *guest);
int net_name_is_sane(char *name);
int path_is_sane(char *path);

int cloonix_caller_uid(void);
int cloonix_caller_gid(void);
void cloonix_drop_root(void);
/* on: what root does by a path, with the rights of the caller: a link put in
   a directory of the caller leads nowhere else; off: root again */
void cloonix_as_caller(int on);


#define CLOONIX_NET_NAME \
  ((get_cloonix_name && get_cloonix_name() && get_cloonix_name()[0]) \
   ? get_cloonix_name() : "-")

/* syslog(3) blocks while the log daemon does not read /dev/log, and these */
/* are event loops: the line goes on a non-blocking socket, a full socket */
/* drops it, and the first line that passes says how many were lost. A */
/* KERR and its TRACE lines wait LOG_WAIT_MS for room, a socket of 10 lines */
/* without systemd, none after a wait in vain until a line passes (a daemon */
/* that does not read); KOUT waits a second for its last word. Weak: one */
/* instance per process. */
#define LOG_WAIT_MS 20
void cloonix_log(int wait_ms, const char *fmt, ...)
     __attribute__((weak, format(printf, 2, 3)));
/* Each line written, where defined: a guest agent sends it to the host for
   the syslog of the net, the switch keeps its last KERR lines for why. */
void cloonix_log_forward(const char *line) __attribute__((weak));
/* No control byte reaches a log daemon, each escapes or drops it its own
   way: a "?", the line the same everywhere. The last newline is kept. */
static inline void cloonix_log_clean(char *s)
{
  for (; *s; s++)
    if (((((unsigned char) *s) < 0x20) && ((*s != '\n') || s[1])) ||
        (*s == 0x7f))
      *s = '?';
}
static inline int cloonix_log_open(const char *path, dev_t *dev, ino_t *ino)
{
  struct sockaddr_un addr;
  struct stat st;
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0)
    return -1;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
  if ((connect(fd, (struct sockaddr *) &addr, sizeof(addr))) ||
      (fstat(fd, &st)))
    {
    close(fd);
    return -1;
    }
  *dev = st.st_dev;
  *ino = st.st_ino;
  return fd;
}

/* CLOONIX_LOG_SOCKET: the syslog of a toy for its processes on the host, */
/* /dev/log until the toy listens there. */
static inline void cloonix_log_send(int wait_ms, char *stamp, char *buf,
                                    int len)
{
  static int fd = -1, on_own, stalled;
  static dev_t dev;
  static ino_t ino;
  static unsigned int dropped;
  static long long full_since_ms;
  extern char *program_invocation_short_name;
  const char *own = getenv("CLOONIX_LOG_SOCKET");
  struct pollfd pfd;
  struct stat st;
  struct timespec ts;
  char lost[512];
  long long now_ms;
  int i, nfd;
  for (i = 0; i < 2; i++)
    {
    /* A child that closed every fd may have another file on this number. */
    if ((fd >= 0) &&
        ((fstat(fd, &st)) || (st.st_dev != dev) || (st.st_ino != ino)))
      fd = -1;
    if ((fd >= 0) && (own) && (!on_own) &&
        ((nfd = cloonix_log_open(own, &st.st_dev, &st.st_ino)) >= 0))
      {
      close(fd);
      fd = nfd;
      on_own = 1;
      dev = st.st_dev;
      ino = st.st_ino;
      }
    if (fd < 0)
      {
      on_own = 0;
      if (own)
        {
        fd = cloonix_log_open(own, &dev, &ino);
        on_own = (fd >= 0);
        }
      if (fd < 0)
        fd = cloonix_log_open("/dev/log", &dev, &ino);
      if (fd < 0)
        return;
      }
    if ((wait_ms > LOG_WAIT_MS) || (wait_ms && (!stalled)))
      {
      pfd.fd = fd;
      pfd.events = POLLOUT;
      stalled = (poll(&pfd, 1, wait_ms) == 0);
      }
    clock_gettime(CLOCK_MONOTONIC, &ts);
    now_ms = (((long long) ts.tv_sec) * 1000) + (ts.tv_nsec / 1000000);
    if (send(fd, buf, len, MSG_NOSIGNAL | MSG_DONTWAIT) == len)
      {
      stalled = 0;
      if (dropped)
        {
        len = snprintf(lost, sizeof(lost), "<%d>%s%s[%d]: KERR: %s "
                       "glob_common.h:cloonix_log line:%d WARNING %u line(s) "
                       "before this one were dropped: the log daemon did not "
                       "read its socket for %lld ms\n",
                       LOG_ERR | LOG_USER, stamp,
                       program_invocation_short_name, (int) getpid(),
                       CLOONIX_NET_NAME, __LINE__, dropped,
                       now_ms - full_since_ms);
        if (send(fd, lost, len, MSG_NOSIGNAL | MSG_DONTWAIT) == len)
          dropped = 0;
        }
      return;
      }
    if ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == ENOBUFS))
      {
      if (!dropped)
        full_since_ms = now_ms;
      dropped += 1;
      return;
      }
    /* The daemon restarted: once more on a new socket. */
    close(fd);
    fd = -1;
    }
}

/* "Dec 29 02:41:10 "; nothing in a guest: its log daemon puts its own, and */
/* the local time is 150 KB of libc in a static agent. */
static inline void cloonix_log_stamp(char *stamp, int len)
{
#ifdef GUEST_AGENT
  stamp[0] = 0;
#else
  struct tm tm;
  time_t now = time(NULL);
  localtime_r(&now, &tm);
  strftime(stamp, len, "%b %e %H:%M:%S ", &tm);
#endif
}

/* One thread at a time; a signal or a fork may hold the turn for ever, so */
/* it is waited for 10 ms at most. */
void cloonix_log(int wait_ms, const char *fmt, ...)
{
  extern char *program_invocation_short_name;
  static int busy;
  char stamp[32], buf[2048];
  int len, hlen, i;
  va_list ap;
  cloonix_log_stamp(stamp, sizeof(stamp));
  hlen = snprintf(buf, sizeof(buf), "<%d>%s%s[%d]: ", LOG_ERR | LOG_USER,
                  stamp, program_invocation_short_name, (int) getpid());
  va_start(ap, fmt);
  len = hlen + vsnprintf(buf + hlen, sizeof(buf) - hlen, fmt, ap);
  va_end(ap);
  if (len > (int) sizeof(buf) - 1)
    len = sizeof(buf) - 1;
  cloonix_log_clean(buf + hlen);
  if (cloonix_log_forward)
    cloonix_log_forward(buf + hlen);
  for (i = 0; __atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE) && (i < 100);
       i++)
    usleep(100);
  cloonix_log_send(wait_ms, stamp, buf, len);
  __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}

/* The recorder: the last KTRC_LINES KTRC of the process, in memory only. */
/* They reach syslog as TRACE lines, each once, before a KERR or a KOUT, at */
/* a crash and on a SIGURG (the tests, at a failure). A site that repeats */
/* keeps one line with its count. Weak: one per process, under a spin lock. */
/* A text past KTRC_LEN ends with [cut]. */
/* KTRC_LIVE 1, a study: every line told as it comes. */
#define KTRC_LIVE 0
#define KTRC_LINES 128
#define KTRC_LEN 400
typedef struct t_ktrc
{
  const char *site;
  const char *file;
  const char *func;
  int line;
  unsigned int nb;
  long long first_ms;
  long long last_ms;
  char text[KTRC_LEN];
} t_ktrc;
t_ktrc g_ktrc[KTRC_LINES] __attribute__((weak));
unsigned long long g_ktrc_nb __attribute__((weak));
unsigned long long g_ktrc_told __attribute__((weak));
int g_ktrc_lock __attribute__((weak));
int g_ktrc_pid __attribute__((weak));
volatile int g_ktrc_asked __attribute__((weak));

static inline long long ktrc_now_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (((long long) ts.tv_sec) * 1000) + (ts.tv_nsec / 1000000);
}

/* A child forked with the recorder of its parent forgets it. */
static inline void ktrc_own(void)
{
  if (g_ktrc_pid != (int) getpid())
    {
    g_ktrc_pid = (int) getpid();
    g_ktrc_told = g_ktrc_nb;
    }
}

int ktrc_tell(int wait_ms) __attribute__((weak));
void ktrc_record(const char *site, const char *file, const char *func,
                 int line, const char *fmt, ...)
     __attribute__((weak, format(printf, 5, 6)));
void ktrc_record(const char *site, const char *file, const char *func,
                 int line, const char *fmt, ...)
{
  t_ktrc *t;
  long long now_ms = ktrc_now_ms();
  va_list ap;
  while (__atomic_exchange_n(&g_ktrc_lock, 1, __ATOMIC_ACQUIRE))
    ;
  t = &(g_ktrc[(g_ktrc_nb + KTRC_LINES - 1) % KTRC_LINES]);
  if ((g_ktrc_nb > g_ktrc_told) && (t->site == site) &&
      (g_ktrc_pid == (int) getpid()))
    {
    t->nb += 1;
    t->last_ms = now_ms;
    }
  else
    {
    ktrc_own();
    t = &(g_ktrc[g_ktrc_nb % KTRC_LINES]);
    t->site = site;
    t->file = file;
    t->func = func;
    t->line = line;
    t->nb = 1;
    t->first_ms = now_ms;
    t->last_ms = now_ms;
    va_start(ap, fmt);
    if (vsnprintf(t->text, KTRC_LEN, fmt, ap) >= KTRC_LEN)
      memcpy(t->text + KTRC_LEN - 7, " [cut]", 7);
    va_end(ap);
    g_ktrc_nb += 1;
    }
  __atomic_store_n(&g_ktrc_lock, 0, __ATOMIC_RELEASE);
  if (KTRC_LIVE)
    ktrc_tell(0);
}

/* local time, UTC in a guest */
static inline void ktrc_hms(long long ms, char *out, int len)
{
  int sec = (ms / 1000) % 86400;
#ifndef GUEST_AGENT
  struct tm tm;
  time_t now = (time_t) (ms / 1000);
  localtime_r(&now, &tm);
  sec = tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec;
#endif
  snprintf(out, len, "%02d:%02d:%02d.%03d", sec / 3600, sec / 60 % 60,
           sec % 60, (int) (ms % 1000));
}

/* The lines not told yet, one at a time out of the lock; the lock taken */
/* elsewhere (a crash in a KTRC), nothing. wait_ms: see cloonix_log. */
int ktrc_tell(int wait_ms)
{
  t_ktrc t;
  unsigned long long lost;
  char first[24], last[24], when[64], older[64];
  int i, spin, nb = 0;
  for (i = 0; i < KTRC_LINES; i++)
    {
    if (__atomic_load_n(&g_ktrc_nb, __ATOMIC_RELAXED) ==
        __atomic_load_n(&g_ktrc_told, __ATOMIC_RELAXED))
      break;
    for (spin = 0; __atomic_exchange_n(&g_ktrc_lock, 1, __ATOMIC_ACQUIRE);
         spin++)
      if (spin > 100000)
        return nb;
    ktrc_own();
    if (g_ktrc_told == g_ktrc_nb)
      {
      __atomic_store_n(&g_ktrc_lock, 0, __ATOMIC_RELEASE);
      break;
      }
    lost = 0;
    if (g_ktrc_nb - g_ktrc_told > KTRC_LINES)
      lost = g_ktrc_nb - KTRC_LINES - g_ktrc_told;
    g_ktrc_told += lost;
    t = g_ktrc[g_ktrc_told % KTRC_LINES];
    g_ktrc_told += 1;
    __atomic_store_n(&g_ktrc_lock, 0, __ATOMIC_RELEASE);
    ktrc_hms(t.first_ms, first, sizeof(first));
    if (t.nb == 1)
      snprintf(when, sizeof(when), "at %s", first);
    else
      {
      ktrc_hms(t.last_ms, last, sizeof(last));
      snprintf(when, sizeof(when), "x%u, %s to %s", t.nb, first, last);
      }
    older[0] = 0;
    if (lost)
      snprintf(older, sizeof(older), " [%llu older not kept]", lost);
    cloonix_log(wait_ms, "KERR: %s %s:%s line:%d TRACE %s (%s)%s\n",
                CLOONIX_NET_NAME,
                (strrchr(t.file, '/') ? strrchr(t.file, '/') + 1 : t.file),
                t.func, t.line, t.text, when, older);
    nb += 1;
    }
  return nb;
}

/* The KERR sites with lines not logged; a site that goes quiet has its */
/* count told when its window ends, by kerr_gate_flush from the event loop, */
/* and every count at the exit of the process, by kerr_gate_exit. */
/* Weak: one list per process, under a spin lock (the gui server threads). */
t_kerr_gate *g_kerr_gate_pending __attribute__((weak));
int g_kerr_gate_lock __attribute__((weak));
int g_kerr_gate_atexit __attribute__((weak));
void kerr_gate_exit(void) __attribute__((weak));
void kerr_gate_pending(t_kerr_gate *g, const char *file, const char *func,
                       int line, const char *fmt) __attribute__((weak));
void kerr_gate_pending(t_kerr_gate *g, const char *file, const char *func,
                       int line, const char *fmt)
{
  while (__atomic_exchange_n(&g_kerr_gate_lock, 1, __ATOMIC_ACQUIRE))
    ;
  if (!g->listed)
    {
    g->fmt = fmt;
    g->file = file;
    g->func = func;
    g->line = line;
    g->listed = 1;
    g->next = g_kerr_gate_pending;
    g_kerr_gate_pending = g;
    }
  if (!g_kerr_gate_atexit)
    {
    g_kerr_gate_atexit = 1;
    atexit(kerr_gate_exit);
    }
  __atomic_store_n(&g_kerr_gate_lock, 0, __ATOMIC_RELEASE);
}

/* The counts of the sites whose window started before ended_ms, each with */
/* the text of its site; the sites told, 32 at most a call. */
int kerr_gate_tell(long long ended_ms) __attribute__((weak));
int kerr_gate_tell(long long ended_ms)
{
  t_kerr_gate **pp, *g;
  char told[32][256];
  int i, nb = 0;
  if (!__atomic_load_n(&g_kerr_gate_pending, __ATOMIC_RELAXED))
    return 0;
  while (__atomic_exchange_n(&g_kerr_gate_lock, 1, __ATOMIC_ACQUIRE))
    ;
  pp = &g_kerr_gate_pending;
  while (((g = *pp) != NULL) && (nb < 32))
    {
    if ((g->skipped) && (g->start_ms > ended_ms))
      {
      pp = &(g->next);
      continue;
      }
    if (g->skipped)
      snprintf(told[nb++], sizeof(told[0]), "%s:%s line:%d WARNING %u "
               "line(s) of this site not logged: %.120s",
               (strrchr(g->file, '/') ? strrchr(g->file, '/') + 1 : g->file),
               g->func, g->line, g->skipped, g->fmt ? g->fmt : "");
    g->skipped = 0;
    g->listed = 0;
    *pp = g->next;
    }
  __atomic_store_n(&g_kerr_gate_lock, 0, __ATOMIC_RELEASE);
  /* Out of the lock: a KERR on the way would take it again. */
  for (i = 0; i < nb; i++)
    cloonix_log(LOG_WAIT_MS, "KERR: %s %s\n", CLOONIX_NET_NAME, told[i]);
  return nb;
}

void kerr_gate_flush(void) __attribute__((weak));
void kerr_gate_flush(void)
{
  static char site;
  kerr_gate_tell(kerr_gate_now_ms() - KERR_WINDOW_MS);
  if (g_ktrc_asked)
    {
    g_ktrc_asked = 0;
    ktrc_record(&site, __FILE__, __func__, __LINE__, "asked by a SIGURG");
    ktrc_tell(LOG_WAIT_MS);
    }
}

void kerr_gate_exit(void)
{
  while (kerr_gate_tell(LLONG_MAX) == 32)
    ;
}

/* "KERR: <net> <file>:<function> line:<n> <text>", what the recorder holds
   before it. Out of line: a site costs its arguments and a call. */
static inline void cloonix_say(int wait_ms, const char *head, const char *file,
                               const char *func, int line, const char *fmt,
                               va_list ap, const char *note)
{
  char text[2048];
  const char *base = strrchr(file, '/');
  vsnprintf(text, sizeof(text), fmt, ap);
  ktrc_tell(LOG_WAIT_MS);
  cloonix_log(wait_ms, "%s %s %s:%s line:%d %s%s\n", head, CLOONIX_NET_NAME,
              base ? base + 1 : file, func, line, text, note);
}

/* 1 when the line passed the gate of its site */
int kerr_say(t_kerr_gate *g, const char *file, const char *func, int line,
             const char *fmt, ...)
     __attribute__((weak, cold, format(printf, 5, 6)));
int kerr_say(t_kerr_gate *g, const char *file, const char *func, int line,
             const char *fmt, ...)
{
  char note[64];
  va_list ap;
  if (!kerr_gate(g, note, sizeof(note)))
    {
    kerr_gate_pending(g, file, func, line, fmt);
    return 0;
    }
  va_start(ap, fmt);
  cloonix_say(LOG_WAIT_MS, "KERR:", file, func, line, fmt, ap, note);
  va_end(ap);
  return 1;
}

void kerr_more(const char *file, const char *func, int line,
               const char *fmt, ...)
     __attribute__((weak, cold, format(printf, 4, 5)));
void kerr_more(const char *file, const char *func, int line,
               const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  cloonix_say(LOG_WAIT_MS, "KERR:", file, func, line, fmt, ap, "");
  va_end(ap);
}

void kout_say(const char *file, const char *func, int line,
              const char *fmt, ...)
     __attribute__((weak, cold, noreturn, format(printf, 4, 5)));
void kout_say(const char *file, const char *func, int line,
              const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  cloonix_say(1000, "KERR KILL", file, func, line, fmt, ap, "");
  va_end(ap);
  exit(-1);
}

/* KERR fault, repeats gated; KOUT fatal, exits; KTRC into the recorder. The
   "" wants a text written there, never one that comes from elsewhere. */
#define KERR(format, a...)                               \
 do {                                                    \
    static t_kerr_gate _kerr_g;                          \
    kerr_say(&_kerr_g, __FILE__, __func__, __LINE__, "" format, ## a); \
    } while (0)

/* A block of lines told as one: its head passes the gate of its site or */
/* not, in passed; the lines after it, KERR_MORE, follow that verdict. */
#define KERR_HEAD(passed, format, a...)                  \
 do {                                                    \
    static t_kerr_gate _kerr_g;                          \
    passed = kerr_say(&_kerr_g, __FILE__, __func__, __LINE__, "" format, \
                      ## a);                             \
    } while (0)

#define KERR_MORE(passed, format, a...)                  \
 do {                                                    \
    if (passed)                                          \
      kerr_more(__FILE__, __func__, __LINE__, "" format, ## a); \
    } while (0)

#define KOUT(format, a...) \
    kout_say(__FILE__, __func__, __LINE__, "" format, ## a)

#define KTRC(format, a...)                               \
 do {                                                    \
    static char _ktrc_site;                              \
    ktrc_record(&_ktrc_site, __FILE__, __func__,         \
                __LINE__, format, ## a);                 \
    } while (0)

#define CLOWNIX_MAX_CHANNELS 10000
#define MAX_SELECT_CHANNELS 2000

enum {
  endp_type_none=13,
  endp_type_eths,
  endp_type_ethv,
  endp_type_taps,
  endp_type_tapv,
  endp_type_nats,
  endp_type_natv,
  endp_type_c2cs,
  endp_type_c2cv,
  endp_type_phyas,
  endp_type_phyav,
  endp_type_phyms,
  endp_type_phymv,
  endp_type_a2b,
};

typedef void (*t_fd_error)(int llid, int err, int from);
typedef int  (*t_fd_event)(int llid, int fd);
typedef void (*t_fd_connect)(int llid, int llid_new);

#define PROXYMARKUP_START "proxymarkup_box_data_start:"
#define PROXYMARKUP_END ":proxymarkup_box_data_end"

#define TRAF_TAP_BUF_LEN 1510
#define END_FRAME_ADDED_CHECK_LEN 4


#define MAX_VM             1000
#define MAX_PHY            32
#define MAX_ETH_VM         32

/* the names of a kind listed from bulk: past it, a warning */
#define MAX_BULK_FILES 1000

#define MAX_CLOWNIX_BOUND_LEN      64

#define VM_CONFIG_FLAG_PERSISTENT      0x00001
#define VM_CONFIG_FLAG_I386            0x00004
#define VM_CONFIG_FLAG_NO_REBOOT       0x00040
#define VM_CONFIG_FLAG_ADDED_CDROM     0x00080
#define VM_CONFIG_FLAG_ADDED_DISK      0x00100
#define VM_CONFIG_FLAG_NO_QEMU_GA      0x00200

#define VM_FLAG_DERIVED_BACKING        0x10000
#define VM_FLAG_IS_INSIDE_CLOON      0x20000
#define VM_FLAG_CLOONIX_AGENT_PING_OK  0x80000

#define DIR_UMID "umid"
#define VM_WORKDIR "vm"

#define CONSOLE_BOX_REQ "console_box name=%63s"
#define CONSOLE_BOX_OK  "console_box_ok name=%s sock=%s"
#define CONSOLE_BOX_KO  "console_box_ko name=%s"

#define MSG_DIGEST_LEN 32

/* The sockets and the logs of a net are in memory, in PROXYSHARE_IN_<net>,
   the same path on the host and in a toy: on a disk, a busy journal held
   the bind or the first connect of a socket, a write of a log, for seconds.
   The MEM_DIRS of the work dir are links to their namesakes there; sock/
   holds the sockets of the top of the work dir, and of a kvm as
   vm<id>_<name>. */
#define SOCK_DIR "sock"
#define DTACH_SOCK "dtach"
#define DOORS_CTRL_SOCK "sock/doors_ctrl_sock"
#define VNC_SOCK "vnc_sock"
#define CLOONIX_SWITCH "sock/cloonix_switch"
#define CONSOLE_SOCK "sock/console_sock"

#define CLOONIX_TOY_INIT "cloonix-init-"
#define SUID_POWER_SOCK_DIR "sock/suid_power"
#define GUI_SERVER_SOCK_DIR  "sock/gui_server"
#define WEB_WRONG_PASS "HTTP/1.1 401 Wrong password"

#define SNF_DIR "snf"
#define NAT_MAIN_DIR  "nat_m"
#define NAT_PROXY_DIR "nat_p"
#define PROXYMOUS "proxymous"
#define A2B_DIR "a2b"
#define C2C_DIR "c2c"
#define CNT_DIR "cnt"
#define LOG_DIR "log"
#define MEM_DIRS {SOCK_DIR, DTACH_SOCK, C2C_DIR, NAT_MAIN_DIR, \
                  A2B_DIR, SNF_DIR, LOG_DIR, NULL}

#define MAX_LAN           (0x5FFF + 2)
#define MAX_BIG_BUF        20000 
#define MAX_PRINT_LEN      10000
/* the text of an a2b profile, and a cnf of an a2b carrying one */
#define MAX_A2B_PROFILE_LEN 40000
#define MAX_A2B_CNF_LEN    (MAX_A2B_PROFILE_LEN + MAX_PATH_LEN)
/* the name of a profile, a line of dump commands holding it */
#define MAX_A2B_PROFILE_NAME 160
/* the file of a sat setting, a cnf of a sat carrying one, a value as dump
   commands gives it */
#define MAX_SAT_FILE_LEN 40000
#define MAX_SAT_CNF_LEN  (MAX_SAT_FILE_LEN + MAX_PATH_LEN)
#define MAX_SAT_VAL_LEN  160
/* the same bounds for an lte, its file the route of a ue */
#define MAX_LTE_CNF_LEN  MAX_SAT_CNF_LEN
#define MAX_LTE_VAL_LEN  MAX_SAT_VAL_LEN
#define HALF_SEC_BEAT      50 

/* an add cnt with all its vmount */
#define MAX_LIST_COMMANDS_LEN     4096
/* a note on an item of the canvas, its end zero included */
#define MAX_NOTE_LEN              101
#define MAX_LIST_COMMANDS_QTY     5000

#define LAN_PORT "_k_"
#define LAN_BRIDGE   "_b_"

#define PROXYSHARE_IN "/dev/shm/cloonix"

#define BASE_NAMESPACE "cloonix"
#define BASE_CGROUP "cloonix"
/* the default airs of the cnt and of the kvm radios, names no item takes */
#define CNTWIFI_LAN "cntwifi"
#define KVMWIFI_LAN "kvmwifi"
/* radios of one cnt or kvm */
#define MAX_VWIF 4
/* the wire num of wlan<i> of a guest; eth<i> is i */
#define WLAN_NUM_BASE 256
#define PATH_NAMESPACE "/var/run/netns/"

#include "glob_wire.h"

typedef struct t_topo_clc
{
  char version[MAX_NAME_LEN];
  char network[MAX_NAME_LEN];
  char username[MAX_NAME_LEN];
  char bin_dir[MAX_PATH_LEN];
  int  server_port;
  int  web_port;
} t_topo_clc;
typedef struct t_lan_group_item
{
  char lan[MAX_NAME_LEN];
} t_lan_group_item;
typedef struct t_lan_group
{
  int nb_lan;
  t_lan_group_item *lan;
} t_lan_group;
typedef struct t_eth_table
{
  int  endp_type;
  int  randmac;
  unsigned char mac_addr[8];
  char vhost_ifname[MAX_NAME_LEN];
  /* its cable cut by cnf <name> eth<i> link=down */
  int  link_down;
} t_eth_table;
typedef struct t_topo_kvm
{
  char name[MAX_NAME_LEN];
  int  vm_config_flags;
  int  cpu;
  int  mem;
  int  nb_tot_nb_vwif;
  int  nb_tot_eth;
  t_eth_table eth_table[MAX_ETH_VM];
  char vwif_air[MAX_VWIF][MAX_NAME_LEN];
  int  vwif_endp_type[MAX_VWIF];   /* eths when its air is captured, ethv not */
  int  vm_id;
  char rootfs_input[MAX_PATH_LEN];
  char rootfs_used[MAX_PATH_LEN];
  char rootfs_backing[MAX_PATH_LEN];
  char added_cdrom[MAX_PATH_LEN];
  char added_disk[MAX_PATH_LEN];
  int  ping_ok;
} t_topo_kvm;

typedef struct t_topo_cnt
{
  char name[MAX_NAME_LEN];
  int  is_persistent;
  int  ping_ok;
  int  vm_id;
  int  nb_tot_nb_vwif;
  int  nb_tot_eth;
  t_eth_table eth_table[MAX_ETH_VM];
  char vwif_air[MAX_VWIF][MAX_NAME_LEN];
  int  vwif_endp_type[MAX_VWIF];   /* eths when its air is captured, ethv not */
  char image[MAX_PATH_LEN];
  char startup_env[MAX_PATH_LEN];
  char vmount[MAX_SIZE_VMOUNT];
} t_topo_cnt;
typedef struct t_topo_c2c
  {
  char name[MAX_NAME_LEN];
  int endp_type;
  char dist_cloon[MAX_NAME_LEN];
  char attlan[MAX_NAME_LEN];
  int local_is_master;
  uint32_t dist_tcp_ip;
  uint16_t dist_tcp_port;
  uint32_t loc_udp_ip;
  uint32_t dist_udp_ip;
  uint16_t loc_udp_port;
  uint16_t dist_udp_port;
  int tcp_connection_peered;
  int udp_connection_peered;
  } t_topo_c2c;
typedef struct t_topo_tap
  {
  char name[MAX_NAME_LEN];
  int endp_type;
  } t_topo_tap;
typedef struct t_topo_phy
  {
  char name[MAX_NAME_LEN];
  int endp_type;
  } t_topo_phy;
typedef struct t_topo_a2b
  {
  char name[MAX_NAME_LEN];
  int endp_type0;
  int endp_type1;
  } t_topo_a2b;
/* a sat: gateway k is attachment k-1, terminal k SAT_MAX_GW+k-1 */
#define SAT_MAX_GW 4
#define SAT_MAX_ST 28
#define SAT_MAX_SIDE (SAT_MAX_GW + SAT_MAX_ST)
/* the capture of the sky of a sat, no attachment: <snf_dir>/<sat>_32 */
#define SAT_SKY_NUM SAT_MAX_SIDE
typedef struct t_topo_sat
  {
  char name[MAX_NAME_LEN];
  int gw;
  int st;
  int endp_type[SAT_MAX_SIDE];
  int sky;
  } t_topo_sat;
/* an lte or an nr: pdn k, dn k of an nr, is attachment k-1, ue k
   LTE_MAX_PDN+k-1; its cells have no attachment */
#define LTE_MAX_ENB 8
#define LTE_MAX_PDN 4
#define LTE_MAX_UE 28
#define LTE_MAX_SIDE (LTE_MAX_PDN + LTE_MAX_UE)
/* the capture of the air of an lte, no attachment: <snf_dir>/<lte>_32 */
#define LTE_SKY_NUM LTE_MAX_SIDE
typedef struct t_topo_lte
  {
  char name[MAX_NAME_LEN];
  int enb;
  int pdn;
  int ue;
  int endp_type[LTE_MAX_SIDE];
  int sky;
  int nr;
  /* the en-gnbs of an lte, EN-DC */
  int gnb;
  } t_topo_lte;
/* a Bluetooth air, the kvm of its controllers, a space between two */
#define BT_MAX_KVM 16
typedef struct t_topo_bt
  {
  char name[MAX_NAME_LEN];
  int sky;
  char kvms[BT_MAX_KVM * MAX_NAME_LEN];
  } t_topo_bt;
typedef struct t_topo_nat
  {
  char name[MAX_NAME_LEN];
  int endp_type;
  } t_topo_nat;
typedef struct t_topo_endp
{
  char name[MAX_NAME_LEN];
  int  num;
  int  type;
  t_lan_group lan;
} t_topo_endp;
typedef struct t_topo_info_phy
{
  char name[MAX_NAME_LEN];
} t_topo_info_phy;
typedef struct t_topo_info
{
  t_topo_clc clc;

  int conf_rank;
  
  int nb_cnt;
  t_topo_cnt *cnt;

  int nb_kvm;
  t_topo_kvm *kvm;

  int nb_c2c;
  t_topo_c2c *c2c;

  int nb_nat;
  t_topo_nat *nat;

  int nb_tap;
  t_topo_tap *tap;

  int nb_a2b;
  t_topo_a2b *a2b;

  int nb_sat;
  t_topo_sat *sat;

  int nb_lte;
  t_topo_lte *lte;

  int nb_bt;
  t_topo_bt *bt;

  int nb_phy;
  t_topo_phy *phy;  

  int nb_endp;
  t_topo_endp *endp;

  int nb_info_phy;
  t_topo_info_phy *info_phy;  

} t_topo_info;

typedef struct t_rx_pktbuf
{
  char rawbuf[MAX_A2D_LEN + 1];   /* a zero after the payload */
  int  offset;
  int  paylen;
  int  dido_llid;
  int  vwifi_base;
  int  vwifi_cid;
  int  type;
  int  val;
  char *payload;
} t_rx_pktbuf;

enum
  {
  bnd_rpct_min = 0,
  bnd_rpct_sigdiag_msg,
  bnd_rpct_poldiag_msg,
  bnd_rpct_cli_req,
  bnd_rpct_cli_resp,
  bnd_rpct_kil_req,
  bnd_rpct_pid_req,
  bnd_rpct_pid_resp,
  bnd_rpct_max,
  };

void rpct_send_sigdiag_msg(int llid, int tid, char *line);
void rpct_send_poldiag_msg(int llid, int tid, char *line);
void rpct_recv_sigdiag_msg(int llid, int tid, char *line);
void rpct_recv_poldiag_msg(int llid, int tid, char *line);
void rpct_send_pid_req(int llid, int tid, char *name, int num);
void rpct_recv_pid_req(int llid, int tid, char *name, int num);
void rpct_send_kil_req(int llid, int tid);
void rpct_recv_kil_req(int llid, int tid);
void rpct_send_pid_resp(int llid, int tid,
                        char *name, int num, int toppid, int pid);
void rpct_recv_pid_resp(int llid, int tid,
                        char *name, int num, int toppid, int pid);
typedef void (*t_rpct_tx)(int llid, int len, char *buf);
int  rpct_decoder(int llid, int len, char *str_rx);
void rpct_redirect_string_tx(t_rpct_tx rpc_tx);
t_rpct_tx rpct_get_string_tx(void);
void rpct_init(t_rpct_tx rpc_tx);
/* The address of the nat on its lan, the gateway of its guest. */
#define NAT_GW "10.117.0.1"
#define DEBUG_LOG_SUID    "debug_suid_power.log"

/* A debug log of a net under its bound: past LOG_BOUND its lines become
   <path>.old, the one before dropped, and it starts again, two bounds on
   disk at most. It is opened at each write. */
#define LOG_BOUND (4 * 1024 * 1024)
static inline void log_bound(const char *path)
{
  char old[MAX_PATH_LEN + 8];
  struct stat st;
  if (stat(path, &st) || (st.st_size <= LOG_BOUND))
    return;
  snprintf(old, sizeof(old), "%s.old", path);
  if (!rename(path, old))
    KTRC("%s past %d bytes, its lines now in %s", path, LOG_BOUND, old);
  else if (errno != ENOENT) /* gone with its net */
    KERR("WARNING %s past %d bytes not bounded: %s", path, LOG_BOUND,
         strerror(errno));
}
#endif

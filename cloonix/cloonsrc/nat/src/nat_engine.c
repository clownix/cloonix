/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The engine: the tap of the lan on one side; on the other a second tap, in a
   network namespace of its own, where the kernel's tcp answers the machines of
   the lan; the sockets of the host beside. What the kernel's tcp sends has its
   threads: the write of an ack to the lan is where a container sends its next
   frames, their segmentation and checksums done in that call, that of its data
   where they are cut for a container. One for two cpus, each its queue of the
   second tap, a flow always the same. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include <net/if.h>
#include <net/route.h>
#include <arpa/inet.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <linux/if_tun.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "ways.h"
#include "flow_stat.h"
#include "nat_sock.h"
#include "nat.h"

char *get_nat_name(void);

#define INNER "inner"
#define EVENTS 64
/* frames read in a row, kept until the end of the turn: what is joined or
   sent as one stays where it was read */
#define ARENA (256 * 1024)
/* room before a packet of the inner tap for the ip header of the lan */
#define HEAD_ROOM 64
#define NAT_QLEN (4 * TAP_QLEN)
#define WAYS_MAX NAT_BACK_MAX

t_nat_stats g_st;
time_t g_now;
uint8_t g_mac[6];
int g_uso;

static t_tap g_tap, g_in[WAYS_MAX];
static t_join g_in_join[WAYS_MAX];
static int g_ways = 1;
static uint8_t g_from[TAP_FIRST + ARENA + 2 * TAP_BIG_MAX];
static int g_ep, g_ready;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static char g_sock_path[MAX_PATH_LEN];
static uint8_t g_in_mac[6];

typedef struct t_dead
{
  struct t_dead *next;
  void *p;
} t_dead;
static t_dead *g_dead;

void ev_add(int fd, t_ev *ev, uint32_t events)
{
  struct epoll_event e = { .events = events, .data.ptr = ev };
  if (epoll_ctl(g_ep, EPOLL_CTL_ADD, fd, &e))
    thread_say("a descriptor cannot be watched: %s", strerror(errno));
}

void ev_del(int fd)
{
  epoll_ctl(g_ep, EPOLL_CTL_DEL, fd, NULL);
}

void ev_free(void *p)
{
  t_dead *d = (t_dead *) malloc(sizeof(t_dead));
  if (!d)
    KOUT("ERROR out of memory");
  d->p = p;
  d->next = g_dead;
  g_dead = d;
}

static void dead_free(void)
{
  t_dead *d;
  while ((d = g_dead))
    {
    g_dead = d->next;
    free(d->p);
    free(d);
    }
}

void to_guest(struct virtio_net_hdr *h, uint8_t *f, int len)
{
  struct iovec iov[2] = { { h, TAP_VHDR }, { f, len } };
  FLOW_ADD(out, 1);
  tap_tx_iov(&g_tap, iov, 2, TAP_VHDR + len);
}

void to_guest_iov(struct iovec *iov, int nb, int len)
{
  FLOW_ADD(out, nb - 2);
  tap_tx_iov(&g_tap, iov, nb, len);
}

void to_inner(struct virtio_net_hdr *h, uint8_t *f, int len, uint32_t id)
{
  int way = id % g_ways;
  memcpy(f, g_in_mac, 6);
  memcpy(f + 6, g_mac, 6);
  put16(f + 12, 0x0800);
  if (h->gso_type == VIRTIO_NET_HDR_GSO_NONE)
    tap_join_tx(&(g_in_join[way]), h, f, len);
  else
    {
    tap_join_flush(&(g_in_join[way]));
    tap_tx_big(&(g_in[way]), h, f, len);
    }
}

void to_inner_flush(void)
{
  int i;
  for (i = 0; i < g_ways; i++)
    tap_join_flush(&(g_in_join[i]));
}

static int to_group(t_pkt *p)
{
  return (p->v4 ? (p->k.p.a[12] >= 224) : (p->k.p.a[0] == 0xff));
}

static void frame_rx(struct virtio_net_hdr *h, uint8_t *f, int len)
{
  static t_say say;
  t_pkt p = { .h = h, .f = f, .len = len };
  int mine = !memcmp(f, g_mac, 6);
  if ((len < ETH_LEN) || ((!mine) && !(f[0] & 1)))
    return;
  if (lan_rx(f, len))
    return;
  if (pkt_parse(&p))
    {
    if (mine && (get16(f + 12) == 0x0800) && (len >= ETH_LEN + 20) &&
        (get16(f + ETH_LEN + 6) & 0x3fff) && say_due(&say))
      thread_say("the fragments of an ip packet are not taken");
    return;
    }
  if ((p.proto == IPPROTO_UDP) && lan_dhcp(&p))
    return;
  if ((p.proto == IPPROTO_ICMPV6) && lan_icmp6(&p))
    return;
  if ((!mine) || to_group(&p))
    return;
  lan_learn(&(p.k.g), f + 6);
  lan_spoke(&(p.k.g));
  if (p.proto == IPPROTO_TCP)
    tcp_from_guest(&p);
  else if (p.proto == IPPROTO_UDP)
    udp_from_guest(&p);
  else if (p.proto == (p.v4 ? IPPROTO_ICMP : IPPROTO_ICMPV6))
    icmp_from_guest(&p);
}

static void tap_cb(void *arg, uint32_t events)
{
  struct virtio_net_hdr h[TAP_BURST];
  uint8_t *f = g_from + TAP_FIRST;
  int i, len;
  (void) arg;
  (void) events;
  for (i = 0; (i < TAP_BURST) && (f < g_from + ARENA); i++)
    {
    len = tap_rx_big(&g_tap, &(h[i]), f, TAP_BIG_MAX);
    if (len == 0)
      break;
    frame_rx(&(h[i]), f, len);
    /* a large one is written or sent at once */
    f += h[i].gso_type ? 0 : TAP_NEXT(len);
    }
  to_inner_flush();
  udp_flush();
}

static void *back_loop(void *data)
{
  static uint8_t buf[WAYS_MAX][HEAD_ROOM + TAP_BIG_MAX];
  int i, len, way = (int) ((t_tap *) data - g_in);
  uint8_t *f = buf[way] + HEAD_ROOM;
  struct pollfd p = { .fd = g_in[way].fd, .events = POLLIN };
  struct virtio_net_hdr h;
  flow_thread("nat-back", way);
  for (;;)
    {
    flow_turn();
    poll(&p, 1, 1000);
    for (i = 0; i < 4 * TAP_BURST; i++)
      {
      len = tap_rx_big(&(g_in[way]), &h, f, TAP_BIG_MAX);
      if (len == 0)
        break;
      tcp_from_inner(&h, f, len);
      }
    }
  return NULL;
}

static void plug_cb(void *arg, uint32_t events)
{
  (void) arg;
  (void) events;
  if (tap_plugged(&g_tap))
    lan_told();
}

static void ended_cb(void *arg, uint32_t events)
{
  (void) arg;
  (void) events;
  relay_ended();
}

/* the segments sent again by the tcp of this namespace: of the two lines
   "Tcp:", names then values */
static void sent_again(void)
{
  static int fd = -1;
  char buf[4096], *names, *vals, *p;
  int n, i;
  if (fd < 0)
    fd = open("/proc/thread-self/net/snmp", O_RDONLY | O_CLOEXEC);
  n = (fd < 0) ? 0 : (int) pread(fd, buf, sizeof(buf) - 1, 0);
  if (n <= 0)
    return;
  buf[n] = 0;
  names = strstr(buf, "\nTcp: ");
  vals = names ? strstr(names + 1, "\nTcp: ") : NULL;
  p = names ? strstr(names, " RetransSegs") : NULL;
  if ((!vals) || (!p) || (p > vals))
    return;
  for (i = 0; names <= p; names++)
    i += (*names == ' ');
  for (vals += 5; i && *vals; vals++)
    i -= (*vals == ' ');
  ST_ADD(sent_again, strtoull(vals, NULL, 10) - g_st.sent_again);
}

static void tick(void)
{
  tcp_tick();
  udp_tick();
  icmp_tick();
  host_tick();
  lan_tick(host_published());
  sent_again();
}

static void inner_ioctl(int s, unsigned long req, void *arg, const char *what)
{
  if (ioctl(s, req, arg))
    KOUT("ERROR the tap of the tcp: %s: %s", what, strerror(errno));
}

/* the tap of the kernel's tcp: 10.80.0.1, the machines of the lan behind it
   each tcp under an address of its own of 10.64.0.0/12 */
static void inner_open(void)
{
  struct rtentry rt;
  struct ifreq r;
  struct sockaddr_in *a;
  int i, s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (s < 0)
    KOUT("ERROR socket: %s", strerror(errno));
  g_ways = (int) sysconf(_SC_NPROCESSORS_ONLN);
  g_ways = (g_ways < 1) ? 1 : ((g_ways > WAYS_MAX) ? WAYS_MAX : g_ways);
  tap_open_ways(g_in, g_ways, "/proc/thread-self/ns/net", INNER,
                "the tcp of the nat", NAT_QLEN);
  for (i = 0; i < g_ways; i++)
    g_in_join[i].tap = &(g_in[i]);
  memset(&r, 0, sizeof(r));
  strncpy(r.ifr_name, "lo", IFNAMSIZ - 1);
  r.ifr_flags = IFF_UP;
  inner_ioctl(s, SIOCSIFFLAGS, &r, "lo up");
  strncpy(r.ifr_name, INNER, IFNAMSIZ - 1);
  a = (struct sockaddr_in *) &(r.ifr_addr);
  a->sin_family = AF_INET;
  a->sin_addr.s_addr = inet_addr("10.80.0.1");
  inner_ioctl(s, SIOCSIFADDR, &r, "address");
  a->sin_addr.s_addr = inet_addr("255.255.255.255");
  inner_ioctl(s, SIOCSIFNETMASK, &r, "mask");
  r.ifr_mtu = NAT_MTU;
  inner_ioctl(s, SIOCSIFMTU, &r, "mtu");
  r.ifr_flags = IFF_UP | IFF_NOARP;
  inner_ioctl(s, SIOCSIFFLAGS, &r, "up");
  memset(&rt, 0, sizeof(rt));
  a = (struct sockaddr_in *) &(rt.rt_dst);
  a->sin_family = AF_INET;
  a->sin_addr.s_addr = inet_addr("10.64.0.0");
  a = (struct sockaddr_in *) &(rt.rt_genmask);
  a->sin_family = AF_INET;
  a->sin_addr.s_addr = inet_addr("255.240.0.0");
  rt.rt_flags = RTF_UP;
  rt.rt_dev = INNER;
  inner_ioctl(s, SIOCADDRT, &rt, "route");
  inner_ioctl(s, SIOCGIFHWADDR, &r, "mac");
  memcpy(g_in_mac, r.ifr_hwaddr.sa_data, 6);
  close(s);
}

/* a setting of the kernel's tcp of the nat */
static void inner_set(const char *name, const char *val)
{
  char path[MAX_PATH_LEN];
  int fd;
  snprintf(path, sizeof(path), "/proc/sys/net/ipv4/%s", name);
  fd = open(path, O_WRONLY | O_CLOEXEC);
  if ((fd < 0) || (write(fd, val, strlen(val)) < 0))
    thread_say("%s not set to %s: %s", path, val, strerror(errno));
  if (fd >= 0)
    close(fd);
}

/* not the time of the day, that somebody may set; to a tick of the kernel */
static time_t now(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
  return ts.tv_sec;
}

static void *engine_loop(void *data)
{
  static t_ev tap_ev = { .cb = tap_cb }, ended_ev = { .cb = ended_cb };
  static t_ev plug_ev = { .cb = plug_cb };
  struct epoll_event ev[EVENTS];
  time_t last = 0, t_now;
  pthread_t t;
  t_ev *e;
  int i, n;
  (void) data;
  flow_thread("nat-engine", -1);
  if (unshare(CLONE_NEWNET))
    KOUT("ERROR no network namespace for the tcp of the nat: %s",
         strerror(errno));
  inner_open();
  /* a path of a smaller mtu behind the lan, found by the tcp itself */
  inner_set("tcp_mtu_probing", "1");
  g_ep = epoll_create1(EPOLL_CLOEXEC);
  if (g_ep < 0)
    KOUT("ERROR epoll: %s", strerror(errno));
  g_now = now();
  lan_init();
  tcp_init();
  /* a thread is born in the namespace of its maker */
  for (i = 0; i < g_ways; i++)
    if (pthread_create(&t, NULL, back_loop, &(g_in[i])))
      KOUT("ERROR a thread of the way back cannot start: %s",
           strerror(errno));
  pthread_mutex_lock(&g_lock);
  g_ready = 1;
  pthread_cond_signal(&g_cond);
  pthread_mutex_unlock(&g_lock);
  ev_add(g_tap.fd, &tap_ev, EPOLLIN);
  ev_add(relay_ended_fd(), &ended_ev, EPOLLIN);
  if (g_tap.plug_fd >= 0)
    ev_add(g_tap.plug_fd, &plug_ev, EPOLLIN);
  for (;;)
    {
    flow_turn();
    n = epoll_wait(g_ep, ev, EVENTS, host_connect(g_sock_path) ? 500 : 20);
    flow_step(step_work);
    /* written each second only: the back threads read it at each frame */
    t_now = now();
    if (t_now != g_now)
      __atomic_store_n(&g_now, t_now, __ATOMIC_RELAXED);
    for (i = 0; i < n; i++)
      {
      e = (t_ev *) ev[i].data.ptr;
      if (e->cb)
        e->cb(e->arg, ev[i].events);
      }
    if (g_now != last)
      {
      last = g_now;
      tick();
      }
    dead_free();
    }
  return NULL;
}

int nat_engine_linked(void)
{
  return host_linked();
}

/* one of its own for every nat, the same after a restart */
static void mac_make(const char *seed)
{
  uint64_t h = 0xcbf29ce484222325ULL;
  for (; *seed; seed++)
    h = (h ^ (uint8_t) *seed) * 0x100000001b3ULL;
  memcpy(g_mac, &h, 6);
  g_mac[0] = 0x02;
}

/* root still there: the tap of the lan opened, then the thread in its own
   namespace; back when root is not needed any more */
void nat_engine_start(char *netns, char *tap, char *sock_path)
{
  char who[2 * MAX_NAME_LEN];
  struct rlimit rl;
  pthread_t t;
  snprintf(g_sock_path, sizeof(g_sock_path), "%s", sock_path);
  mac_make(sock_path);
  signal(SIGPIPE, SIG_IGN);
  if (!getrlimit(RLIMIT_NOFILE, &rl))
    {
    rl.rlim_cur = rl.rlim_max;
    setrlimit(RLIMIT_NOFILE, &rl);
    }
  snprintf(who, sizeof(who), "nat %s", get_nat_name());
  tap_open_ways(&g_tap, 1, netns, tap, who, NAT_QLEN);
  g_uso = g_tap.uso;
  tap_plug_open(&g_tap, netns);
  tap_beat_start();
  relay_start();
  if (pthread_create(&t, NULL, engine_loop, NULL))
    KOUT("ERROR the engine cannot start: %s", strerror(errno));
  pthread_mutex_lock(&g_lock);
  while (!g_ready)
    pthread_cond_wait(&g_cond, &g_lock);
  pthread_mutex_unlock(&g_lock);
}

void nat_stat(char *buf, int len)
{
#define ST(n) #n " %llu "
#define SV(n) \
  (unsigned long long) __atomic_load_n(&(g_st.n), __ATOMIC_RELAXED)
  snprintf(buf, len, ST(tcp_open) ST(tcp_all) ST(tcp_refused) ST(udp_open)
           ST(udp_all) ST(udp_rx) ST(udp_tx) ST(udp_sends) ST(udp_reads)
           ST(sock_waits) ST(to_host) ST(to_guest) ST(host_full)
           ST(guest_full) ST(sent_again) "tap_lost %llu",
           SV(tcp_open), SV(tcp_all), SV(tcp_refused), SV(udp_open),
           SV(udp_all), SV(udp_rx), SV(udp_tx), SV(udp_sends), SV(udp_reads),
           SV(sock_waits), SV(to_host), SV(to_guest), SV(host_full),
           SV(guest_full), SV(sent_again), g_tap.lost);
}

/* the nat: any frames of a machine into it, any packets of its inner tcp
   back, between them the tcp, udp and pings it opens; no socket of the host
   is real. What it writes on the lan and to its tcp must be frames of the
   right length with right checksums when they came so. */
/* build: -ICLOONSRC/nat/src -Wl,-z,muldefs */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/uio.h>

static int fake_connect(int fd, const struct sockaddr *a, socklen_t l);
static int fake_getsockopt(int fd, int lv, int o, void *v, socklen_t *l);
static ssize_t fake_sendmsg(int fd, const struct msghdr *m, int f);
static ssize_t fake_send(int fd, const void *b, size_t n, int f);
static int fake_bind(int fd, const struct sockaddr *a, socklen_t l);
static int fake_recvmmsg(int fd, struct mmsghdr *m, unsigned int nb, int f,
                         struct timespec *t);
static ssize_t fake_recvmsg(int fd, struct msghdr *m, int f);
#include "nat_pkt.c"
#undef BUCKETS
#include "nat_lan.c"
#undef BUCKETS
#undef FIN
#define connect fake_connect
#define getsockopt fake_getsockopt
#define sendmsg fake_sendmsg
#define send fake_send
#define bind fake_bind
#define recvmmsg fake_recvmmsg
#define recvmsg fake_recvmsg
#define hash_of tcp_hash_of
#define flow_find tcp_flow_find
#define flow_new tcp_flow_new
#define flow_free tcp_flow_free
#define g_nb tcp_g_nb
#include "nat_tcp.c"
#undef BUCKETS
#undef FLOWS_MAX
#undef flow_find
#undef flow_new
#undef flow_free
#undef g_nb
#define flow_find udp_flow_find
#define flow_new udp_flow_new
#define flow_free udp_flow_free
#define g_nb udp_g_nb
#include "nat_udp.c"
#undef g_nb
#undef IDLE_SECS
#undef DATA_MAX
#define g_nb ping_g_nb
#include "nat_icmp.c"

t_nat_stats g_st;
time_t g_now = 1000;
uint8_t g_mac[6] = { 2, 1, 2, 3, 4, 5 };
int g_uso = 1;
t_nat_info g_info;
static int g_err, g_valid;

static void bad(const char *what, int len)
{
  fprintf(stderr, "ERROR %s, %d bytes\n", what, len);
  abort();
}

static int fake_connect(int fd, const struct sockaddr *a, socklen_t l)
{
  (void) fd; (void) a; (void) l;
  errno = EINPROGRESS;
  return -1;
}
static int fake_getsockopt(int fd, int lv, int o, void *v, socklen_t *l)
{
  (void) fd; (void) lv; (void) o; (void) l;
  *(int *) v = g_err;
  return 0;
}
static ssize_t fake_sendmsg(int fd, const struct msghdr *m, int f)
{
  size_t i, n = 0;
  (void) fd; (void) f;
  for (i = 0; i < m->msg_iovlen; i++)
    n += m->msg_iov[i].iov_len;
  if (n > 65507)
    bad("a datagram too long", (int) n);
  errno = g_err;
  return g_err ? -1 : (ssize_t) n;
}
static ssize_t fake_send(int fd, const void *b, size_t n, int f)
{
  (void) fd; (void) b; (void) f;
  return (ssize_t) n;
}
static int fake_bind(int fd, const struct sockaddr *a, socklen_t l)
{
  (void) fd; (void) a; (void) l;
  return 0;
}
/* what the host answers to a machine: from its peer, of any size, joined by
   the kernel or not */
static const uint8_t *g_in_d;
static size_t g_in_size_left;
static struct sockaddr_storage g_from;
static int fake_recvmmsg(int fd, struct mmsghdr *m, unsigned int nb, int f,
                         struct timespec *t)
{
  struct cmsghdr *c;
  int i, n, size;
  (void) fd; (void) f; (void) t;
  for (i = 0; (i < (int) nb) && (g_in_size_left >= 3); i++)
    {
    n = (g_in_d[0] & 1) ? 1400 : (g_in_d[1] << 8 | g_in_d[2]) % 65508;
    size = (g_in_d[0] & 2) ? 1 + g_in_d[2] * 8 : 0;
    memcpy(m[i].msg_hdr.msg_name, &g_from, sizeof(g_from));
    memset(m[i].msg_hdr.msg_iov[0].iov_base, g_in_d[1], n);
    m[i].msg_len = n;
    if (size)
      {
      c = CMSG_FIRSTHDR(&(m[i].msg_hdr));
      c->cmsg_level = SOL_UDP;
      c->cmsg_type = UDP_GRO;
      c->cmsg_len = CMSG_LEN(sizeof(int));
      memcpy(CMSG_DATA(c), &size, sizeof(size));
      }
    else
      m[i].msg_hdr.msg_controllen = 0;
    g_in_d += 3;
    g_in_size_left -= 3;
    }
  return i ? i : -1;
}
static ssize_t fake_recvmsg(int fd, struct msghdr *m, int f)
{
  struct sock_extended_err e;
  struct cmsghdr *c;
  (void) fd; (void) f;
  if (g_in_size_left < 4)
    return -1;
  memset(&e, 0, sizeof(e));
  e.ee_errno = (g_in_d[0] & 1) ? EMSGSIZE : EHOSTUNREACH;
  e.ee_origin = g_in_d[1] & 3;
  e.ee_type = 3;
  e.ee_code = g_in_d[2] & 15;
  memcpy(m->msg_name, &g_from, sizeof(g_from));
  c = CMSG_FIRSTHDR(m);
  c->cmsg_level = IPPROTO_IP;
  c->cmsg_type = IP_RECVERR;
  c->cmsg_len = CMSG_LEN(sizeof(e));
  memcpy(CMSG_DATA(c), &e, sizeof(e));
  m->msg_controllen = c->cmsg_len;
  memset(m->msg_iov[0].iov_base, 1, m->msg_iov[0].iov_len);
  f = g_in_d[3] * 2;
  g_in_d += 4;
  g_in_size_left -= 4;
  return f;
}
int say_due(t_say *s) { (void) s; return 1; }
void thread_say(const char *fmt, ...) { (void) fmt; }
void ev_add(int fd, t_ev *ev, uint32_t e) { (void) fd; (void) ev; (void) e; }
void ev_del(int fd) { (void) fd; }
static void *g_free[70000];
static int g_nb_free;
void ev_free(void *p)
{
  if (g_nb_free == 70000)
    bad("too much freed", 0);
  g_free[g_nb_free++] = p;
}
int host_sock(int kind) { return (kind & 1) && (g_now & 1) ? -1 : dup(0); }
uint32_t host_dns(uint32_t ip) { return (g_now & 2) ? ip + 1 : ip; }
void sock_reset(int fd) { close(fd); }
void relay_add(int in, int out, uint32_t id)
{
  (void) id;
  close(in);
  close(out);
}
void to_inner_flush(void) { }

/* a frame whole: its lengths, its checksums when none is left to do */
static void look(struct virtio_net_hdr *h, uint8_t *f, int len, int tcp_ok)
{
  t_pkt p = { .h = h, .f = f, .len = len };
  uint8_t *l4;
  int n;
  if (get16(f + 12) == 0x0806)
    return;
  if (pkt_parse(&p))
    {
    if ((p.proto != 44) && !(get16(f + 20) & 0x3fff))
      bad("not a packet", len);
    return;
    }
  if ((p.end != len) && (len > 60))
    bad("a wrong length", len);
  if (p.v4 && (sum_fold(sum_add(0, f + p.l3, 20)) != 0xffff))
    bad("a wrong ip checksum", len);
  if (p.proto == 44)
    return;
  l4 = f + p.l4;
  n = p.end - p.l4;
  if (h->flags & VIRTIO_NET_HDR_F_NEEDS_CSUM)
    {
    uint16_t c;
    memcpy(&c, l4 + ((p.proto == 6) ? 16 : 6), 2);
    if ((h->csum_start != p.l4) ||
        (sum_fold(pkt_pseudo(&(p.k), p.proto, n)) != c))
      bad("a wrong pseudo header", len);
    }
  else if ((p.proto != 6) || tcp_ok)
    {
    uint64_t s = (p.proto == 1) ? 0 : pkt_pseudo(&(p.k), p.proto, n);
    if (sum_fold(sum_add(s, l4, n)) != 0xffff)
      bad("a wrong checksum", len);
    }
}

void to_guest(struct virtio_net_hdr *h, uint8_t *f, int len)
{
  look(h, f, len, g_valid);
}

void to_guest_iov(struct iovec *iov, int nb, int len)
{
  int i, n = 0;
  for (i = 0; i < nb; i++)
    n += (int) iov[i].iov_len;
  if (n != len)
    bad("a wrong sum of pieces", n);
}

void to_inner(struct virtio_net_hdr *h, uint8_t *f, int len, uint32_t id)
{
  (void) id;
  put16(f + 12, 0x0800);
  look(h, f, len, g_valid);
}

/* its checksums made right, a machine that means well */
static void mend(t_pkt *p)
{
  uint8_t *l4 = p->f + p->l4;
  int n = p->end - p->l4;
  if ((p->proto != 6) || (n < 20))
    return;
  l4[16] = l4[17] = 0;
  sum_put(l4 + 16, sum_end(pkt_pseudo(&(p->k), 6, n), l4, n));
  g_valid = 1;
}

static void lan_frame(uint8_t *f, int len, int kind)
{
  struct virtio_net_hdr h;
  t_pkt p = { .h = &h, .f = f, .len = len };
  memset(&h, 0, sizeof(h));
  if ((len < ETH_LEN) || lan_rx(f, len) || pkt_parse(&p))
    return;
  if ((p.proto == IPPROTO_UDP) && lan_dhcp(&p))
    return;
  if ((p.proto == IPPROTO_ICMPV6) && lan_icmp6(&p))
    return;
  if (kind & 1)
    mend(&p);
  if ((kind & 6) == 6)
    {
    h.gso_type = (p.proto == 17) ? 5 : p.v4 ? 1 : 4;
    h.gso_size = 100;
    h.flags = 1;
    }
  lan_learn(&(p.k.g), f + 6);
  if (p.proto == IPPROTO_TCP)
    tcp_from_guest(&p);
  else if (p.proto == IPPROTO_UDP)
    {
    udp_from_guest(&p);
    udp_flush();
    }
  else if (p.proto == (p.v4 ? IPPROTO_ICMP : IPPROTO_ICMPV6))
    icmp_from_guest(&p);
}

/* the inner tcp to one of the tcp there are */
static void inner_frame(uint8_t *f, int len, int kind)
{
  struct virtio_net_hdr h;
  uint8_t *ip = f + ETH_LEN, *th = ip + 20;
  t_key k;
  int n = len - ETH_LEN - 20;
  if (n < 20)
    return;
  memset(&h, 0, sizeof(h));
  put16(f + 12, 0x0800);
  ip[0] = 0x45;
  ip[9] = 6;
  put16(ip + 2, 20 + n);
  put32(ip + 16, ID_NET | ((g_next_id + IDS - (kind & 3)) % IDS));
  memset(&k, 0, sizeof(k));
  addr_set4(&(k.g), 0);
  addr_set4(&(k.p), 0);
  memcpy(k.g.a + 12, ip + 12, 4);
  memcpy(k.p.a + 12, ip + 16, 4);
  th[16] = th[17] = 0;
  sum_put(th + 16, sum_end(pkt_pseudo(&k, 6, n), th, n));
  g_valid = 1;
  tcp_from_inner(&h, f, len);
}

/* a frame of a machine with right headers round the n bytes at d */
static int build(uint8_t *f, int what, const uint8_t *d, int n)
{
  static const uint16_t port[4] = { 80, 53, 1234, 40000 };
  static const uint8_t proto[8] = { 0, 0, 6, 6, 17, 17, 1, 58 };
  int v4 = !(what & 1), a = n ? d[0] : 0, bytes = n;
  uint8_t mac[6] = { 2, 9, 9, 9, 9, (uint8_t) (a & 3) }, *l4;
  t_key k;
  if (what == 1)
    {
    put16(f + 12, 0x0806);
    put16(f + 16, 0x0800);
    memcpy(f + 18, d, (n > 24) ? 24 : n);
    if (a & 4)
      memcpy(f + 38, g_gw4.a + 12, 4);
    return 60;
    }
  /* pkt_head writes for a machine: the two sides turned */
  memset(&k, 0, sizeof(k));
  if (v4)
    {
    addr_set4(&(k.p), htonl(0x0a750000 | (10 + ((a >> 2) & 1))));
    k.g = g_gw4;
    if (a & 8)
      addr_set4(&(k.g), htonl(0x08080800 | (a >> 4)));
    }
  else
    {
    memset(&(k.p), 0x20, 16);
    k.p.a[15] = (uint8_t) (a & 7);
    k.g = g_gw6;
    if (a & 8)
      memset(&(k.g), 0x24, 16);
    }
  if (what >= 6)
    v4 = (what == 6);
  l4 = pkt_head(f, &k, g_mac, proto[what], bytes);
  memcpy(f + 6, mac, 6);
  memcpy(l4, d, n);
  if ((what < 6) && (n >= 8))
    {
    put16(l4, port[d[1] & 3]);
    put16(l4 + 2, port[(d[1] >> 2) & 3]);
    if (proto[what] == 17)
      {
      put16(l4 + 4, n);
      if ((d[1] >> 4) == 1)
        {
        put16(l4 + 2, v4 ? 67 : 547);
        if (v4 && (n >= 8 + 240))
          {
          l4[8] = l4[9] = 1;
          l4[10] = 6;
          put32(l4 + 8 + 236, 0x63825363);
          }
        }
      }
    else if ((n >= 20) && !(d[1] & 0x80))
      {
      l4[12] = (uint8_t) (0x50 + ((d[1] >> 1) & 0x30));
      if (d[1] & 0x10)
        l4[13] = 2;
      }
    }
  else if (n >= 2)
    {
    static const uint8_t t4[4] = { 8, 0, 3, 8 };
    static const uint8_t t6[8] = { 128, 133, 135, 136, 135, 133, 143, 1 };
    l4[0] = (what == 6) ? t4[d[1] & 3] : t6[d[1] & 7];
    if ((l4[0] == 135) && (n >= 24) && (d[1] & 8))
      memcpy(l4 + 8, g_gw6.a, 16);
    }
  return (int) (l4 - f) + n;
}

/* the host: answers and errors of a socket, a peer of a published port */
static void host_side(const uint8_t *d, int n)
{
  t_udps *s = NULL;
  static t_udps pub = { .port = 5000, .v4 = 1, .flows = 1 };
  int i, at = n ? d[0] * 64 : 0;
  struct sockaddr_in *a4 = (struct sockaddr_in *) &g_from;
  t_udpf *fl = NULL;
  if (n < 2)
    return;
  for (i = 0; (i < BUCKETS) && !fl; i++)
    fl = g_flow[(at + i) % BUCKETS];
  g_in_d = d + 2;
  g_in_size_left = n - 2;
  if (fl)
    {
    s = fl->s;
    g_from = fl->to;
    sock_cb(s, (d[1] & 1) ? EPOLLERR : EPOLLIN);
    }
  memset(&g_from, 0, sizeof(g_from));
  a4->sin_family = AF_INET;
  a4->sin_port = htons(d[1]);
  a4->sin_addr.s_addr = (d[1] & 2) ? htonl(INADDR_LOOPBACK) : d[0];
  g_in_d = d + 2;
  g_in_size_left = n - 2;
  if (d[1] & 4)
    sock_cb(&pub, EPOLLIN);
  if (d[1] & 8)
    {
    pub_one(dup(0), &g_from, 80);
    if (g_id[g_next_id] && (d[1] & 16))
      in_cb(g_id[g_next_id], 0);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t size)
{
  static int ready;
  uint8_t *f;
  t_flow *fl;
  int len, kind;
  if (!ready)
    {
    lan_init();
    g_info.nb4 = g_info.nb6 = NAT_DNS_MAX;
    memset(g_info.dns4, 0x09, sizeof(g_info.dns4));
    memset(g_info.addr6, 0x20, 16);
    memset(g_info.dns6, 0x26, sizeof(g_info.dns6));
    strcpy(g_info.search, "home.lan example.org");
    ready = 1;
    }
  while (size >= 4)
    {
    kind = d[0];
    len = d[1] * 8 + (d[2] & 7);
    if (len > (int) size - 3)
      len = (int) size - 3;
    f = calloc(1, 256 + len);
    memcpy(f + 64, d + 3, len);
    g_valid = 0;
    g_err = (d[2] & 0x40) ? ECONNREFUSED : 0;
    if (kind & 0x80)
      inner_frame(f + 64, len, kind);
    else if ((kind & 0x18) == 0x18)
      host_side(d + 3, len);
    else
      {
      /* of its very size, for the sanitizer */
      int n = (d[2] & 0x38) ? build(f + 64, (d[2] >> 3) & 7, d + 3, len) : len;
      uint8_t *g = malloc(n ? n : 1);
      memcpy(g, f + 64, n);
      lan_frame(g, n, kind);
      free(g);
      }
    free(f);
    /* a SYN held came maybe with a wrong checksum */
    g_valid = 0;
    fl = g_id[g_next_id];
    if (fl && (fl->state == st_connect) && (kind & 0x40))
      out_cb(fl, 0);
    if (kind & 0x20)
      {
      g_now += 40;
      tcp_socks(4);
      tcp_tick();
      udp_tick();
      icmp_tick();
      }
    while (g_nb_free)
      free(g_free[--g_nb_free]);
    d += 3 + len;
    size -= 3 + len;
    }
  return 0;
}

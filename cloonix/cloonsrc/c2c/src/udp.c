/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The udp socket of the c2c is made and bound by proxymous on the host and
   handed over here (SCM_RIGHTS on the datagram pair of the c2c): the frames
   go from this process to the peer, no relay. Proxymous then says the peer
   address and the path mtu on the same pair. Df is set on the socket: a
   frame that does not fit the path goes in chunks (c2c_wire.c). One socket, a
   thread a direction: four other ways were slower on true machines (todo.rst).
   The thread to the peer has the send side, the thread from the peer the
   receive side (ways.h); the loop has the pair, the probes and the opening
   of the socket, under ways_lock. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/udp.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/sockios.h>
#include <linux/sock_diag.h>
#include <sys/un.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <linux/capability.h>

#include "io_clownix.h"
#include "util_sock.h"
#include "ways.h"
#include "flow_stat.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "rxtx.h"
#include "udp.h"
#include "c2c_wire.h"
#include "packet_mss_clamp.h"

void reply_probe_udp(uint8_t probe_idx);
char *get_c2c_name(void);

#define FD_REQ   "cloonix_c2c_udp_fd"
#define MTU_REQ  "cloonix_c2c_mtu_req"
/* the mtu before proxymous says it, and after a send refused for its size */
#define MTU_SAFE 1280

/* a send waits no longer for room */
#define SEND_WAIT_US 20000

/* the pair of the c2c: the end of proxymous, this one */
static struct sockaddr_un g_far = { .sun_family = AF_UNIX }, g_near;
static int g_fd_unix = -1;
static int g_fd_udp = -1;
static int g_llid_unix;
/* the loop and the thread from the peer: a byte to it says that the socket
   changed, one from it is the index of a probe of the peer */
static int g_wake[2] = { -1, -1 };
static int g_traffic_mngt;
static struct sockaddr_in g_peer;
static int g_peer_known;
static int g_mtu;
static int g_mtu_said;
static int g_payload_max;
static t_c2c_rx g_rx;
static uint64_t g_win_start;
static unsigned long g_nb_full, g_nb_no_peer, g_nb_too_big, g_nb_foreign;
static unsigned long g_nb_unreach;

/* said: the mtu proxymous read on the route, a drop of it is told */
static void set_mtu(int mtu, int said)
{
  if (mtu < 576)
    mtu = 576;
  if (mtu > C2C_FRAME_MAX + C2C_HDR + C2C_IP_UDP)
    mtu = C2C_FRAME_MAX + C2C_HDR + C2C_IP_UDP;
  if (said)
    {
    if (g_mtu_said && (mtu < g_mtu_said))
      KERR("WARNING %s: path mtu to the peer down from %d to %d: frames "
           "over %d bytes go in chunks, the tcp mss lowered to fit",
           get_c2c_name(), g_mtu_said, mtu, mtu - C2C_IP_UDP - C2C_HDR);
    g_mtu_said = mtu;
    }
  if (mtu == g_mtu)
    return;
  g_mtu = mtu;
  g_payload_max = mtu - C2C_IP_UDP - C2C_HDR;
  packet_mss_clamp_frame_max(g_payload_max);
}

static int to_proxymous(char *msg)
{
  if (sendto(g_fd_unix, msg, strlen(msg) + 1, 0, (struct sockaddr *) &g_far,
             sizeof(g_far)) < 0)
    {
    static t_say last;
    if (say_due(&last))
      thread_say("%s not sent to proxymous: %s", msg, strerror(errno));
    return -1;
    }
  return 0;
}

/* CAP_NET_ADMIN only: permitted if keep, effective if on */
static int net_admin(int keep, int on)
{
  struct __user_cap_header_struct hdr;
  struct __user_cap_data_struct data[2];
  memset(&hdr, 0, sizeof(hdr));
  memset(data, 0, sizeof(data));
  hdr.version = _LINUX_CAPABILITY_VERSION_3;
  if (keep)
    data[0].permitted = 1U << CAP_NET_ADMIN;
  if (on)
    data[0].effective = 1U << CAP_NET_ADMIN;
  return (int) syscall(SYS_capset, &hdr, data);
}

/* root goes, CAP_NET_ADMIN is kept, not effective, for udp_opts */
void udp_drop_root(void)
{
  if (prctl(PR_SET_KEEPCAPS, 1, 0, 0, 0))
    KERR("WARNING %s: PR_SET_KEEPCAPS: %s", get_c2c_name(), strerror(errno));
  cloonix_drop_root();
  prctl(PR_SET_KEEPCAPS, 0, 0, 0, 0);
  if (getuid() && net_admin(1, 0))
    KERR("WARNING %s: CAP_NET_ADMIN not kept, the udp buffers will not be "
         "forced: %s", get_c2c_name(), strerror(errno));
}

/* a thread is born with the capabilities of its maker, it uses none */
void udp_caps_drop(void)
{
  if (getuid() && net_admin(0, 0))
    thread_say("CAP_NET_ADMIN left to a thread: %s", strerror(errno));
}

/* forced past rmem_max/wmem_max, then no capability is left */
static void udp_opts(int fd)
{
  int sz = 4 * 1024 * 1024, rcv, snd, err, on = 1;
  struct timeval tv = { 0, SEND_WAIT_US };
  if (setsockopt(fd, SOL_UDP, UDP_GRO, &on, sizeof(on)))
    KERR("WARNING %s: UDP_GRO: %s, its datagrams are read one by one",
         get_c2c_name(), strerror(errno));
  if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)))
    KERR("WARNING %s: a send to the peer may wait for ever: %s",
         get_c2c_name(), strerror(errno));
  if (getuid())
    net_admin(1, 1);
  err = sock_bufs_set(fd, sz, &rcv, &snd);
  if (getuid() && net_admin(0, 0))
    KERR("WARNING %s: CAP_NET_ADMIN not dropped: %s", get_c2c_name(),
         strerror(errno));
  if (err)
    KERR("WARNING %s: udp socket buffers of %d bytes in, %d out, %d asked: "
         "%s", get_c2c_name(), rcv, snd, sz, strerror(err));
}

/* One datagram from proxymous: the udp socket, the peer, the mtu. */
static int unix_rx_one(int fd)
{
  char buf[MAX_PATH_LEN], cbuf[CMSG_SPACE(sizeof(int))];
  struct msghdr msg;
  struct iovec iov;
  struct cmsghdr *cm;
  unsigned int ip;
  unsigned short port;
  int len, mtu, got = -1;
  memset(&msg, 0, sizeof(msg));
  memset(buf, 0, sizeof(buf));
  iov.iov_base = buf;
  iov.iov_len = sizeof(buf) - 1;
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = cbuf;
  msg.msg_controllen = sizeof(cbuf);
  len = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
  if (len < 0)
    return ((errno == EAGAIN) || (errno == EINTR)) ? 0 : -1;
  for (cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm))
    if ((cm->cmsg_level == SOL_SOCKET) && (cm->cmsg_type == SCM_RIGHTS))
      memcpy(&got, CMSG_DATA(cm), sizeof(int));
  if (got >= 0)
    {
    if (g_fd_udp >= 0)
      close(got);
    else
      {
      udp_opts(got);
      __atomic_store_n(&g_fd_udp, got, __ATOMIC_RELEASE);
      }
    }
  else if (sscanf(buf, "cloonix_c2c_peer %x %hu %d", &ip, &port, &mtu) == 3)
    {
    memset(&g_peer, 0, sizeof(g_peer));
    g_peer.sin_family = AF_INET;
    g_peer.sin_addr.s_addr = htonl(ip);
    g_peer.sin_port = htons(port);
    g_peer_known = 1;
    set_mtu(mtu, 1);
    }
  else if (sscanf(buf, "cloonix_c2c_mtu %d", &mtu) == 1)
    set_mtu(mtu, 1);
  else
    KERR("WARNING %s: from proxymous, not understood: %.40s",
         get_c2c_name(), buf);
  return 1;
}

static int unix_rx_cb(int llid, int fd)
{
  int i, r, result = 0;
  ways_lock();
  for (i = 0; i < 8; i++)
    {
    r = unix_rx_one(fd);
    if (r <= 0)
      break;
    result = r;
    }
  ways_unlock();
  return result;
}

static void not_sent(int err, int nb)
{
  static t_say last_full, last_unreach;
  if ((err == EAGAIN) || (err == ENOBUFS))
    {
    int queued = -1;
    g_nb_full += nb;
    FLOW_ADD(full, nb);
    if (say_due(&last_full))
      {
      ioctl(g_fd_udp, SIOCOUTQ, &queued);
      thread_say("the udp socket to the peer stays full (%s, %d bytes "
                 "queued), %lu datagrams dropped so far", strerror(err),
                 queued, g_nb_full);
      }
    }
  else
    {
    g_nb_unreach += nb;
    if (say_due(&last_unreach))
      thread_say("a send to the peer failed: %s, %lu datagrams so far",
                 strerror(err), g_nb_unreach);
    }
}

static int send_one(uint8_t *dgram, int len)
{
  if (sendto(g_fd_udp, dgram, len, 0, (struct sockaddr *) &g_peer,
             sizeof(g_peer)) == len)
    return 0;
  return errno;
}

static void out_now(uint8_t *dgram, int len)
{
  int err = send_one(dgram, len);
  if (err)
    not_sent(err, 1);
}

static void too_big(int len)
{
  static t_say last;
  g_nb_too_big += 1;
  if (say_due(&last))
    thread_say("a frame of %d bytes needs more than %d chunks of %d on this "
               "path (mtu %d), %lu dropped so far", len, C2C_MAX_CHUNKS,
               g_payload_max, g_mtu, g_nb_too_big);
}

/* The path learnt a smaller mtu: safe size now, the real one asked, the
   frame of the refused datagrams sent again in smaller chunks. */
static void refused_for_size(uint8_t *dgram, int len)
{
  static uint8_t frame[C2C_FRAME_MAX];
  uint32_t seq;
  int n = c2c_wire_join(dgram, len, frame, &seq);
  if (g_mtu > MTU_SAFE)
    {
    set_mtu(MTU_SAFE, 0);
    to_proxymous(MTU_REQ);
    }
  if (n && (c2c_wire_split(dgram[1], seq, frame, n, g_payload_max,
                           out_now) < 0))
    too_big(n);
}

/* The datagrams of a turn, one after the other: those of one size, the last
   may be shorter, are a run, that the kernel takes, routes and cuts as one
   (UDP_SEGMENT). On the wire they are the same datagrams. */
#define BURST_NB    64
#define BURST_BYTES 65000
typedef struct t_run
{
  uint8_t *data;
  int bytes;
  int seg;
  int nb;
} t_run;
/* frames of the usual size, room for a jumbo one behind them */
#define OUT_ROOM (BURST_NB * (C2C_HDR + 2048))
static uint8_t g_out[OUT_ROOM + C2C_HDR + TAP_BIG_MAX];
static t_run g_run[BURST_NB];
static int g_out_used, g_out_nb, g_nb_run;
static uint32_t g_seq;
static int g_no_segment;

/* a run refused whole goes one datagram at a time */
static void run_refused(t_run *run, int err)
{
  uint8_t *d = run->data;
  int i, n, one, nb_ok = 0;
  for (i = 0; i < run->nb; i++, d += n)
    {
    n = (i == run->nb - 1) ? (int) (run->data + run->bytes - d) : run->seg;
    one = send_one(d, n);
    if (one == EMSGSIZE)
      refused_for_size(d, n);
    else if (one)
      not_sent(one, 1);
    else
      nb_ok += 1;
    }
  if ((run->nb > 1) && (nb_ok == run->nb) && !g_no_segment)
    {
    thread_say("runs of datagrams refused (%s), no checksum offload on the "
               "way out: they go one by one", strerror(err));
    g_no_segment = 1;
    }
}

void udp_tx_flush(void)
{
  static struct mmsghdr m[BURST_NB];
  static struct iovec iov[BURST_NB];
  static union { char b[CMSG_SPACE(2)]; struct cmsghdr h; } c[BURST_NB];
  t_run *run;
  int i, r, left = g_out_nb;
  if (!g_nb_run)
    return;
  flow_step(step_write);
  FLOW_ADD(writes, g_nb_run);
  FLOW_ADD(out, g_out_nb);
  for (i = 0; i < g_nb_run; i++)
    {
    iov[i].iov_base = g_run[i].data;
    iov[i].iov_len = g_run[i].bytes;
    memset(&m[i], 0, sizeof(m[i]));
    m[i].msg_hdr.msg_name = &g_peer;
    m[i].msg_hdr.msg_namelen = sizeof(g_peer);
    m[i].msg_hdr.msg_iov = &iov[i];
    m[i].msg_hdr.msg_iovlen = 1;
    if (g_run[i].nb > 1)
      {
      uint16_t seg = (uint16_t) g_run[i].seg;
      c[i].h.cmsg_level = SOL_UDP;
      c[i].h.cmsg_type = UDP_SEGMENT;
      c[i].h.cmsg_len = CMSG_LEN(2);
      memcpy(CMSG_DATA(&c[i].h), &seg, 2);
      m[i].msg_hdr.msg_control = c[i].b;
      m[i].msg_hdr.msg_controllen = sizeof(c[i].b);
      }
    }
  for (i = 0; i < g_nb_run; i += r)
    {
    r = sendmmsg(g_fd_udp, m + i, g_nb_run - i, 0);
    /* it has waited for room, the rest of the turn does not */
    if ((r <= 0) && ((errno == EAGAIN) || (errno == ENOBUFS)))
      {
      not_sent(errno, left);
      break;
      }
    if (r <= 0)
      {
      run_refused(&g_run[i], errno);
      r = 1;
      }
    for (run = &g_run[i]; run < &g_run[i + r]; run++)
      left -= run->nb;
    }
  flow_step(step_work);
  g_nb_run = 0;
  g_out_nb = 0;
  g_out_used = 0;
}

/* the datagram of len bytes written at the end of the burst is part of it */
static void burst_add(int len)
{
  t_run *run = g_nb_run ? &g_run[g_nb_run - 1] : NULL;
  if ((!run) || g_no_segment || (len > run->seg) ||
      (run->bytes != run->nb * run->seg) || (run->bytes + len > BURST_BYTES))
    {
    run = &g_run[g_nb_run++];
    run->data = g_out + g_out_used;
    run->bytes = 0;
    run->seg = len;
    run->nb = 0;
    }
  run->bytes += len;
  run->nb += 1;
  g_out_used += len;
  g_out_nb += 1;
  if ((g_out_nb == BURST_NB) ||
      (g_out_used > OUT_ROOM))
    udp_tx_flush();
}

static void out_burst(uint8_t *dgram, int len)
{
  memcpy(g_out + g_out_used, dgram, len);
  burst_add(len);
}

static int no_peer(void)
{
  static t_say last;
  if ((g_fd_udp >= 0) && g_peer_known)
    return 0;
  g_nb_no_peer += 1;
  if (say_due(&last))
    thread_say("%lu frame(s) dropped so far, no peer address yet",
               g_nb_no_peer);
  return 1;
}

/* The peer named by the probe order, until proxymous says it. */
void udp_set_peer_hint(char *ip, uint16_t port)
{
  struct in_addr addr;
  if (g_peer_known || (!inet_aton(ip, &addr)))
    return;
  ways_lock();
  memset(&g_peer, 0, sizeof(g_peer));
  g_peer.sin_family = AF_INET;
  g_peer.sin_addr = addr;
  g_peer.sin_port = htons(port);
  g_peer_known = 1;
  ways_unlock();
}

void udp_tx_sig_send(int len, uint8_t *tx)
{
  ways_lock();
  if (!no_peer())
    c2c_wire_split(C2C_KIND_PROBE, 0, tx, len, g_payload_max, out_now);
  ways_unlock();
}

/* Where the next frame is read, TAP_BIG_MAX bytes: in its datagram. */
uint8_t *udp_tx_room(void)
{
  return g_out + g_out_used + C2C_HDR;
}

void udp_tx_traf(int len)
{
  static uint8_t frame[C2C_FRAME_MAX];
  if (no_peer())
    return;
  g_seq += 1;
  if (len <= g_payload_max)
    {
    c2c_wire_head(g_out + g_out_used, g_seq, len);
    burst_add(C2C_HDR + len);
    return;
    }
  memcpy(frame, udp_tx_room(), len);
  if (c2c_wire_split(C2C_KIND_DATA, g_seq, frame, len, g_payload_max,
                     out_burst) < 0)
    too_big(len);
}

static void gap_warn(int missing)
{
  uint64_t now = cloonix_get_msec();
  unsigned long secs = (unsigned long) ((now - g_win_start) / 1000);
  unsigned long all = g_rx.win_frames + g_rx.win_missing;
  unsigned long per = all ? (1000 * g_rx.win_missing) / all : 0;
  thread_say("udp sequence gap: %d frame(s) missing before %u; in %lu s %lu "
             "of %lu frames missing (%lu.%lu%%), largest gap %d, largest "
             "datagram %d; since the start %lu gaps, %lu missing, %lu with a "
             "chunk lost, %lu late, of %lu received", missing, g_rx.last,
             secs, g_rx.win_missing, all, per / 10, per % 10,
             g_rx.win_max_gap, g_rx.win_max_len, g_rx.gaps, g_rx.missing,
             g_rx.broken, g_rx.late, g_rx.frames);
  g_win_start = now;
  g_rx.win_frames = 0;
  g_rx.win_missing = 0;
  g_rx.win_max_gap = 0;
  g_rx.win_max_len = 0;
}

static void rx_dgram(uint8_t *buf, int len, struct sockaddr_in *from)
{
  static t_say last_gap, last_foreign, last_old;
  uint8_t *frame, probe_idx;
  char probe[32];
  int n, res = c2c_rx_bad, missing = 0;
  /* the bound port takes anybody's datagrams: the peer's only */
  int peer = (from->sin_addr.s_addr == g_peer.sin_addr.s_addr) &&
             (from->sin_port == g_peer.sin_port);
  if (peer)
    res = c2c_wire_rx(&g_rx, buf, len, &frame, &n, &missing);
  if (missing && say_due(&last_gap))
    gap_warn(missing);
  if (res == c2c_rx_frame)
    {
    if (g_traffic_mngt == 0)
      {
      static unsigned long nb_no_mngt;
      nb_no_mngt += 1;
      if ((nb_no_mngt % 1000) == 1)
        thread_say("data arrived before the enter-traffic message did, "
                   "forwarding it anyway (%lu frames so far)", nb_no_mngt);
      }
    rxtx_tx_enqueue(n, frame);
    /* the next frame in chunks is put together at the same place */
    if (frame == g_rx.asm_buf)
      rxtx_tx_flush();
    }
  else if (res == c2c_rx_probe)
    {
    memset(probe, 0, sizeof(probe));
    memcpy(probe, frame, (n < 31) ? n : 31);
    if ((sscanf(probe, "cloonix_udp_probe %hhu", &probe_idx) == 1) &&
        (write(g_wake[1], &probe_idx, 1) != 1))
      thread_say("a probe of the peer not passed on: %s", strerror(errno));
    }
  /* CA FE from the peer's own port: the frame header of a former c2c */
  else if ((res == c2c_rx_bad) && peer && (len >= 2) &&
           (buf[0] == 0xCA) && (buf[1] == 0xFE))
    {
    g_nb_foreign += 1;
    if (say_due(&last_old))
      thread_say("the peer %s runs a c2c older than this one, its frames are "
                 "of the former format and are dropped (%lu so far): install "
                 "the same cloonix on both machines and restart both nets",
                 inet_ntoa(from->sin_addr), g_nb_foreign);
    }
  else if (res == c2c_rx_bad)
    {
    g_nb_foreign += 1;
    if (say_due(&last_foreign))
      thread_say("%lu udp datagram(s) not from the peer or not of a c2c "
                 "dropped so far, the last of %d bytes from %s:%hu",
                 g_nb_foreign, len, inet_ntoa(from->sin_addr),
                 ntohs(from->sin_port));
    }
}

/* One read: a datagram, or a run of them that the kernel put together
   (UDP_GRO), each of seg bytes, the last may be shorter. Their number. */
static int udp_rx_run(int fd)
{
  static uint8_t buf[65536];
  struct sockaddr_in from;
  union { char b[CMSG_SPACE(sizeof(int))]; struct cmsghdr h; } c;
  struct iovec iov = { buf, sizeof(buf) };
  struct msghdr msg;
  struct cmsghdr *cm;
  int len, off, seg, nb = 0;
  memset(&msg, 0, sizeof(msg));
  msg.msg_name = &from;
  msg.msg_namelen = sizeof(from);
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = c.b;
  msg.msg_controllen = sizeof(c.b);
  flow_step(step_read);
  len = recvmsg(fd, &msg, MSG_DONTWAIT);
  flow_step(step_work);
  if (len < 0)
    {
    static t_say last_err;
    if ((errno != EAGAIN) && (errno != EINTR) && say_due(&last_err))
      thread_say("a read of its udp socket failed: %s", strerror(errno));
    return 0;
    }
  /* the far end probes before proxymous gave this end its address: its
     prober tries again */
  if (!g_peer_known)
    return 1;
  FLOW_ADD(reads, 1);
  FLOW_ADD(bytes, len);
  seg = len;
  for (cm = CMSG_FIRSTHDR(&msg); cm; cm = CMSG_NXTHDR(&msg, cm))
    if ((cm->cmsg_level == SOL_UDP) && (cm->cmsg_type == UDP_GRO))
      memcpy(&seg, CMSG_DATA(cm), sizeof(int));
  off = 0;
  do
    {
    rx_dgram(buf + off, (len - off < seg) ? (len - off) : seg, &from);
    nb += 1;
    off += seg;
    } while ((seg > 0) && (off < len));
  FLOW_ADD(in, nb);
  rxtx_tx_flush();
  return nb;
}

/* Some 64 datagrams a turn. */
void udp_rx_turn(void)
{
  int nb = 0, r;
  if (g_fd_udp < 0)
    return;
  do
    {
    r = udp_rx_run(g_fd_udp);
    nb += r;
    } while (r && (nb < 64));
}

/* of flow_stat.h: what the socket lost, its buffer full, and this one */
void udp_stat(char *buf, int len)
{
  uint32_t m[SK_MEMINFO_VARS] = { 0 };
  socklen_t l = sizeof(m);
  getsockopt(g_fd_udp, SOL_SOCKET, SO_MEMINFO, m, &l);
  snprintf(buf, len, "udp_dropped %u rcvbuf %u", m[SK_MEMINFO_DROPS],
           m[SK_MEMINFO_RCVBUF]);
}

/* the socket may change or be missing: the loop then wakes this thread */
void udp_rx_wait(void)
{
  struct pollfd pfd[2];
  uint8_t b;
  memset(pfd, 0, sizeof(pfd));
  pfd[0].fd = __atomic_load_n(&g_fd_udp, __ATOMIC_ACQUIRE);
  pfd[0].events = POLLIN;
  pfd[1].fd = g_wake[1];
  pfd[1].events = POLLIN;
  poll(pfd, 2, 1000);
  if (pfd[0].revents & ~POLLIN)
    usleep(10000);
  while (read(g_wake[1], &b, 1) == 1)
    ;
}

static int probe_rx_cb(int llid, int fd)
{
  uint8_t idx;
  int nb = 0;
  (void) llid;
  while (read(fd, &idx, 1) == 1)
    {
    reply_probe_udp(idx);
    nb += 1;
    }
  return nb;
}

static void udp_close(void)
{
  ways_lock();
  if (g_llid_unix && msg_exist_channel(g_llid_unix))
    msg_delete_channel(g_llid_unix);
  if (g_fd_udp != -1)
    close(g_fd_udp);
  if (g_fd_unix != -1)
    close(g_fd_unix);
  __atomic_store_n(&g_fd_udp, -1, __ATOMIC_RELEASE);
  g_fd_unix = -1;
  g_llid_unix = 0;
  g_peer_known = 0;
  g_nb_run = 0;
  g_out_nb = 0;
  g_out_used = 0;
  if (g_near.sun_path[0])
    unlink(g_near.sun_path);
  ways_unlock();
}

static void err_cb(int llid, int err, int from)
{
  KERR("ERROR %s: its socket of %s failed (%d %d)", get_c2c_name(),
       (llid == g_llid_unix) ? "proxymous" : "the probes", err, from);
  udp_close();
}

/* before the threads */
void udp_start(void)
{
  if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0,
                 g_wake) ||
      (msg_watch_fd(g_wake[0], probe_rx_cb, err_cb, "probes") == 0))
    KOUT("ERROR %s: no pair for the probes: %s", get_c2c_name(),
         strerror(errno));
}

int udp_get_traffic_mngt(void)
{
  return g_traffic_mngt;
}

void udp_enter_traffic_mngt(void)
{
  ways_lock();
  g_traffic_mngt = 1;
  ways_unlock();
}

/* Ok only with the udp socket in hand: asked of proxymous, 2 s at most. */
int udp_init(char *net, uint16_t udp_port)
{
  struct pollfd pfd;
  int i, max = sizeof(g_far.sun_path);
  char *c2c = get_c2c_name();
  udp_close();
  ways_lock();
  g_traffic_mngt = 0;
  g_mtu = 0;
  g_mtu_said = 0;
  set_mtu(MTU_SAFE, 0);
  memset(&g_rx, 0, sizeof(g_rx));
  g_win_start = cloonix_get_msec();
  ways_unlock();
  if (udp_port == 0)
    KOUT("ERROR No port udp");
  if ((snprintf(g_far.sun_path, max, "%s_%s/dgram_c2c_%hu_tx.sock",
                PROXYSHARE_IN, net, udp_port) >= max) ||
      (snprintf(g_near.sun_path, max, "%s_%s/dgram_c2c_%hu_rx.sock",
                PROXYSHARE_IN, net, udp_port) >= max))
    KOUT("ERROR c2c %s: a socket path over 107 characters in net %s", c2c, net);
  unlink(g_near.sun_path);
  g_fd_unix = util_socket_unix_dgram(g_near.sun_path);
  if (g_fd_unix < 0)
    {
    KERR("ERROR c2c %s: no unix socket %s to the proxy", c2c,
         g_near.sun_path);
    return -1;
    }
  nonblock_fd(g_fd_unix);
  for (i = 0; (i < 20) && (g_fd_udp < 0); i++)
    {
    to_proxymous(FD_REQ);
    pfd.fd = g_fd_unix;
    pfd.events = POLLIN;
    if (poll(&pfd, 1, 100) > 0)
      {
      ways_lock();
      while (unix_rx_one(g_fd_unix) > 0 && (g_fd_udp < 0));
      ways_unlock();
      }
    }
  if (g_fd_udp < 0)
    {
    KERR("ERROR %s: proxymous did not hand over the udp socket of port %hu "
         "in 2 s; a proxymous started before an install does not know this "
         "request: restart the net", c2c, udp_port);
    udp_close();
    return -1;
    }
  if (write(g_wake[0], "", 1) != 1)
    KERR("WARNING %s: its thread not told of the udp socket: %s", c2c,
         strerror(errno));
  g_llid_unix = msg_watch_fd(g_fd_unix, unix_rx_cb, err_cb, "udpctl");
  if (g_llid_unix == 0)
    {
    KERR("ERROR %s: its socket of proxymous cannot be watched", c2c);
    udp_close();
    return -1;
    }
  return 0;
}

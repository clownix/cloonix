/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The frames of a port of a lan, both ways, from a packet ring on the
   port itself: copied there when they pass, so a guest that rewrites in place
   the frame it got (an SRv6 End) does not change what is shown. The ring is
   there while somebody watches: without it no copy, nobody woken. With it the
   frames are taken each RING_READ_MS: woken at each frame, this end slows the
   sender. The kernel packs them in blocks, closed when full or RING_READ_MS
   old. A large segment is cut here in the frames its sender would have sent,
   a checksum left to the offload is finished. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <errno.h>
#include <sys/mman.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>
#include <netinet/in.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "pcap_fan.h"
#include "flow_stat.h"
#include "port_ring.h"

/* three large segments a block */
#define RING_BLOCK_SIZE (256 * 1024)
#define RING_BLOCK_NB   32
#define RING_SIZE       ((size_t) RING_BLOCK_SIZE * RING_BLOCK_NB)
/* the kernel wants it, a block holds what fits */
#define RING_FRAME_SIZE 2048
#define RING_READ_MS    2
/* frames a turn: the loop keeps its beat under a flood */
#define RING_TURN       2048

static char g_label[3 * MAX_NAME_LEN];
static t_pcap_fan g_fan;
static uint8_t *g_ring;
static int g_ring_idx;
static int g_ring_fd = -1;
static int g_timer_fd = -1;
static int g_ifindex;
/* of 10 ms: the ring outlives its last receiver, made and undone it costs
   some 100 ms of the loop */
#define RING_REST 100
static int g_resting;

/* Told when say_due; the beat tells the end of a burst. */
static void ring_losses(void)
{
  static unsigned long lost, told;
  static t_say say;
  struct tpacket_stats st;
  socklen_t sl = sizeof(st);
  if (!getsockopt(g_ring_fd, SOL_PACKET, PACKET_STATISTICS, &st, &sl))
    {
    lost += st.tp_drops;
    FLOW_ADD(full, st.tp_drops);
    }
  if ((lost != told) && say_due(&say))
    {
    told = lost;
    KERR("WARNING %s: %lu frames not shown so far, its ring full",
         g_label, lost);
    }
}

static int g_beats;
static void ring_losses_beat(void *data)
{
  ring_losses();
  g_beats = (g_ring != NULL);
  if (g_beats)
    clownix_timeout_every(1000, ring_losses_beat, NULL);
}

/* one frame of the ring; the number of frames it makes */
static int ring_frame(struct tpacket3_hdr *h)
{
  static t_say say;
  uint8_t head[TAP_CUT_HEAD + 4], *data, *f = (uint8_t *) h + h->tp_mac;
  uint64_t usec = (uint64_t) h->tp_sec * 1000000 + h->tp_nsec / 1000;
  int n, nb = 0, len = h->tp_snaplen, tagged = 0;
  uint16_t tag[2];
  struct virtio_net_hdr vh;
  t_cut cut;
  memcpy(&vh, f - sizeof(vh), sizeof(vh));
  /* the kernel keeps a vlan tag out of the frame of a packet socket */
  if ((h->tp_status & TP_STATUS_VLAN_VALID) && (len >= 12))
    {
    tag[0] = htons((h->tp_status & TP_STATUS_VLAN_TPID_VALID) ?
                   h->hv1.tp_vlan_tpid : ETH_P_8021Q);
    tag[1] = htons((uint16_t) h->hv1.tp_vlan_tci);
    tagged = 4;
    }
  if (vh.gso_type == VIRTIO_NET_HDR_GSO_NONE)
    tap_csum_finish(&vh, f, len);
  else if (tap_cut_start(&cut, &vh, f, len, TAP_BIG_MAX))
    {
    if (say_due(&say))
      KERR("WARNING %s: a segment of %d bytes (gso type %d, size %d) could "
           "not be cut, shown whole", g_label, len, vh.gso_type,
           vh.gso_size);
    }
  else
    {
    while ((n = tap_cut_head(&cut, head, &data)) > 0)
      {
      if (tagged)
        {
        memmove(head + 16, head + 12, cut.head - 12);
        memcpy(head + 12, tag, 4);
        }
      pcap_fan_put(&g_fan, usec, head, cut.head + tagged, data, n);
      nb += 1;
      }
    return nb;
    }
  if (tagged)
    {
    memcpy(head, f, 12);
    memcpy(head + 12, tag, 4);
    pcap_fan_put(&g_fan, usec, head, 16, f + 12, len - 12);
    }
  else
    pcap_fan_put(&g_fan, usec, NULL, 0, f, len);
  return 1;
}

/* the next block, copied for the receivers and given back; its number of
   frames, 0 when none is closed */
static int ring_block(void)
{
  struct tpacket_block_desc *b;
  struct tpacket3_hdr *h;
  int i, nb, total = 0, losing = 0;
  b = (struct tpacket_block_desc *)
      (g_ring + (size_t) g_ring_idx * RING_BLOCK_SIZE);
  if (!(__atomic_load_n(&(b->hdr.bh1.block_status), __ATOMIC_ACQUIRE) &
        TP_STATUS_USER))
    return 0;
  nb = (int) b->hdr.bh1.num_pkts;
  h = (struct tpacket3_hdr *) ((uint8_t *) b +
                               b->hdr.bh1.offset_to_first_pkt);
  for (i = 0; i < nb; i++)
    {
    losing |= h->tp_status & TP_STATUS_LOSING;
    FLOW_ADD(bytes, h->tp_snaplen);
    total += ring_frame(h);
    h = (struct tpacket3_hdr *) ((uint8_t *) h + h->tp_next_offset);
    }
  __atomic_store_n(&(b->hdr.bh1.block_status), TP_STATUS_KERNEL,
                   __ATOMIC_RELEASE);
  g_ring_idx = (g_ring_idx + 1) % RING_BLOCK_NB;
  FLOW_ADD(reads, 1);
  FLOW_ADD(in, nb);
  FLOW_ADD(out, total);
  if (losing)
    ring_losses();
  return total ? total : 1;
}

/* off, or with no port, the socket is bound to a protocol no frame has: out
   of the path of the frames */
static int ring_bind(int on)
{
  struct sockaddr_ll sll;
  memset(&sll, 0, sizeof(sll));
  sll.sll_family = AF_PACKET;
  sll.sll_protocol = htons((on && g_ifindex) ? ETH_P_ALL : ETH_P_LOOPBACK);
  sll.sll_ifindex = g_ifindex;
  return bind(g_ring_fd, (struct sockaddr *) &sll, sizeof(sll));
}

void port_ring_index(int ifindex)
{
  if (ifindex == g_ifindex)
    return;
  g_ifindex = ifindex;
  if (g_ring && ring_bind(1))
    KERR("WARNING %s: its ring not bound to the port %d: %s", g_label,
         ifindex, strerror(errno));
}

static int ring_set(int blocks)
{
  struct tpacket_req3 req;
  memset(&req, 0, sizeof(req));
  if (blocks)
    {
    req.tp_block_size = RING_BLOCK_SIZE;
    req.tp_block_nr = blocks;
    req.tp_frame_size = RING_FRAME_SIZE;
    req.tp_frame_nr = blocks * (RING_BLOCK_SIZE / RING_FRAME_SIZE);
    req.tp_retire_blk_tov = RING_READ_MS;
    }
  return setsockopt(g_ring_fd, SOL_PACKET, PACKET_RX_RING, &req,
                    sizeof(req));
}

static void timer_set(int ms)
{
  struct itimerspec it;
  memset(&it, 0, sizeof(it));
  it.it_value.tv_nsec = it.it_interval.tv_nsec = ms * 1000000;
  if (timerfd_settime(g_timer_fd, 0, &it, NULL))
    KERR("ERROR %s: its timer not set: %s", g_label, strerror(errno));
}

static void ring_off(void)
{
  timer_set(0);
  /* a port gone gives no frame */
  if (ring_bind(0) && (errno != ENODEV))
    KERR("ERROR %s: its ring still takes the frames: %s", g_label,
         strerror(errno));
  munmap(g_ring, RING_SIZE);
  g_ring = NULL;
  if (ring_set(0))
    KERR("ERROR %s: its ring not freed: %s", g_label, strerror(errno));
}

static void ring_rest(void *data)
{
  g_resting = 0;
  if (!g_fan.nb)
    ring_off();
}

/* the ring there while somebody receives */
static void receivers(int nb)
{
  if ((!nb) && g_ring && (!g_resting))
    {
    g_resting = 1;
    clownix_timeout_add(RING_REST, ring_rest, NULL, NULL, NULL);
    }
  if ((!nb) || g_ring)
    return;
  if (ring_set(RING_BLOCK_NB))
    {
    KERR("ERROR %s: no packet ring, nothing captured: %s", g_label,
         strerror(errno));
    return;
    }
  g_ring = mmap(NULL, RING_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
                g_ring_fd, 0);
  if (g_ring == MAP_FAILED)
    KOUT("ERROR %s: mmap of its ring: %s", g_label, strerror(errno));
  g_ring_idx = 0;
  /* a port going is found again by its name */
  if (ring_bind(1) && (errno != ENODEV))
    KOUT("ERROR %s: its ring not bound: %s", g_label, strerror(errno));
  timer_set(RING_READ_MS);
  if (!g_beats)
    clownix_timeout_add(1000, ring_losses_beat, NULL, NULL, NULL);
  g_beats = 1;
}

static int rx_timer(int llid, int fd)
{
  uint64_t nb;
  int n, total = 0;
  if (read(fd, &nb, sizeof(nb)) != sizeof(nb))
    return 1;
  flow_turn();
  flow_step(step_work);
  while ((total < RING_TURN) && ((n = ring_block()) > 0))
    total += n;
  pcap_fan_flush(&g_fan);
  flow_step(step_wait);
  return total + 1;
}

static void err_timer(int llid, int err, int from)
{
  KOUT("ERROR %s: its timer failed, error %d", g_label, err);
}

/* "snf of <name> <num> on <port>": what a grep of the user's name finds */
void port_ring_label_set(char *port, char *name_num)
{
  char *num = strrchr(name_num, '_');
  int len = num ? (int) (num - name_num) : (int) strlen(name_num);
  snprintf(g_label, sizeof(g_label), "snf of %.*s %s on %s", len, name_num,
           num ? num + 1 : "", port);
}

char *port_ring_label(void)
{
  return g_label;
}

void port_ring_open(void)
{
  int ver = TPACKET_V3, one = 1;
  g_ring_fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, 0);
  if ((g_ring_fd < 0) ||
      setsockopt(g_ring_fd, SOL_PACKET, PACKET_VERSION, &ver, sizeof(ver)) ||
      setsockopt(g_ring_fd, SOL_PACKET, PACKET_VNET_HDR, &one, sizeof(one)))
    KOUT("ERROR %s: no packet socket: %s", g_label, strerror(errno));
}

void port_ring_serve(char *sock)
{
  char why[MAX_PATH_LEN];
  g_timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  if ((g_timer_fd < 0) ||
      (!msg_watch_fd(g_timer_fd, rx_timer, err_timer, "ring")))
    KOUT("ERROR %s: no timer for its ring: %s", g_label, strerror(errno));
  pcap_fan_init(&g_fan, g_label);
  g_fan.change = receivers;
  if (pcap_fan_on(&g_fan, sock, 1, 0, why, sizeof(why)))
    KOUT("ERROR %s: %s", g_label, why);
  /* the ring gives the wall clock */
  g_fan.wall0 = 0;
}

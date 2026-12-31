/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A thread a direction (ways.h): way 0 from the tap to the peer, way 1 from
   the peer to the tap. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <poll.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "ways.h"
#include "flow_stat.h"
#include "udp.h"
#include "rxtx.h"
#include "c2c_wire.h"
#include "packet_arp_mangle.h"
#include "packet_mss_clamp.h"

char *get_c2c_name(void);

#define SAID_BEATS 100
static t_tap g_tap;
static t_join g_join = { .tap = &g_tap };
static int g_mac_mangle;

/* udp -> tap: the frame stays valid until the flush */
void rxtx_tx_enqueue(int len, uint8_t *buf)
{
  if (g_mac_mangle)
    packet_arp_mangle(1, len, buf);
  packet_mss_clamp(len, buf);
  tap_join_tx(&g_join, NULL, buf, len);
}

void rxtx_tx_flush(void)
{
  tap_join_flush(&g_join);
}

/* the frame of len bytes in the room of the burst */
static void to_udp(int len, uint8_t *buf)
{
  if (g_mac_mangle)
    packet_arp_mangle(0, len, buf);
  packet_mss_clamp(len, buf);
  udp_tx_traf(len);
}

/* tap -> udp; before the tunnel opens a frame has nowhere to go. A large
   segment goes in the datagrams of its frames, on the wire as ever. A frame is
   read in its datagram, but behind a large segment, where another is likely. */
static void tap_turn(void)
{
  static uint8_t room[TAP_FIRST + TAP_BIG_MAX], *big = room + TAP_FIRST;
  static int was;
  struct virtio_net_hdr h;
  t_cut cut;
  uint8_t *buf;
  int i, n, len;
  for (i = 0; i < TAP_BURST; i++)
    {
    buf = udp_tx_room();
    len = tap_rx_big(&g_tap, &h, was ? big : buf, C2C_FRAME_MAX);
    if (len == 0)
      break;
    if (was != (h.gso_type != 0))
      {
      memcpy(was ? buf : big, was ? big : buf, len);
      was = !was;
      }
    if (!udp_get_traffic_mngt())
      continue;
    if (!h.gso_type)
      {
      tap_csum_finish(&h, buf, len);
      to_udp(len, buf);
      }
    else if (tap_cut_start(&cut, &h, big, len, C2C_FRAME_MAX))
      tap_failed(&g_tap, EMSGSIZE);
    else
      while ((n = tap_cut_next(&cut, (buf = udp_tx_room()))))
        to_udp(n, buf);
    }
  udp_tx_flush();
}

static void *to_peer(void *id)
{
  struct pollfd pfd = { .fd = g_tap.fd, .events = POLLIN };
  (void) id;
  udp_caps_drop();
  flow_thread("to", -1);
  while (!__atomic_load_n(&(g_tap.gone), __ATOMIC_ACQUIRE))
    {
    flow_turn();
    poll(&pfd, 1, 1000);
    ways_enter(0);
    tap_turn();
    ways_leave(0);
    }
  return NULL;
}

static void *from_peer(void *id)
{
  (void) id;
  udp_caps_drop();
  flow_thread("from", -1);
  while (!__atomic_load_n(&(g_tap.gone), __ATOMIC_ACQUIRE))
    {
    flow_turn();
    udp_rx_wait();
    ways_enter(1);
    udp_rx_turn();
    ways_leave(1);
    }
  return NULL;
}

void rxtx_mac_mangle(uint8_t *mac)
{
  ways_lock();
  g_mac_mangle = 1;
  set_arp_mangle_mac_hwaddr(mac);
  ways_unlock();
}

/* the tap opened, root still there */
void rxtx_tap_open(char *netns, char *tap)
{
  char who[2 * MAX_NAME_LEN];
  snprintf(who, sizeof(who), "c2c %s", get_c2c_name());
  tap_open_ways(&g_tap, 1, netns, tap, who, TAP_QLEN);
}

static void timeout_said(void *data)
{
  (void) data;
  thread_say_flush("c2c", get_c2c_name());
  clownix_timeout_every(SAID_BEATS, timeout_said, NULL);
}

void rxtx_start(void)
{
  static t_way way[2] = { to_peer, from_peer };
  udp_start();
  ways_start(2, way, "c2c", get_c2c_name());
  tap_beat_start();
  clownix_timeout_every(SAID_BEATS, timeout_said, NULL);
}

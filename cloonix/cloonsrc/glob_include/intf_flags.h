/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
#include <stdint.h>
/* The flag calls leave errno set: the caller reports it with its context. */
/* by netlink, the queue of 0 kept as it is; 0 or -1 with its KERR */
int intf_set_mtu_qlen(char *intf, int mtu, int qlen);
int set_intf_flags_iff_up_down(char *intf, int up);
int intf_set_mac(char *intf, char *mac);
/* The sctp an interface sends leaves it cut and with its checksum: a packet
   socket, a sniff, drops one left to the offload. fd: a socket of the
   namespace of intf. */
void intf_sctp_whole(int fd, char *intf);
/* conf: an interface, all or default of the namespace of the caller */
void ipv6_off(char *conf);

/* A tap this process reads and writes itself, opened in the namespace of
   the net: no child, no pipe. who: "<kind> <name>", for its lines. What
   reads and writes it, tap_big.h, logs nothing, a thread may call it: it
   counts, tap_beat says, and stops the helper when its tap is gone. */
#define TAP_FRAME_MAX 2048
/* The largest mtu a machine may set on its eth, the jumbo frames of the
   switches: the taps of the kvm, a2b, c2c, nat and snf let them by. A frame
   of it with its mac header and two vlan tags. */
#define LAN_MTU_MAX 9216
#define JUMBO_FRAME_MAX (LAN_MTU_MAX + 14 + 8)
/* frames the kernel keeps for its reader during a burst */
#define TAP_QLEN 4096
/* frames a turn at most */
#define TAP_BURST 64
typedef struct t_tap
{
  int fd;
  /* it takes udp in large segments, since linux 6.2 */
  int uso;
  char name[MAX_NAME_LEN];
  char label[MAX_PATH_LEN];
  /* the errno of a tap gone, the frames it refused and their last errno */
  int gone;
  int refused_err;
  unsigned long refused, refused_told;
  /* the frames the kernel dropped, their reader behind */
  unsigned long long lost, lost_told;
  t_say say_refused, say_lost;
  /* of tap_plug_open */
  int plug_fd, idx, on_lan;
  uint32_t plug_lost;
  struct t_tap *next;
} t_tap;
/* of tap_big.c: each frame behind a virtio_net_hdr; a call that failed */
void tap_open_vnet(t_tap *t, int ways, char *netns, char *name,
                   const char *who, int mtu, int qlen);
void tap_failed(t_tap *t, int err);
/* in the loop: its llid, its frames given to rx_cb, and the beat */
int tap_watch(t_tap *t, t_fd_event rx_cb);
/* A gateway tells its address when it is put on a lan: a machine there may
   have the mac of the one before. As root, plug_fd, a socket of the namespace
   of the net, -1 with its KERR; then, each time it has something, 1 for a tap
   that is on a lan since the last call. */
void tap_plug_open(t_tap *t, char *netns);
int tap_plugged(t_tap *t);
/* the beat alone, for the taps read by a thread */
void tap_beat_start(void);

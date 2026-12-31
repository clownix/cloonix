/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
#include <sys/uio.h>
#include <linux/virtio_net.h>
/* The tcp and the udp of a tap in large segments: a read gives up to 64 kB of
   one flow and the size to cut it at, a write takes as much. The frames a sniffer or a
   container sees stay those of the mtu: the kernel cuts for them. */
#define TAP_BIG_MAX (65536 + 64)

/* a tap that gives frames of 1500 bytes at most, and takes large segments */
void tap_open_frames(t_tap *t, char *netns, char *name, const char *who);

/* Jumbo frames and large segments both ways, qlen of them kept for its reader;
   without the large segments when the kernel refuses them. ways: so many queues, a t_tap each: what is written by
   one, a flow, comes back by the same */
void tap_open_ways(t_tap *t, int ways, char *netns, char *name,
                   const char *who, int qlen);

/* A frame is read and written in one piece with its virtio_net_hdr, in the
   TAP_VHDR bytes before it. */
#define TAP_VHDR ((int) sizeof(struct virtio_net_hdr))
/* from a frame to the place of the next one, the first at TAP_FIRST */
#define TAP_FIRST 64
#define TAP_NEXT(len) (((len) + TAP_VHDR + 63) & ~63)
/* The next frame, in f, TAP_BIG_MAX bytes of room; over max only one to be
   cut (h->gso_type). Its length, 0 for none. */
int tap_rx_big(t_tap *t, struct virtio_net_hdr *h, uint8_t *f, int max);
/* as it was read */
void tap_tx_big(t_tap *t, const struct virtio_net_hdr *h, uint8_t *f,
                int len);
/* in nb pieces, its virtio_net_hdr the first, len bytes with it */
void tap_tx_iov(t_tap *t, struct iovec *iov, int nb, int len);

/* the checksum a guest left to the offload, finished in place */
void tap_csum_finish(struct virtio_net_hdr *h, uint8_t *f, int len);

/* A large segment cut in the frames its sender would have sent: a tcp, a
   udp, behind vlan tags or mpls labels, in an ip, an srv6, a gre, a vxlan or
   a geneve. */
#define TAP_CUT_OUTER 6
#define TAP_CUT_HEAD 256
typedef struct t_cut
{
  uint8_t *f;
  int len, l3, l4, head, gso, off, nb, proto;
  /* the headers around: an ip, a udp when negative */
  int nb_outer, outer[TAP_CUT_OUTER];
  /* of each frame, once tap_cut_left */
  struct virtio_net_hdr h;
} t_cut;
/* -1 for one that cannot be cut in frames of max bytes */
int tap_cut_start(t_cut *c, struct virtio_net_hdr *h, uint8_t *f, int len,
                  int max);
/* the checksums of the frames left to the offload, c->h to give with each;
   without it, or behind a header that wants its own, they are done */
void tap_cut_left(t_cut *c);
/* the length of the next frame, written in out, 0 at the end */
int tap_cut_next(t_cut *c, uint8_t *out);
/* the next frame in two: its c->head first bytes in out, of TAP_CUT_HEAD,
   the rest where it lies, *data; the length of that rest, 0 at the end */
int tap_cut_head(t_cut *c, uint8_t *out, uint8_t **data);

/* Consecutive segments of one tcp, or datagrams of one udp, given one by one,
   in one write. The order is kept, a frame that does not continue the run ends
   it, one with a wrong checksum goes alone as it is. A frame given stays valid
   until the flush, TAP_VHDR bytes before it are taken. h: as it was read, NULL for one whose checksum is done. */
#define TAP_JOIN_MAX 64
typedef struct t_join
{
  t_tap *tap;
  uint8_t *first;
  struct virtio_net_hdr h;
  int nb, done, len, proto, l3, l4, head, gso, bytes;
  uint8_t last_flags;
  struct iovec iov[TAP_JOIN_MAX + 2];
} t_join;
void tap_join_tx(t_join *j, const struct virtio_net_hdr *h, uint8_t *f,
                 int len);
void tap_join_flush(t_join *j);

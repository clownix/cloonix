/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Air link suid_power (medium) <-> doorways (kvm radios): seqpacket
   <root>/sock/air_link; a message holds the records of a turn, each its
   length on 2 bytes, then its type, the kvm name, the agent payload. */
#ifndef AIR_LINK_H
#define AIR_LINK_H
#include <stdint.h>

#define AIR_LINK_SOCK "sock/air_link"
#define AIR_LINK_HEAD (1 + MAX_NAME_LEN)
/* the socket buffers of the link, then the bytes queued past them before
   a frame is dropped: a burst of the radios waits, a flood is bounded */
#define AIR_LINK_BUF (4 * 1024 * 1024)
#define AIR_LINK_QUEUE (2 * 1024 * 1024)
/* KVMWIFI_FRAME_HEAD then the frame: the radio index is the sender's to
   suid_power, the receiver's to doorways */
#define AIR_LINK_FRAME 1
/* to doorways: the radio index, the fading in dB, then per peer its
   address and its snr byte, KVMWIFI_PEER_LEN bytes */
#define AIR_LINK_PEERS 2
/* the bytes of a message at most, less when the socket sends less; the
   messages read at most a wakeup */
#define AIR_LINK_MSG (64 * 1024)
#define AIR_LINK_RX 16

/* the records of a turn, sent at its end or when full; what the queue of
   the socket refuses past AIR_LINK_QUEUE dropped and said, label first */
typedef struct t_air_batch
{
  char label[64];
  int max;
  int len;
  int count;
  unsigned long dropped;
  t_say say;
  uint8_t buf[AIR_LINK_MSG];
} t_air_batch;

void air_link_init(t_air_batch *b, const char *label);
/* the most a message holds when the socket sends at most snd bytes */
void air_link_bound(t_air_batch *b, int snd);
/* 0 added; -1 too long for a message; -2 the socket in error on the
   flush it made, its errno kept; -3 dropped, AIR_LINK_QUEUE reached, said */
int air_link_put(t_air_batch *b, int llid, int type, const char *name,
                 const uint8_t *pay, int len);
/* 0 sent or queued, -1 dropped past AIR_LINK_QUEUE and said, -2 the
   socket in error, its errno kept; the batch empty after */
int air_link_flush(t_air_batch *b, int llid);
/* each record of a message given to rx: 0, -1 at a malformed one */
int air_link_records(uint8_t *msg, int len, void (*rx)(uint8_t *rec, int len));

#endif

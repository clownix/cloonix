/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A capture and its receivers: the port of an item, an air, the medium of a
   sat, an lte or a bt. Pcap records of its link type go to every subscriber
   of its unix socket <snf_dir>/<name>_<num>_pcap_sock, the main server,
   webshark, PcapRec. A receiver gets the file header then whole records, those
   that come after it; one slower than the capture loses whole records past
   its own queue, never the others. With no receiver nothing is recorded.
   In the io library, on its loop. */
#ifndef PCAP_FAN_H
#define PCAP_FAN_H
#include <stdint.h>

#define FAN_RCV_MAX 16

typedef struct t_fan_rcv
{
  int llid;
  unsigned long lost;
} t_fan_rcv;

typedef struct t_pcap_fan
{
  char label[4 * MAX_NAME_LEN];
  char path[MAX_PATH_LEN];
  int on;
  int llid;
  uint32_t linktype;
  t_fan_rcv rcv[FAN_RCV_MAX];
  int nb;
  /* the number of receivers changed, before the header to a new one */
  void (*change)(int nb);
  uint8_t *buf;
  int len;
  int recs;
  /* the clock of the caller, the wall clock at its start */
  uint64_t t0;
  uint64_t wall0;
  struct t_pcap_fan *next;
} t_pcap_fan;

/* label: the words of its KERR, "lte lte1" */
void pcap_fan_init(t_pcap_fan *p, const char *label);
/* its socket listens, 0; -1 with why */
int pcap_fan_on(t_pcap_fan *p, char *path, uint32_t linktype, uint64_t now_us,
                char *why, int len);
/* its receivers ended, its socket gone */
void pcap_fan_off(t_pcap_fan *p);
/* a receiver: a record goes */
int pcap_fan_takes(t_pcap_fan *p);
/* a record of now_us, h then d, kept until the flush */
void pcap_fan_put(t_pcap_fan *p, uint64_t now_us, uint8_t *h, int hlen,
                  uint8_t *d, int dlen);
void pcap_fan_flush(t_pcap_fan *p);
#endif

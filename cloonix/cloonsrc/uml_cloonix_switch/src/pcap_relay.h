/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-snf, an air, an item --unix sock--> here --rpc--> client; webshark
   and PcapRec are at the socket themselves */
#ifndef PCAP_RELAY_H
#define PCAP_RELAY_H
void pcap_relay_open(int llid, int tid, char *name, int num,
                     char *filter, int batch);
void pcap_relay_web(int llid, int tid, char *name, int num);
void pcap_relay_close(int llid, int tid, char *name, int num);
void pcap_relay_gone(char *name, int num);
void pcap_relay_beat(void);
#endif

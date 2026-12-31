/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */

/* tcpdump-syntax filter: ip ip6 arp tcp udp icmp icmp6 igmp, vlan [id] (what
   comes after is read inside the tag), mpls [label] (each mpls one label
   deeper), ip proto <n>, ip6 proto <n>, [src|dst] host and net of ipv4 or
   ipv6, [src|dst] port, portrange, less, greater, and/or/not, (). No
   offsets. */
#ifndef PCAP_FILTER_H
#define PCAP_FILTER_H

#include <stdint.h>

typedef struct t_pcap_filter t_pcap_filter;

t_pcap_filter *pcap_filter_compile(const char *text, char *err, int errlen);

int pcap_filter_match(t_pcap_filter *flt, const uint8_t *pkt, int len);

void pcap_filter_free(t_pcap_filter *flt);

const char *pcap_filter_text(t_pcap_filter *flt);

#endif

/* packet-udp.h
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __PACKET_UDP_H__
#define __PACKET_UDP_H__

#include <epan/conversation.h>


typedef struct _e_udphdr {
    uint16_t uh_sport;
    uint16_t uh_dport;
    uint32_t uh_ulen;
    uint32_t uh_sum_cov;
    uint16_t uh_sum;
    uint32_t uh_stream;
    address ip_src;
    address ip_dst;
} e_udphdr;

typedef struct _udp_flow_t {
    uint32_t process_uid;    /* UID of local process */
    uint32_t process_pid;    /* PID of local process */
    char *username;        /* Username of the local process */
    char *command;         /* Local process name + path + args */
} udp_flow_t;

struct udp_analysis {
    udp_flow_t  flow1;
    udp_flow_t  flow2;
    udp_flow_t  *fwd;
    udp_flow_t  *rev;
    uint32_t    stream;
    uint32_t    pnum;
    nstime_t    ts_first;
    nstime_t    ts_prev;
};

void decode_udp_ports(tvbuff_t *, int, packet_info *, proto_tree *, int, int, int);
struct udp_analysis * get_udp_conversation_data(conversation_t *, packet_info *);


#endif

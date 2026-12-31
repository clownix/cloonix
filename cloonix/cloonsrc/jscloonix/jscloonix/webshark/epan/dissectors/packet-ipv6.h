/** @file
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __PACKET_IPV6_H__
#define __PACKET_IPV6_H__

#include <inttypes.h>
#include <wsutil/inet_addr.h>
#include <epan/conversation.h>

#define IPv6_ADDR_SIZE          16
#define IPv6_HDR_SIZE           40
#define IPv6_FRAGMENT_HDR_SIZE  8


/*
 * Extension Headers
 */


/* Routing header */
struct ws_ip6_rthdr {
    uint8_t ip6r_nxt;        /* next header */
    uint8_t ip6r_len;        /* length in units of 8 octets */
    uint8_t ip6r_type;       /* routing type */
    uint8_t ip6r_segleft;    /* segments left */
    /* followed by routing type specific data */
};


#define IP6F_OFF_MASK           0xfff8 /* mask out offset from _offlg */
#define IP6F_RESERVED_MASK      0x0006 /* reserved bits in ip6f_offlg */
#define IP6F_MORE_FRAG          0x0001 /* more-fragments flag */

struct ipv6_analysis {

    /* Initial frame starting this conversation
     */
    uint32_t initial_frame;

    uint32_t stream;
};

 struct ipv6_analysis *get_ipv6_conversation_data(conversation_t *conv,
                                packet_info *pinfo);

#endif

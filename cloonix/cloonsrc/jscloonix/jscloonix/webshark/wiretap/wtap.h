/* Wiretap Library
 * Copyright (c) 1998 by Gilbert Ramirez <gram@alumni.rice.edu>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WTAP_H__
#define __WTAP_H__

#include <wireshark.h>
#include <wsutil/buffer.h>
#include <wsutil/nstime.h>
#include <wsutil/inet_addr.h>

/* the link layers of the captures of cloonix */
#define WTAP_ENCAP_UNKNOWN                        0
#define WTAP_ENCAP_ETHERNET                       1
#define WTAP_ENCAP_IEEE_802_11_RADIOTAP          23
#define WTAP_ENCAP_USER0                         45
#define WTAP_ENCAP_USER1                         46
#define WTAP_ENCAP_USER2                         47
#define WTAP_ENCAP_BLUETOOTH_LE_LL_WITH_PHDR    161

/* the encapsulation of a link type of pcap */
int wtap_pcap_encap_to_wtap_encap(int encap);

#define REC_TYPE_PACKET         0

#define WTAP_HAS_TS             0x00000001  /**< time stamp */
#define WTAP_HAS_CAP_LEN        0x00000002  /**< captured length separate from on-the-network length */

struct eth_phdr {
    int    fcs_len;  /* Number of bytes of FCS - -1 means "unknown" */
};

union wtap_pseudo_header {
    struct eth_phdr eth;
};

typedef struct {
    uint32_t  caplen;           /* data length in the file */
    uint32_t  len;              /* data length on the wire */
    int       pkt_encap;        /* WTAP_ENCAP_ value for this packet */
    union wtap_pseudo_header pseudo_header;
} wtap_packet_header;

typedef struct wtap_rec {
    unsigned  rec_type;          /* what type of record is this? */
    uint32_t  presence_flags;    /* what stuff do we have? */
    nstime_t  ts;                /* time stamp */
    int       tsprec;            /* WS_TSPREC_ value for this record */
    union {
        wtap_packet_header packet_header;
    } rec_header;
} wtap_rec;

#endif /* __WTAP_H__ */

/** @file
 * Definitions for address types
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __ADDRESS_TYPES_H__
#define __ADDRESS_TYPES_H__

#include "address.h"


typedef int (*AddrValueToString)(const address* addr, char *buf, int buf_len);
typedef int (*AddrValueToStringLen)(const address* addr);
typedef unsigned (*AddrValueToByte)(const address* addr, uint8_t *buf, unsigned buf_len);
typedef int (*AddrFixedLen)(void);
typedef const char* (*AddrColFilterString)(const address* addr, bool src);
typedef int (*AddrNameResolutionLen)(void);
typedef const char* (*AddrNameResolutionToString)(const address* addr);

struct _address_type_t;
typedef struct _address_type_t address_type_t;


int ipv4_to_str(const address* addr, char *buf, int buf_len);

void address_types_initialize(void);

/* Address type functions used by multiple (dissector) address types */
int none_addr_to_str(const address* addr, char *buf, int buf_len);
int none_addr_str_len(const address* addr);
int none_addr_len(void);

int ether_to_str(const address* addr, char *buf, int buf_len);
int ether_str_len(const address* addr);
int ether_len(void);
const char* ether_name_resolution_str(const address* addr);
int ether_name_resolution_len(void);


#endif /* __ADDRESS_TYPES_H__ */

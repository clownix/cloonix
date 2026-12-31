/* packet-pw-common.h
 * Interface of pw-common module
 * Copyright 2009, Artem Tamazov <artem.tamazov@tellabs.com>
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PACKET_PW_COMMON_H
#define PACKET_PW_COMMON_H

#include <epan/packet.h>


extern void pwc_item_append_text_n_items(proto_item* item, const int n, const char * const item_text);

#endif

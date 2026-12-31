/** @file
 *
 * Definitions for the Wireshark Memory Manager Simple Allocator
 * Copyright 2012, Evan Huus <eapache@gmail.com>
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WMEM_ALLOCATOR_SIMPLE_H__
#define __WMEM_ALLOCATOR_SIMPLE_H__

#include "wmem_core.h"


void
wmem_simple_allocator_init(wmem_allocator_t *allocator);


#endif /* __WMEM_ALLOCATOR_SIMPLE_H__ */

/** @file
 *
 * Definitions for the Wireshark Memory Manager User Callback Internals
 * Copyright 2012, Evan Huus <eapache@gmail.com>
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WMEM_USER_CB_INT_H__
#define __WMEM_USER_CB_INT_H__

#include <glib.h>

#include "wmem_user_cb.h"


void
wmem_call_callbacks(wmem_allocator_t *allocator, wmem_cb_event_t event);


#endif /* __WMEM_USER_CB_INT_H__ */

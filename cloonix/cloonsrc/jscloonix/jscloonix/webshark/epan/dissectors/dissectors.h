/* dissectors.h
 * Definitions for protocol registration
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __DISSECTOR_REGISTER_H__
#define __DISSECTOR_REGISTER_H__


#ifndef NULL
#define NULL ((void*)0)
#endif
typedef struct _dissector_reg {
    const char *cb_name;
    void (*cb_func)(void);
} dissector_reg_t;

extern dissector_reg_t const dissector_reg_proto[];
extern dissector_reg_t const dissector_reg_handoff[];


#endif /* __DISSECTOR_REGISTER_H__ */

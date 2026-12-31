/* register.c
 * Definitions for protocol registration
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "register.h"

#include <glib.h>

#include "epan/dissectors/dissectors.h"

void
register_all_protocols(void)
{
    for (const dissector_reg_t *r = dissector_reg_proto; r->cb_func; r++)
        r->cb_func();
}

void
register_all_protocol_handoffs(void)
{
    for (const dissector_reg_t *r = dissector_reg_handoff; r->cb_func; r++)
        r->cb_func();
}

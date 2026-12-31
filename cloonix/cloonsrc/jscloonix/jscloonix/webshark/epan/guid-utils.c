/* guid-utils.c
 * GUID handling
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 *
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <string.h>
#include <glib.h>
#include <epan/epan.h>
#include <wsutil/unicode-utils.h>
#include <epan/wmem_scopes.h>
#include "guid-utils.h"

static wmem_tree_t *guid_to_name_tree;


void guids_init(void)
{
	guid_to_name_tree=wmem_tree_new(wmem_epan_scope());
}


unsigned guid_hash(const e_guid_t *guid)
{
	return g_int64_hash((const int64_t *)guid);
}

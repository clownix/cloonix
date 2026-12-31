/** @file
 * Definitions for column handling routines
 * Column preference and format settings.
 *
 * For internal Wireshark useonly. Don't include this header in dissectors!
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __COLUMN_H__
#define __COLUMN_H__

#include <epan/column-utils.h>


void                 get_column_format_matches(bool *, const int);
const char          *get_column_text(column_info *cinfo, const int col);
void col_finalize(column_info *cinfo);
void build_column_format_array(column_info *cinfo);
void column_register_fields(void);

#endif /* column.h */

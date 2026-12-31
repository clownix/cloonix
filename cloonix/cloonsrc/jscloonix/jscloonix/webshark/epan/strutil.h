/* strutil.h
 * String utility definitions
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __STRUTIL_H__
#define __STRUTIL_H__

#include <epan/wmem_scopes.h>
#include <wsutil/str_util.h>


int        get_token_len(const unsigned char *linep, const unsigned char *lineend,
    const unsigned char **next_token);

bool       hex_str_to_bytes(const char *hex_str, GByteArray *bytes,
    bool force_separators);


bool       rel_oid_str_to_bytes(const char *oid_str, GByteArray *bytes, bool is_absolute);

bool       oid_str_to_bytes(const char *oid_str, GByteArray *bytes);


#define FORMAT_LABEL_REPLACE_SPACE      (0x1 << 0)

size_t ws_label_strcpy(char *label_str, size_t bufsize, size_t pos, const uint8_t *str, int flags);

size_t ws_label_strcat(char *label_str, size_t bufsize, const uint8_t *str, int flags);

unsigned char module_check_valid_name(const char *name, bool lower_only);


#endif /* __STRUTIL_H__ */

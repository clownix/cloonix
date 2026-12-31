/** @file
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WSUTIL_REGEX_H__
#define __WSUTIL_REGEX_H__

#include <wireshark.h>


struct _ws_regex;
typedef struct _ws_regex ws_regex_t;


#define WS_REGEX_CASELESS       (1U << 0)

 ws_regex_t *
ws_regex_compile_ex(const char *patt, ssize_t size, char **errmsg, unsigned flags);

/** Matches a null-terminated subject string. */
 bool
ws_regex_matches(const ws_regex_t *re, const char *subj);

/** Matches a subject string length in 8 bit code units. */
 bool
ws_regex_matches_length(const ws_regex_t *re,
                        const char *subj, ssize_t subj_length);


 void
ws_regex_free(ws_regex_t *re);

 const char *
ws_regex_pattern(const ws_regex_t *re);


#endif /* __WSUTIL_REGEX_H__ */

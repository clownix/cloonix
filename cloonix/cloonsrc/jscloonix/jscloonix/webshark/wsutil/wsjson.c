/* wsjson.c
 * JSON parsing functions.
 *
 * Copyright 2016, Dario Lombardo
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Reduced for webshark: json_validate only. */

#include "config.h"

#include "wsjson.h"

#include <wsutil/jsmn.h>

bool
json_validate(const uint8_t *buf, const size_t len)
{
    /* We expect no more than 1024 tokens */
    unsigned max_tokens = 1024;
    jsmntok_t* t;
    jsmn_parser p;
    int rcode;

    if (len == 0 || buf[0] == '\0')
        return false;
    t = g_new0(jsmntok_t, max_tokens);
    jsmn_init(&p);
    rcode = jsmn_parse(&p, buf, len, t, max_tokens);
    g_free(t);
    return rcode >= 0;
}

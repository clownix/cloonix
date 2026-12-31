/** @file
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WS_ASSERT_H__
#define __WS_ASSERT_H__


#include "config.h"
#include <stdbool.h>
#include <string.h>
#include <wsutil/wmem/wmem.h>

#define WS_ASSERT_ENABLED       1


#define ws_assert_if_active(active, expr) \
        do {                                                \
            if ((active) && !(expr))                        \
                ws_error("assertion failed: %s", #expr);    \
        } while (0)


#define ws_assert(expr) \
        ws_assert_if_active(WS_ASSERT_ENABLED, expr)


#define ws_assert_not_reached() \
        ws_error("assertion \"not reached\" failed")


#endif /* __WS_ASSERT_H__ */

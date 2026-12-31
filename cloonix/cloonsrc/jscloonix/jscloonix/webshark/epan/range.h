/* range.h
 * Range routines
 *
 * Dick Gooris <gooris@lucent.com>
 * Ulf Lamping <ulf.lamping@web.de>
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __RANGE_H__
#define __RANGE_H__

#include <epan/wmem_scopes.h>


/** @file
 * Range strings a variant of value_strings
 */

/**@todo where's the best place for these? */

typedef struct range_admin_tag {
    uint32_t low;
    uint32_t high;
} range_admin_t;

/** user specified range(s) */
typedef struct epan_range {
    unsigned        nranges;   /**< number of entries in ranges */
    range_admin_t   ranges[];  /**< flexible array of range entries */
} range_t;

/**
 * Return value from range_convert_str().
 */
typedef enum {
    CVT_NO_ERROR,
    CVT_SYNTAX_ERROR,
    CVT_NUMBER_TOO_BIG
} convert_ret_t;


convert_ret_t range_convert_str(wmem_allocator_t *scope, range_t **range, const char *es, uint32_t max_value);
convert_ret_t range_convert_str_work(wmem_allocator_t *scope, range_t **range, const char *es,
    uint32_t max_value, bool err_on_max);

bool value_is_in_range(const range_t *range, uint32_t val);


#endif /* __RANGE_H__ */

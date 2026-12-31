/* unit_strings.h
 * Units to append to field values
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __UNIT_STRINGS_H__
#define __UNIT_STRINGS_H__

#include <stdint.h>


typedef struct unit_name_string {
    char *singular;     /**< name to use for 1 unit */
    char *plural;       /**< name to use for < 1 or > 1 units */
} unit_name_string;

const char* unit_name_string_get_value(uint32_t value, const unit_name_string* units);
const char* unit_name_string_get_value64(uint64_t value, const unit_name_string* units);
const char* unit_name_string_get_double(double value, const unit_name_string* units);
extern const unit_name_string units_byte_bytes;
extern const unit_name_string units_octet_octets;
extern const unit_name_string units_second_seconds; // full unit name "second[s?]"
extern const unit_name_string units_nanosecond_nanoseconds; // full unit name "nanosecond[s?]"
extern const unit_name_string units_decibels;
extern const unit_name_string units_dbm;
extern const unit_name_string units_mhz;
extern const unit_name_string units_microwatts;


#endif /* __UNIT_STRINGS_H__ */

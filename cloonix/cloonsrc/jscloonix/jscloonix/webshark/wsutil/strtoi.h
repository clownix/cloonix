/** @file
 * Utilities to convert strings to integers
 *
 * Copyright 2016, Dario Lombardo
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef _WS_STRTOI_H
#define _WS_STRTOI_H

#include <stdbool.h>
#include <inttypes.h>


bool ws_strtoi64(const char* str, const char** endptr, int64_t* cint);
bool ws_strtoi32(const char* str, const char** endptr, int32_t* cint);

bool ws_strtou64(const char* str, const char** endptr, uint64_t* cint);
bool ws_strtou32(const char* str, const char** endptr, uint32_t* cint);
bool ws_strtou8 (const char* str, const char** endptr, uint8_t*  cint);


bool ws_hexstrtou32(const char* str, const char** endptr, uint32_t* cint);
bool ws_hexstrtou8 (const char* str, const char** endptr, uint8_t*  cint);

bool ws_basestrtou64(const char* str, const char** endptr, uint64_t* cint, int base);
bool ws_basestrtou32(const char* str, const char** endptr, uint32_t* cint, int base);
bool ws_basestrtou8 (const char* str, const char** endptr, uint8_t*  cint, int base);


#endif

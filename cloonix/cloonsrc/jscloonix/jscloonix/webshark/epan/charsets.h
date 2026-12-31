/** @file
 * Routines for handling character sets
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __CHARSETS_H__
#define __CHARSETS_H__


/*
 * Translation tables that map the upper 128 code points in single-byte
 * "extended ASCII" character encodings to Unicode code points in the
 * Basic Multilingual Plane.
 */


uint8_t * get_ascii_string(wmem_allocator_t *scope, const uint8_t *ptr, int length);

uint8_t * get_utf_8_string(wmem_allocator_t *scope, const uint8_t *ptr, int length);


uint8_t * get_utf_16_string(wmem_allocator_t *scope, const uint8_t *ptr, int length, unsigned encoding);


#endif /* __CHARSETS_H__ */


/** @file
 * Definitions for value_string structures and routines
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __VALUE_STRING_H__
#define __VALUE_STRING_H__

#include <stdint.h>

#include <epan/wmem_scopes.h>


typedef struct _value_string {
    uint32_t     value;
    const char *strptr;
} value_string;


#define _VS_ENUM_XXX(array_name, macro) \
enum { \
    array_name##_VALUE_STRING_LIST(macro) \
    _##array_name##_ENUM_DUMMY = 0 \
}

#define _VS_ARRAY_SC_XXX(array_name, macro, sc)  \
    _VS_ARRAY_SC_TYPE_NAME(array_name, sc) = { \
    array_name##_VALUE_STRING_LIST(macro) \
    { 0, NULL } \
}

#define _VS_ARRAY_XXX(array_name, macro)  \
    _VS_ARRAY_TYPE_NAME(array_name) = { \
    array_name##_VALUE_STRING_LIST(macro) \
    { 0, NULL } \
}

#define _VS_ARRAY_SC_TYPE_NAME(array_name, sc) sc const value_string array_name[]
#define _VS_ARRAY_TYPE_NAME(array_name) const value_string array_name[]

#define _VS_ENUM_ENTRY( name, value, string) name = value,
#define _VS_ARRAY_ENTRY(name, value, string) { value, string },

#define _VS_ENUM_ENTRY2( name, value) name = value,
#define _VS_ARRAY_ENTRY2(name, value) { value, #name },

const char * val_to_str(const uint32_t val, const value_string *vs, const char *fmt)
G_GNUC_PRINTF(3, 0);

char * val_to_str_wmem(wmem_allocator_t *scope, const uint32_t val, const value_string *vs, const char *fmt)
G_GNUC_PRINTF(4, 0);

const char * val_to_str_const(const uint32_t val, const value_string *vs, const char *unknown_str);

const char * try_val_to_str(const uint32_t val, const value_string *vs);

const char * try_val_to_str_idx(const uint32_t val, const value_string *vs, int *idx);


typedef struct _val64_string {
    uint64_t     value;
    const char *strptr;
} val64_string;


const char * try_val64_to_str(const uint64_t val, const val64_string *vs);

const char * try_val64_to_str_idx(const uint64_t val, const val64_string *vs, int *idx);


typedef struct _value_string_ext value_string_ext;
typedef const value_string *(*_value_string_match2_t)(const uint32_t, value_string_ext*);

struct _value_string_ext {
    _value_string_match2_t _vs_match2;
    uint32_t               _vs_first_value; /* first value of the value_string array       */
    unsigned               _vs_num_entries; /* number of entries in the value_string array */
                                            /*  (excluding final {0, NULL})                */
    const value_string    *_vs_p;           /* the value string array address              */
    const char            *_vs_name;        /* vse "Name" (for error messages)             */
};

#define VALUE_STRING_EXT_VS_P(x)           (x)->_vs_p

const value_string * _try_val_to_str_ext_init(const uint32_t val, value_string_ext *vse);
#define VALUE_STRING_EXT_INIT(x) { _try_val_to_str_ext_init, 0, G_N_ELEMENTS(x)-1, x, #x }


const char * val_to_str_ext(const uint32_t val, value_string_ext *vse, const char *fmt)
G_GNUC_PRINTF(3, 0);


const char * val_to_str_ext_const(const uint32_t val, value_string_ext *vs, const char *unknown_str);

const char * try_val_to_str_ext(const uint32_t val, value_string_ext *vse);


typedef struct _val64_string_ext val64_string_ext;
typedef const val64_string *(*_val64_string_match2_t)(const uint64_t, val64_string_ext*);

struct _val64_string_ext {
    _val64_string_match2_t _vs_match2;
    uint64_t               _vs_first_value; /* first value of the val64_string array       */
    unsigned               _vs_num_entries; /* number of entries in the val64_string array */
                                            /*  (excluding final {0, NULL})                */
    const val64_string    *_vs_p;           /* the value string array address              */
    const char            *_vs_name;        /* vse "Name" (for error messages)             */
};

#define VAL64_STRING_EXT_VS_P(x)           (x)->_vs_p

const val64_string * _try_val64_to_str_ext_init(const uint64_t val, val64_string_ext *vse);
#define VAL64_STRING_EXT_INIT(x) { _try_val64_to_str_ext_init, 0, G_N_ELEMENTS(x)-1, x, #x }


const char * val64_to_str_ext(const uint64_t val, val64_string_ext *vse, const char *fmt)
G_GNUC_PRINTF(3, 0);


const char * try_val64_to_str_ext(const uint64_t val, val64_string_ext *vse);


typedef struct _string_string {
    const char *value;
    const char *strptr;
} string_string;

const char * str_to_str(const char *val, const string_string *vs, const char *fmt)
G_GNUC_PRINTF(3, 0);

const char * try_str_to_str(const char *val, const string_string *vs);

const char * try_str_to_str_idx(const char *val, const string_string *vs, int *idx);

typedef struct _range_string {
    uint64_t     value_min;
    uint64_t     value_max;
    const char *strptr;
} range_string;

const char * rval_to_str(const uint32_t val, const range_string *rs, const char *fmt)
G_GNUC_PRINTF(3, 0);

const char * rval_to_str_const(const uint32_t val, const range_string *rs, const char *unknown_str);
const char * try_rval_to_str(const uint32_t val, const range_string *rs);
const char * try_rval_to_str_idx(const uint32_t val, const range_string *rs, int *idx);
const char * try_rval64_to_str(const uint64_t val, const range_string *rs);
const char * try_rval64_to_str_idx(const uint64_t val, const range_string *rs, int *idx);

typedef struct _bytes_string {
  const uint8_t *value;
  const size_t  value_length;
  const char   *strptr;
} bytes_string;

const char * bytesprefix_to_str(const uint8_t *haystack, const size_t haystack_len, const bytes_string *bs, const char *fmt)
G_GNUC_PRINTF(4, 0);
const char * try_bytesprefix_to_str(const uint8_t *haystack, const size_t haystack_len, const bytes_string *bs);


#endif /* __VALUE_STRING_H__ */

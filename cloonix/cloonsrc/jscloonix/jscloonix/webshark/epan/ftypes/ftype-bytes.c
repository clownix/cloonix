/*
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 2001 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"

#include <ftypes-int.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <epan/strutil.h>
#include <epan/oids.h>
#include <epan/osi-utils.h>
#include <epan/to_str.h>
#include <wsutil/array.h>

static void
bytes_fvalue_new(fvalue_t *fv)
{
	fv->value.bytes = NULL;
}

static void
bytes_fvalue_copy(fvalue_t *dst, const fvalue_t *src)
{
	dst->value.bytes = g_bytes_ref(src->value.bytes);
}

static void
bytes_fvalue_free(fvalue_t *fv)
{
	if (fv->value.bytes) {
		g_bytes_unref(fv->value.bytes);
		fv->value.bytes = NULL;
	}
}

static void
bytes_fvalue_set(fvalue_t *fv, GBytes *value)
{
	/* Free up the old value, if we have one */
	bytes_fvalue_free(fv);

	fv->value.bytes = g_bytes_ref(value);
}

static GBytes *
bytes_fvalue_get(fvalue_t *fv)
{
	return g_bytes_ref(fv->value.bytes);
}

static char *
oid_to_repr(wmem_allocator_t *scope, const fvalue_t *fv, ftrepr_t rtype , int field_display )
{
	return oid_encoded2string(scope, g_bytes_get_data(fv->value.bytes, NULL), (unsigned)g_bytes_get_size(fv->value.bytes));
}


static char *
system_id_to_repr(wmem_allocator_t *scope, const fvalue_t *fv, ftrepr_t rtype , int field_display )
{
	return print_system_id(scope,  g_bytes_get_data(fv->value.bytes, NULL), (unsigned)g_bytes_get_size(fv->value.bytes));
}

char *
bytes_to_dfilter_repr(wmem_allocator_t *scope,
			const uint8_t *src, size_t src_size)
{
	char *buf;
	size_t max_char_size;
	char *buf_ptr;

	/* Include space for extra punct and '\0'. */
	max_char_size = src_size * 3 + 1;

	buf = wmem_alloc(scope, max_char_size);
	buf_ptr = bytes_to_hexstr_punct(buf, src, src_size, ':');
	if (src_size == 1)
		*buf_ptr++ = ':';
	*buf_ptr = '\0';
	return buf;
}

static char *
bytes_to_repr(wmem_allocator_t *scope, const fvalue_t *fv, ftrepr_t rtype, int field_display)
{
	char separator;
	const uint8_t *bytes;
	size_t bytes_size;

	bytes = g_bytes_get_data(fv->value.bytes, &bytes_size);

	if (rtype == FTREPR_DFILTER) {
		if (bytes_size == 0) {
			/* An empty byte array in a display filter is represented as "" */
			return wmem_strdup(scope, "\"\"");
		}
		return bytes_to_dfilter_repr(scope, bytes, bytes_size);
	}

	switch(FIELD_DISPLAY(field_display))
	{
	case SEP_DOT:
		separator = '.';
		break;
	case SEP_DASH:
		separator = '-';
		break;
	case SEP_SPACE:
	case SEP_COLON:
	case BASE_NONE:
	default:
		separator = ':';
		break;
	}

	if (bytes_size) {
		return bytes_to_str_punct_maxlen(scope, bytes, bytes_size, separator, 0);
	}

	return wmem_strdup(scope, "");
}

static bool
bytes_from_string(fvalue_t *fv, const char *s, size_t len, char **err_msg )
{
	GByteArray	*bytes;

	bytes = g_byte_array_new();

	if (len == 0)
		len = strlen(s);

	g_byte_array_append(bytes, (const uint8_t *)s, (unsigned)len);

	/* Free up the old value, if we have one */
	bytes_fvalue_free(fv);
	fv->value.bytes = g_byte_array_free_to_bytes(bytes);

	return true;
}

GByteArray *
byte_array_from_literal(const char *s, char **err_msg)
{
	GByteArray	*bytes;
	bool	res;

	/* Skip leading colon if any. */
	if (*s == ':')
		s++;

	/*
	 * Special case where the byte string is specified using a one byte
	 * hex literal. We can't allow this for byte strings that are longer
	 * than one byte, because then we'd have to know which endianness the
	 * byte string should be in.
	 */
	if (strlen(s) == 4 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		s = s + 2;

	bytes = g_byte_array_new();

	/* Hack: If we have a binary number 0bXXXXXXXX use that as a byte array
	 * of length one. This is ambiguous because it can also be
	 * parsed (without separators) as a byte array of length 5:
	 * 	0bXXXXXXXX = 0b:XX:XX:XX:XX = { 0x0b, 0xXX, 0xXX, 0xXX, 0xXX } */
	if (strlen(s) == 10 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B') &&
						(s[2] == '0' || s[2] == '1')) {
		errno = 0;
		char *endptr;
		long number = strtol(s + 2, &endptr, 2);
		if (errno == 0 && *endptr == '\0' && number >= 0x0 && number <= 0xff) {
			uint8_t byte = (uint8_t)number;
			g_byte_array_append(bytes, &byte, 1);
			return bytes;
		}
	}

	res = hex_str_to_bytes(s, bytes, false);

	if (!res) {
		if (err_msg != NULL)
			*err_msg = ws_strdup_printf("\"%s\" is not a valid byte string.", s);
		g_byte_array_free(bytes, true);
		return NULL;
	}

	return bytes;
}

static bool
bytes_from_literal(fvalue_t *fv, const char *s, bool allow_partial_value , char **err_msg)
{
	GByteArray	*bytes;

	bytes = byte_array_from_literal(s, err_msg);
	if (bytes == NULL)
		return false;

	/* Free up the old value, if we have one */
	bytes_fvalue_free(fv);

	fv->value.bytes = g_byte_array_free_to_bytes(bytes);

	return true;
}

GByteArray *
byte_array_from_charconst(unsigned long num, char **err_msg)
{
	if (num > UINT8_MAX) {
		if (err_msg) {
			*err_msg = ws_strdup_printf("%lu is too large for a byte value", num);
		}
		return NULL;
	}

	GByteArray *bytes = g_byte_array_new();
	uint8_t one_byte = (uint8_t)num;
	g_byte_array_append(bytes, &one_byte, 1);
	return bytes;
}

static bool
bytes_from_charconst(fvalue_t *fv, unsigned long num, char **err_msg)
{
	GByteArray	*bytes;

	bytes = byte_array_from_charconst(num, err_msg);
	if (bytes == NULL)
		return false;

	/* Free up the old value, if we have one */
	bytes_fvalue_free(fv);

	fv->value.bytes = g_byte_array_free_to_bytes(bytes);

	return true;
}

static bool
bytes_from_uinteger64(fvalue_t *fv, const char *s , uint64_t num, char **err_msg)
{
	if (num > UINT8_MAX) {
		if (err_msg) {
			*err_msg = ws_strdup_printf("%s is too large for a byte value", s);
		}
		return false;
	}

	return bytes_from_charconst(fv, (unsigned long)num, err_msg);
}

static bool
bytes_from_sinteger64(fvalue_t *fv, const char *s, int64_t num, char **err_msg)
{
	if (num < 0) {
		if (err_msg) {
			*err_msg = ws_strdup_printf("Byte values cannot be negative");
		}
		return false;
	}
	return bytes_from_uinteger64(fv, s, (uint64_t)num, err_msg);
}


static bool
ether_from_literal(fvalue_t *fv, const char *s, bool allow_partial_value, char **err_msg)
{
	/*
	 * Don't request an error message if bytes_from_literal fails;
	 * if it does, we'll report an error specific to this address
	 * type.
	 */
	if (bytes_from_literal(fv, s, true, NULL)) {
		if (g_bytes_get_size(fv->value.bytes) > FT_ETHER_LEN) {
			if (err_msg != NULL) {
				*err_msg = ws_strdup_printf("\"%s\" contains too many bytes to be a valid Ethernet address.",
				    s);
			}
			return false;
		}
		else if (g_bytes_get_size(fv->value.bytes) < FT_ETHER_LEN && !allow_partial_value) {
			if (err_msg != NULL) {
				*err_msg = ws_strdup_printf("\"%s\" contains too few bytes to be a valid Ethernet address.",
				    s);
			}
			return false;
		}

		return true;
	}

	/* XXX - Try resolving as an Ethernet host name and parse that? */

	if (err_msg != NULL)
		*err_msg = ws_strdup_printf("\"%s\" is not a valid Ethernet address.", s);
	return false;
}

static bool
oid_from_literal(fvalue_t *fv, const char *s, bool allow_partial_value , char **err_msg)
{
	GByteArray	*bytes;
	bool	res;

	bytes = g_byte_array_new();
	res = oid_str_to_bytes(s, bytes);
	if (!res) {
		if (err_msg != NULL)
			*err_msg = ws_strdup_printf("\"%s\" is not a valid OBJECT IDENTIFIER.", s);
		g_byte_array_free(bytes, true);
		return false;
	}

	/* Free up the old value, if we have one */
	bytes_fvalue_free(fv);
	fv->value.bytes = g_byte_array_free_to_bytes(bytes);

	return true;
}


static bool
system_id_from_literal(fvalue_t *fv, const char *s, bool allow_partial_value , char **err_msg)
{
	/*
	 * Don't request an error message if bytes_from_literal fails;
	 * if it does, we'll report an error specific to this address
	 * type.
	 */
	if (bytes_from_literal(fv, s, true, NULL)) {
		if (g_bytes_get_size(fv->value.bytes) > MAX_SYSTEMID_LEN) {
			if (err_msg != NULL) {
				*err_msg = ws_strdup_printf("\"%s\" contains too many bytes to be a valid OSI System-ID.",
				    s);
			}
			return false;
		}

		return true;
	}

	/* XXX - need better validation of OSI System-ID address */

	if (err_msg != NULL)
		*err_msg = ws_strdup_printf("\"%s\" is not a valid OSI System-ID.", s);
	return false;
}


static unsigned
len(fvalue_t *fv)
{
	return (unsigned)g_bytes_get_size(fv->value.bytes);
}

static void
slice(fvalue_t *fv, GByteArray *bytes, unsigned offset, unsigned length)
{
	const uint8_t *data = (const uint8_t *)g_bytes_get_data(fv->value.bytes, NULL) + offset;
	g_byte_array_append(bytes, data, length);
}

static enum ft_result
cmp_order(const fvalue_t *fv_a, const fvalue_t *fv_b, int *cmp)
{
	*cmp = g_bytes_compare(fv_a->value.bytes, fv_b->value.bytes);
	return FT_OK;
}

static enum ft_result
bytes_bitwise_and(fvalue_t *fv_dst, const fvalue_t *fv_a, const fvalue_t *fv_b, char **err_ptr )
{
	GByteArray	*dst;
	const uint8_t *p_a, *p_b;
	size_t size_a, size_b;

	p_a = g_bytes_get_data(fv_a->value.bytes, &size_a);
	p_b = g_bytes_get_data(fv_b->value.bytes, &size_b);

	size_t len = MIN(size_a, size_b);
	if (len == 0) {
		fv_dst->value.bytes = g_bytes_new(NULL, 0);
		return FT_OK;
	}

	dst = g_byte_array_sized_new((unsigned)len);
	for (size_t i = 0; i < len; i++) {
		uint8_t byte = p_a[i] & p_b[i];
		g_byte_array_append(dst, &byte, 1);
	}
	fv_dst->value.bytes = g_byte_array_free_to_bytes(dst);
	return FT_OK;
}

static enum ft_result
cmp_contains(const fvalue_t *fv_a, const fvalue_t *fv_b, bool *contains)
{
	const void *data_a, *data_b;
	size_t size_a, size_b;

	data_a = g_bytes_get_data(fv_a->value.bytes, &size_a);
	data_b = g_bytes_get_data(fv_b->value.bytes, &size_b);

	if (ws_memmem(data_a, size_a, data_b, size_b)) {
		*contains = true;
	}
	else {
		*contains = false;
	}

	return FT_OK;
}

static enum ft_result
cmp_matches(const fvalue_t *fv, const ws_regex_t *regex, bool *matches)
{
	const void *data;
	size_t data_size;

	data = g_bytes_get_data(fv->value.bytes, &data_size);

	*matches = ws_regex_matches_length(regex, data, data_size);
	return FT_OK;
}

static unsigned
bytes_hash(const fvalue_t *fv)
{
	return g_bytes_hash(fv->value.bytes);
}

static bool
bytes_is_zero(const fvalue_t *fv)
{
	const uint8_t *data;
	size_t data_size;

	data = g_bytes_get_data(fv->value.bytes, &data_size);

	if (data_size == 0)
		return true;

	for (size_t i = 0; i < data_size; i++) {
		if (data[i] != 0) {
			return false;
		}
	}
	return true;
}

void
ftype_register_bytes(void)
{

	static const ftype_t bytes_type = {
		FT_BYTES,			/* ftype */
		0,				/* wire_size */
		bytes_fvalue_new,		/* new_value */
		bytes_fvalue_copy,		/* copy_value */
		bytes_fvalue_free,		/* free_value */
		bytes_from_literal,		/* val_from_literal */
		bytes_from_string,		/* val_from_string */
		bytes_from_charconst,		/* val_from_charconst */
		bytes_from_uinteger64,		/* val_from_uinteger64 */
		bytes_from_sinteger64,		/* val_from_sinteger64 */
		NULL,				/* val_from_double */
		bytes_to_repr,			/* val_to_string_repr */

		NULL,				/* val_to_uinteger64 */
		NULL,				/* val_to_sinteger64 */
		NULL,				/* val_to_double */

		{ .set_value_bytes = bytes_fvalue_set },	/* union set_value */
		{ .get_value_bytes = bytes_fvalue_get },	/* union get_value */

		cmp_order,
		cmp_contains,
		cmp_matches,

		bytes_hash,			/* hash */
		bytes_is_zero,			/* is_zero */
		NULL,				/* is_negative */
		len,
		(FvalueSlice)slice,
		bytes_bitwise_and,		/* bitwise_and */
		NULL,				/* unary_minus */
		NULL,				/* add */
		NULL,				/* subtract */
		NULL,				/* multiply */
		NULL,				/* divide */
		NULL,				/* modulo */
	};

	static const ftype_t ether_type = {
		FT_ETHER,			/* ftype */
		FT_ETHER_LEN,			/* wire_size */
		bytes_fvalue_new,		/* new_value */
		bytes_fvalue_copy,		/* copy_value */
		bytes_fvalue_free,		/* free_value */
		ether_from_literal,		/* val_from_literal */
		NULL,				/* val_from_string */
		NULL,				/* val_from_charconst */
		NULL,				/* val_from_uinteger64 */
		NULL,				/* val_from_sinteger64 */
		NULL,				/* val_from_double */
		bytes_to_repr,			/* val_to_string_repr */

		NULL,				/* val_to_uinteger64 */
		NULL,				/* val_to_sinteger64 */
		NULL,				/* val_to_double */

		{ .set_value_bytes = bytes_fvalue_set },	/* union set_value */
		{ .get_value_bytes = bytes_fvalue_get },	/* union get_value */

		cmp_order,
		cmp_contains,
		cmp_matches,

		bytes_hash,			/* hash */
		bytes_is_zero,			/* is_zero */
		NULL,				/* is_negative */
		len,
		(FvalueSlice)slice,
		bytes_bitwise_and,		/* bitwise_and */
		NULL,				/* unary_minus */
		NULL,				/* add */
		NULL,				/* subtract */
		NULL,				/* multiply */
		NULL,				/* divide */
		NULL,				/* modulo */
	};

	static const ftype_t oid_type = {
		FT_OID,			/* ftype */
		0,			/* wire_size */
		bytes_fvalue_new,		/* new_value */
		bytes_fvalue_copy,		/* copy_value */
		bytes_fvalue_free,		/* free_value */
		oid_from_literal,		/* val_from_literal */
		NULL,				/* val_from_string */
		NULL,				/* val_from_charconst */
		NULL,				/* val_from_uinteger64 */
		NULL,				/* val_from_sinteger64 */
		NULL,				/* val_from_double */
		oid_to_repr,			/* val_to_string_repr */

		NULL,				/* val_to_uinteger64 */
		NULL,				/* val_to_sinteger64 */
		NULL,				/* val_to_double */

		{ .set_value_bytes = bytes_fvalue_set },	/* union set_value */
		{ .get_value_bytes = bytes_fvalue_get },	/* union get_value */

		cmp_order,
		cmp_contains,
		NULL,				/* cmp_matches */

		bytes_hash,			/* hash */
		bytes_is_zero,			/* is_zero */
		NULL,				/* is_negative */
		len,
		(FvalueSlice)slice,
		bytes_bitwise_and,		/* bitwise_and */
		NULL,				/* unary_minus */
		NULL,				/* add */
		NULL,				/* subtract */
		NULL,				/* multiply */
		NULL,				/* divide */
		NULL,				/* modulo */
	};

	static const ftype_t system_id_type = {
		FT_SYSTEM_ID,			/* ftype */
		0,			/* wire_size */
		bytes_fvalue_new,		/* new_value */
		bytes_fvalue_copy,		/* copy_value */
		bytes_fvalue_free,		/* free_value */
		system_id_from_literal,		/* val_from_literal */
		NULL,				/* val_from_string */
		NULL,				/* val_from_charconst */
		NULL,				/* val_from_uinteger64 */
		NULL,				/* val_from_sinteger64 */
		NULL,				/* val_from_double */
		system_id_to_repr,		/* val_to_string_repr */

		NULL,				/* val_to_uinteger64 */
		NULL,				/* val_to_sinteger64 */
		NULL,				/* val_to_double */

		{ .set_value_bytes = bytes_fvalue_set }, /* union set_value */
		{ .get_value_bytes = bytes_fvalue_get },	/* union get_value */

		cmp_order,
		cmp_contains,
		NULL,				/* cmp_matches */

		bytes_hash,			/* hash */
		bytes_is_zero,			/* is_zero */
		NULL,				/* is_negative */
		len,
		(FvalueSlice)slice,
		bytes_bitwise_and,		/* bitwise_and */
		NULL,				/* unary_minus */
		NULL,				/* add */
		NULL,				/* subtract */
		NULL,				/* multiply */
		NULL,				/* divide */
		NULL,				/* modulo */
	};

	ftype_register(FT_BYTES, &bytes_type);
	ftype_register(FT_ETHER, &ether_type);
	ftype_register(FT_OID, &oid_type);
	ftype_register(FT_SYSTEM_ID, &system_id_type);
}


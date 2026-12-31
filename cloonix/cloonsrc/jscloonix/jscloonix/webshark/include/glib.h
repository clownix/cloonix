/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What the wireshark code uses of glib, under the same names: wsutil/glib_min.c.
   No thread, no locale, an allocation refused ends the program. */
#ifndef GLIB_MIN_H
#define GLIB_MIN_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <limits.h>
#include <float.h>
#include <arpa/inet.h>
#include <endian.h>

typedef int gboolean;
#define FALSE 0
#define TRUE  1
typedef unsigned guint;
typedef size_t gsize;
typedef int64_t gint64;
typedef uint32_t gunichar;
typedef uint16_t gunichar2;
typedef void *gpointer;

#define G_LITTLE_ENDIAN 1234
#define G_BIG_ENDIAN    4321
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define G_BYTE_ORDER    G_BIG_ENDIAN
#else
#define G_BYTE_ORDER    G_LITTLE_ENDIAN
#endif
#define G_USEC_PER_SEC  1000000
#define G_STRFUNC       __func__
#define G_MAXSSIZE      SSIZE_MAX

#undef MAX
#undef MIN
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define CLAMP(x, a, b) (((x) > (b)) ? (b) : (((x) < (a)) ? (a) : (x)))
#define G_N_ELEMENTS(a) (sizeof(a) / sizeof((a)[0]))
#define G_STRINGIFY_(x) #x
#define G_STRINGIFY(x) G_STRINGIFY_(x)
#define G_LIKELY(x)   __builtin_expect(!!(x), 1)
#define G_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define G_GNUC_PRINTF(f, a) __attribute__((format(printf, f, a)))
#define G_GNUC_MALLOC __attribute__((malloc))
#define G_GNUC_ALLOC_SIZE(n) __attribute__((alloc_size(n)))
#define G_GNUC_WARN_UNUSED_RESULT __attribute__((warn_unused_result))
#define G_GNUC_NULL_TERMINATED __attribute__((sentinel))
#define GUINT_TO_POINTER(u) ((void *) (uintptr_t) (u))
#define GINT_TO_POINTER(i)  ((void *) (intptr_t) (i))
#define GPOINTER_TO_UINT(p) ((guint) (uintptr_t) (p))
#define GPOINTER_TO_INT(p)  ((int) (intptr_t) (p))
#define g_htons htons
#define g_htonl htonl
#define g_ntohs ntohs
#define g_ntohl ntohl
#define GUINT64_FROM_BE be64toh
#define GUINT64_TO_BE   htobe64

void glib_failed(const char *file, int line, const char *what)
  __attribute__((noreturn));
#define g_assert_not_reached() glib_failed(__FILE__, __LINE__, "not reached")
#define g_return_val_if_fail(x, v) do { if (!(x)) return (v); } while (0)

/* memory */
void *g_malloc(size_t len) G_GNUC_MALLOC G_GNUC_ALLOC_SIZE(1);
void *g_malloc0(size_t len) G_GNUC_MALLOC G_GNUC_ALLOC_SIZE(1);
void *g_realloc(void *p, size_t len);
void *g_memdup2(const void *p, size_t len);
#define g_free free
#define g_new(type, nb)  ((type *) g_malloc(sizeof(type) * (nb)))
#define g_new0(type, nb) ((type *) g_malloc0(sizeof(type) * (nb)))
#define g_slice_new(type)     g_new(type, 1)
#define g_slice_new0(type)    g_new0(type, 1)
#define g_slice_free(type, p) free(p)
#define g_slice_alloc(len)    g_malloc(len)
#define g_slice_free1(len, p) free(p)

/* strings */
typedef struct { char *str; size_t len, allocated_len; } GString;
char *g_strdup(const char *s);
char *g_strdup_printf(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
size_t g_strlcpy(char *to, const char *from, size_t len);
size_t g_strlcat(char *to, const char *from, size_t len);
char *g_strstrip(char *s);
char *g_strchomp(char *s);
char **g_strsplit_set(const char *s, const char *set, int max);
guint g_strv_length(char **v);
void g_strfreev(char **v);
char *g_ascii_strdown(const char *s, ssize_t len);
char *g_ascii_strup(const char *s, ssize_t len);
int g_ascii_strcasecmp(const char *a, const char *b);
int g_ascii_strncasecmp(const char *a, const char *b, size_t len);
int g_strcmp0(const char *a, const char *b);
#define g_snprintf snprintf
#define g_stpcpy stpcpy
#define g_strerror strerror
#define g_ascii_strtod strtod
#define g_ascii_strtoll strtoll
#define g_ascii_strtoull strtoull
#define G_ASCII_DTOSTR_BUF_SIZE 39
#define g_ascii_formatd(to, len, fmt, v) snprintf(to, len, fmt, v)
#define g_ascii_dtostr(to, len, v) snprintf(to, len, "%.17g", v)
#define g_str_has_prefix(s, p) (!strncmp(s, p, strlen(p)))
static inline bool g_ascii_isdigit(char c) { return c >= '0' && c <= '9'; }
static inline bool g_ascii_isupper(char c) { return c >= 'A' && c <= 'Z'; }
static inline bool g_ascii_islower(char c) { return c >= 'a' && c <= 'z'; }
static inline bool g_ascii_isalpha(char c) { return g_ascii_isupper(c & ~32); }
static inline bool g_ascii_isalnum(char c) { return g_ascii_isalpha(c) || g_ascii_isdigit(c); }
static inline bool g_ascii_isprint(char c) { return c >= ' ' && c <= '~'; }
static inline bool g_ascii_isspace(char c) { return c == ' ' || (c >= '\t' && c <= '\r' && c != '\v'); }
static inline bool g_ascii_isxdigit(char c) { return g_ascii_isdigit(c) || ((c & ~32) >= 'A' && (c & ~32) <= 'F'); }
static inline int g_ascii_xdigit_value(char c) { return g_ascii_isdigit(c) ? c - '0' : (c & ~32) - 'A' + 10; }
static inline char g_ascii_tolower(char c) { return g_ascii_isupper(c) ? c + 32 : c; }
static inline char g_ascii_toupper(char c) { return g_ascii_islower(c) ? c - 32 : c; }

GString *g_string_new(const char *s);
GString *g_string_new_len(const char *s, ssize_t len);
char *g_string_free(GString *s, bool with_text);
GString *g_string_append(GString *s, const char *t);
GString *g_string_append_len(GString *s, const char *t, ssize_t len);
GString *g_string_append_unichar(GString *s, gunichar c);
GString *g_string_truncate(GString *s, size_t len);
void g_string_printf(GString *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
void g_string_append_printf(GString *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);

static inline void g_string_append_c(GString *s, char c)
{
  if (s->len + 1 >= s->allocated_len)
    g_string_append_len(s, &c, 1);
  else
    {
    s->str[s->len++] = c;
    s->str[s->len] = 0;
    }
}

/* utf-8 */
bool g_utf8_validate(const char *s, ssize_t len, const char **end);
gunichar g_utf8_get_char(const char *s);
gunichar g_utf8_get_char_validated(const char *s, ssize_t len);
long g_utf8_strlen(const char *s, ssize_t len);
char *g_utf8_offset_to_pointer(const char *s, long nb);
char *g_utf8_prev_char(const char *s);
char *g_utf8_find_prev_char(const char *start, const char *s);
int g_utf8_len(unsigned char first);
#define g_utf8_next_char(s) ((s) + g_utf8_len(*(const unsigned char *) (s)))
int g_unichar_to_utf8(gunichar c, char *to);
bool g_unichar_validate(gunichar c);
bool g_unichar_isprint(gunichar c);
bool g_unichar_isspace(gunichar c);

char *g_base64_encode(const uint8_t *p, size_t len);
uint8_t *g_base64_decode(const char *s, size_t *len);
gint64 g_get_monotonic_time(void);
uint32_t g_random_int(void);

/* hash tables */
typedef void (*GDestroyNotify)(void *p);
typedef void (*GFunc)(void *p, void *arg);
typedef int (*GCompareFunc)(const void *a, const void *b);
typedef guint (*GHashFunc)(const void *key);
typedef gboolean (*GEqualFunc)(const void *a, const void *b);
typedef void (*GHFunc)(void *key, void *value, void *arg);
typedef gboolean (*GHRFunc)(void *key, void *value, void *arg);
typedef struct GHashTable GHashTable;
typedef struct { GHashTable *table; guint at; } GHashTableIter;
guint g_direct_hash(const void *p);
gboolean g_direct_equal(const void *a, const void *b);
guint g_int_hash(const void *p);
gboolean g_int_equal(const void *a, const void *b);
guint g_int64_hash(const void *p);
gboolean g_int64_equal(const void *a, const void *b);
guint g_double_hash(const void *p);
guint g_str_hash(const void *p);
gboolean g_str_equal(const void *a, const void *b);
GHashTable *g_hash_table_new_full(GHashFunc hash, GEqualFunc equal,
                                  GDestroyNotify key_free, GDestroyNotify value_free);
#define g_hash_table_new(hash, equal) g_hash_table_new_full(hash, equal, NULL, NULL)
void g_hash_table_destroy(GHashTable *t);
void g_hash_table_remove_all(GHashTable *t);
gboolean g_hash_table_insert(GHashTable *t, void *key, void *value);
gboolean g_hash_table_add(GHashTable *t, void *key);
void *g_hash_table_lookup(GHashTable *t, const void *key);
gboolean g_hash_table_lookup_extended(GHashTable *t, const void *key,
                                      void **was, void **value);
#define g_hash_table_contains(t, key) g_hash_table_lookup_extended(t, key, NULL, NULL)
gboolean g_hash_table_remove(GHashTable *t, const void *key);
guint g_hash_table_size(GHashTable *t);
void g_hash_table_foreach(GHashTable *t, GHFunc fn, void *arg);
guint g_hash_table_foreach_remove(GHashTable *t, GHRFunc fn, void *arg);
void g_hash_table_iter_init(GHashTableIter *it, GHashTable *t);
gboolean g_hash_table_iter_next(GHashTableIter *it, void **key, void **value);

/* arrays */
typedef struct { void **pdata; guint len, room, refs; GDestroyNotify free; } GPtrArray;
typedef struct { uint8_t *data; guint len, room; } GByteArray;
typedef struct { uint8_t *data; size_t len; guint refs; } GBytes;
GPtrArray *g_ptr_array_new_full(guint room, GDestroyNotify free);
#define g_ptr_array_new() g_ptr_array_new_full(0, NULL)
#define g_ptr_array_sized_new(room) g_ptr_array_new_full(room, NULL)
#define g_ptr_array_new_with_free_func(free) g_ptr_array_new_full(0, free)
void g_ptr_array_add(GPtrArray *a, void *p);
void *g_ptr_array_remove_index(GPtrArray *a, guint i);
void g_ptr_array_sort(GPtrArray *a, GCompareFunc cmp);
GPtrArray *g_ptr_array_ref(GPtrArray *a);
void g_ptr_array_unref(GPtrArray *a);
void **g_ptr_array_free(GPtrArray *a, bool with_data);
#define g_ptr_array_index(a, i) ((a)->pdata[i])
GByteArray *g_byte_array_sized_new(guint room);
#define g_byte_array_new() g_byte_array_sized_new(0)
GByteArray *g_byte_array_append(GByteArray *a, const uint8_t *p, guint len);
GByteArray *g_byte_array_set_size(GByteArray *a, guint len);
GByteArray *g_byte_array_remove_range(GByteArray *a, guint at, guint len);
uint8_t *g_byte_array_free(GByteArray *a, bool with_data);
void g_byte_array_unref(GByteArray *a);
GBytes *g_byte_array_free_to_bytes(GByteArray *a);
GBytes *g_bytes_new(const void *p, size_t len);
GBytes *g_bytes_ref(GBytes *b);
void g_bytes_unref(GBytes *b);
const void *g_bytes_get_data(GBytes *b, size_t *len);
size_t g_bytes_get_size(GBytes *b);
int g_bytes_compare(const void *a, const void *b);
guint g_bytes_hash(const void *b);

/* lists */
typedef struct GSList { void *data; struct GSList *next; } GSList;
GSList *g_slist_append(GSList *l, void *p);
GSList *g_slist_prepend(GSList *l, void *p);
GSList *g_slist_concat(GSList *a, GSList *b);
GSList *g_slist_remove_link(GSList *l, GSList *one);
GSList *g_slist_delete_link(GSList *l, GSList *one);
GSList *g_slist_find_custom(GSList *l, const void *p, GCompareFunc cmp);
GSList *g_slist_nth(GSList *l, guint nb);
guint g_slist_length(GSList *l);
void g_slist_foreach(GSList *l, GFunc fn, void *arg);
void g_slist_free(GSList *l);
void g_slist_free_full(GSList *l, GDestroyNotify fn);
#define g_slist_next(l) ((l) ? (l)->next : NULL)
#endif

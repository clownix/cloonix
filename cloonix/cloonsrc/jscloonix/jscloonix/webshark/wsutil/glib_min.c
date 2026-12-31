/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What the wireshark code uses of glib: include/glib.h. */
#include "config.h"
#include <errno.h>
#include <sys/random.h>

void glib_failed(const char *file, int line, const char *what)
{
  KERR("ERROR %s line:%d %s", file, line, what);
  abort();
}

/* memory */

void *g_realloc(void *p, size_t len)
{
  if (!len)
    {
    free(p);
    return NULL;
    }
  p = realloc(p, len);
  if (!p)
    glib_failed(__FILE__, __LINE__, "no memory");
  return p;
}

void *g_malloc(size_t len)
{
  return g_realloc(NULL, len);
}

void *g_malloc0(size_t len)
{
  void *p = len ? calloc(1, len) : NULL;
  if (len && (!p))
    glib_failed(__FILE__, __LINE__, "no memory");
  return p;
}

void *g_memdup2(const void *p, size_t len)
{
  return (p && len) ? memcpy(g_malloc(len), p, len) : NULL;
}

/* p with room for need of size: *room doubles, NULL and 0 at first */
static void *grown(void *p, guint *room, size_t need, size_t size)
{
  size_t nb = *room ? *room : 16;
  if (need <= *room)
    return p;
  while (nb < need)
    nb *= 2;
  if (nb > INT32_MAX)
    glib_failed(__FILE__, __LINE__, "an array too long");
  *room = nb;
  return g_realloc(p, nb * size);
}

/* strings */

char *g_strdup(const char *s)
{
  return s ? g_memdup2(s, strlen(s) + 1) : NULL;
}

static char *vprinted(const char *fmt, va_list a)
{
  char *s;
  if (vasprintf(&s, fmt, a) < 0)
    glib_failed(__FILE__, __LINE__, "vasprintf");
  return s;
}

char *g_strdup_printf(const char *fmt, ...)
{
  va_list a;
  char *s;
  va_start(a, fmt);
  s = vprinted(fmt, a);
  va_end(a);
  return s;
}

size_t g_strlcpy(char *to, const char *from, size_t len)
{
  size_t n = strlen(from);
  if (len)
    {
    len = MIN(n, len - 1);
    memcpy(to, from, len);
    to[len] = 0;
    }
  return n;
}

size_t g_strlcat(char *to, const char *from, size_t len)
{
  size_t was = strnlen(to, len);
  return was + ((was < len) ? g_strlcpy(to + was, from, len - was) : strlen(from));
}

char *g_strchomp(char *s)
{
  size_t len = strlen(s);
  while (len && g_ascii_isspace(s[len - 1]))
    s[--len] = 0;
  return s;
}

char *g_strstrip(char *s)
{
  char *p = s;
  while (g_ascii_isspace(*p))
    p++;
  memmove(s, p, strlen(p) + 1);
  return g_strchomp(s);
}

char **g_strsplit_set(const char *s, const char *set, int max)
{
  char **v = g_new0(char *, 1);
  int nb = 0;
  size_t len;
  while (*s || nb)
    {
    len = (nb + 1 == max) ? strlen(s) : strcspn(s, set);
    v = g_realloc(v, (nb + 2) * sizeof(*v));
    v[nb] = g_malloc(len + 1);
    memcpy(v[nb], s, len);
    v[nb++][len] = 0;
    v[nb] = NULL;
    if (!s[len])
      break;
    s += len + 1;
    }
  return v;
}

guint g_strv_length(char **v)
{
  guint nb = 0;
  while (v[nb])
    nb++;
  return nb;
}

void g_strfreev(char **v)
{
  guint i;
  for (i = 0; v && v[i]; i++)
    free(v[i]);
  free(v);
}

char *g_ascii_strdown(const char *s, ssize_t len)
{
  char *p, *r = (len < 0) ? g_strdup(s) : strndup(s, len);
  for (p = r; p && *p; p++)
    *p = g_ascii_tolower(*p);
  return r;
}

char *g_ascii_strup(const char *s, ssize_t len)
{
  char *p, *r = (len < 0) ? g_strdup(s) : strndup(s, len);
  for (p = r; p && *p; p++)
    *p = g_ascii_toupper(*p);
  return r;
}

int g_ascii_strncasecmp(const char *a, const char *b, size_t len)
{
  int d;
  for (; len; len--, a++, b++)
    {
    d = (uint8_t) g_ascii_tolower(*a) - (uint8_t) g_ascii_tolower(*b);
    if (d || (!*a))
      return d;
    }
  return 0;
}

int g_ascii_strcasecmp(const char *a, const char *b)
{
  return g_ascii_strncasecmp(a, b, SIZE_MAX);
}

int g_strcmp0(const char *a, const char *b)
{
  if ((!a) || (!b))
    return (a != NULL) - (b != NULL);
  return strcmp(a, b);
}

GString *g_string_append_len(GString *s, const char *t, ssize_t len)
{
  while (s->len + len >= s->allocated_len)
    s->str = g_realloc(s->str, s->allocated_len = 2 * s->allocated_len + 32);
  memcpy(s->str + s->len, t, len);
  s->len += len;
  s->str[s->len] = 0;
  return s;
}

GString *g_string_new_len(const char *s, ssize_t len)
{
  return g_string_append_len(g_new0(GString, 1), s, (len < 0) ? strlen(s) : (size_t) len);
}

GString *g_string_new(const char *s)
{
  return g_string_new_len(s ? s : "", -1);
}

char *g_string_free(GString *s, bool with_text)
{
  char *str = with_text ? NULL : s->str;
  if (with_text)
    free(s->str);
  free(s);
  return str;
}

GString *g_string_append(GString *s, const char *t)
{
  return g_string_append_len(s, t, strlen(t));
}

GString *g_string_append_unichar(GString *s, gunichar c)
{
  char utf[6];
  return g_string_append_len(s, utf, g_unichar_to_utf8(c, utf));
}

GString *g_string_truncate(GString *s, size_t len)
{
  s->len = MIN(s->len, len);
  s->str[s->len] = 0;
  return s;
}

void g_string_append_printf(GString *s, const char *fmt, ...)
{
  va_list a;
  char *t;
  va_start(a, fmt);
  t = vprinted(fmt, a);
  va_end(a);
  g_string_append(s, t);
  free(t);
}

void g_string_printf(GString *s, const char *fmt, ...)
{
  va_list a;
  char *t;
  va_start(a, fmt);
  t = vprinted(fmt, a);
  va_end(a);
  g_string_append(g_string_truncate(s, 0), t);
  free(t);
}

/* utf-8 */

int g_utf8_len(unsigned char c)
{
  return (c < 0xC0) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : (c < 0xF8) ? 4 :
         (c < 0xFC) ? 5 : (c < 0xFE) ? 6 : 1;
}

bool g_unichar_validate(gunichar c)
{
  return (c < 0x110000) && ((c & 0xFFFFF800) != 0xD800);
}

gunichar g_utf8_get_char(const char *s)
{
  int i, len = g_utf8_len(*s);
  gunichar c = (len == 1) ? (uint8_t) *s : (uint8_t) *s & (0x7F >> len);
  for (i = 1; i < len; i++)
    c = (c << 6) | (s[i] & 0x3F);
  return c;
}

/* -1 for what is none, -2 for one that stops short */
gunichar g_utf8_get_char_validated(const char *s, ssize_t max)
{
  static const gunichar least[7] = { 0, 0, 0x80, 0x800, 0x10000, 0x200000, 0x4000000 };
  int i, len = g_utf8_len(*s);
  gunichar c;
  if ((!max) || ((max > 0) && (!*s)))
    return -2;
  if ((len == 1) && (*s & 0x80))
    return -1;
  for (i = 1; i < len; i++)
    {
    if ((max >= 0) && (i >= max))
      return -2;
    if ((s[i] & 0xC0) != 0x80)
      return ((max >= 0) && (len > max)) ? -1 : s[i] ? -1 : -2;
    }
  c = g_utf8_get_char(s);
  return ((c < least[len]) || (!g_unichar_validate(c))) ? (gunichar) -1 : c;
}

bool g_utf8_validate(const char *s, ssize_t len, const char **end)
{
  const char *stop = (len < 0) ? NULL : s + len;
  while (stop ? (s < stop) : (*s != 0))
    {
    if (g_utf8_get_char_validated(s, stop ? stop - s : -1) >= (gunichar) -2)
      break;
    s = g_utf8_next_char(s);
    }
  if (end)
    *end = s;
  return stop ? (s == stop) : !*s;
}

long g_utf8_strlen(const char *s, ssize_t len)
{
  const char *stop = (len < 0) ? NULL : s + len;
  long nb = 0;
  while ((stop ? (s < stop) : 1) && *s)
    {
    s = g_utf8_next_char(s);
    nb += (!stop) || (s <= stop);
    }
  return nb;
}

char *g_utf8_prev_char(const char *s)
{
  do
    s--;
  while ((*s & 0xC0) == 0x80);
  return (char *) s;
}

char *g_utf8_find_prev_char(const char *start, const char *s)
{
  while (s > start)
    if ((*--s & 0xC0) != 0x80)
      return (char *) s;
  return NULL;
}

char *g_utf8_offset_to_pointer(const char *s, long nb)
{
  for (; nb > 0; nb--)
    s = g_utf8_next_char(s);
  for (; nb < 0; nb++)
    s = g_utf8_prev_char(s);
  return (char *) s;
}

int g_unichar_to_utf8(gunichar c, char *to)
{
  int i, len = (c < 0x80) ? 1 : (c < 0x800) ? 2 : (c < 0x10000) ? 3 :
               (c < 0x200000) ? 4 : (c < 0x4000000) ? 5 : 6;
  for (i = len - 1; i > 0; i--, c >>= 6)
    to[i] = 0x80 | (c & 0x3F);
  to[0] = (len == 1) ? c : (0xFF00 >> len) | c;
  return len;
}

/* Not to be shown: the controls, those that format or turn a text, and up to
   0x7FF what no letter has. Past it, the browser shows its box for those. */
bool g_unichar_isprint(gunichar c)
{
  static const gunichar no[][2] = {
    { 0, 0x1F }, { 0x7F, 0x9F }, { 0xAD, 0xAD }, { 0x378, 0x379 },
    { 0x380, 0x383 }, { 0x38B, 0x38B }, { 0x38D, 0x38D }, { 0x3A2, 0x3A2 },
    { 0x530, 0x530 }, { 0x557, 0x558 }, { 0x58B, 0x58C }, { 0x590, 0x590 },
    { 0x5C8, 0x5CF }, { 0x5EB, 0x5EE }, { 0x5F5, 0x605 }, { 0x61C, 0x61C },
    { 0x6DD, 0x6DD }, { 0x70E, 0x70F }, { 0x74B, 0x74C }, { 0x7B2, 0x7BF },
    { 0x7FB, 0x7FC }, { 0x890, 0x891 }, { 0x8E2, 0x8E2 }, { 0x180E, 0x180E },
    { 0x200B, 0x200F }, { 0x2028, 0x202E }, { 0x2060, 0x206F },
    { 0xD7FC, 0xDFFF }, { 0xFDD0, 0xFDEF }, { 0xFEFD, 0xFF00 },
    { 0xFFEF, 0xFFFB }, { 0xFFFE, 0xFFFF }, { 0x110BD, 0x110BD },
    { 0x110CD, 0x110CD }, { 0x13430, 0x1343F }, { 0x1BCA0, 0x1BCA3 },
    { 0x1D173, 0x1D17A }, { 0x40000, 0xE00FF }, { 0xE01F0, 0xEFFFF } };
  guint i;
  for (i = 0; (i < G_N_ELEMENTS(no)) && (c >= no[i][0]); i++)
    if (c <= no[i][1])
      return false;
  return c < 0x110000;
}

bool g_unichar_isspace(gunichar c)
{
  return (c < 0x80) ? g_ascii_isspace(c) :
         (c == 0xA0) || (c == 0x1680) || ((c >= 0x2000) && (c <= 0x200A)) ||
         (c == 0x2028) || (c == 0x2029) || (c == 0x202F) || (c == 0x205F) ||
         (c == 0x3000);
}

static const char g_b64[] =
  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *g_base64_encode(const uint8_t *p, size_t len)
{
  char *s = g_malloc(4 * ((len + 2) / 3) + 1), *t = s;
  uint32_t v;
  int i, nb;
  for (; len; len -= nb, p += nb)
    {
    nb = MIN(len, 3);
    v = (p[0] << 16) | ((nb > 1) ? p[1] << 8 : 0) | ((nb > 2) ? p[2] : 0);
    for (i = 0; i < 4; i++, v <<= 6)
      *t++ = (i > nb) ? '=' : g_b64[(v >> 18) & 0x3F];
    }
  *t = 0;
  return s;
}

/* what is none of its letters is passed over */
uint8_t *g_base64_decode(const char *s, size_t *len)
{
  uint8_t *p = g_malloc0(strlen(s) / 4 * 3 + 1), *t = p;
  const char *at;
  uint32_t v = 0;
  char last[2] = "";
  int nb = 0;
  for (; *s; s++)
    {
    at = strchr(g_b64, *s);
    if ((!at) && (*s != '='))
      continue;
    last[1] = last[0];
    last[0] = *s;
    v = (v << 6) | (at ? at - g_b64 : 0);
    if (++nb % 4)
      continue;
    *t++ = v >> 16;
    if (last[1] != '=')
      *t++ = v >> 8;
    if (last[0] != '=')
      *t++ = v;
    }
  *len = t - p;
  return p;
}

gint64 g_get_monotonic_time(void)
{
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

uint32_t g_random_int(void)
{
  uint32_t v = 0;
  if (getrandom(&v, sizeof(v), GRND_NONBLOCK) != sizeof(v))
    v = g_get_monotonic_time();
  return v;
}

/* Hash tables: a power of two of places, the next one taken when a place is
   not free. A place left by a key stays marked until the table is laid again. */

/* the hash of a place says it free or left, that of a key is above */
enum { FREE, LEFT, HELD };
typedef struct { void *key, *value; guint hash; } t_place;
struct GHashTable {
  t_place *place;
  guint size, held, used;              /* used: held or left */
  GHashFunc hash;
  GEqualFunc equal;
  GDestroyNotify key_free, value_free;
};

guint g_direct_hash(const void *p) { return GPOINTER_TO_UINT(p); }
gboolean g_direct_equal(const void *a, const void *b) { return a == b; }
guint g_int_hash(const void *p) { return *(const uint32_t *) p; }
gboolean g_int_equal(const void *a, const void *b)
{
  return *(const uint32_t *) a == *(const uint32_t *) b;
}
guint g_int64_hash(const void *p)
{
  uint64_t v = *(const uint64_t *) p;
  return v ^ (v >> 32);
}
gboolean g_int64_equal(const void *a, const void *b)
{
  return *(const uint64_t *) a == *(const uint64_t *) b;
}
guint g_double_hash(const void *p) { return g_int64_hash(p); }

static guint bytes_hash(const char *s, size_t len)
{
  guint h = 5381;
  while (len--)
    h = h * 33 + *s++;
  return h;
}
guint g_str_hash(const void *p) { return bytes_hash(p, strlen(p)); }
gboolean g_str_equal(const void *a, const void *b) { return !strcmp(a, b); }

GHashTable *g_hash_table_new_full(GHashFunc hash, GEqualFunc equal,
                                  GDestroyNotify key_free, GDestroyNotify value_free)
{
  GHashTable *t = g_new0(GHashTable, 1);
  t->size = 8;
  t->place = g_new0(t_place, t->size);
  t->hash = hash;
  t->equal = equal;
  t->key_free = key_free;
  t->value_free = value_free;
  return t;
}

/* that of a key, spread: those of numbers and of pointers follow each other */
static guint hash_of(GHashTable *t, const void *key)
{
  guint h = t->hash(key) * 0x9E3779B1U;
  h ^= h >> 15;
  return (h < HELD) ? h + HELD : h;
}

static t_place *place_of(GHashTable *t, const void *key, guint hash)
{
  guint i;
  t_place *p;
  for (i = hash; ; i++)
    {
    p = &t->place[i & (t->size - 1)];
    if (p->hash == FREE)
      return NULL;
    if ((p->hash == hash) &&
        ((p->key == key) || (t->equal && t->equal(p->key, key))))
      return p;
    }
}

static void place_put(GHashTable *t, void *key, void *value, guint hash)
{
  guint i = hash;
  while (t->place[i & (t->size - 1)].hash != FREE)
    i++;
  t->place[i & (t->size - 1)] = (t_place) { key, value, hash };
  t->held++;
  t->used++;
}

/* laid again, for half as much again as it holds at least */
static void laid_again(GHashTable *t)
{
  t_place *was = t->place;
  guint i, nb = t->size;
  for (t->size = 8; t->size < t->held + t->held / 2 + 2; t->size *= 2)
    ;
  t->place = g_new0(t_place, t->size);
  t->held = t->used = 0;
  for (i = 0; i < nb; i++)
    if (was[i].hash >= HELD)
      place_put(t, was[i].key, was[i].value, was[i].hash);
  free(was);
}

static void place_free(GHashTable *t, t_place *p)
{
  t_place was = *p;
  *p = (t_place) { NULL, NULL, LEFT };
  t->held--;
  if (t->key_free)
    t->key_free(was.key);
  if (t->value_free)
    t->value_free(was.value);
}

/* the key kept is the first one, the last one with last */
static gboolean put(GHashTable *t, void *key, void *value, bool last)
{
  guint hash = hash_of(t, key);
  t_place was, *p = place_of(t, key, hash);
  if (!p)
    {
    if ((t->used + 1) * 4 > t->size * 3)
      laid_again(t);
    place_put(t, key, value, hash);
    return true;
    }
  was = *p;
  p->value = value;
  if (last)
    p->key = key;
  if (t->key_free)
    t->key_free(last ? was.key : key);
  if (t->value_free)
    t->value_free(was.value);
  return false;
}

gboolean g_hash_table_insert(GHashTable *t, void *key, void *value)
{
  return put(t, key, value, false);
}

gboolean g_hash_table_add(GHashTable *t, void *key)
{
  return put(t, key, key, true);
}

gboolean g_hash_table_lookup_extended(GHashTable *t, const void *key,
                                      void **was, void **value)
{
  t_place *p = place_of(t, key, hash_of(t, key));
  if (was)
    *was = p ? p->key : NULL;
  if (value)
    *value = p ? p->value : NULL;
  return p != NULL;
}

void *g_hash_table_lookup(GHashTable *t, const void *key)
{
  t_place *p = place_of(t, key, hash_of(t, key));
  return p ? p->value : NULL;
}

gboolean g_hash_table_remove(GHashTable *t, const void *key)
{
  t_place *p = place_of(t, key, hash_of(t, key));
  if (p)
    place_free(t, p);
  return p != NULL;
}

guint g_hash_table_size(GHashTable *t)
{
  return t->held;
}

void g_hash_table_foreach(GHashTable *t, GHFunc fn, void *arg)
{
  guint i;
  for (i = 0; i < t->size; i++)
    if (t->place[i].hash >= HELD)
      fn(t->place[i].key, t->place[i].value, arg);
}

guint g_hash_table_foreach_remove(GHashTable *t, GHRFunc fn, void *arg)
{
  guint i, nb = 0;
  for (i = 0; i < t->size; i++)
    if ((t->place[i].hash >= HELD) &&
        fn(t->place[i].key, t->place[i].value, arg))
      {
      place_free(t, &t->place[i]);
      nb++;
      }
  return nb;
}

void g_hash_table_remove_all(GHashTable *t)
{
  guint i;
  for (i = 0; i < t->size; i++)
    if (t->place[i].hash >= HELD)
      place_free(t, &t->place[i]);
  laid_again(t);
}

void g_hash_table_destroy(GHashTable *t)
{
  g_hash_table_remove_all(t);
  free(t->place);
  free(t);
}

void g_hash_table_iter_init(GHashTableIter *it, GHashTable *t)
{
  it->table = t;
  it->at = 0;
}

gboolean g_hash_table_iter_next(GHashTableIter *it, void **key, void **value)
{
  t_place *p;
  while (it->at < it->table->size)
    {
    p = &it->table->place[it->at++];
    if (p->hash < HELD)
      continue;
    if (key)
      *key = p->key;
    if (value)
      *value = p->value;
    return true;
    }
  return false;
}

/* arrays */

GPtrArray *g_ptr_array_new_full(guint room, GDestroyNotify free)
{
  GPtrArray *a = g_new0(GPtrArray, 1);
  a->pdata = grown(NULL, &a->room, room, sizeof(void *));
  a->refs = 1;
  a->free = free;
  return a;
}

void g_ptr_array_add(GPtrArray *a, void *p)
{
  a->pdata = grown(a->pdata, &a->room, (size_t) a->len + 1, sizeof(void *));
  a->pdata[a->len++] = p;
}

void *g_ptr_array_remove_index(GPtrArray *a, guint i)
{
  void *p = a->pdata[i];
  if (a->free)
    a->free(p);
  a->len--;
  memmove(a->pdata + i, a->pdata + i + 1, (a->len - i) * sizeof(void *));
  return p;
}

/* the order of the equal ones is kept */
void g_ptr_array_sort(GPtrArray *a, GCompareFunc cmp)
{
  guint i, k;
  void *p;
  for (i = 1; i < a->len; i++)
    {
    p = a->pdata[i];
    for (k = i; k && (cmp(&a->pdata[k - 1], &p) > 0); k--)
      a->pdata[k] = a->pdata[k - 1];
    a->pdata[k] = p;
    }
}

GPtrArray *g_ptr_array_ref(GPtrArray *a)
{
  a->refs++;
  return a;
}

void **g_ptr_array_free(GPtrArray *a, bool with_data)
{
  void **data = a->pdata;
  guint i, nb = a->len;
  a->pdata = NULL;
  a->len = a->room = 0;
  if (with_data)
    {
    for (i = 0; a->free && (i < nb); i++)
      a->free(data[i]);
    free(data);
    data = NULL;
    }
  if (!--a->refs)
    free(a);
  return data;
}

void g_ptr_array_unref(GPtrArray *a)
{
  if (a->refs > 1)
    a->refs--;
  else
    g_ptr_array_free(a, true);
}

GByteArray *g_byte_array_sized_new(guint room)
{
  GByteArray *a = g_new0(GByteArray, 1);
  if (room)
    a->data = grown(NULL, &a->room, room, 1);
  return a;
}

GByteArray *g_byte_array_set_size(GByteArray *a, guint len)
{
  a->data = grown(a->data, &a->room, len, 1);
  a->len = len;
  return a;
}

GByteArray *g_byte_array_append(GByteArray *a, const uint8_t *p, guint len)
{
  guint was = a->len;
  if (len)
    {
    a->data = grown(a->data, &a->room, (size_t) was + len, 1);
    memcpy(a->data + was, p, len);
    a->len = was + len;
    }
  return a;
}

GByteArray *g_byte_array_remove_range(GByteArray *a, guint at, guint len)
{
  a->len -= len;
  memmove(a->data + at, a->data + at + len, a->len - at);
  return a;
}

uint8_t *g_byte_array_free(GByteArray *a, bool with_data)
{
  uint8_t *data = with_data ? NULL : a->data;
  if (with_data)
    free(a->data);
  free(a);
  return data;
}

void g_byte_array_unref(GByteArray *a)
{
  g_byte_array_free(a, true);
}

GBytes *g_bytes_new(const void *p, size_t len)
{
  GBytes *b = g_new0(GBytes, 1);
  b->data = g_memdup2(p, len);
  b->len = len;
  b->refs = 1;
  return b;
}

GBytes *g_byte_array_free_to_bytes(GByteArray *a)
{
  GBytes *b = g_new0(GBytes, 1);
  b->len = a->len;
  b->data = g_byte_array_free(a, false);
  b->refs = 1;
  return b;
}

GBytes *g_bytes_ref(GBytes *b)
{
  b->refs++;
  return b;
}

void g_bytes_unref(GBytes *b)
{
  if ((!b) || --b->refs)
    return;
  free(b->data);
  free(b);
}

const void *g_bytes_get_data(GBytes *b, size_t *len)
{
  if (len)
    *len = b->len;
  return b->data;
}

size_t g_bytes_get_size(GBytes *b)
{
  return b->len;
}

int g_bytes_compare(const void *a, const void *b)
{
  const GBytes *x = a, *y = b;
  size_t len = MIN(x->len, y->len);
  int d = len ? memcmp(x->data, y->data, len) : 0;
  return d ? d : (x->len > y->len) - (x->len < y->len);
}

guint g_bytes_hash(const void *b)
{
  return bytes_hash((const char *) ((const GBytes *) b)->data,
                    ((const GBytes *) b)->len);
}

/* lists */

GSList *g_slist_prepend(GSList *l, void *p)
{
  GSList *one = g_new(GSList, 1);
  *one = (GSList) { p, l };
  return one;
}

GSList *g_slist_concat(GSList *a, GSList *b)
{
  GSList *l;
  if (!a)
    return b;
  for (l = a; l->next; l = l->next)
    ;
  l->next = b;
  return a;
}

GSList *g_slist_append(GSList *l, void *p)
{
  return g_slist_concat(l, g_slist_prepend(NULL, p));
}

GSList *g_slist_remove_link(GSList *l, GSList *one)
{
  GSList **at = &l;
  while (*at && (*at != one))
    at = &(*at)->next;
  if (*at)
    {
    *at = one->next;
    one->next = NULL;
    }
  return l;
}

GSList *g_slist_delete_link(GSList *l, GSList *one)
{
  l = g_slist_remove_link(l, one);
  free(one);
  return l;
}

GSList *g_slist_find_custom(GSList *l, const void *p, GCompareFunc cmp)
{
  while (l && cmp(l->data, p))
    l = l->next;
  return l;
}

GSList *g_slist_nth(GSList *l, guint nb)
{
  while (l && nb--)
    l = l->next;
  return l;
}

guint g_slist_length(GSList *l)
{
  guint nb = 0;
  for (; l; l = l->next)
    nb++;
  return nb;
}

void g_slist_foreach(GSList *l, GFunc fn, void *arg)
{
  GSList *next;
  for (; l; l = next)
    {
    next = l->next;
    fn(l->data, arg);
    }
}

void g_slist_free_full(GSList *l, GDestroyNotify fn)
{
  GSList *next;
  for (; l; l = next)
    {
    next = l->next;
    if (fn)
      fn(l->data);
    free(l);
    }
}

void g_slist_free(GSList *l)
{
  g_slist_free_full(l, NULL);
}

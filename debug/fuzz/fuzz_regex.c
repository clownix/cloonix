/* the regular expressions of the filters of webshark (wsutil/regex.c): a
   pattern, the bytes it is looked for in. It says the same in a group, and
   what it finds in bytes, one that looks ahead for it finds. */
/* build: -D_GNU_SOURCE -DHAVE_CONFIG_H -ICLOONSRC/jscloonix/jscloonix/webshark -ICLOONSRC/jscloonix/jscloonix/webshark/include CLOONSRC/jscloonix/jscloonix/webshark/wsutil/regex.c CLOONSRC/jscloonix/jscloonix/webshark/wsutil/glib_min.c CLOONSRC/jscloonix/jscloonix/webshark/wsutil/crash_info.c */
#include "config.h"
#include "wsutil/regex.h"

char *ws_escape_string_len(wmem_allocator_t *a, const char *s, ssize_t len,
                           bool quoted)
{
  return g_strdup("");
}

/* 1, 0, or -1 when it is refused */
static int found(const char *head, const char *p, size_t n, const char *tail,
                 const char *t, size_t len)
{
  char *why = NULL, *all = malloc(n + 32);
  size_t h = strlen(head);
  ws_regex_t *re;
  int is = -1;
  memcpy(all, head, h);
  memcpy(all + h, p, n);
  memcpy(all + h + n, tail, strlen(tail));
  re = ws_regex_compile_ex(all, h + n + strlen(tail), &why, WS_REGEX_CASELESS);
  if (re)
    {
    is = ws_regex_matches_length(re, t, len);
    ws_regex_free(re);
    }
  else if (!why)
    abort();
  free(why);
  free(all);
  return is;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  size_t n;
  const char *p = (const char *) data + 1;
  int is, same;
  if ((size < 2) || (size > 400))
    return 0;
  n = data[0] % size;
  size -= 1 + n;
  is = found("", p, n, "", p + n, size);
  /* they take the ) behind them */
  if (memchr(p, 'Q', n) || memchr(p, '#', n) || (n && (p[n - 1] == '\\')))
    return 0;
  same = found("(?:", p, n, ")", p + n, size);
  if ((is >= 0) && (same >= 0) && (is != same))
    abort();
  same = found("(?=", p, n, ")", p + n, size);
  if ((is >= 0) && (same >= 0) && (is != same))
    abort();
  return 0;
}

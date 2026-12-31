/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The regular expressions of "matches", written as those of perl: whether one
   is found in bytes, not where. All the ways are followed at once, so its time
   is that of the bytes, whatever the expression. What asks for more, a back
   reference, a recursion, an atomic group, is refused by its name. */
#include "config.h"
#include "regex.h"
#include <wsutil/str_util.h>

#define CODE_MAX 50000                 /* steps of an expression */
#define DEPTH_MAX 250                  /* groups in groups */
#define REPEAT_MAX 65535
#define BEHIND_MAX 255                 /* bytes a look behind may span */

/* one byte of a set; go on at x or y; an assertion; a look, its own steps
   follow, x behind them; found. x and y count from the step itself. */
enum { S_SET, S_FORK, S_IS, S_LOOK, S_FOUND };
enum { IS_BEGIN, IS_LINE, IS_END, IS_LINE_END, IS_LAST, IS_WORD, IS_NO_WORD };
enum { LOOK_BEHIND = 1, LOOK_NOT = 2 };
typedef struct { uint8_t set[32]; } t_set;
typedef struct { int op, x, y; } t_step;

struct _ws_regex {
  char *pattern;
  t_step *s;
  int nb, room;
  t_set *set;
  int nb_set, room_set;
  t_set first;                         /* the bytes a match begins by */
  bool any_first;
};

typedef struct {
  ws_regex_t *re;
  const char *p, *end, *why;
  int depth;
  bool caseless, dotall, lines, spaced;
} t_parse;

static bool has(const t_set *s, uint8_t c) { return (s->set[c >> 3] >> (c & 7)) & 1; }
static void put(t_set *s, uint8_t c) { s->set[c >> 3] |= 1 << (c & 7); }
static bool is_word(uint8_t c) { return g_ascii_isalnum(c) || (c == '_'); }

static void put_range(t_set *s, int a, int b)
{
  for (; a <= b; a++)
    put(s, a);
}

static void put_all_but(t_set *s, const t_set *no)
{
  int i;
  for (i = 0; i < 32; i++)
    s->set[i] |= ~no->set[i];
}

static int step(t_parse *a, int op, int x, int y)
{
  ws_regex_t *re = a->re;
  if (re->nb == CODE_MAX)
    {
    a->why = "the regular expression is too large";
    re->nb = 0;
    }
  if (re->nb == re->room)
    re->s = g_realloc(re->s, (re->room = 2 * re->room + 64) * sizeof(t_step));
  re->s[re->nb] = (t_step) { op, x, y };
  return re->nb++;
}

/* a step before those from at on */
static void step_before(t_parse *a, int at, int op, int x, int y)
{
  t_step one = { op, x, y };
  step(a, op, x, y);
  if (a->why)
    return;
  memmove(a->re->s + at + 1, a->re->s + at, (a->re->nb - 1 - at) * sizeof(one));
  a->re->s[at] = one;
}

static void step_set(t_parse *a, t_set *s)
{
  ws_regex_t *re = a->re;
  int c;
  if (a->caseless)
    for (c = 'a'; c <= 'z'; c++)
      if (has(s, c) || has(s, c - 32))
        {
        put(s, c);
        put(s, c - 32);
        }
  if (re->nb_set == re->room_set)
    re->set = g_realloc(re->set, (re->room_set = 2 * re->room_set + 16) *
                                 sizeof(t_set));
  re->set[re->nb_set] = *s;
  step(a, S_SET, re->nb_set++, 0);
}

static void step_byte(t_parse *a, uint8_t c)
{
  t_set s = { { 0 } };
  put(&s, c);
  step_set(a, &s);
}

static void step_any(t_parse *a, bool line_end)
{
  t_set s;
  memset(&s, 0xFF, sizeof(s));
  if (!line_end)
    s.set['\n' >> 3] &= ~(1 << ('\n' & 7));
  step_set(a, &s);
}

/* \d and the others: true with the set they are, added to s */
static bool kind_of(char c, t_set *s)
{
  t_set k = { { 0 } };
  int i;
  switch (g_ascii_tolower(c))
    {
    case 'd': put_range(&k, '0', '9'); break;
    case 'w': for (i = 0; i < 256; i++) if (is_word(i)) put(&k, i); break;
    case 's': put_range(&k, '\t', '\r'); put(&k, ' '); break;
    case 'h': put(&k, '\t'); put(&k, ' '); put(&k, 0xA0); break;
    case 'v': put_range(&k, '\n', '\r'); put(&k, 0x85); break;
    default: return false;
    }
  if (g_ascii_isupper(c))
    put_all_but(s, &k);
  else
    for (i = 0; i < 32; i++)
      s->set[i] |= k.set[i];
  return true;
}

static int digits(t_parse *a, int base, int most)
{
  int v = 0;
  for (; most-- && (a->p < a->end) && g_ascii_isxdigit(*a->p) &&
         (g_ascii_xdigit_value(*a->p) < base); a->p++)
    v = MIN(v * base + g_ascii_xdigit_value(*a->p), 0x10000);
  return v;
}

/* the byte an escape names, its letter read; -1 for none */
static int byte_of(t_parse *a, char c)
{
  int v;
  switch (c)
    {
    case 'a': return 7;
    case 'e': return 27;
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'c':
      if ((a->p == a->end) || (!g_ascii_isprint(*a->p)))
        return -1;
      return g_ascii_toupper(*a->p++) ^ 64;
    case '0': return digits(a, 8, 2);
    case 'x': case 'o':
      if ((a->p < a->end) && (*a->p == '{'))
        {
        a->p++;
        v = digits(a, (c == 'x') ? 16 : 8, 8);
        return ((a->p < a->end) && (*a->p++ == '}') && (v < 256)) ? v : -1;
        }
      return (c == 'x') ? digits(a, 16, 2) : -1;
    }
  return g_ascii_isalnum(c) ? -1 : (uint8_t) c;
}

static bool next_is(t_parse *a, const char *s)
{
  size_t len = strlen(s);
  if (((size_t) (a->end - a->p) < len) || memcmp(a->p, s, len))
    return false;
  a->p += len;
  return true;
}

/* [:alpha:], its [ read: true when it was one */
static bool named_set(t_parse *a, t_set *s)
{
  static const char *name[] = { "alpha", "digit", "alnum", "upper", "lower",
    "space", "blank", "punct", "print", "graph", "cntrl", "xdigit", "word",
    "ascii" };
  const char *was = a->p;
  t_set k = { { 0 } };
  bool no;
  int c, i;
  if (!next_is(a, ":"))
    return false;
  no = next_is(a, "^");
  for (i = 0; i < (int) G_N_ELEMENTS(name); i++)
    if (next_is(a, name[i]))
      break;
  if ((i == (int) G_N_ELEMENTS(name)) || (!next_is(a, ":]")))
    {
    a->p = was;
    return false;
    }
  for (c = 0; c < 128; c++)
    if ((i == 0) ? g_ascii_isalpha(c) : (i == 1) ? g_ascii_isdigit(c) :
        (i == 2) ? g_ascii_isalnum(c) : (i == 3) ? g_ascii_isupper(c) :
        (i == 4) ? g_ascii_islower(c) :
        (i == 5) ? ((c == ' ') || ((c >= '\t') && (c <= '\r'))) :
        (i == 6) ? ((c == ' ') || (c == '\t')) :
        (i == 7) ? (g_ascii_isprint(c) && (c != ' ') && (!g_ascii_isalnum(c))) :
        (i == 8) ? g_ascii_isprint(c) :
        (i == 9) ? (g_ascii_isprint(c) && (c != ' ')) :
        (i == 10) ? ((c < 32) || (c == 127)) : (i == 11) ? g_ascii_isxdigit(c) :
        (i == 12) ? is_word(c) : 1)
      put(&k, c);
  if (no)
    put_all_but(s, &k);
  else
    for (i = 0; i < 32; i++)
      s->set[i] |= k.set[i];
  return true;
}

/* one of a set: the byte it is, -1 for a set, added to s */
static int in_set(t_parse *a, t_set *s)
{
  char c = *a->p++;
  int v;
  if ((c == '[') && named_set(a, s))
    return -1;
  if (c != '\\')
    return (uint8_t) c;
  if (a->p == a->end)
    {
    a->why = "\\ at end of pattern";
    return -1;
    }
  c = *a->p++;
  if (kind_of(c, s))
    return -1;
  if (c == 'b')
    return 8;
  if (g_ascii_isdigit(c) && (c < '8'))
    {
    a->p--;
    return digits(a, 8, 3) & 255;
    }
  v = byte_of(a, c);
  if (v < 0)
    a->why = "unrecognized character follows \\";
  return v;
}

/* [...], its [ read */
static void set(t_parse *a)
{
  t_set s = { { 0 } }, all = { { 0 } };
  bool no = next_is(a, "^"), first = true;
  int from, to;
  for (; (a->p < a->end) && ((*a->p != ']') || first) && (!a->why); first = false)
    {
    from = in_set(a, &s);
    if (from < 0)
      continue;
    to = from;
    if ((a->end - a->p >= 2) && (a->p[0] == '-') && (a->p[1] != ']'))
      {
      a->p++;
      to = in_set(a, &s);
      if (to < 0)
        {
        put(&s, '-');
        to = from;
        }
      else if (to < from)
        a->why = "range out of order in character class";
      }
    put_range(&s, from, to);
    }
  if ((!a->why) && (!next_is(a, "]")))
    a->why = "missing terminating ] for character class";
  if (no)
    {
    bool was = a->caseless;
    if (was)
      for (from = 'a'; from <= 'z'; from++)
        if (has(&s, from) || has(&s, from - 32))
          {
          put(&s, from);
          put(&s, from - 32);
          }
    put_all_but(&all, &s);
    a->caseless = false;
    step_set(a, &all);
    a->caseless = was;
    }
  else
    step_set(a, &s);
}

static void ways(t_parse *a);

/* the end of a group, its content read by ways() */
static void group(t_parse *a)
{
  t_parse was = *a;
  if (++a->depth > DEPTH_MAX)
    a->why = "parentheses are too deeply nested";
  if (!a->why)
    ways(a);
  if ((!a->why) && (!next_is(a, ")")))
    a->why = "missing closing parenthesis";
  was.p = a->p;
  was.why = a->why;
  *a = was;
}

static void look(t_parse *a, int how)
{
  int at = step(a, S_LOOK, 0, how);
  group(a);
  step(a, S_FOUND, 0, 0);
  if (!a->why)
    a->re->s[at].x = a->re->nb - at;
}

/* what (? begins; true when it is no atom: a comment, options to the end */
static bool special(t_parse *a)
{
  bool on = true;
  char c, end;
  t_parse was = *a;
  if (next_is(a, "#"))
    {
    while ((a->p < a->end) && (*a->p != ')'))
      a->p++;
    if (!next_is(a, ")"))
      a->why = "missing ) after (?# comment";
    return true;
    }
  if (next_is(a, "=") || next_is(a, "!"))
    look(a, (a->p[-1] == '!') ? LOOK_NOT : 0);
  else if (next_is(a, "<=") || next_is(a, "<!"))
    look(a, LOOK_BEHIND | ((a->p[-1] == '!') ? LOOK_NOT : 0));
  else if (next_is(a, "|"))
    group(a);
  else if (next_is(a, "P<") || next_is(a, "<") || next_is(a, "'"))
    {
    end = (a->p[-1] == '<') ? '>' : '\'';
    while ((a->p < a->end) && is_word(*a->p))
      a->p++;
    if ((a->p == a->end) || (*a->p++ != end))
      a->why = "syntax error in subpattern name (missing terminator?)";
    else
      group(a);
    }
  else
    {
    while (a->p < a->end)
      {
      c = *a->p++;
      if (c == '-')
        on = false;
      else if (c == 'i')
        a->caseless = on;
      else if (c == 's')
        a->dotall = on;
      else if (c == 'm')
        a->lines = on;
      else if (c == 'x')
        a->spaced = on;
      else if ((c == ')') || (c == ':'))
        break;
      else if ((c != 'n') && (c != 'U') && (c != 'J'))
        {
        a->why = "a recursion, a condition or an atomic group is not done here";
        return false;
        }
      }
    if ((a->p == a->end) && (a->p[-1] != ')') && (a->p[-1] != ':'))
      a->why = "missing closing parenthesis";
    else if (a->p[-1] == ')')
      return true;
    else
      group(a);
    was.p = a->p;
    was.why = a->why;
    *a = was;
    }
  return false;
}

static void way(t_parse *a);

/* what follows a \ outside a set */
static void escape(t_parse *a)
{
  static const char is[] = "AzZbB";
  static const int what[] = { IS_BEGIN, IS_LAST, IS_END, IS_WORD, IS_NO_WORD };
  t_set s = { { 0 } };
  const char *at;
  int v;
  char c;
  if (a->p == a->end)
    {
    a->why = "\\ at end of pattern";
    return;
    }
  c = *a->p++;
  at = strchr(is, c);
  if (at && c)
    step(a, S_IS, what[at - is], 0);
  else if (c == 'G')
    step(a, S_IS, IS_BEGIN, 0);
  else if (c == 'K')
    ;
  else if (kind_of(c, &s))
    step_set(a, &s);
  else if (c == 'N')
    step_any(a, false);
  else if (c == 'R')
    {
    static const char any_end[] = "(?:\\r\\n|\\r(?!\\n)|[\\n\\x0b\\f\\x85])";
    t_parse was = *a;
    a->p = any_end;
    a->end = any_end + strlen(any_end);
    way(a);
    was.why = a->why;
    *a = was;
    }
  else if (c == 'Q')
    {
    while ((a->p < a->end) && (!next_is(a, "\\E")))
      step_byte(a, *a->p++);
    }
  else if (c == 'E')
    ;
  else if (g_ascii_isdigit(c) && (c != '0'))
    a->why = "a back reference is not done here";
  else if ((v = byte_of(a, c)) < 0)
    a->why = "unrecognized character follows \\";
  else
    step_byte(a, v);
}

/* the steps from at on, so many times; most -1 for no end */
static void repeated(t_parse *a, int at, int least, int most)
{
  ws_regex_t *re = a->re;
  int i, k, len = re->nb - at;
  t_step *one;
  if (!len)
    return;
  one = g_memdup2(re->s + at, len * sizeof(t_step));
  re->nb = at;
  for (i = 0; (i < MAX(least, most)) || ((most < 0) && (i <= least)); i++)
    {
    /* a* is (a+)? */
    if ((most < 0) && (i == least) && least)
      {
      step(a, S_FORK, -len, 1);
      break;
      }
    if (i >= least)
      step(a, S_FORK, 1, (most < 0) ? len + 2 : (most - i) * (len + 1));
    for (k = 0; (k < len) && (!a->why); k++)
      step(a, one[k].op, one[k].x, one[k].y);
    if ((most < 0) && (i == least))
      step(a, S_FORK, -len - 1, -len - 1);
    if (a->why)
      break;
    }
  free(one);
}

/* {2,5}, its { read: true when it is one */
static bool counted(t_parse *a, int *least, int *most)
{
  const char *was = a->p;
  *least = -1;
  if ((a->p < a->end) && g_ascii_isdigit(*a->p))
    *least = digits(a, 10, 8);
  *most = *least;
  if (next_is(a, ","))
    {
    *most = ((a->p < a->end) && g_ascii_isdigit(*a->p)) ? digits(a, 10, 8) : -1;
    if ((*least < 0) && (*most >= 0))
      *least = 0;
    }
  if ((*least < 0) || (!next_is(a, "}")))
    {
    a->p = was;
    return false;
    }
  if ((*least > REPEAT_MAX) || (*most > REPEAT_MAX))
    a->why = "number too big in {} quantifier";
  else if ((*most >= 0) && (*most < *least))
    a->why = "numbers out of order in {} quantifier";
  return true;
}

static void times(t_parse *a, int at, bool atom)
{
  int least = 0, most = -1;
  char c;
  while (a->spaced && (a->p < a->end) && g_ascii_isspace(*a->p))
    a->p++;
  if (a->p == a->end)
    return;
  c = *a->p++;
  if (c == '+')
    least = 1;
  else if (c == '?')
    most = 1;
  else if ((c != '*') && ((c != '{') || (!counted(a, &least, &most))))
    {
    a->p--;
    return;
    }
  if (a->why)
    return;
  if (!atom)
    a->why = "quantifier does not follow a repeatable item";
  else if (next_is(a, "+"))
    a->why = "a possessive quantifier is not done here";
  else
    {
    next_is(a, "?");
    if (!most)
      a->re->nb = at;
    else
      repeated(a, at, least, most);
    }
}

/* one after the other, to the end of the way */
static void way(t_parse *a)
{
  bool atom;
  char c;
  int at;
  while ((a->p < a->end) && (*a->p != '|') && (*a->p != ')') && (!a->why))
    {
    c = *a->p++;
    at = a->re->nb;
    atom = true;
    if (a->spaced && (g_ascii_isspace(c) || (c == '\v')))
      continue;
    if (a->spaced && (c == '#'))
      {
      while ((a->p < a->end) && (*a->p++ != '\n'))
        ;
      continue;
      }
    if (c == '\\')
      escape(a);
    else if (c == '[')
      set(a);
    else if (c == '(')
      {
      if (next_is(a, "*"))
        a->why = "a verb is not done here";
      else if (!next_is(a, "?"))
        group(a);
      else if (special(a))
        continue;
      }
    else if (c == '.')
      step_any(a, a->dotall);
    else if (c == '^')
      step(a, S_IS, a->lines ? IS_LINE : IS_BEGIN, 0);
    else if (c == '$')
      step(a, S_IS, a->lines ? IS_LINE_END : IS_END, 0);
    else if ((c == '*') || (c == '+') || (c == '?'))
      {
      a->p--;
      atom = false;
      }
    else
      step_byte(a, c);
    if (!a->why)
      times(a, at, atom);
    }
}

/* the ways of a group: each but the last is a fork, then a jump to the end */
static void ways(t_parse *a)
{
  int at, last = -1;
  for (;;)
    {
    at = a->re->nb;
    way(a);
    if (a->why || (a->p == a->end) || (*a->p != '|'))
      break;
    a->p++;
    step_before(a, at, S_FORK, 1, a->re->nb - at + 2);
    last = step(a, S_FORK, last, 0);
    }
  while ((last >= 0) && (!a->why))
    {
    at = a->re->s[last].x;
    a->re->s[last].x = a->re->s[last].y = a->re->nb - last;
    last = at;
    }
}

/* the bytes a match begins by; any when it may be empty */
static void firsts(ws_regex_t *re)
{
  uint8_t *seen = g_malloc0(re->nb);
  int *todo = g_malloc((2 * re->nb + 2) * sizeof(int)), n = 0, at, i;
  t_step *s;
  todo[n++] = 0;
  while (n)
    {
    at = todo[--n];
    s = &re->s[at];
    if (seen[at])
      continue;
    seen[at] = 1;
    if (s->op == S_FOUND)
      re->any_first = true;
    else if (s->op == S_SET)
      for (i = 0; i < 32; i++)
        re->first.set[i] |= re->set[s->x].set[i];
    else
      {
      todo[n++] = at + ((s->op == S_IS) ? 1 : s->x);
      if (s->op == S_FORK)
        todo[n++] = at + s->y;
      }
    }
  free(seen);
  free(todo);
}

ws_regex_t *
ws_regex_compile_ex(const char *patt, ssize_t size, char **errmsg, unsigned flags)
{
  ws_regex_t *re = g_new0(ws_regex_t, 1);
  size_t len = (size < 0) ? strlen(patt) : (size_t) size;
  t_parse a = { .re = re, .p = patt, .end = patt + len,
                .caseless = (flags & WS_REGEX_CASELESS) != 0 };
  ways(&a);
  if ((!a.why) && (a.p < a.end))
    a.why = "unmatched closing parenthesis";
  step(&a, S_FOUND, 0, 0);
  if (a.why)
    {
    *errmsg = g_strdup(a.why);
    ws_regex_free(re);
    return NULL;
    }
  firsts(re);
  re->pattern = ws_escape_string_len(NULL, patt, size, false);
  return re;
}

typedef struct {
  const ws_regex_t *re;
  const uint8_t *t;
  size_t len;
  size_t *mark;                        /* where each step was last reached, +1 */
  int *todo;
} t_run;

static bool found(const ws_regex_t *re, const uint8_t *t, size_t len, int from,
                  size_t at, bool here, size_t to);

static bool holds(t_run *r, const t_step *s, size_t at)
{
  const uint8_t *t = r->t;
  size_t len = r->len, back;
  bool is = false;
  if (s->op == S_LOOK)
    {
    int from = (int) (s - r->re->s) + 1;
    if (!(s->y & LOOK_BEHIND))
      is = found(r->re, t, len, from, at, true, SIZE_MAX);
    for (back = 0; (s->y & LOOK_BEHIND) && (!is) && (back <= at) &&
                   (back <= BEHIND_MAX); back++)
      is = found(r->re, t, len, from, at - back, true, at);
    return is != ((s->y & LOOK_NOT) != 0);
    }
  switch (s->x)
    {
    case IS_BEGIN: return at == 0;
    case IS_LINE: return (at == 0) || ((t[at - 1] == '\n') && (at < len));
    case IS_LINE_END: return (at == len) || (t[at] == '\n');
    case IS_END: return (at == len) || ((t[at] == '\n') && (at + 1 == len));
    case IS_LAST: return at == len;
    }
  is = (at && is_word(t[at - 1])) != ((at < len) && is_word(t[at]));
  return is == (s->x == IS_WORD);
}

/* the steps reached from one without a byte, those that want one added to
   list; true when the end is among them and may be here */
static bool reached(t_run *r, int from, size_t at, size_t to, int *list, int *nb)
{
  int n = 0, i;
  const t_step *s;
  r->todo[n++] = from;
  while (n)
    {
    i = r->todo[--n];
    if (r->mark[i] == at + 1)
      continue;
    r->mark[i] = at + 1;
    s = &r->re->s[i];
    if (s->op == S_SET)
      list[(*nb)++] = i;
    else if (s->op == S_FOUND)
      {
      if ((to == SIZE_MAX) || (to == at))
        return true;
      }
    else if (s->op == S_FORK)
      {
      r->todo[n++] = i + s->y;
      if (s->x != s->y)
        r->todo[n++] = i + s->x;
      }
    else if (holds(r, s, at))
      r->todo[n++] = i + ((s->op == S_LOOK) ? s->x : 1);
    }
  return false;
}

/* from: its first step; here: at and not later; to: its end, SIZE_MAX any */
static bool found(const ws_regex_t *re, const uint8_t *t, size_t len, int from,
                  size_t at, bool here, size_t to)
{
  t_run r = { re, t, len, g_malloc0(re->nb * sizeof(size_t)),
              g_malloc((2 * re->nb + 2) * sizeof(int)) };
  int *list = g_malloc(re->nb * sizeof(int));
  int *next = g_malloc(re->nb * sizeof(int)), *was;
  int nb = 0, more, i;
  bool is = here && reached(&r, from, at, to, list, &nb);
  while (!is)
    {
    if (!here)
      {
      while ((!nb) && (!re->any_first) && (at < len) && (!has(&re->first, t[at])))
        at++;
      if ((re->any_first || ((at < len) && has(&re->first, t[at]))) &&
          (is = reached(&r, from, at, to, list, &nb)))
        break;
      }
    if ((at >= len) || (at >= to) || (here && !nb))
      break;
    for (i = more = 0; (i < nb) && (!is); i++)
      if (has(&re->set[re->s[list[i]].x], t[at]))
        is = reached(&r, list[i] + 1, at + 1, to, next, &more);
    at++;
    was = list;
    list = next;
    next = was;
    nb = more;
    }
  free(r.mark);
  free(r.todo);
  free(list);
  free(next);
  return is;
}

bool
ws_regex_matches_length(const ws_regex_t *re, const char *subj, ssize_t len)
{
  return found(re, (const uint8_t *) subj, (len < 0) ? strlen(subj) : (size_t) len,
               0, 0, false, SIZE_MAX);
}

bool
ws_regex_matches(const ws_regex_t *re, const char *subj)
{
  return ws_regex_matches_length(re, subj, -1);
}

void
ws_regex_free(ws_regex_t *re)
{
  free(re->s);
  free(re->set);
  free(re->pattern);
  free(re);
}

const char *
ws_regex_pattern(const ws_regex_t *re)
{
  return re->pattern;
}

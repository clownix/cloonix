/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The bounded warnings of an emulated item, the lte or the sat. */
#include <stdio.h>
#include <string.h>
#include "io_clownix.h"
#include "item_warn.h"

/* a bound crossed or a fault: a line per bound and who when say_due, the
   pair seen longest ago forgotten when 512 are kept */
#define WARN_KEYS 512
void warn_bound(const char *what, int who)
{
  static const char *key[WARN_KEYS];
  static int kwho[WARN_KEYS];
  static unsigned long cnt[WARN_KEYS];
  static t_say say[WARN_KEYS];
  char w[MAX_NAME_LEN + 1];
  int i, old = 0;
  for (i = 0; (i < WARN_KEYS) && key[i] &&
              ((key[i] != what) || (kwho[i] != who)); i++)
    if (say[i].seen < say[old].seen)
      old = i;
  if (i == WARN_KEYS)
    {
    i = old;
    cnt[i] = 0;
    memset(&(say[i]), 0, sizeof(t_say));
    }
  key[i] = what;
  kwho[i] = who;
  cnt[i] += 1;
  if (say_due(&(say[i])))
    {
    who_word(who, w, sizeof(w));
    KERR("WARNING %s %s%s: %s, %lu so far", get_item_kind(), get_item_name(),
         w, what, cnt[i]);
    }
}

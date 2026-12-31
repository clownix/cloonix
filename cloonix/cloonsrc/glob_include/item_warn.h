/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The bounded warnings of an emulated item, the lte or the sat: one KERR per
   10 s per bound and who. The item gives get_item_kind, get_item_name and
   who_word. */
#ifndef ITEM_WARN_H
#define ITEM_WARN_H
char *get_item_kind(void);
char *get_item_name(void);
void who_word(int who, char *w, int len);
void warn_bound(const char *what, int who);
#endif

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The lines another program appends to its log file, read as they come. */
#ifndef LOG_TAIL_H
#define LOG_TAIL_H

#define LOG_TAIL_MAX (1024 * 1024)

typedef struct t_log_tail
{
  long off;
  char head[128];    /* first line: a rotation rewrites it */
} t_log_tail;

typedef void (*t_log_tail_cb)(void *ctx, char *line);

/* Each complete line since the last call, at most max bytes read; end: */
/* the writer is gone, an unterminated last line is given too. */
void log_tail_read(t_log_tail *lt, char *path, int max, int end,
                   t_log_tail_cb cb, void *ctx);

/* A relayed line said once, its repeats (alike but for digits) within */
/* LOG_FOLD_MS counted and said as a count. */
#define LOG_FOLD_MS 60000

typedef struct t_log_fold
{
  char line[256];
  char kind[256];    /* the line without its digits */
  long long said;
  int repeats;
} t_log_fold;

/* say(ctx, line, 0): a line to say; say(ctx, line, n): n repeats of it */
typedef void (*t_log_fold_cb)(void *ctx, char *line, int repeats);

void log_fold_line(t_log_fold *lf, char *line, long long now,
                   t_log_fold_cb say, void *ctx);
/* the repeats not said yet: once LOG_FOLD_MS passed, at once with end */
void log_fold_tick(t_log_fold *lf, long long now, int end,
                   t_log_fold_cb say, void *ctx);

#endif

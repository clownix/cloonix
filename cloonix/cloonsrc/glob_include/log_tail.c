/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "log_tail.h"

#define LOG_TAIL_BUF 4096

static void first_line(int fd, char *head, int len)
{
  int rd;
  memset(head, 0, len);
  rd = pread(fd, head, len - 1, 0);
  if (rd <= 0)
    head[0] = 0;
  else
    head[strcspn(head, "\n")] = 0;
}

void log_tail_read(t_log_tail *lt, char *path, int max, int end,
                   t_log_tail_cb cb, void *ctx)
{
  char buf[LOG_TAIL_BUF], head[sizeof(lt->head)];
  char *line, *nl;
  int fd, rd, keep = 0, total = 0;
  struct stat st;
  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return;
  first_line(fd, head, sizeof(head));
  if (((fstat(fd, &st) == 0) && (st.st_size < lt->off)) ||
      ((lt->head[0]) && (strcmp(head, lt->head))))
    lt->off = 0;
  memcpy(lt->head, head, sizeof(head));
  while (total < max)
    {
    rd = pread(fd, buf + keep, sizeof(buf) - 1 - keep, lt->off + keep);
    if (rd <= 0)
      break;
    total += rd;
    rd += keep;
    buf[rd] = 0;
    line = buf;
    while ((nl = memchr(line, '\n', rd - (line - buf))) != NULL)
      {
      *nl = 0;
      cb(ctx, line);
      lt->off += nl - line + 1;
      line = nl + 1;
      }
    keep = rd - (line - buf);
    if (keep == (int) sizeof(buf) - 1)
      {
      /* longer than buf: given in pieces */
      cb(ctx, buf);
      lt->off += keep;
      keep = 0;
      }
    else if (keep)
      memmove(buf, line, keep);
    }
  if ((end) && (keep))
    {
    buf[keep] = 0;
    cb(ctx, buf);
    lt->off += keep;
    }
  close(fd);
}

/* line without its digits, cut to len - 1 chars */
static void kind_of(char *line, char *kind, int len)
{
  int i, j = 0;
  for (i = 0; (line[i]) && (j < len - 1); i++)
    if (!isdigit((unsigned char) line[i]))
      kind[j++] = line[i];
  kind[j] = 0;
}

void log_fold_tick(t_log_fold *lf, long long now, int end,
                   t_log_fold_cb say, void *ctx)
{
  if ((lf->repeats) && ((end) || (now - lf->said >= LOG_FOLD_MS)))
    {
    say(ctx, lf->line, lf->repeats);
    lf->repeats = 0;
    lf->said = now;
    }
}

void log_fold_line(t_log_fold *lf, char *line, long long now,
                   t_log_fold_cb say, void *ctx)
{
  char kind[sizeof(lf->kind)];
  kind_of(line, kind, sizeof(kind));
  if ((lf->kind[0]) && (now - lf->said < LOG_FOLD_MS) &&
      (!strcmp(kind, lf->kind)))
    {
    lf->repeats += 1;
    return;
    }
  log_fold_tick(lf, now, 1, say, ctx);
  say(ctx, line, 0);
  snprintf(lf->line, sizeof(lf->line), "%s", line);
  memcpy(lf->kind, kind, sizeof(kind));
  lf->said = now;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "commun_daemon.h"
#include "utils_cmd_line_maker.h"
#include "tool_answer.h"

#define MAX_ANSWERS 32

typedef struct t_answer
{
  int mark, llid, tid, qty;
  char tool[MAX_NAME_LEN];
  t_list_commands *list;
  struct t_answer *next;
} t_answer;

static t_answer *g_answers;
static int g_nb, g_mark;

static t_answer *find_answer(int mark)
{
  t_answer *cur = g_answers;
  while (cur && (cur->mark != mark))
    cur = cur->next;
  return cur;
}

static void timer_unanswered(void *data)
{
  int mark = (int) (long) data;
  t_answer *cur = find_answer(mark);
  if (cur)
    {
    KERR("ERROR dump %s: its daemon did not answer", cur->tool);
    cur->qty = utils_line_store(cur->list, 0, "no answer in 10 s");
    tool_answer_end(mark, -1);
    }
}

int tool_answer_begin(int cli_llid, int cli_tid, char *tool)
{
  t_answer *cur;
  if (g_nb >= MAX_ANSWERS)
    return 0;
  cur = (t_answer *) clownix_malloc(sizeof(t_answer), 7);
  memset(cur, 0, sizeof(t_answer));
  cur->list = utils_lines_alloc();
  snprintf(cur->tool, sizeof(cur->tool), "%s", tool);
  cur->llid = cli_llid;
  cur->tid = cli_tid;
  g_mark = (g_mark % 30000) + 1;
  cur->mark = g_mark;
  cur->next = g_answers;
  g_answers = cur;
  g_nb += 1;
  clownix_timeout_add(1000, timer_unanswered, (void *) (long) g_mark, NULL,
                      NULL);
  return g_mark;
}

void tool_answer_line(int mark, char *line)
{
  t_answer *cur = find_answer(mark);
  if (cur)
    cur->qty = utils_line_store(cur->list, cur->qty, "%s", line);
}

void tool_answer_end(int mark, int status)
{
  t_answer *cur = find_answer(mark), **at = &g_answers;
  if (!cur)
    return;
  while (*at != cur)
    at = &((*at)->next);
  *at = cur->next;
  g_nb -= 1;
  if (cur->qty == 0)
    cur->qty = 1;
  if (msg_exist_channel(cur->llid))
    send_tool_resp(cur->llid, cur->tid, cur->tool, status, cur->qty,
                   cur->list);
  else
    KERR("WARNING the client asking for %s left before the answer came, "
         "%d line(s) dropped", cur->tool, cur->qty);
  free(cur->list);
  clownix_free(cur, __FUNCTION__);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A dump that a daemon answers line by line, given whole to the client at its
   end, or after 10 s without one. */
/* its mark, 0 when too many are waited for */
int  tool_answer_begin(int cli_llid, int cli_tid, char *tool);
void tool_answer_line(int mark, char *line);
void tool_answer_end(int mark, int status);

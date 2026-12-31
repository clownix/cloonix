/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int produce_list_commands(t_list_commands *hlist);
void last_commands_keep(void);
void last_commands_stop(int del_all);
int last_commands_read(t_list_commands *list, int *status);


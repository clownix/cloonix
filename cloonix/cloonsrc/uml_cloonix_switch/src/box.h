/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void box_sigdiag_resp(char *line);
int box_create(int vm_id, t_topo_cnt *cnt);
/* one that runs, told to a suid_power that starts again */
int box_known(int vm_id, t_topo_cnt *cnt, int pid);


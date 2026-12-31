/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int targz_resolve(int llid, int tid, t_topo_cnt *cnt, char *err);
int targz_forget(char *name);
int targz_is_extracted_name(char *name);
int targz_name_len(char *image);
void targz_init(void);

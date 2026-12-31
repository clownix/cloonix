/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void mk_cnt_dir(void);
void mk_mem_dirs(char *mem);
void rm_work_dir(char *dir);

int mk_machine_dirs(char *name, int vm_id);
int rm_machine_dirs(int vm_id, char *err);


int  my_mkdir(char *dst_dir, int wr_all);



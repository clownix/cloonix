/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int box_utils_unlink_sub_dir_files(char *dir);
int my_mkdir(char *dst_dir);
void log_write_req(char *line);
int execute_cmd(char *cmd);
int utils_umount(char *path, int flags);
struct t_box;
char *box_utils_cnf(struct t_box *cur);
void utils_init(char *log);
uid_t get_caller_uid(void);
gid_t get_caller_gid(void);


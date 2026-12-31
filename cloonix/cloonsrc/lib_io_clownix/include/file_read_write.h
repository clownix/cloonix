/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
char *mydirname(char *path);
char *read_whole_file(char *file_name, int *len, char *err);
int write_whole_file(char *file_name, char *buf, int len, char *err);
int file_exists(char *path, int mode);
/* rm -rf by descriptors, no link followed, no mount entered: of dir, emptied
   and kept when it is a mount point; of name in dir. What another process
   removes meanwhile is removed. -1: err, MAX_PATH_LEN, names what resisted */
int rm_tree(char *dir, char *err);
int rm_tree_at(int dir, char *name, char *err);
int machine_is_kvm_able(void);
int dev_file_rw_ko(char *dev_file, char *why);
int i_am_inside_cloonix(char *name);


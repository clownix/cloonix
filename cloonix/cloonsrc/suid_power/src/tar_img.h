/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* its image can hold it, its users found: 0, or -1 and why */
int tar_img_check(t_box *cur, char *why);
#define SUBID_FIRST 100000
#define SUBID_QTY   65536
/* the range of the user of that uid in /etc/subuid or /etc/subgid, 0: none */
int tar_img_subid(char *file, int id, int *start, int *qty);

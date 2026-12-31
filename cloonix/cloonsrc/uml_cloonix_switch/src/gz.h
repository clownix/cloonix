/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A gzip file read uncompressed; one that is not gzip is given as it is. */
typedef struct t_gz t_gz;
/* NULL, and errno */
t_gz *gz_open(char *path);
/* the bytes given, 0 at the end, -1 for a damaged file: gz_said */
int gz_read(t_gz *g, void *buf, int len);
char *gz_said(t_gz *g);
void gz_close(t_gz *g);

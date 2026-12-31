/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A network namespace held by a file of PATH_NAMESPACE, as ip netns makes
   it: ip netns exec <name> enters it. */
/* name holds the namespace at from, a file of /proc; 0, -1 and its KERR */
int netns_file_make(char *name, char *from);
/* 0 when it was there and is gone */
int netns_file_del(char *name);
/* this process is in it: 0, -1 and its KERR */
int netns_enter(char *name);

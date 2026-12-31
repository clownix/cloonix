/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The cable of a port. */
int port_link_born(char *name, int num, char *vhost);
int port_link_set(char *name, int num, char *vhost, int up);
/* up for a plug: a cut interface stays down */
int port_link_up_unless_cut(char *vhost);

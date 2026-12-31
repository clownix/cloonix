/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void box_kill_all(void);
void box_recv_sigdiag_msg(char *line);
void box_beat(void);
/* the radios of a container deleted are gone, NULL: those of all */
void box_radios_gone(char *name);
/* its first process, 0 when it does not run */
int  box_get_pid(char *name);
/* of a container on that image: 1, 2 when it is persistent, 0: none */
int  box_image_user(char *lower);
void box_init(char *var_root);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void uml_clownix_switch_error_cb(int llid, int err, int from);
void uml_clownix_switch_rx_cb(int llid, int len, char *buf);
int get_running_in_toy(void);
void net_step(const char *name);
int get_uml_cloonix_started(void);


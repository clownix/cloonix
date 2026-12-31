/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void auto_self_destruction(int llid, int tid, char *reason);
/* a stop asked while the net stops: answered with the first one */
void auto_self_destruction_wait(int llid, int tid);
void inc_lock_self_destruction_dir(void);
void dec_lock_self_destruction_dir(void);

int get_glob_req_self_destruction(void);


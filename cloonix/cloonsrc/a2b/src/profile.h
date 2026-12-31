/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int  profile_set(int dir, uint64_t epoch, char *text, char *err, int len);
void profile_off(int dir);
int profile_on(int dir);
int64_t profile_rate_max(int dir);
void profile_now(int dir, uint64_t usec,
                 int64_t *delay, int64_t *rate, int64_t *loss);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* replace_ipsrc or replace_ipdst on, t with s, or off */
int replace_cnf(int dir, char *type, int on, uint8_t t[4], uint8_t s[4]);
int replace_on(int dir);
void replace_packet(int dir, t_pkt *pkt);
void replace_beat(void);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* the socket of a machine just launched, until it answers */
void kvm_order_begin(char *name);
/* it answered: it runs */
int  kvm_order_ready(char *name);
/* its agent looked for again */
void kvm_order_agent_again(char *name);
void kvm_order_reset(char *name, int llid, int tid);
void kvm_order_save(char *name, char *path, int llid, int tid);
void kvm_order_link(char *name, int num, int up, int llid, int tid);
void kvm_order_init(void);

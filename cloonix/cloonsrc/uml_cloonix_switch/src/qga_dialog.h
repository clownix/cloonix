/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
enum
{
backdoor_evt_none = 0,
backdoor_evt_connected,
backdoor_evt_disconnected,
backdoor_evt_ping_ok,
backdoor_evt_ping_ko,
};

void qga_event_backdoor(char *name, int backdoor_evt);
/* its backdoor made anew: no answer of its agent yet */
void qga_agent_not_heard(char *name);
void qga_dialog_init(void);
struct t_list_commands;
int qga_why(char *name, struct t_list_commands *list, int qty);

/* its kvm goes */
void qga_dialog_end(char *name);
/* its guest starts again */
void qga_guest_reset(char *name);

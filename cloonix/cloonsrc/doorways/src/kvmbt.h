/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void kvmbt_ask(char *name, char *cmd);
void kvmbt_agent_alive(t_backdoor_vm *bvm);
void kvmbt_agent_down(t_backdoor_vm *bvm);
void kvmbt_rx_ctrl(t_backdoor_vm *bvm, int val, int len, char *payload);
void kvmbt_rx_frame(t_backdoor_vm *bvm, int len, char *payload);
void kvmbt_gone(t_backdoor_vm *bvm);

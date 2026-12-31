/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
struct t_backdoor_vm;
void llid_traf_tx_to_client(struct t_backdoor_vm *bvm, int dido_llid, int len,
                            int type, int val, char *buf);
void llid_traf_end_of(struct t_backdoor_vm *bvm);
void llid_traf_client_gone(int dido_llid);
void llid_traf_rx_from_client(int dido_llid, int len, char *buf);
void llid_traf_heartbeat(void);


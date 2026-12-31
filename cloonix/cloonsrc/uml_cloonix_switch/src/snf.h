/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* the interface num of name sniffed or not; -1 when there is none */
int snf_set(char *name, int num, int on);
void snf_eth_born(char *name, int num);
int snf_sniffed(int endp_type);
int snf_shown(char *name, int num, int endp_type);
/* an interface there and sniffed: its capture is wanted */
int snf_wanted(char *name, int num);
/* 2 its capture served, 1 starting or stopping, 0 none */
int snf_state(char *name, int num);
int snf_renew(char *name, int num);
void snf_state_explain(char *name, int num, char *err);
int snf_collect_snf(t_eventfull_endp *eventfull);
int snf_get_qty(void);
void snf_llid_closed(int llid, int from_clone);
void snf_pid_resp(int llid, char *vhost, int pid);
/* the pids of those up in lst, of snf_get_qty() places: how many */
int  snf_get_all_pid(t_pid_lst *lst);
int  snf_diag_llid(int llid);
void snf_poldiag_resp(int llid, int tid, char *line);
void snf_stop_all(void);
void snf_init(void);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void suid_power_self_kill(void);
void suid_power_llid_closed(int llid, int from_clone);
int suid_power_pid(void);
typedef void (*t_kvm_launch_end)(char *name, int ok);
void suid_power_launch_vm(t_vm *vm, t_kvm_launch_end end);
void suid_power_spawn(char **argv);
void suid_power_kill_vm(int vm_id);
/* killed, or never there: it writes nothing more */
int suid_power_vm_gone(int vm_id);
void suid_power_kill_pid(int pid);
int suid_power_ns_cmd(int cli_llid, int cli_tid, int nb, t_pid_lst *lst);
void suid_power_sigdiag_resp(int llid, int tid, char *line);
void suid_power_poldiag_resp(int llid, int tid, char *line);
int  suid_power_diag_llid(int llid);
void suid_power_pid_resp(int llid, int tid, char *name, int pid);
void suid_power_first_start(void);
int suid_power_get_pid(int vm_id);

int suid_power_get_topo_info_phy(t_topo_info_phy **phy);

void suid_power_init(void);
/* 0 sent, -1 without a link to it */
int suid_power_ask(char *req);
/* 1: it runs, or is started again */
int suid_power_comes(void);

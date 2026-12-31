/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
char *pthexec_agent_iso_amd64(void);
char *pthexec_agent_dir_cnt(void);
int pthexec_words(char *line, char **argv, int max);
FILE *pthexec_popen(char *cmd, int *child_pid);
int   pthexec_pclose(FILE *iop, int child_pid);
char *pthexec_kvm_bin(void);
void  pthexec_set_rank(int rank);
char *pthexec_lan_port(int vm_id, int eth);

char *pthexec_box_bin(void);
char *pthexec_cloonix_cfg(void);
char *pthexec_cxp_cli(void);
char *pthexec_dtach_bin(void);
char *pthexec_usr_libexec_cloonix(void);
char *pthexec_cloonfs_suid_power(void);
char *pthexec_cloonfs_lan(void);
char *pthexec_cloonfs_doorways(void);
char *pthexec_cloonfs_gui_server(void);
char *pthexec_self_bin_dir(void);

int pthexec_running_in_toy(char *name);

void pthexec_init(void);


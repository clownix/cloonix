/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
char *utils_get_cnt_dir(void);

char *utils_get_nat_main_dir(void);
char *utils_get_nat_proxy_dir(void);
char *utils_get_snf_pcap_dir(void);

void utils_send_status_ko(int *llid, int *tid, char *err);
void utils_send_status_ok(int *llid, int *tid);
/* what leaves the normal path, said in the syslog and to the client that
   asked, one sentence for both */
#define KERR_KO(llid, tid, ...) SAY_KO("ERROR", llid, tid, __VA_ARGS__)
#define KERR_WARN_KO(llid, tid, ...) SAY_KO("WARNING", llid, tid, __VA_ARGS__)
#define SAY_KO(kind, llid, tid, ...) \
  do \
    { \
    static t_kerr_gate _kerr_g; \
    utils_say_ko(&_kerr_g, __FILE__, __func__, __LINE__, kind " %s", llid, \
                 tid, __VA_ARGS__); \
    } while (0)
void utils_say_ko(t_kerr_gate *g, const char *file, const char *func, int line,
                  const char *said, int *llid, int *tid, const char *fmt, ...)
    __attribute__((cold, format(printf, 8, 9)));
struct t_list_commands;
struct t_list_commands *utils_lines_alloc(void);
int utils_line_store(struct t_list_commands *list, int qty,
                     const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int utils_shell_quote(char *out, int size, const char *txt);
int utils_unplug_answered(int llid, int tid, char *name, int num, char *on,
                          char *lan);
int utils_get_next_tid(void);
int utils_get_eth_numbers(int nb_tot_eth, t_eth_table *eth_tab, int *nb_eth);
char *utils_dir_conf_tmp(int vm_id);
char *utils_get_root_fs(char *rootfs);
void utils_chk_my_dirs(t_vm *vm);
void utils_finish_vm_init(void *ul_vm_id);
void utils_trace_argv(char *name, char **argv);
int utils_execv(void *ptr);
typedef struct { char **argv; char *passwd; } t_execv_passwd;
int utils_execv_passwd(void *ptr);

char *utils_get_disks_path_name(int vm_id);
char *utils_get_cnt_backdoor(char *name);
char *utils_get_order_path(int vm_id);
char *utils_get_qga_path(int vm_id);
char *utils_get_qbackdoor_path(int vm_id);

char *utils_get_dtach_sock_path(char *name);
char *utils_get_kvm_log_path(char *name);
int utils_kvm_said(char *name, char *said, int len);
char *utils_get_vnc_path(int vm_id);
char *utils_get_cloonix_switch_path(void);
void free_wake_up_eths(t_vm *vm);
void free_wake_up_eths_and_delete_vm(t_vm *vm, int error_death, char *why);
char *utils_bin(char *name);
int util_get_max_tempo_fail(void);
/* its link, its pid asked and suidroot, a message, sent; 0: not there yet */
int helper_connect(char *sock, int type, char *name, char *suidroot);
/* a mac of an item of this host, and its text */
void utils_random_mac(unsigned char *mac, int id, char *txt);
void utils_derive_mac(unsigned char *mac, unsigned char lead,
                      char *name, int eth);

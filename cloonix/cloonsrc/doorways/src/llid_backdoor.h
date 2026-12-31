/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
typedef struct t_backdoor_vm
{                       
  char name[MAX_NAME_LEN];
  char backdoor[MAX_PATH_LEN];
  int backdoor_llid; 
  int connect_count;
  /* of a container: joined at once, its agent is up in 0.1 s */
  unsigned long quick_ms;
  long long heartbeat_abeat;
  int heartbeat_ref;
  long long connect_abs_beat_timer;
  int connect_ref_timer;
  t_rx_pktbuf rx_pktbuf;
  int ping_agent_rx;
  int last_ping_agent_rx;
  int fail_ping_agent_rx;
  /* rounds of 30 unanswered pings in a row, told at 1, 2, 4, 8... */
  int ko_rounds;
  int ping_status;
  int ping_id;
  int cloonix_up_and_running;
  int cloonix_not_yet_connected;
  uint64_t reboot_ms;
  /* a close waits BACKDOOR_CLOSE_GRACE_MS for the delete that explains it */
  uint64_t closed_ms;
  char closed_how[MAX_NAME_LEN];
  /* the radios of the kvm, see kvmwifi.c */
  int wifi;
  int wifi_nb;
  /* per radio the peers suid_power told last, length -1 for none yet */
  uint8_t wifi_peers[MAX_VWIF][KVMWIFI_PEERS_MAX];
  int wifi_peers_len[MAX_VWIF];
  char wifi_req[MAX_NAME_LEN];
  uint64_t wifi_ask_ms;
  /* the Bluetooth controller of the kvm, see kvmbt.c */
  int bt;
  char bt_air[MAX_NAME_LEN];
  int bt_llid;
  uint64_t bt_ask_ms;
  uint64_t bt_try_ms;
  unsigned long bt_fails;
  t_say bt_say;
  unsigned long bt_dropped;
  t_say bt_drop_say;
  t_kerr_gate kerr_gate;
  struct t_backdoor_vm *prev;
  struct t_backdoor_vm *next;
} t_backdoor_vm;
t_backdoor_vm *llid_backdoor_get_bvm(char *name);
t_backdoor_vm *llid_backdoor_get_first(void);
int  llid_backdoor_ready(char *name, t_backdoor_vm **bvm);
/* nothing goes to an agent that is not there */
void llid_backdoor_tx(t_backdoor_vm *bvm, int dido_llid, int type, int val,
                      const void *data, int len);
void llid_backdoor_begin_unix(char *name, char *path);
void llid_backdoor_end_unix(char *name);
void llid_backdoor_tx_gps_to_agent(char *name, char *txt);
void llid_backdoor_cloonix_up_vport_and_running(char *name);
void llid_backdoor_cloonix_down_and_not_running(char *name);
void llid_backdoor_reboot_announced(char *name);

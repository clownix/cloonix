/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef C2C_H
#define C2C_H
#include "commun_daemon.h"
typedef struct t_c2c
{
  int get_udp_port_done;
  int must_restart;
  char socket[MAX_PATH_LEN];
  char name[MAX_NAME_LEN];
  char vhost[MAX_NAME_LEN];
  char dist_passwd[MSG_DIGEST_LEN];
  int drv_llid;
  int pid;
  int c2c_id;
  int closed_count;
  int closed_llid_received;
  int suid_root_done;
  int peer_conf_done;
  t_topo_c2c topo;

  int ref_tid;
  int pair_llid;
  int peer_llid;
  long long watch_ms;
  int peer_silence_ms;
  int probe_silence_ms;
  int udp_dist_port_chosen;
  int udp_loc_port_chosen;
  int udp_connection_tx_configured;
  int state_up;
  long long state_ms;
  long long destroy_ms;
  int c2c_udp_port_low;

  int destroy_c2c_done;
  int kil_done;
  int kil_beats;

  int recv_delete_req_from_client;

  /* where it stands, for how long, the last time its peer was spoken to */
  int step;
  int step_said;
  int step_ms;
  long long said_ms;

  struct t_c2c *prev;
  struct t_c2c *next;
} t_c2c;

t_c2c *c2c_get_first(int *nb_c2c);
void c2c_llid_closed(int llid, int from_clone);
void c2c_pid_resp(int llid, char *name, int pid);
int  c2c_diag_llid(int llid);
void c2c_sigdiag_resp(int llid, int tid, char *line);
t_c2c *c2c_exists(char *name);
int c2c_is_going(char *name);
void c2c_attlan_clear(char *name);
/* both sides in the udp traffic: its lan may go to cloonix-lan */
int c2c_running(t_c2c *cur);
/* a plug, an unplug or the running state: its lan to cloonix-lan now, not on a beat */
void c2c_cable_now(char *name);

void c2c_add(int llid, int tid, char *name, uint32_t loc_udp_ip,
                 char *dist, uint32_t dist_ip, uint16_t dist_port,
                 char *dist_passwd, uint32_t dist_udp_ip,
                 uint16_t c2c_udp_port_low);

void c2c_del(int llid, int tid, char *name);
void c2c_topo_endp_push(void);

t_c2c *c2c_find_with_pair_llid(int llid);
/* 1 the c2c process is up, 0 not yet, -1 gone, err filled */
int c2c_up_test(void *ctx, char *err);

void c2c_peer_conf(int llid, int tid, char *name, int peer_status,
                       char *dist,     char *loc,
                       uint32_t dist_udp_ip,   uint32_t loc_udp_ip,
                       uint16_t dist_udp_port, uint16_t loc_udp_port);

void c2c_peer_ping(int llid, int tid, char *name, int peer_status);
void c2c_peer_add(int llid, int tid, char *name, char *dist,
                      char *loc, uint16_t c2c_udp_port_low);

void c2c_peer_add_ack(int llid, int tid, char *name,
                          char *dist, char *loc, int ack);

int c2c_mac_mangle(char *name, uint8_t *mac);
void c2c_proxy_dist_udp_ip_port_OK(char *name,
                                       uint32_t ip, uint16_t udp_port);


void c2c_transmit_get_free_udp_port(char *name, uint16_t udp_port);
void carefull_destroy_c2c(t_c2c *cur);
void c2c_init(void);

#endif

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* what cloonix-lan is asked: 0 sent, -1 not */
int msg_send_add_tap(char *name, char *vhost, char *mac);
int msg_send_del_tap(char *name, char *vhost);
int msg_send_add_phy(char *name, char *vhost, char *mac, int num_macvlan);
int msg_send_del_phy(char *name, char *vhost, int num_macvlan);
int msg_send_vhost_up(char *name, int num, char *vhost);
int msg_send_port_mac(char *vhost, char *mac);
/* item: that of lan_to_name.h */
int msg_send_add_lan_endp(int item, char *name, int num, char *vhost,
                          char *lan);
int msg_send_del_lan_endp(int item, char *name, int num, char *vhost,
                          char *lan);
void msg_lan_add_name(char *name);
void msg_lan_del_name(char *name);
/* for a client, answered when it is done */
void msg_lan_stp(int llid, int tid, char *lan, int val);
void msg_eth_link(int llid, int tid, char *name, int num, char *vhost,
                  int up);
/* its answer to the request tid */
void msg_answered(int tid, int ko, char *line);
/* those that wait for their answer, all or of a name */
int msg_lanreq_get_qty(void);
int msg_lanreq_exists_name(char *name);
void msg_init(void);

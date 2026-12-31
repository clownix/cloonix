/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int c2c_chainlan_store_cmd(char *name, uint8_t *mac);
int c2c_chainlan_mac_mangle(char *name, uint8_t *mac);
void c2c_chainlan_resp_add_lan(int is_ko, char *name, int num,
                               char *vhost, char *lan);
void c2c_chainlan_resp_del_lan(int is_ko, char *name, int num,
                               char *vhost, char *lan);
int c2c_chainlan_action_heartbeat(t_c2c *c2c, char *attlan);
void c2c_chainlan_add(t_c2c *cur);
void c2c_chainlan_del(t_c2c *cur);
/* out of its lan */
void c2c_chainlan_partial_del(t_c2c *cur);
/* the client answered once cloonix-lan has the c2c in or out of the lan */
void c2c_chainlan_ack_plug(int llid, int tid, char *name, char *lan);
int c2c_chainlan_pending(t_c2c *c2c);
void c2c_chainlan_ack_unplug(int llid, int tid, char *name, char *lan);
/* the lan asked for a c2c, kept in recv_add_lan.c: 1 and lan filled, or 0 */
int shadown_lan_exists(char *name, int num, char *lan);
/* that lan is asked for a c2c, its peer there or not */
int shadown_lan_named(char *lan);
void shadown_lan_del_name(char *name);


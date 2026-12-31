/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void udp_tx_sig_send(int len, uint8_t *tx);
/* a frame: read in the room, then its length; sent at the flush */
uint8_t *udp_tx_room(void);
void udp_tx_traf(int len);
void udp_tx_flush(void);
void udp_set_peer_hint(char *ip, uint16_t port);
int  udp_get_traffic_mngt(void);
void udp_enter_traffic_mngt(void);
int udp_init(char *net, uint16_t udp_port);
void udp_drop_root(void);
void udp_start(void);
void udp_stat(char *buf, int len);
/* in the threads */
void udp_caps_drop(void);
void udp_rx_wait(void);
void udp_rx_turn(void);

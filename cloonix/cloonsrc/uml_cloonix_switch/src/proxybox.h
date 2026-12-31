/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void proxybox_transmit_write_start_status_file_ready(void);
void proxybox_transmit_web_close(void);
void proxybox_transmit_req_nat(char *name, int on, char *ports);
void proxybox_transmit_req_nat_publish(char *name, char *ports);
void proxybox_kill(void);
int proxybox_connect_proxy_ok(void);
long long proxybox_silence_ms(void);
void proxybox_transmit_proxy_data(char *name, int len, char *buf);
void proxybox_transmit_c2c_del(char *name);

void proxybox_transmit_dist_tcp_ip_port(char *name, uint32_t ip,
                                         uint16_t port, char *passwd);
void proxybox_transmit_dist_udp_ip_port(char *name,uint32_t ip,uint16_t port);
void proxybox_transmit_req_udp(char *name, int c2c_udp_port_low);
void proxybox_init(char *passwd);

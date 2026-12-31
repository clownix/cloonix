/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int util_read (char *ptr, int max, int fd);
int util_proxy_client_socket_unix(char *pname, int *fd);
int util_client_socket_unix(char *pname, int *fd);
int util_socket_unix_dgram(char *pname);
int util_socket_listen_unix(char *pname);
int util_socket_listen_inet( uint16_t port );
int util_port_busy(uint16_t port);
void util_fd_accept(int fd_listen, int *fd, const char *fct);
/* as many descriptors as the table of channels holds, the hard limit when it
   is lower; past it a connection is refused */
void util_fd_limit(void);
void util_free_fd(int fd);
int util_nonblock_client_socket_unix(char *pname, int *fd);
int util_nonblock_client_socket_inet(uint32_t ip, uint16_t port);
int util_write_all(int fd, const char *buf, int len);

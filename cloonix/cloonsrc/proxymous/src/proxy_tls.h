/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* TLS termination for the https port and the doors port. See proxy_tls.c. */

/* Certificate, key and the shared SSL_CTX, once. 0 when tls can be served. */
int proxy_tls_init(void);


/* fd: the tcp socket of the client, named in the warnings */
void *proxy_tls_alloc(int fd);
void  proxy_tls_free(void *handle);
/* the client of fd and the port it came to, to name it in a warning */
void  peer_of_fd(int fd, char *out, int len);
/* 1 once its handshake is through */
int   proxy_tls_done(void *handle);
/* the certificate served; the client, ip:port to local port */
const char *proxy_tls_get_path(void);
const char *proxy_tls_peer(void *handle);

typedef void (*t_proxy_tls_out)(void *user, int len, char *buf);
int proxy_tls_rx_cipher(void *handle, int len, char *buf,
                        t_proxy_tls_out plain_cb,
                        t_proxy_tls_out cipher_cb, void *user);

int proxy_tls_tx_plain(void *handle, int len, char *buf,
                       t_proxy_tls_out cipher_cb, void *user);

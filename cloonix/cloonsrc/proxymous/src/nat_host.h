/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */

/* The sockets of the host for a nat, asked for on path; -1 when a port
   cannot be held. */
/* ports : "tcp:8080:80,udp:127.0.0.1:5353:53" or "none". */
int nat_host_start(char *nat, char *path, char *ports);
/* Its published ports changed, -1 with the former ones kept. */
int nat_host_ports(char *nat, char *ports);
void nat_host_stop(char *nat);

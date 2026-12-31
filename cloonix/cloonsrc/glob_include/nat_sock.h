/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
#include <stdint.h>
/* Between the nat and proxymous, on a seqpacket socket: the nat, which may be
   in the namespaces of a toy, asks for sockets of the host; proxymous opens
   them as the user it runs as, and gives them with SCM_RIGHTS. */
enum {
  nat_sock_tcp4 = 0,
  nat_sock_tcp6,
  nat_sock_udp4,
  nat_sock_udp6,
  nat_sock_ping4,
  nat_sock_ping6,
  nat_sock_kinds,
  /* the published ports: a socket bound to one, or one no longer held */
  nat_sock_pub_add,
  nat_sock_pub_del,
  nat_sock_info,
};
/* sockets in one answer at most */
#define NAT_SOCK_MAX 64
#define NAT_SEARCH_MAX 256
/* as many as a resolv.conf holds */
#define NAT_DNS_MAX 3

/* what the guests are told: the nameservers, the domains to search, an
   address of the host in its global ipv6 prefix, all zero for none */
typedef struct t_nat_info
{
  int nb4, nb6;
  uint32_t dns4[NAT_DNS_MAX];
  uint8_t dns6[NAT_DNS_MAX][16];
  uint8_t addr6[16];
  char search[NAT_SEARCH_MAX];
} t_nat_info;

typedef struct t_nat_sock
{
  int kind;
  /* asked, or given */
  int nb;
  /* why less than asked was given */
  int err;
  /* of a published port */
  int udp, host, guest;
  uint32_t id;
  t_nat_info info;
} t_nat_sock;

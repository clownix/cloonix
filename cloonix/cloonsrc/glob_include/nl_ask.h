/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A request to the kernel by rtnetlink: begun, its attributes added, sent and
   its answer awaited. */
#include <stdint.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/neighbour.h>
#include <linux/pkt_sched.h>

typedef struct t_nl_ask
{
  struct nlmsghdr h;
  union { struct ifinfomsg link; struct ndmsg neigh; struct tcmsg tc; } u;
  char a[512];
} t_nl_ask;

/* a socket of the namespace the caller is in, that it keeps; -1 and errno */
int nl_sock(void);
/* what the kernel could not put in a socket since its birth */
uint32_t nl_lost(int s);
/* a child waits: a kernel that takes seconds to end a namespace is no fault */
void nl_wait(int s, int secs);
/* zeroed, acked unless a dump */
void nl_link(t_nl_ask *q, int type, int flags, int idx);
void nl_neigh(t_nl_ask *q, int type, int flags, int idx);
/* at the root of an interface */
void nl_qdisc(t_nl_ask *q, int type, int flags, int idx);
struct rtattr *nl_add(t_nl_ask *q, int type, const void *data, int len);
void nl_u32(t_nl_ask *q, int type, uint32_t v);
void nl_u16(t_nl_ask *q, int type, uint16_t v);
void nl_u8(t_nl_ask *q, int type, uint8_t v);
void nl_str(t_nl_ask *q, int type, const char *s);
/* a veth to make: name where the socket is, set up or not, peer in the
   namespace of the file ns, always down: the kernel refuses to set an end up
   before its pair is whole; a mac or NULL for each */
void nl_veth(t_nl_ask *q, char *name, uint8_t *mac, int up, char *peer,
             uint8_t *peer_mac, int ns);
struct rtattr *nl_nest(t_nl_ask *q, int type);
void nl_nest_end(t_nl_ask *q, struct rtattr *nest);

/* the attributes of len bytes from ra: calls each for one */
typedef void (*t_nl_attr)(int type, void *data, int len, void *d);
void nl_attrs(struct rtattr *ra, int len, t_nl_attr each, void *d);
/* those of a link or of a neighbour */
void nl_msg_attrs(struct nlmsghdr *h, t_nl_attr each, void *d);

/* 0 or the errno of the refusal; each: called for each message that comes
   back, or NULL */
typedef void (*t_nl_msg)(struct nlmsghdr *h, void *d);
int nl_go(int s, t_nl_ask *q, t_nl_msg each, void *d);
/* what the kernel said more of the last refusal, " (...)" or "" */
char *nl_said(void);

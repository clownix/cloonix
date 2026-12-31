/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What the files of the nat share. One thread, the engine, reads the tap of
   the lan and owns the flows and their sockets; the back thread takes what the
   kernel's tcp answers to the lan; the relay thread moves the tcp data; the
   main one talks to the server and to proxymous. */
#pragma once
#include <stdint.h>
#include <pthread.h>
#include <netinet/in.h>
#include <linux/virtio_net.h>
#include "net_bytes.h"

#define NAT_MTU 1500

/* an address, an ipv4 as ::ffff:a.b.c.d */
typedef struct t_addr
{
  uint8_t a[16];
} t_addr;

/* a machine of the lan and its peer as this machine sees it; the ports as
   they are in the headers */
typedef struct t_key
{
  t_addr g, p;
  uint16_t gport, pport;
} t_key;

/* a frame of the lan, its ip header at l3, what follows at l4, up to end */
typedef struct t_pkt
{
  struct virtio_net_hdr *h;
  uint8_t *f;
  int len, v4, l3, l4, end, proto;
  t_key k;
} t_pkt;

/* a descriptor watched by the engine */
typedef struct t_ev
{
  void (*cb)(void *arg, uint32_t events);
  void *arg;
} t_ev;

/* the threads of the way back, at most */
#define NAT_BACK_MAX 4

typedef struct t_nat_stats
{
  uint64_t tcp_open, tcp_all, tcp_refused, udp_open, udp_all;
  uint64_t udp_rx, udp_tx, udp_sends, udp_reads, sock_waits;
  uint64_t to_host, to_guest, host_full, guest_full;
  /* the segments the tcp of the nat sent again to the machines of the lan */
  uint64_t sent_again;
} t_nat_stats;
extern t_nat_stats g_st;
/* each of one thread, read by the loop */
#define ST_ADD(what, nb) \
  __atomic_store_n(&(g_st.what), g_st.what + (nb), __ATOMIC_RELAXED)

/* nat_engine.c */
extern time_t g_now;
extern uint8_t g_mac[6];
/* the kernel cuts the large udp written to a tap */
extern int g_uso;
void nat_engine_start(char *netns, char *tap, char *sock_path);
int nat_engine_linked(void);
void ev_add(int fd, t_ev *ev, uint32_t events);
void ev_del(int fd);
/* freed after the events of this turn, which may name it */
void ev_free(void *p);
void to_guest(struct virtio_net_hdr *h, uint8_t *f, int len);
struct iovec;
/* datagrams in pieces, the virtio header and theirs the first two, of len
   bytes in all */
void to_guest_iov(struct iovec *iov, int nb, int len);
/* to the kernel's tcp of the nat: whole, or joined to the one before */
void to_inner(struct virtio_net_hdr *h, uint8_t *f, int len, uint32_t id);
void to_inner_flush(void);
void nat_stat(char *buf, int len);

/* nat_pkt.c */
#define ETH_LEN 14
int pkt_parse(t_pkt *p);
int addr_v4(const t_addr *a);
void addr_set4(t_addr *a, uint32_t ip);
uint32_t addr_get4(const t_addr *a);
int addr_same(const t_addr *a, const t_addr *b);
const char *addr_txt(const t_addr *a);
uint32_t key_hash(const t_key *k);
/* the ethernet and ip headers of a frame for g from p, bytes after them;
   where what follows them goes */
uint8_t *pkt_head(uint8_t *f, const t_key *k, const uint8_t *mac, int proto,
                  int bytes);
/* the pseudo header of that frame */
uint64_t pkt_pseudo(const t_key *k, int proto, int bytes);
/* an icmp error for a frame of the lan: what it held from l3 */
void pkt_icmp_error(const t_key *k, int proto, const uint8_t *data, int len,
                    int type, int code, uint32_t info);

/* nat_lan.c: arp, dhcp, ndp, dhcpv6, the macs of the lan */
extern t_addr g_gw4, g_gw6;
void lan_init(void);
void lan_learn(const t_addr *a, const uint8_t *mac);
/* the mac of a, broadcast and an arp sent for one not known */
void lan_mac(const t_addr *a, uint8_t *mac);
void lan_ask(const t_addr *a);
void lan_spoke(const t_addr *a);
t_addr lan_served(void);
void lan_tick(int published);
uint32_t lan_ip_of_mac(const uint8_t *mac);
int lan_rx(uint8_t *f, int len);
int lan_dhcp(t_pkt *p);
int lan_icmp6(t_pkt *p);
void lan_info(void);
void lan_told(void);

/* nat_tcp.c */
void tcp_init(void);
void tcp_from_guest(t_pkt *p);
/* of the back threads */
void tcp_from_inner(struct virtio_net_hdr *h, uint8_t *f, int len);
void tcp_published(int fd, int port);
void tcp_socks(int nb);
void tcp_relay_ended(uint32_t id);
void tcp_tick(void);
/* the peer of the host behind one of the lan, and the reverse */
struct sockaddr_storage;
int peer_of(const t_key *k, struct sockaddr_storage *sa);
void peer_seen(const struct sockaddr_storage *sa, t_addr *a, uint16_t *port);

/* nat_relay.c */
void relay_start(void);
/* both sockets are its own from there; id given back when they are closed */
void relay_add(int in, int out, uint32_t id);
void relay_ended(void);
int relay_ended_fd(void);
void sock_reset(int fd);

/* nat_udp.c */
typedef struct t_udps t_udps;
void udp_from_guest(t_pkt *p);
void udp_flush(void);
t_udps *udp_published(int fd, int port);
void udp_unpublished(t_udps *s);
void udp_tick(void);

/* nat_icmp.c */
void icmp_from_guest(t_pkt *p);
void icmp_tick(void);

/* nat_host.c: the sockets of the host, opened by proxymous */
int host_connect(char *sock_path);
int host_linked(void);
int host_sock(int kind);
void host_tick(void);
int host_published(void);
/* the nameserver a guest was given, or the one of the host in its place */
uint32_t host_dns(uint32_t ip);
extern t_nat_info g_info;

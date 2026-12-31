/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* An address asked by dhcp for a guest whose image has no client: the
   question alone, who asks sets it. No renewal. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>

#include "commun.h"
#include "net_bytes.h"

#define COOKIE 0x63825363
/* the headers of ip and of udp, the fixed part of a bootp and its cookie */
#define AT_BOOTP 28
#define AT_OPTS (AT_BOOTP + 240)
#define ASK_LEN (AT_BOOTP + 300)

typedef struct t_ask
{
  int fd;
  struct sockaddr_ll all;
  uint8_t mac[6];
  uint8_t id[4];
  char host[64];
} t_ask;

/* an option: its length, 0 for none */
static int opt(const uint8_t *o, const uint8_t *end, int type,
               const uint8_t **v)
{
  for (; (o + 1 < end) && (o[0] != 255); o += o[0] ? 2 + o[1] : 1)
    if (o[0] && (o + 2 + o[1] > end))
      break;
    else if (o[0] == type)
      {
      *v = o + 2;
      return o[1];
      }
  return 0;
}

static uint8_t *put_opt(uint8_t *o, int type, int len, const void *v)
{
  o[0] = (uint8_t) type;
  o[1] = (uint8_t) len;
  memcpy(o + 2, v, len);
  return o + 2 + len;
}

/* a discover, or the request of what an offer gives */
static int ask(t_ask *a, const uint8_t *addr, const uint8_t *server)
{
  static const uint8_t want[] = { 1, 3, 6 };
  uint8_t f[ASK_LEN], *b = f + AT_BOOTP, *o = f + AT_OPTS;
  uint8_t type = addr ? 3 : 1;
  memset(f, 0, sizeof(f));
  f[0] = 0x45;
  put16(f + 2, sizeof(f));
  f[8] = 64;
  f[9] = IPPROTO_UDP;
  memset(f + 16, 0xff, 4);
  sum_put(f + 10, sum_end(0, f, 20));
  put16(f + 20, 68);
  put16(f + 22, 67);
  put16(f + 24, sizeof(f) - 20);
  b[0] = b[1] = 1;
  b[2] = 6;
  memcpy(b + 4, a->id, 4);
  /* answered to all: it has no address yet */
  b[10] = 0x80;
  memcpy(b + 28, a->mac, 6);
  put32(b + 236, COOKIE);
  o = put_opt(o, 53, 1, &type);
  if (addr)
    {
    o = put_opt(o, 50, 4, addr);
    o = put_opt(o, 54, 4, server);
    }
  o = put_opt(o, 55, sizeof(want), want);
  if (a->host[0] && (strlen(a->host) < 30))
    o = put_opt(o, 12, strlen(a->host), a->host);
  o[0] = 255;
  return sendto(a->fd, f, sizeof(f), 0, (struct sockaddr *) &(a->all),
                sizeof(a->all)) == sizeof(f) ? 0 : -1;
}

/* an answer of this type to this question, ms at most: its length */
static int answer(t_ask *a, uint8_t *f, int max, int type, int ms)
{
  struct pollfd pfd = { .fd = a->fd, .events = POLLIN };
  const uint8_t *v = NULL;
  struct timespec now;
  int64_t end = 0, t = 0;
  int n;
  while (1)
    {
    clock_gettime(CLOCK_MONOTONIC, &now);
    t = (int64_t) now.tv_sec * 1000 + now.tv_nsec / 1000000;
    end = end ? end : t + ms;
    if ((t >= end) || (poll(&pfd, 1, (int) (end - t)) <= 0))
      return 0;
    n = recv(a->fd, f, max, 0);
    if ((n < AT_OPTS + 3) || (f[0] != 0x45) || (f[9] != IPPROTO_UDP) ||
        (get16(f + 22) != 68) || (f[AT_BOOTP] != 2) ||
        memcmp(f + AT_BOOTP + 4, a->id, 4) ||
        memcmp(f + AT_BOOTP + 28, a->mac, 6) ||
        (get32(f + AT_BOOTP + 236) != COOKIE) ||
        (opt(f + AT_OPTS, f + n, 53, &v) != 1))
      continue;
    if (v[0] == type)
      return n;
    /* refused: asked again from the start */
    if (v[0] == 6)
      return 0;
    }
}

static int open_ask(t_ask *a, char *itf)
{
  struct ifreq r;
  int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  memset(&r, 0, sizeof(r));
  strncpy(r.ifr_name, itf, IFNAMSIZ - 1);
  if ((s < 0) || ioctl(s, SIOCGIFHWADDR, &r))
    return -1;
  memcpy(a->mac, r.ifr_hwaddr.sa_data, 6);
  if (ioctl(s, SIOCGIFFLAGS, &r))
    return -1;
  r.ifr_flags |= IFF_UP;
  if (ioctl(s, SIOCSIFFLAGS, &r) || ioctl(s, SIOCGIFINDEX, &r))
    return -1;
  close(s);
  a->all.sll_family = AF_PACKET;
  a->all.sll_protocol = htons(ETH_P_IP);
  a->all.sll_ifindex = r.ifr_ifindex;
  a->all.sll_halen = 6;
  memset(a->all.sll_addr, 0xff, 6);
  a->fd = socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETH_P_IP));
  if (a->fd < 0)
    return -1;
  gethostname(a->host, sizeof(a->host) - 1);
  if (getrandom(a->id, 4, 0) != 4)
    return -1;
  return bind(a->fd, (struct sockaddr *) &(a->all), sizeof(a->all));
}

static void say(const uint8_t *v, int len)
{
  int i;
  for (i = 0; i + 4 <= len; i += 4)
    printf("%s%u.%u.%u.%u", i ? "," : "", v[i], v[i+1], v[i+2], v[i+3]);
}

/* dhcp <itf>: "<address> <mask> [gw=<address>] [dns=<address>,...]" */
int dhcp(char *itf)
{
  t_ask a;
  uint8_t f[1600], addr[4], server[4];
  const uint8_t *v = NULL;
  int n = 0, l, tries;
  memset(&a, 0, sizeof(a));
  if (open_ask(&a, itf))
    {
    fprintf(stderr, "dhcp: %s: %s\n", itf, strerror(errno));
    return 1;
    }
  for (tries = 0; (!n) && (tries < 3); tries++)
    {
    if (ask(&a, NULL, NULL))
      {
      fprintf(stderr, "dhcp: %s: %s\n", itf, strerror(errno));
      return 1;
      }
    n = answer(&a, f, sizeof(f), 2, 1500 + 500 * tries);
    if ((!n) || (opt(f + AT_OPTS, f + n, 54, &v) != 4))
      {
      n = 0;
      continue;
      }
    memcpy(server, v, 4);
    memcpy(addr, f + AT_BOOTP + 16, 4);
    n = ask(&a, addr, server) ? 0 : answer(&a, f, sizeof(f), 5, 2000);
    }
  if ((!n) || (opt(f + AT_OPTS, f + n, 1, &v) != 4))
    {
    fprintf(stderr, "dhcp: nobody gives an address on the lan of %s\n", itf);
    return 1;
    }
  say(f + AT_BOOTP + 16, 4);
  printf(" ");
  say(v, 4);
  l = opt(f + AT_OPTS, f + n, 3, &v);
  if (l >= 4)
    {
    printf(" gw=");
    say(v, 4);
    }
  l = opt(f + AT_OPTS, f + n, 6, &v);
  if (l >= 4)
    {
    printf(" dns=");
    say(v, l);
    }
  printf("\n");
  return 0;
}

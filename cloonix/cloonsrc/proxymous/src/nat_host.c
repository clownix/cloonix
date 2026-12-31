/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The host side of the nats: each asks here for the sockets of the host its
   machines need, opened as the user of this process and given by SCM_RIGHTS;
   its published ports are bound here, and what the host is told to its
   guests: its nameservers, the domains to search, an ipv6. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "proxy_box.h"
#include "nat_sock.h"
#include "nat_host.h"

/* The public resolver of last resort, for a host with no usable nameserver,
   said once; the one of ipv6 for a host with none in ipv6. */
#define DNS_FALLBACK "9.9.9.9"
#define DNS6_FALLBACK "2620:fe::fe"
/* where the route to the ipv6 internet is looked for, nothing is sent */
#define V6_FAR "2001:4860:4860::8888"
#define MAX_PUBS (2 * MAX_NAT_PUBLISHED)
#define BACKLOG 1024

typedef struct t_pub
{
  int udp, v6, host, guest;
  char addr[MAX_NAME_LEN];
  int fd;
  uint32_t id;
} t_pub;

typedef struct t_host
{
  char nat[MAX_NAME_LEN];
  char path[MAX_PATH_LEN];
  int listen_llid, llid, fd;
  t_pub pub[MAX_PUBS];
  int nb;
  struct t_host *next;
} t_host;

static t_host *g_head;
static uint32_t g_id;

static t_host *host_find(char *nat)
{
  t_host *h = g_head;
  while (h && strcmp(h->nat, nat))
    h = h->next;
  return h;
}

/* a message to a nat, with nb sockets, closed here: it has its own */
static void give(t_host *h, t_nat_sock *m, int *fds, int nb, int keep)
{
  char ctl[CMSG_SPACE(NAT_SOCK_MAX * sizeof(int))]
       __attribute__((aligned(sizeof(struct cmsghdr))));
  struct iovec iov = { m, sizeof(*m) };
  struct msghdr mh;
  struct cmsghdr *c;
  int i;
  memset(&mh, 0, sizeof(mh));
  mh.msg_iov = &iov;
  mh.msg_iovlen = 1;
  if (nb)
    {
    mh.msg_control = ctl;
    mh.msg_controllen = CMSG_SPACE(nb * sizeof(int));
    c = CMSG_FIRSTHDR(&mh);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(nb * sizeof(int));
    memcpy(CMSG_DATA(c), fds, nb * sizeof(int));
    }
  if ((h->llid) &&
      (sendmsg(h->fd, &mh, MSG_DONTWAIT | MSG_NOSIGNAL) != sizeof(*m)) &&
      (errno != EPIPE) && (errno != ECONNRESET))
    KERR("WARNING nat %s: its sockets not given: %s", h->nat,
         strerror(errno));
  for (i = 0; (i < nb) && !keep; i++)
    close(fds[i]);
}

static void give_socks(t_host *h, int kind, int nb)
{
  static const struct { int family, type, proto; } k[nat_sock_kinds] = {
    { AF_INET, SOCK_STREAM, 0 }, { AF_INET6, SOCK_STREAM, 0 },
    { AF_INET, SOCK_DGRAM, 0 }, { AF_INET6, SOCK_DGRAM, 0 },
    { AF_INET, SOCK_DGRAM, IPPROTO_ICMP },
    { AF_INET6, SOCK_DGRAM, IPPROTO_ICMPV6 } };
  t_nat_sock m;
  int fds[NAT_SOCK_MAX], fd;
  memset(&m, 0, sizeof(m));
  m.kind = kind;
  if (nb > NAT_SOCK_MAX)
    nb = NAT_SOCK_MAX;
  while (m.nb < nb)
    {
    fd = socket(k[kind].family, k[kind].type | SOCK_NONBLOCK | SOCK_CLOEXEC,
                k[kind].proto);
    if (fd < 0)
      {
      m.err = errno;
      break;
      }
    fds[m.nb++] = fd;
    }
  give(h, &m, fds, m.nb, 0);
}

/* The nameservers of the host that are not on its loopback, of ipv4 and of
   ipv6; one on 127.0.0.1 is reached by the gateway. The domains to search. */
static void find_dns(t_nat_info *in)
{
  static const char *files[2] = { "/run/systemd/resolve/resolv.conf",
                                  "/etc/resolv.conf" };
  static int said;
  const char *unread = NULL;
  char line[512], ip[MAX_NAME_LEN];
  struct in6_addr a6;
  struct in_addr a4;
  int i, six, err = 0;
  FILE *f;
  for (i = 0; (i < 2) && !in->nb4; i++)
    {
    six = in->nb6;
    f = fopen(files[i], "r");
    if (!f)
      {
      if ((errno != ENOENT) && !unread)
        {
        unread = files[i];
        err = errno;
        }
      continue;
      }
    while (fgets(line, sizeof(line), f))
      {
      line[strcspn(line, "\r\n")] = 0;
      if (sscanf(line, "nameserver %63s", ip) == 1)
        {
        if (!strcmp(ip, "127.0.0.1"))
          strcpy(ip, NAT_GW);
        if ((in->nb4 < NAT_DNS_MAX) && strncmp(ip, "127.", 4) &&
            (inet_pton(AF_INET, ip, &a4) == 1))
          in->dns4[in->nb4++] = a4.s_addr;
        else if ((!six) && (in->nb6 < NAT_DNS_MAX) && strcmp(ip, "::1") &&
                 (inet_pton(AF_INET6, ip, &a6) == 1) &&
                 !IN6_IS_ADDR_LINKLOCAL(&a6))
          memcpy(in->dns6[in->nb6++], &a6, 16);
        }
      else if (((!strncmp(line, "search ", 7)) ||
                (!strncmp(line, "domain ", 7))) && !in->search[0])
        snprintf(in->search, NAT_SEARCH_MAX, "%.*s", NAT_SEARCH_MAX - 1,
                 line + 7);
      }
    fclose(f);
    }
  if (!in->nb4)
    {
    /* the usual state of a desktop (127.0.0.53): said once */
    if ((!said) && unread)
      KERR("WARNING %s cannot be read: %s, the guests are given %s",
           unread, strerror(err), DNS_FALLBACK);
    else if (!said)
      KERR("WARNING no usable host nameserver found, the guests are given %s",
           DNS_FALLBACK);
    said = 1;
    in->dns4[in->nb4++] = inet_addr(DNS_FALLBACK);
    }
  /* a search of only a dot is none */
  if (!strcmp(in->search, "."))
    in->search[0] = 0;
  if (!in->nb6)
    inet_pton(AF_INET6, DNS6_FALLBACK, in->dns6[in->nb6++]);
}

/* the address the host itself would write from to the ipv6 internet */
static void find_v6(t_nat_info *in)
{
  struct sockaddr_in6 a = { .sin6_family = AF_INET6, .sin6_port = htons(53) };
  socklen_t len = sizeof(a);
  int fd = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    {
    if (errno != EAFNOSUPPORT)
      KERR("WARNING an ipv6 socket: %s", strerror(errno));
    return;
    }
  inet_pton(AF_INET6, V6_FAR, &(a.sin6_addr));
  if ((!connect(fd, (struct sockaddr *) &a, sizeof(a))) &&
      (!getsockname(fd, (struct sockaddr *) &a, &len)) &&
      !IN6_IS_ADDR_LINKLOCAL(&(a.sin6_addr)) &&
      !IN6_IS_ADDR_LOOPBACK(&(a.sin6_addr)))
    memcpy(in->addr6, &(a.sin6_addr), 16);
  close(fd);
}

static void give_info(t_host *h)
{
  t_nat_sock m;
  memset(&m, 0, sizeof(m));
  m.kind = nat_sock_info;
  find_dns(&(m.info));
  find_v6(&(m.info));
  give(h, &m, NULL, 0, 0);
}

static void give_pub(t_host *h, t_pub *p, int add)
{
  t_nat_sock m;
  memset(&m, 0, sizeof(m));
  m.kind = add ? nat_sock_pub_add : nat_sock_pub_del;
  m.udp = p->udp;
  m.host = p->host;
  m.guest = p->guest;
  m.id = p->id;
  give(h, &m, &(p->fd), add ? 1 : 0, 1);
}

static t_host *host_of_llid(int llid)
{
  t_host *h = g_head;
  while (h && (h->llid != llid) && (h->listen_llid != llid))
    h = h->next;
  return h;
}

static void err_cb(int llid, int err, int from)
{
  t_host *h = host_of_llid(llid);
  (void) err;
  (void) from;
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (h && (h->llid == llid))
    h->llid = 0;
  else if (h)
    {
    h->listen_llid = 0;
    KERR("ERROR nat %s: %s not listened to any more", h->nat, h->path);
    }
}

static int rx_cb(int llid, int fd)
{
  t_host *h = host_of_llid(llid);
  t_nat_sock m;
  int n = (int) recv(fd, &m, sizeof(m), MSG_DONTWAIT);
  if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    return 0;
  if ((n != sizeof(m)) || (!h))
    return -1;
  if (m.kind == nat_sock_info)
    give_info(h);
  else if ((m.kind >= 0) && (m.kind < nat_sock_kinds) && (m.nb > 0))
    give_socks(h, m.kind, m.nb);
  else
    KERR("ERROR nat %s: a request it does not know: %d", h->nat, m.kind);
  return 1;
}

static int accept_cb(int llid, int fd)
{
  t_host *h = host_of_llid(llid);
  int i, new = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (new < 0)
    {
    if (errno != EAGAIN)
      KERR("WARNING nat %s: its link: %s", h ? h->nat : "?", strerror(errno));
    return 0;
    }
  if ((!h) || (h->llid))
    {
    KERR("WARNING nat %s: a second one asks for its sockets, refused",
         h ? h->nat : "?");
    close(new);
    return 0;
    }
  h->fd = new;
  h->llid = msg_watch_fd(new, rx_cb, err_cb, "natsk");
  if (h->llid == 0)
    KOUT("ERROR nat %s: its socket cannot be watched", h->nat);
  give_info(h);
  for (i = 0; i < h->nb; i++)
    give_pub(h, &(h->pub[i]), 1);
  return 1;
}

/* a port of the host held: its socket, -1 with errno; beside: a udp one of
   ours that holds it goes */
static int pub_bind(t_pub *p, int beside)
{
  struct sockaddr_storage sa;
  struct sockaddr_in *a4 = (struct sockaddr_in *) &sa;
  struct sockaddr_in6 *a6 = (struct sockaddr_in6 *) &sa;
  int one = 1, none = 0, err;
  int fd = socket(p->v6 ? AF_INET6 : AF_INET,
                  (p->udp ? SOCK_DGRAM : SOCK_STREAM) | SOCK_NONBLOCK |
                  SOCK_CLOEXEC, 0);
  if (fd < 0)
    return -1;
  memset(&sa, 0, sizeof(sa));
  if (p->v6)
    {
    a6->sin6_family = AF_INET6;
    a6->sin6_port = htons((uint16_t) p->host);
    setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof(one));
    }
  else
    {
    a4->sin_family = AF_INET;
    a4->sin_port = htons((uint16_t) p->host);
    if (p->addr[0])
      inet_pton(AF_INET, p->addr, &(a4->sin_addr));
    }
  if ((!p->udp) || beside)
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  if ((!bind(fd, (struct sockaddr *) &sa,
             p->v6 ? sizeof(*a6) : sizeof(*a4))) &&
      ((p->udp) || (!listen(fd, BACKLOG))))
    {
    if (p->udp && beside)
      setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &none, sizeof(none));
    return fd;
    }
  err = errno;
  close(fd);
  errno = err;
  return -1;
}

static int in_list(t_pub *list, int nb, int fd, uint32_t id)
{
  int i;
  for (i = 0; i < nb; i++)
    if ((list[i].fd == fd) && ((!id) || (list[i].id == id)))
      return 1;
  return 0;
}

static t_pub *pub_held(t_host *h, t_pub *p)
{
  int i;
  for (i = 0; i < h->nb; i++)
    if ((h->pub[i].udp == p->udp) && (h->pub[i].v6 == p->v6) &&
        (h->pub[i].host == p->host) && !strcmp(h->pub[i].addr, p->addr))
      return &(h->pub[i]);
  return NULL;
}

/* A port held under another address, on its way out: the udp one lets the
   new one in beside it, the tcp one stops listening, its port still its own
   (ports_back). 0 for none. */
static int pub_room(t_host *h, t_pub *list, int nb, t_pub *p, int on)
{
  int i, found = 0;
  t_pub *was;
  for (i = 0; i < h->nb; i++)
    {
    was = &(h->pub[i]);
    if ((was->udp != p->udp) || (was->v6 != p->v6) ||
        (was->host != p->host) || in_list(list, nb, was->fd, 0))
      continue;
    if (p->udp)
      setsockopt(was->fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    else if (on)
      shutdown(was->fd, SHUT_RDWR);
    found = 1;
    }
  return found;
}

/* a change refused: the ports before it listen as they did */
static void ports_back(t_host *h)
{
  int i;
  for (i = 0; i < h->nb; i++)
    if ((!h->pub[i].udp) && listen(h->pub[i].fd, BACKLOG))
      KERR("ERROR nat %s: port tcp %d of the host lost: %s", h->nat,
           h->pub[i].host, strerror(errno));
}

/* its socket, held already or bound now, -1 with errno */
static int pub_fd(t_host *h, t_pub *list, int nb, t_pub *p, t_pub *was)
{
  int fd, err;
  if (was)
    return (p->udp || !listen(was->fd, BACKLOG)) ? was->fd : -1;
  fd = pub_bind(p, 0);
  if ((fd < 0) && (errno == EADDRINUSE) && pub_room(h, list, nb, p, 1))
    {
    fd = pub_bind(p, 1);
    err = errno;
    pub_room(h, list, nb, p, 0);
    errno = err;
    }
  return fd;
}

/* one port more in list, held already or bound now; -1 when it cannot be */
static int pub_take(t_host *h, t_pub *list, int *nb, t_pub *p)
{
  t_pub *was = pub_held(h, p);
  if (*nb == MAX_PUBS)
    {
    KERR("ERROR nat %s: published port %d past %d ports", h->nat, p->host,
         MAX_NAT_PUBLISHED);
    return -1;
    }
  p->id = ++g_id;
  p->fd = pub_fd(h, list, *nb, p, was);
  if ((was) && (was->guest == p->guest))
    p->id = was->id;
  if (p->fd < 0)
    {
    /* a host without ipv6 holds the port in ipv4 */
    if (p->v6 && ((errno == EAFNOSUPPORT) || (errno == EADDRNOTAVAIL)))
      return 0;
    KERR("ERROR nat %s: port %s %s%s%d of the host cannot be held: %s",
         h->nat, p->udp ? "udp" : "tcp", p->addr, p->addr[0] ? ":" : "",
         p->host, strerror(errno));
    return -1;
    }
  list[(*nb)++] = *p;
  return 0;
}

int nat_host_ports(char *nat, char *ports)
{
  static t_pub list[MAX_PUBS];
  t_host *h = host_find(nat);
  char tmp[NAT_PORTS_LEN], proto[MAX_NAME_LEN], *tok, *sav;
  int i, nb = 0, bad = 0;
  t_pub p;
  if (!h)
    return -1;
  snprintf(tmp, sizeof(tmp), "%s",
           (ports && strcmp(ports, "none")) ? ports : "");
  for (tok = strtok_r(tmp, ",", &sav); tok && !bad;
       tok = strtok_r(NULL, ",", &sav))
    {
    memset(&p, 0, sizeof(p));
    if (nat_publish_parse(tok, proto, p.addr, &(p.host), &(p.guest)))
      {
      KERR("ERROR published port %s: proto:[address:]host:guest expected",
           tok);
      bad = 1;
      break;
      }
    p.udp = !strcmp(proto, "udp");
    bad = pub_take(h, list, &nb, &p);
    /* on every address of the host: those of ipv6 too */
    if ((!bad) && (!p.addr[0]))
      {
      p.v6 = 1;
      bad = pub_take(h, list, &nb, &p);
      }
    }
  if (bad)
    {
    for (i = 0; i < nb; i++)
      if (!in_list(h->pub, h->nb, list[i].fd, 0))
        close(list[i].fd);
    ports_back(h);
    return -1;
    }
  for (i = 0; i < h->nb; i++)
    if (!in_list(list, nb, h->pub[i].fd, h->pub[i].id))
      {
      give_pub(h, &(h->pub[i]), 0);
      if (!in_list(list, nb, h->pub[i].fd, 0))
        {
        /* it answers no more from here, the nat has it for some ms yet */
        if (!h->pub[i].udp)
          shutdown(h->pub[i].fd, SHUT_RDWR);
        close(h->pub[i].fd);
        }
      }
  for (i = 0; i < nb; i++)
    if (!in_list(h->pub, h->nb, list[i].fd, list[i].id))
      give_pub(h, &(list[i]), 1);
  memcpy(h->pub, list, sizeof(list));
  h->nb = nb;
  return 0;
}

int nat_host_start(char *nat, char *path, char *ports)
{
  struct sockaddr_un a = { .sun_family = AF_UNIX };
  t_host *h;
  int fd;
  if (strlen(path) >= sizeof(a.sun_path))
    {
    KERR("ERROR nat %s: socket path too long: %s", nat, path);
    return -1;
    }
  strcpy(a.sun_path, path);
  unlink(path);
  fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if ((fd < 0) || bind(fd, (struct sockaddr *) &a, sizeof(a)) ||
      listen(fd, 1))
    {
    KERR("ERROR nat %s: %s: %s", nat, path, strerror(errno));
    if (fd >= 0)
      close(fd);
    return -1;
    }
  h = (t_host *) calloc(1, sizeof(t_host));
  if (!h)
    KOUT("ERROR out of memory");
  snprintf(h->nat, MAX_NAME_LEN, "%s", nat);
  snprintf(h->path, MAX_PATH_LEN, "%s", path);
  h->listen_llid = msg_watch_fd(fd, accept_cb, err_cb, "natls");
  if (h->listen_llid == 0)
    KOUT("ERROR nat %s: %s cannot be watched", nat, path);
  h->next = g_head;
  g_head = h;
  if (nat_host_ports(nat, ports))
    {
    nat_host_stop(nat);
    return -1;
    }
  return 0;
}

void nat_host_stop(char *nat)
{
  t_host **at = &g_head, *h;
  int i;
  while (*at && strcmp((*at)->nat, nat))
    at = &((*at)->next);
  h = *at;
  if (!h)
    return;
  *at = h->next;
  if (h->llid && msg_exist_channel(h->llid))
    msg_delete_channel(h->llid);
  if (h->listen_llid && msg_exist_channel(h->listen_llid))
    msg_delete_channel(h->listen_llid);
  for (i = 0; i < h->nb; i++)
    close(h->pub[i].fd);
  unlink(h->path);
  free(h);
}

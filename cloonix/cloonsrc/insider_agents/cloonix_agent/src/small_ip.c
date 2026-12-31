/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The ip of a container whose image has no iproute2: links, addresses,
   routes, with the words and the refusals of iproute2. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>

#include "commun.h"

#define PIECE 65536
#define U32(rta) (*(uint32_t *) RTA_DATA(rta))
#define U8(rta) (*(uint8_t *) RTA_DATA(rta))
#define NB(tab) ((int) (sizeof(tab) / sizeof(*(tab))))
#define EACH(nh, all, len) \
  for (nh = (struct nlmsghdr *) (all); NLMSG_OK(nh, len); nh = NLMSG_NEXT(nh, len))

typedef struct t_req
{
  struct nlmsghdr nh;
  char body[256];
} t_req;

typedef struct t_prefix
{
  int family;
  int size;
  int len;
  int len_given;
  uint8_t data[16];
} t_prefix;

static int g_nl, g_family, g_brief, g_oneline;

/* in the order of iproute2 */
static struct { unsigned int bit; char *name; } g_link_flags[] =
{
  {0x8, "LOOPBACK"}, {0x2, "BROADCAST"}, {0x10, "POINTOPOINT"},
  {0x1000, "MULTICAST"}, {0x80, "NOARP"}, {0x200, "ALLMULTI"},
  {0x100, "PROMISC"}, {0x400, "MASTER"}, {0x800, "SLAVE"}, {0x4, "DEBUG"},
  {0x8000, "DYNAMIC"}, {0x1, "UP"}, {0x10000, "LOWER_UP"},
  {0x20000, "DORMANT"}, {0x40000, "ECHO"},
};
static char *g_states[] = {"UNKNOWN", "NOTPRESENT", "DOWN", "LOWERLAYERDOWN",
                           "TESTING", "DORMANT", "UP"};
/* by bit; the 7th is said when it is not there */
static char *g_addr_flags[] = {"secondary", "nodad", "optimistic", "dadfailed",
                               "home", "deprecated", "tentative", "dynamic",
                               "mngtmpaddr", "noprefixroute", "autojoin",
                               "stable-privacy"};
/* who made the address, told by the kernels since 5.18 */
#define ADDR_PROTO 11
static char *g_addr_protos[] = {"", "kernel_lo", "kernel_ra", "kernel_ll"};
static char *g_route_types[] = {"", "", "local ", "broadcast ", "anycast ",
                                "multicast ", "blackhole ", "unreachable ",
                                "prohibit ", "throw "};
static char *g_protos[] = {[RTPROT_KERNEL] = "kernel",
                           [RTPROT_STATIC] = "static", [RTPROT_RA] = "ra",
                           [RTPROT_DHCP] = "dhcp"};

__attribute__((format(printf, 1, 2), noreturn))
static void die(char *fmt, ...)
{
  va_list ap;
  fflush(stdout);
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc('\n', stderr);
  exit(1);
}

__attribute__((noreturn)) static void unknown(char *word)
{
  die("ip: %s: not known by the small ip of cloonix, install iproute2 in the "
      "image", word);
}

/* word is full or its beginning */
static int is(char *word, char *full)
{
  return *word && !strncmp(word, full, strlen(word));
}

static char *next(char ***argv)
{
  if (!(*argv)[1])
    die("Command line is not complete, a word is missing after \"%s\"",
        (*argv)[0]);
  return *++*argv;
}

static int device(char *name, char *fmt)
{
  int idx = if_nametoindex(name);
  if (!idx)
    die(fmt, name);
  return idx;
}
#define FIND "Cannot find device \"%s\""
#define EXIST "Device \"%s\" does not exist."

static char *name_of(int idx)
{
  static char name[IF_NAMESIZE + 4];
  if (!if_indextoname(idx, name))
    snprintf(name, sizeof(name), "if%d", idx);
  return name;
}

static char *text(int family, void *data)
{
  static char txt[INET6_ADDRSTRLEN];
  return (char *) inet_ntop(family, data, txt, sizeof(txt));
}

static void prefix_read(t_prefix *p, char *word, int family, char *what)
{
  char copy[64], *slash, *end = "";
  snprintf(copy, sizeof(copy), "%s", word);
  slash = strchr(copy, '/');
  if (slash)
    *slash = 0;
  p->family = strchr(copy, ':') ? AF_INET6 : AF_INET;
  p->size = (p->family == AF_INET6) ? 16 : 4;
  p->len = p->size * 8;
  p->len_given = (slash != NULL);
  if (slash)
    p->len = strtoul(slash + 1, &end, 10);
  if ((family && (family != p->family)) || *end || (p->len < 0) ||
      (slash && (!slash[1] || (strlen(slash) > 4))) || (p->len > p->size * 8) ||
      (inet_pton(p->family, copy, p->data) != 1))
    die("Error: %s %s is expected rather than \"%s\".",
        !family ? "any valid" : (family == AF_INET) ? "inet" : "inet6",
        what, word);
}

static void put(struct nlmsghdr *nh, int type, void *data, int len)
{
  struct rtattr *rta;
  if (NLMSG_ALIGN(nh->nlmsg_len) + RTA_SPACE(len) > sizeof(t_req))
    die("ip: too many words");
  rta = (struct rtattr *) ((char *) nh + NLMSG_ALIGN(nh->nlmsg_len));
  rta->rta_type = type;
  rta->rta_len = RTA_LENGTH(len);
  memcpy(RTA_DATA(rta), data, len);
  nh->nlmsg_len = NLMSG_ALIGN(nh->nlmsg_len) + RTA_SPACE(len);
}

static void *request(t_req *req, int type, int flags, int body)
{
  memset(req, 0, sizeof(*req));
  req->nh.nlmsg_type = type;
  req->nh.nlmsg_flags = flags;
  req->nh.nlmsg_len = NLMSG_LENGTH(body);
  return req->body;
}

static void attributes(struct rtattr **tb, int max, struct rtattr *rta, int len)
{
  memset(tb, 0, (max + 1) * sizeof(*tb));
  for (; RTA_OK(rta, len); rta = RTA_NEXT(rta, len))
    if ((rta->rta_type & NLA_TYPE_MASK) <= max)
      tb[rta->rta_type & NLA_TYPE_MASK] = rta;
}

/* Done or exit 2 with the reason of the kernel; accepted: an errno let by. */
static void ask(struct nlmsghdr *nh, int accepted)
{
  char buf[8192], *msg = NULL;
  struct nlmsghdr *ans = (struct nlmsghdr *) buf;
  struct nlmsgerr *err = NLMSG_DATA(ans);
  struct rtattr *tb[NLMSGERR_ATTR_MAX + 1];
  nh->nlmsg_flags |= NLM_F_REQUEST | NLM_F_ACK;
  if ((send(g_nl, nh, nh->nlmsg_len, 0) < 0) ||
      (recv(g_nl, buf, sizeof(buf), 0) < (int) NLMSG_LENGTH(sizeof(*err))))
    die("RTNETLINK: %s", strerror(errno));
  attributes(tb, NLMSGERR_ATTR_MAX, (struct rtattr *) (err + 1),
             ans->nlmsg_len - NLMSG_LENGTH(sizeof(*err)));
  if (tb[NLMSGERR_ATTR_MSG])
    msg = RTA_DATA(tb[NLMSGERR_ATTR_MSG]);
  if (-err->error == accepted)
    return;
  if (msg && *msg)
    fprintf(stderr, "%s: %s%s\n", err->error ? "Error" : "Warning", msg,
            (msg[strlen(msg) - 1] == '.') ? "" : ".");
  else if (err->error)
    fprintf(stderr, "RTNETLINK answers: %s\n", strerror(-err->error));
  if (err->error)
    exit(2);
}

/* Every message of a dump, one after the other. */
static char *dump(int type, int family, int *len)
{
  t_req req;
  char *all = NULL;
  struct nlmsghdr *nh;
  int n, used = 0;
  *(uint8_t *) request(&req, type, NLM_F_REQUEST | NLM_F_DUMP,
                       sizeof(struct ifinfomsg)) = family;
  if (send(g_nl, &req, req.nh.nlmsg_len, 0) < 0)
    die("Cannot send dump request: %s", strerror(errno));
  while (1)
    {
    all = realloc(all, used + PIECE);
    if (!all)
      die("ip: no memory");
    n = recv(g_nl, all + used, PIECE, 0);
    if (n <= 0)
      die("Dump terminated: %s", strerror(errno));
    EACH(nh, all + used, n)
      {
      if (nh->nlmsg_type == NLMSG_ERROR)
        die("RTNETLINK answers: %s",
            strerror(-((struct nlmsgerr *) NLMSG_DATA(nh))->error));
      if (nh->nlmsg_type == NLMSG_DONE)
        {
        *len = (char *) nh - all;
        return all;
        }
      }
    used = (char *) nh - all;
    }
}

static void print_mac(struct rtattr *rta)
{
  uint8_t *mac = RTA_DATA(rta);
  int i, len = RTA_PAYLOAD(rta);
  if (len == 4)
    printf("%s", text(AF_INET, mac));
  else
    for (i = 0; i < len; i++)
      printf("%s%02x", i ? ":" : "", mac[i]);
}

static void print_link_flags(unsigned int flags)
{
  int i;
  char *sep = "";
  printf("<");
  if ((flags & IFF_UP) && !(flags & IFF_RUNNING))
    {
    printf("NO-CARRIER");
    sep = ",";
    }
  for (i = 0; i < NB(g_link_flags); i++)
    if (flags & g_link_flags[i].bit)
      {
      printf("%s%s", sep, g_link_flags[i].name);
      sep = ",";
      }
  printf("> ");
}

static void print_link(struct nlmsghdr *nh, int is_addr)
{
  struct ifinfomsg *ifi = NLMSG_DATA(nh);
  struct rtattr *tb[IFLA_MAX + 1];
  char name[64], *state = g_states[0];
  int len, type = ifi->ifi_type;
  attributes(tb, IFLA_MAX, IFLA_RTA(ifi), IFLA_PAYLOAD(nh));
  len = snprintf(name, 32, "%s", name_of(ifi->ifi_index));
  if (tb[IFLA_LINK] && !U32(tb[IFLA_LINK]))
    sprintf(name + len, "@NONE");
  else if (tb[IFLA_LINK] && tb[IFLA_LINK_NETNSID])
    sprintf(name + len, "@if%u", U32(tb[IFLA_LINK]));
  else if (tb[IFLA_LINK])
    sprintf(name + len, "@%s", name_of(U32(tb[IFLA_LINK])));
  if (tb[IFLA_OPERSTATE] && (U8(tb[IFLA_OPERSTATE]) < NB(g_states)))
    state = g_states[U8(tb[IFLA_OPERSTATE])];
  if (g_brief)
    {
    printf("%-16s %-14s ", name, state);
    if (is_addr)
      return;
    if (tb[IFLA_ADDRESS] && RTA_PAYLOAD(tb[IFLA_ADDRESS]))
      {
      print_mac(tb[IFLA_ADDRESS]);
      printf(" ");
      }
    print_link_flags(ifi->ifi_flags);
    return;
    }
  printf("%d: %s: ", ifi->ifi_index, name);
  print_link_flags(ifi->ifi_flags);
  if (tb[IFLA_MTU])
    printf("mtu %u ", U32(tb[IFLA_MTU]));
  if (tb[IFLA_QDISC])
    printf("qdisc %s ", (char *) RTA_DATA(tb[IFLA_QDISC]));
  if (tb[IFLA_MASTER])
    printf("master %s ", name_of(U32(tb[IFLA_MASTER])));
  printf("state %s ", state);
  if (!is_addr && tb[IFLA_LINKMODE])
    printf("mode %s ", U8(tb[IFLA_LINKMODE]) ? "DORMANT" : "DEFAULT");
  if (tb[IFLA_GROUP] && U32(tb[IFLA_GROUP]))
    printf("group %u ", U32(tb[IFLA_GROUP]));
  else
    printf("group default ");
  if (tb[IFLA_TXQLEN] && U32(tb[IFLA_TXQLEN]))
    printf("qlen %u", U32(tb[IFLA_TXQLEN]));
  printf("%s", g_oneline ? "\\" : "\n");
  if ((type == 1) || (type == 772) || (type == 65534))
    printf("    link/%s ", (type == 1) ? "ether" :
                           (type == 772) ? "loopback" : "none");
  else
    printf("    link/[%d] ", type);
  if (tb[IFLA_ADDRESS] && RTA_PAYLOAD(tb[IFLA_ADDRESS]))
    {
    print_mac(tb[IFLA_ADDRESS]);
    if (tb[IFLA_BROADCAST])
      {
      printf(" %s ", (ifi->ifi_flags & IFF_POINTOPOINT) ? "peer" : "brd");
      print_mac(tb[IFLA_BROADCAST]);
      }
    }
  if (tb[IFLA_LINK_NETNSID])
    printf(" link-netnsid %u", U32(tb[IFLA_LINK_NETNSID]));
  printf("\n");
}

static void print_scope(int scope)
{
  printf("scope %s ", (scope == RT_SCOPE_LINK) ? "link" :
                      (scope == RT_SCOPE_HOST) ? "host" :
                      (scope == RT_SCOPE_SITE) ? "site" : "global");
}

static void print_lft(char *what, uint32_t sec)
{
  if (sec == 0xFFFFFFFF)
    printf("%s forever", what);
  else
    printf("%s %usec", what, sec);
}

static void print_addr(struct nlmsghdr *nh)
{
  struct ifaddrmsg *ifa = NLMSG_DATA(nh);
  struct rtattr *tb[ADDR_PROTO + 1], *local;
  struct ifa_cacheinfo *ci;
  int i, proto, size = (ifa->ifa_family == AF_INET6) ? 16 : 4;
  unsigned int flags;
  attributes(tb, ADDR_PROTO, IFA_RTA(ifa), IFA_PAYLOAD(nh));
  local = tb[IFA_LOCAL] ? tb[IFA_LOCAL] : tb[IFA_ADDRESS];
  if (!local)
    return;
  if (!g_brief && g_oneline)
    printf("%d: %s", ifa->ifa_index, name_of(ifa->ifa_index));
  if (!g_brief)
    printf("    inet%s ", (ifa->ifa_family == AF_INET6) ? "6" : "");
  printf("%s", text(ifa->ifa_family, RTA_DATA(local)));
  if (tb[IFA_ADDRESS] &&
      memcmp(RTA_DATA(tb[IFA_ADDRESS]), RTA_DATA(local), size))
    printf(" peer %s", text(ifa->ifa_family, RTA_DATA(tb[IFA_ADDRESS])));
  printf("/%d ", ifa->ifa_prefixlen);
  if (g_brief)
    return;
  if (tb[IFA_RT_PRIORITY])
    printf("metric %u ", U32(tb[IFA_RT_PRIORITY]));
  if (tb[IFA_BROADCAST])
    printf("brd %s ", text(ifa->ifa_family, RTA_DATA(tb[IFA_BROADCAST])));
  print_scope(ifa->ifa_scope);
  flags = tb[IFA_FLAGS] ? U32(tb[IFA_FLAGS]) : ifa->ifa_flags;
  flags ^= IFA_F_PERMANENT;
  for (i = 0; i < NB(g_addr_flags); i++)
    if (flags & (1 << i))
      printf("%s ", (!i && (size == 16)) ? "temporary" : g_addr_flags[i]);
  proto = tb[ADDR_PROTO] ? *((uint8_t *) RTA_DATA(tb[ADDR_PROTO])) : 0;
  if ((proto > 0) && (proto < NB(g_addr_protos)))
    printf("proto %s ", g_addr_protos[proto]);
  if (tb[IFA_LABEL])
    printf("%s", (char *) RTA_DATA(tb[IFA_LABEL]));
  if (tb[IFA_CACHEINFO])
    {
    ci = RTA_DATA(tb[IFA_CACHEINFO]);
    print_lft(g_oneline ? "\\       valid_lft" : "\n       valid_lft",
              ci->ifa_valid);
    print_lft(" preferred_lft", ci->ifa_prefered);
    }
  printf("\n");
}

static int addr_kept(struct nlmsghdr *nh, int idx, int scope)
{
  struct ifaddrmsg *ifa = NLMSG_DATA(nh);
  return ((!idx || (idx == (int) ifa->ifa_index)) &&
          ((ifa->ifa_family == AF_INET) || (ifa->ifa_family == AF_INET6)) &&
          (!g_family || (g_family == ifa->ifa_family)) &&
          ((scope < 0) || (scope == ifa->ifa_scope)));
}

static void show_links(int is_addr, int dev, int scope)
{
  struct nlmsghdr *nh, *na;
  int idx, any, kept, len, left, alen = 0;
  char *links = dump(RTM_GETLINK, AF_UNSPEC, &len), *addrs = NULL;
  if (is_addr)
    addrs = dump(RTM_GETADDR, g_family, &alen);
  EACH(nh, links, len)
    {
    idx = ((struct ifinfomsg *) NLMSG_DATA(nh))->ifi_index;
    if (dev && (dev != idx))
      continue;
    any = kept = 0;
    left = alen;
    EACH(na, addrs, left)
      {
      any |= addr_kept(na, idx, -1);
      kept |= addr_kept(na, idx, scope);
      }
    if (is_addr && !kept && (any || g_family))
      continue;
    if (!is_addr || g_brief || !g_oneline)
      print_link(nh, is_addr);
    left = alen;
    EACH(na, addrs, left)
      if (addr_kept(na, idx, scope))
        print_addr(na);
    if (g_brief)
      printf("\n");
    }
}

static void flush_addrs(int dev, int scope)
{
  struct nlmsghdr *nh;
  int len;
  char *addrs = dump(RTM_GETADDR, g_family, &len);
  EACH(nh, addrs, len)
    if (addr_kept(nh, dev, scope))
      {
      nh->nlmsg_type = RTM_DELADDR;
      nh->nlmsg_flags = 0;
      /* a secondary goes with its primary */
      ask(nh, EADDRNOTAVAIL);
      }
}

static void set_link(char **argv)
{
  t_req req;
  struct ifinfomsg *ifi = request(&req, RTM_NEWLINK, 0, sizeof(*ifi));
  char *end;
  uint32_t mtu;
  for (; *argv; argv++)
    {
    if (!strcmp(*argv, "up") || !strcmp(*argv, "down"))
      {
      ifi->ifi_change |= IFF_UP;
      ifi->ifi_flags = strcmp(*argv, "up") ? 0 : IFF_UP;
      }
    else if (!strcmp(*argv, "mtu"))
      {
      mtu = strtoul(next(&argv), &end, 10);
      if (*end || !**argv)
        die("Error: argument \"%s\" is wrong: Invalid \"mtu\" value", *argv);
      put(&req.nh, IFLA_MTU, &mtu, 4);
      }
    else if (!strcmp(*argv, "dev"))
      ifi->ifi_index = device(next(&argv), FIND);
    else if (ifi->ifi_index)
      unknown(*argv);
    else
      ifi->ifi_index = device(*argv, FIND);
    }
  if (!ifi->ifi_index)
    die("Not enough information: \"dev\" argument is required.");
  ask(&req.nh, 0);
}

static void change_addr(int flags, char **argv)
{
  t_req req;
  int type = flags ? RTM_NEWADDR : RTM_DELADDR;
  struct ifaddrmsg *ifa = request(&req, type, flags, sizeof(*ifa));
  t_prefix local, brd;
  char *dev = NULL, *brd_word = NULL;
  uint32_t mask;
  memset(&local, 0, sizeof(local));
  for (; *argv; argv++)
    {
    if (!strcmp(*argv, "dev"))
      dev = next(&argv);
    else if (is(*argv, "broadcast") || !strcmp(*argv, "brd"))
      brd_word = next(&argv);
    else if (local.size || !strpbrk(*argv, ".:"))
      unknown(*argv);
    else
      prefix_read(&local, *argv, g_family, "prefix");
    }
  if (!dev)
    die("Not enough information: \"dev\" argument is required.");
  if (!local.size)
    die("Not enough information: an address is required.");
  ifa->ifa_family = local.family;
  ifa->ifa_prefixlen = local.len;
  put(&req.nh, IFA_LOCAL, local.data, local.size);
  /* removed without its mask: whatever the mask it has */
  if ((type == RTM_NEWADDR) || local.len_given || (local.family == AF_INET6))
    put(&req.nh, IFA_ADDRESS, local.data, local.size);
  if ((type == RTM_NEWADDR) && (local.family == AF_INET) &&
      (local.data[0] == 127))
    ifa->ifa_scope = RT_SCOPE_HOST;
  if (brd_word && (local.family != AF_INET))
    die("Broadcast can be set only for IPv4 addresses");
  if (brd_word && strcmp(brd_word, "+"))
    {
    prefix_read(&brd, brd_word, AF_INET, "address");
    put(&req.nh, IFA_BROADCAST, brd.data, brd.size);
    }
  else if (brd_word && (type == RTM_NEWADDR) && (local.len <= 30))
    {
    mask = htonl(0xFFFFFFFF >> local.len) | *(uint32_t *) local.data;
    put(&req.nh, IFA_BROADCAST, &mask, 4);
    }
  ifa->ifa_index = device(dev, FIND);
  ask(&req.nh, 0);
}

/* What follows "to" of a route, or the whole of what is to be shown. */
static void route_words(char **argv, t_prefix *dst, t_prefix *gw, char **dev)
{
  memset(dst, 0, sizeof(*dst));
  memset(gw, 0, sizeof(*gw));
  dst->len = -1;
  *dev = NULL;
  for (; *argv; argv++)
    {
    if (!strcmp(*argv, "dev"))
      *dev = next(&argv);
    else if (!strcmp(*argv, "via"))
      prefix_read(gw, next(&argv), dst->family ? dst->family : g_family,
                  "address");
    else if (dst->len >= 0)
      unknown(*argv);
    else if (!strcmp(*argv, "default"))
      dst->len = 0;
    else if (!strpbrk(*argv, ".:"))
      unknown(*argv);
    else
      prefix_read(dst, *argv, g_family, "prefix");
    }
}

static void change_route(int flags, char **argv)
{
  t_req req;
  int type = flags ? RTM_NEWROUTE : RTM_DELROUTE;
  struct rtmsg *rtm = request(&req, type, flags, sizeof(*rtm));
  t_prefix dst, gw;
  char *dev;
  uint32_t idx;
  route_words(argv, &dst, &gw, &dev);
  if (dst.len < 0)
    die("Not enough information: \"default\" or a prefix is required.");
  rtm->rtm_family = dst.family ? dst.family : gw.family ? gw.family :
                    g_family ? g_family : AF_INET;
  rtm->rtm_dst_len = dst.len;
  rtm->rtm_table = RT_TABLE_MAIN;
  if (type == RTM_NEWROUTE)
    {
    rtm->rtm_protocol = RTPROT_BOOT;
    rtm->rtm_type = RTN_UNICAST;
    }
  if (rtm->rtm_family == AF_INET6)
    rtm->rtm_scope = RT_SCOPE_UNIVERSE;
  else if (type == RTM_DELROUTE)
    rtm->rtm_scope = RT_SCOPE_NOWHERE;
  else if (!gw.size)
    rtm->rtm_scope = RT_SCOPE_LINK;
  if (dst.size)
    put(&req.nh, RTA_DST, dst.data, dst.size);
  if (gw.size)
    put(&req.nh, RTA_GATEWAY, gw.data, gw.size);
  if (dev)
    {
    idx = device(dev, FIND);
    put(&req.nh, RTA_OIF, &idx, 4);
    }
  ask(&req.nh, 0);
}

static void print_route(struct nlmsghdr *nh, struct rtattr **tb, int dev)
{
  struct rtmsg *rtm = NLMSG_DATA(nh);
  struct rtattr *mx[RTAX_MAX + 1];
  struct rta_cacheinfo *ci;
  int family = rtm->rtm_family, proto = rtm->rtm_protocol;
  if (rtm->rtm_type < NB(g_route_types))
    printf("%s", g_route_types[rtm->rtm_type]);
  if (!tb[RTA_DST])
    printf("default ");
  else if (rtm->rtm_dst_len == ((family == AF_INET6) ? 128 : 32))
    printf("%s ", text(family, RTA_DATA(tb[RTA_DST])));
  else
    printf("%s/%d ", text(family, RTA_DATA(tb[RTA_DST])), rtm->rtm_dst_len);
  if (tb[RTA_GATEWAY])
    printf("via %s ", text(family, RTA_DATA(tb[RTA_GATEWAY])));
  if (tb[RTA_OIF] && !dev)
    printf("dev %s ", name_of(U32(tb[RTA_OIF])));
  if ((proto < NB(g_protos)) && g_protos[proto])
    printf("proto %s ", g_protos[proto]);
  else if (proto != RTPROT_BOOT)
    printf("proto %d ", proto);
  if (rtm->rtm_scope != RT_SCOPE_UNIVERSE)
    print_scope(rtm->rtm_scope);
  if (tb[RTA_PREFSRC])
    printf("src %s ", text(family, RTA_DATA(tb[RTA_PREFSRC])));
  if (tb[RTA_PRIORITY])
    printf("metric %u ", U32(tb[RTA_PRIORITY]));
  printf("%s%s%s", (rtm->rtm_flags & RTNH_F_DEAD) ? "dead " : "",
                   (rtm->rtm_flags & RTNH_F_ONLINK) ? "onlink " : "",
                   (rtm->rtm_flags & RTNH_F_LINKDOWN) ? "linkdown " : "");
  if (tb[RTA_CACHEINFO] && (family == AF_INET6))
    {
    ci = RTA_DATA(tb[RTA_CACHEINFO]);
    if (ci->rta_expires)
      printf("expires %dsec ", ci->rta_expires / (int) sysconf(_SC_CLK_TCK));
    if (ci->rta_error)
      printf("error %d ", ci->rta_error);
    }
  if (tb[RTA_METRICS])
    {
    attributes(mx, RTAX_MAX, RTA_DATA(tb[RTA_METRICS]),
               RTA_PAYLOAD(tb[RTA_METRICS]));
    if (mx[RTAX_MTU])
      printf("mtu %u ", U32(mx[RTAX_MTU]));
    if (mx[RTAX_HOPLIMIT])
      printf("hoplimit %u ", U32(mx[RTAX_HOPLIMIT]));
    }
  if (tb[RTA_PREF])
    printf("pref %s", (U8(tb[RTA_PREF]) == 0) ? "medium" :
                      (U8(tb[RTA_PREF]) == 1) ? "high" : "low");
  printf("\n");
}

static void show_routes(char **argv)
{
  struct nlmsghdr *nh;
  struct rtmsg *rtm;
  struct rtattr *tb[RTA_MAX + 1];
  t_prefix dst, gw;
  char *dev, *routes;
  int len, idx = 0, family = g_family ? g_family : AF_INET;
  route_words(argv, &dst, &gw, &dev);
  if (dev)
    idx = device(dev, FIND);
  routes = dump(RTM_GETROUTE, family, &len);
  EACH(nh, routes, len)
    {
    rtm = NLMSG_DATA(nh);
    attributes(tb, RTA_MAX, RTM_RTA(rtm), RTM_PAYLOAD(nh));
    if ((rtm->rtm_family != family) || (rtm->rtm_table != RT_TABLE_MAIN) ||
        (rtm->rtm_flags & RTM_F_CLONED) ||
        (idx && (!tb[RTA_OIF] || (idx != (int) U32(tb[RTA_OIF])))) ||
        ((dst.len >= 0) && (dst.len != rtm->rtm_dst_len)) ||
        ((dst.len > 0) &&
         memcmp(dst.data, RTA_DATA(tb[RTA_DST]), dst.size)) ||
        (gw.size && (!tb[RTA_GATEWAY] ||
         memcmp(gw.data, RTA_DATA(tb[RTA_GATEWAY]), gw.size))))
      continue;
    print_route(nh, tb, idx);
    }
}

/* [dev] X [scope S] */
static int selection(char **argv, int *scope)
{
  int dev = 0;
  for (; *argv; argv++)
    {
    if (scope && !strcmp(*argv, "scope"))
      {
      next(&argv);
      *scope = !strcmp(*argv, "global") ? RT_SCOPE_UNIVERSE :
               !strcmp(*argv, "link") ? RT_SCOPE_LINK :
               !strcmp(*argv, "host") ? RT_SCOPE_HOST : -1;
      if (*scope < 0)
        unknown(*argv);
      }
    else if (dev)
      unknown(*argv);
    else
      dev = device(strcmp(*argv, "dev") ? *argv : next(&argv), EXIST);
    }
  return dev;
}

int small_ip(char **argv)
{
  static struct { char *name; int flags; } verbs[] =
  {
    {"add", NLM_F_CREATE | NLM_F_EXCL},
    {"replace", NLM_F_CREATE | NLM_F_REPLACE},
    {"delete", 0},
  };
  int i, dev, addr, route, link, show, one = 1, scope = -1;
  char *cmd = "show";
  for (argv++; *argv && (**argv == '-'); argv++)
    {
    if (!strcmp(*argv, "-4"))
      g_family = AF_INET;
    else if (!strcmp(*argv, "-6"))
      g_family = AF_INET6;
    else if ((strlen(*argv) > 2) && is(*argv, "-brief"))
      g_brief = 1;
    else if (is(*argv, "-oneline"))
      g_oneline = 1;
    else
      unknown(*argv);
    }
  if (!*argv)
    die("Usage: ip [-4|-6] [-br] [-o] { link | addr | route } ...\n"
        "  link  { set [dev] X {up|down|mtu N} | show [dev X] }\n"
        "  addr  { add|replace|del A/M [brd +] dev X |\n"
        "          flush|show [dev X] [scope global|link|host] }\n"
        "  route { add|del|replace|show {default|P/M} [via G] [dev X] }\n"
        "The small ip of cloonix: for more, install iproute2 in the image.");
  addr = is(*argv, "address");
  route = is(*argv, "route");
  link = is(*argv, "link");
  if (!addr && !route && !link)
    unknown(*argv);
  if (*++argv)
    cmd = *argv++;
  g_nl = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (g_nl < 0)
    die("Cannot open netlink socket: %s", strerror(errno));
  /* without them the kernel gives its errno and no sentence */
  setsockopt(g_nl, SOL_NETLINK, NETLINK_EXT_ACK, &one, sizeof(one));
  setsockopt(g_nl, SOL_NETLINK, NETLINK_CAP_ACK, &one, sizeof(one));
  for (i = 0; !link && (i < NB(verbs)); i++)
    if (is(cmd, verbs[i].name))
      {
      if (addr)
        change_addr(verbs[i].flags, argv);
      else
        change_route(verbs[i].flags, argv);
      return 0;
      }
  show = is(cmd, "show") || is(cmd, "list");
  if (link && is(cmd, "set"))
    set_link(argv);
  else if (route && show)
    show_routes(argv);
  else if (show || (addr && is(cmd, "flush")))
    {
    dev = selection(argv, addr ? &scope : NULL);
    if (show)
      show_links(addr, dev, scope);
    else if (dev)
      flush_addrs(dev, scope);
    else
      die("Flush requires arguments.");
    }
  else
    unknown(cmd);
  return 0;
}

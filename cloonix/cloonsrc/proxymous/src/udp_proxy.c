/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <sys/types.h> 
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <string.h>
#include <stdlib.h>
#include <netdb.h>
#include <signal.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/stat.h>
#include <errno.h>
#include <sys/select.h>
#include <fcntl.h>
#include <linux/sock_diag.h>
#include <ifaddrs.h>
#include "io_clownix.h"
#include "proxy_box.h"
#include "util_sock.h"

/* /proc/net/snmp: every socket of the host, read once per process. */
typedef struct t_snmp_cnt
{
  unsigned long long reasm_fails, reasm_timeout, out_discards, frag_fails;
  unsigned long long frag_creates, csum_errors, sndbuf_errors;
} t_snmp_cnt;

/* The device of the route to the peer. */
typedef struct t_dev_cnt
{
  unsigned long long rx_dropped, rx_missed, tx_dropped;
} t_dev_cnt;

typedef struct t_udp_proxy
{
  int used;
  char name[MAX_NAME_LEN];
  char unix_dgram_rx[MAX_PATH_LEN];
  char unix_dgram_tx[MAX_PATH_LEN];
  struct sockaddr_in loc_addr;
  uint32_t distant_ip;
  uint16_t distant_udp_port;
  char distant_ip_string[MAX_NAME_LEN];
  int udp_sock;
  int unix_sock;
  int unix_llid;
  int mtu_sock;
  int path_mtu;
  long long timer_abs;
  int timer_ref;
  uint64_t drops_checked;
  /* the kernel drops at its last line */
  uint32_t kernel_drops;
  t_say drops_say;
  int drops_unreadable;
  char dev[MAX_NAME_LEN];
  int mtu;
  int dev_set;
  uint64_t dev_checked;
  t_dev_cnt devc;
} t_udp_proxy;

static t_udp_proxy g_proxy[MAX_C2C];

/* Losses no socket of this process sees, from the counters of the host:
   /proc/net/snmp and the device of the route to the peer. */

static int split(char *line, char **tok, int max)
{
  char *save, *t;
  int nb = 0;
  for (t = strtok_r(line, " \n", &save); t && (nb < max);
       t = strtok_r(NULL, " \n", &save))
    tok[nb++] = t;
  return nb;
}

static unsigned long long field(char **names, char **values, int nb,
                                char *want)
{
  int i;
  for (i = 1; i < nb; i++)
    if (!strcmp(names[i], want))
      return strtoull(values[i], NULL, 10);
  return 0;
}

/* The Ip and Udp counters of /proc/net/snmp, in one read. */
static int snmp_read(t_snmp_cnt *c)
{
  static t_say last;
  char names[1024], values[1024], *n[64], *v[64];
  int nn, nv;
  FILE *fp = fopen("/proc/net/snmp", "r");
  if (fp == NULL)
    {
    if (say_due(&last))
      KERR("WARNING /proc/net/snmp cannot be read, the losses of the "
           "host are not said: %s", strerror(errno));
    return -1;
    }
  memset(c, 0, sizeof(t_snmp_cnt));
  while (fgets(names, sizeof(names), fp) && fgets(values, sizeof(values), fp))
    {
    nn = split(names, n, 64);
    nv = split(values, v, 64);
    if (nv < nn)
      nn = nv;
    if ((nn < 2) || strcmp(n[0], v[0]))
      continue;
    if (!strcmp(n[0], "Ip:"))
      {
      c->reasm_fails   = field(n, v, nn, "ReasmFails");
      c->reasm_timeout = field(n, v, nn, "ReasmTimeout");
      c->out_discards  = field(n, v, nn, "OutDiscards");
      c->frag_fails    = field(n, v, nn, "FragFails");
      c->frag_creates  = field(n, v, nn, "FragCreates");
      }
    else if (!strcmp(n[0], "Udp:"))
      {
      c->csum_errors   = field(n, v, nn, "InCsumErrors");
      c->sndbuf_errors = field(n, v, nn, "SndbufErrors");
      }
    }
  fclose(fp);
  return 0;
}

static unsigned long long dev_stat(char *dev, char *stat)
{
  char path[2*MAX_NAME_LEN];
  unsigned long long val = 0;
  FILE *fp;
  if (!dev[0])
    return 0;
  snprintf(path, sizeof(path), "/sys/class/net/%s/%s", dev, stat);
  fp = fopen(path, "r");
  if (fp == NULL)
    {
    static t_say last;
    if (say_due(&last))
      KERR("WARNING %s cannot be read: %s", path, strerror(errno));
    return 0;
    }
  if (fscanf(fp, "%llu", &val) != 1)
    val = 0;
  fclose(fp);
  return val;
}

/* A peer on this host, 127/8 or an address of its own: its frames go on lo,
   which /proc/net/route, the main table only, does not say. */
static int peer_is_local(uint32_t ip)
{
  struct ifaddrs *ifa, *cur;
  int local = ((ip >> 24) == 127);
  if ((!local) && (getifaddrs(&ifa) == 0))
    {
    for (cur = ifa; cur && (!local); cur = cur->ifa_next)
      if (cur->ifa_addr && (cur->ifa_addr->sa_family == AF_INET) &&
          (((struct sockaddr_in *) cur->ifa_addr)->sin_addr.s_addr ==
           htonl(ip)))
        local = 1;
    freeifaddrs(ifa);
    }
  return local;
}

/* The device of the most specific route to ip, from /proc/net/route. */
static void dev_of_peer(uint32_t ip, char *dev)
{
  char line[256], ifn[MAX_NAME_LEN];
  unsigned int dst, gw, flags, refcnt, use, metric, mask;
  int best = -1, bits;
  FILE *fp;
  memset(dev, 0, MAX_NAME_LEN);
  if (peer_is_local(ip))
    {
    strcpy(dev, "lo");
    return;
    }
  fp = fopen("/proc/net/route", "r");
  if (fp == NULL)
    {
    static t_say last;
    if (say_due(&last))
      KERR("WARNING /proc/net/route cannot be read, the device toward the "
           "peer is not known: %s", strerror(errno));
    return;
    }
  while (fgets(line, sizeof(line), fp))
    {
    if (sscanf(line, "%63s %x %x %x %u %u %u %x", ifn, &dst, &gw, &flags,
               &refcnt, &use, &metric, &mask) != 8)
      continue;
    if ((htonl(ip) & mask) != dst)
      continue;
    bits = __builtin_popcount(mask);
    if (bits > best)
      {
      best = bits;
      strncpy(dev, ifn, MAX_NAME_LEN-1);
      }
    }
  fclose(fp);
}

/* Every 10 s at most per process: the udp and ip losses of the host,
   all its sockets, said once whatever the number of c2c. */
static void snmp_losses(void)
{
  static t_snmp_cnt was;
  static int set;
  static uint64_t checked;
  t_snmp_cnt now;
  uint64_t ms = cloonix_get_msec();
  if (ms - checked < 10000)
    return;
  checked = ms;
  if (snmp_read(&now))
    return;
  if (set && ((now.reasm_fails > was.reasm_fails) ||
              (now.csum_errors > was.csum_errors)))
    KERR("WARNING udp in of the host, all its sockets: ip reassembly "
         "failed %llu (timeouts %llu), udp checksum errors %llu",
         now.reasm_fails - was.reasm_fails,
         now.reasm_timeout - was.reasm_timeout,
         now.csum_errors - was.csum_errors);
  if (set && (now.frag_fails > was.frag_fails))
    KERR("WARNING ip out of the host, all its sockets: fragmentation "
         "failed %llu, fragments made %llu (udp send buffer %llu, ip out "
         "discards %llu)", now.frag_fails - was.frag_fails,
         now.frag_creates - was.frag_creates,
         now.sndbuf_errors - was.sndbuf_errors,
         now.out_discards - was.out_discards);
  was = now;
  set = 1;
}

/* Every 10 s at most per c2c: the losses of the device toward its peer. */
static void dev_losses(t_udp_proxy *cur)
{
  t_dev_cnt now, *was = &(cur->devc);
  uint64_t ms = cloonix_get_msec();
  if (ms - cur->dev_checked < 10000)
    return;
  cur->dev_checked = ms;
  if (!cur->dev[0])
    {
    dev_of_peer(cur->distant_ip, cur->dev);
    cur->mtu = (int) dev_stat(cur->dev, "mtu");
    }
  if (!cur->dev[0])
    return;
  now.rx_dropped = dev_stat(cur->dev, "statistics/rx_dropped");
  now.rx_missed  = dev_stat(cur->dev, "statistics/rx_missed_errors");
  now.tx_dropped = dev_stat(cur->dev, "statistics/tx_dropped");
  if (cur->dev_set && (now.rx_missed > was->rx_missed))
    KERR("WARNING %s: %s, the device toward the peer, missed %llu frames "
         "(dropped %llu)", cur->name, cur->dev,
         now.rx_missed - was->rx_missed, now.rx_dropped - was->rx_dropped);
  if (cur->dev_set && (now.tx_dropped > was->tx_dropped))
    KERR("WARNING %s: %s, the device toward the peer, dropped %llu frames "
         "on send", cur->name, cur->dev, now.tx_dropped - was->tx_dropped);
  *was = now;
  cur->dev_set = 1;
}

static int udp_proxy_init(t_udp_proxy *cur, char *proxyshare,
                          uint16_t *udp_port, uint16_t c2c_udp_port_low);
static int from_box_rx_one(int llid, int fd);

static void proxy_free(t_udp_proxy *cur);

static t_udp_proxy *proxy_find(char *name)
{
  int i;
  t_udp_proxy *result = NULL;
  if ((name) && (name[0]))
    {
    for (i=0; i<MAX_C2C; i++)
      {
      if ((g_proxy[i].used) && (!strcmp(g_proxy[i].name, name)))
        {
        result = &(g_proxy[i]);
        break;
        }
      }
    }
  return result;
}

static t_udp_proxy *proxy_find_with_llid(int llid)
{
  int i;
  t_udp_proxy *result = NULL;
  for (i=0; i<MAX_C2C; i++)
    {
    if ((g_proxy[i].used) &&
        (g_proxy[i].unix_llid == llid))
      {
      result = &(g_proxy[i]);
      break;
      }
    }
  return result;
}

static t_udp_proxy *proxy_alloc(char *name)
{
  int i;
  t_udp_proxy *cur = NULL;
  char busy[MAX_C2C * MAX_NAME_LEN];
  int len = 0;
  for (i=0; i<MAX_C2C; i++)
    {
    if (!g_proxy[i].used)
      {
      cur = &(g_proxy[i]);
      break;
      }
    }
  if (!cur)
    {
    memset(busy, 0, MAX_C2C * MAX_NAME_LEN);
    for (i=0; i<MAX_C2C; i++)
      len += snprintf(busy+len, (MAX_C2C * MAX_NAME_LEN) - len,
                      "%s ", g_proxy[i].name);
    KERR("ERROR %s wants a udp proxy and all %d are taken by: %s",
         name, MAX_C2C, busy);
    }
  else
    {
    memset(cur, 0, sizeof(t_udp_proxy));
    cur->used = 1;
    cur->udp_sock = -1;
    cur->unix_sock = -1;
    cur->mtu_sock = -1;
    strncpy(cur->name, name, MAX_NAME_LEN-1);
    }
  return cur;
}

static int udp_init_pick_a_free_udp_port(t_udp_proxy *cur, uint16_t *udp_port,
                                         uint16_t c2c_udp_port_low)
{
  int i, fd, result = -1, max_try=100;
  uint16_t port;
  uint32_t len = sizeof(struct sockaddr_in);
  *udp_port = -1;
  if ((fd = socket(AF_INET, SOCK_DGRAM, 0))< 0)
    KOUT("ERROR udp socket: %s", strerror(errno));
  memset(&(cur->loc_addr),  0, len);
  cur->loc_addr.sin_family = AF_INET;
  cur->loc_addr.sin_addr.s_addr = INADDR_ANY;
  for(i=0; i<max_try; i++)
    {
    port = c2c_udp_port_low + i;
    cur->loc_addr.sin_port = htons(port);
    if (bind(fd, (const struct sockaddr *)&(cur->loc_addr), len) == 0)
      {
      result = 0;
      *udp_port = port;
      cur->udp_sock = fd;
      break;
      }
    }
  if (result)
    {
    /* The socket goes back when no port could be bound: this leaked one
       descriptor per failed attempt. */
    close(fd);
    KERR("ERROR %s found no free udp port from %hu", cur->name,
         c2c_udp_port_low);
    }
  return result;
}

static void from_box_err_cb(int llid, int err, int from)
{   
  t_udp_proxy *cur = proxy_find_with_llid(llid);
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (!cur)
    KTRC("box side error on llid %d, no proxy of that llid", llid);
  else
    {
    KERR("ERROR %s: the box side of its udp proxy failed (%d %d)",
         cur->name, err, from);
    proxy_free(cur);
    }
}

/* The path mtu to the peer, from a socket connected to it for that only:
   the route learns a smaller one from the icmp of a router. */
static int path_mtu(t_udp_proxy *cur)
{
  struct sockaddr_in addr;
  socklen_t len = sizeof(int);
  int mtu = 0;
  if (!cur->distant_ip)
    return 0;
  if (cur->mtu_sock < 0)
    {
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(cur->distant_ip);
    addr.sin_port = htons(cur->distant_udp_port);
    cur->mtu_sock = socket(AF_INET, SOCK_DGRAM|SOCK_CLOEXEC, 0);
    if ((cur->mtu_sock >= 0) &&
        connect(cur->mtu_sock, (struct sockaddr *) &addr, sizeof(addr)))
      {
      close(cur->mtu_sock);
      cur->mtu_sock = -1;
      }
    }
  if ((cur->mtu_sock < 0) ||
      getsockopt(cur->mtu_sock, IPPROTO_IP, IP_MTU, &mtu, &len))
    {
    if (!cur->dev[0])
      dev_of_peer(cur->distant_ip, cur->dev);
    mtu = (int) dev_stat(cur->dev, "mtu");
    }
  return (mtu > 0) ? mtu : 1500;
}

/* text, with the udp socket when sock */
static int to_c2c(t_udp_proxy *cur, char *text, int sock)
{
  struct sockaddr_un name;
  struct msghdr msg;
  struct iovec iov;
  char cbuf[CMSG_SPACE(sizeof(int))];
  struct cmsghdr *cm;
  memset(&name, 0, sizeof(name));
  name.sun_family = AF_UNIX;
  strncpy(name.sun_path, cur->unix_dgram_rx, sizeof(name.sun_path)-1);
  memset(&msg, 0, sizeof(msg));
  iov.iov_base = text;
  iov.iov_len = strlen(text) + 1;
  msg.msg_name = &name;
  msg.msg_namelen = sizeof(name);
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  if (sock)
    {
    memset(cbuf, 0, sizeof(cbuf));
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof(cbuf);
    cm = CMSG_FIRSTHDR(&msg);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cm), &(cur->udp_sock), sizeof(int));
    }
  if (sendmsg(cur->unix_sock, &msg, 0) < 0)
    {
    KERR("WARNING %s: %s not given to the c2c: %s", cur->name, text,
         strerror(errno));
    return -1;
    }
  return 0;
}

static void peer_to_c2c(t_udp_proxy *cur)
{
  char text[MAX_NAME_LEN];
  cur->path_mtu = path_mtu(cur);
  snprintf(text, sizeof(text), "cloonix_c2c_peer %x %hu %d", cur->distant_ip,
           cur->distant_udp_port, cur->path_mtu);
  to_c2c(cur, text, 0);
}

/* The c2c asks for its udp socket, or for the path mtu after a send
   refused for its size. */
static int from_box_rx_one(int llid, int fd)
{
  char buf[MAX_NAME_LEN], text[MAX_NAME_LEN];
  int len;
  t_udp_proxy *cur = proxy_find_with_llid(llid);
  if (!cur)
    {
    KERR("ERROR data on llid %d with no udp proxy behind it", llid);
    if (msg_exist_channel(llid))
      msg_delete_channel(llid);
    return -1;
    }
  memset(buf, 0, sizeof(buf));
  len = read(fd, buf, sizeof(buf) - 1);
  if (len < 0)
    {
    if ((errno == EAGAIN) || (errno == EINTR))
      return 0;
    KERR("ERROR %s: read on the box side failed: %s",
         cur->name, strerror(errno));
    proxy_free(cur);
    return -1;
    }
  if (!strcmp(buf, "cloonix_c2c_udp_fd"))
    {
    if (!to_c2c(cur, "cloonix_c2c_udp_fd", 1) && cur->distant_ip)
      peer_to_c2c(cur);
    }
  else if (!strcmp(buf, "cloonix_c2c_mtu_req"))
    {
    if (cur->mtu_sock >= 0)
      close(cur->mtu_sock);
    cur->mtu_sock = -1;
    cur->path_mtu = path_mtu(cur);
    snprintf(text, sizeof(text), "cloonix_c2c_mtu %d", cur->path_mtu);
    to_c2c(cur, text, 0);
    }
  else
    KERR("WARNING %s: from the c2c, not understood: %.40s", cur->name, buf);
  return 1;
}

/* A few requests per wakeup from the c2c, never frames. */
static int from_box_rx_cb(int llid, int fd)
{
  int i, result = 0, r;
  for (i=0; i<8; i++)
    {
    r = from_box_rx_one(llid, fd);
    if (r <= 0)
      return (r < 0) ? r : result;
    result = r;
    }
  return result;
}

/* The kernel drops at the udp socket from the peer when its receive buffer
   is full, unseen by read: its counter read every 10 s, said by say_due. */
static void udp_kernel_drops(t_udp_proxy *cur)
{
  uint32_t mem[SK_MEMINFO_VARS], drops;
  socklen_t len = sizeof(mem);
  uint64_t now = cloonix_get_msec();
  if (now - cur->drops_checked < 10000)
    return;
  cur->drops_checked = now;
  if (getsockopt(cur->udp_sock, SOL_SOCKET, SO_MEMINFO, mem, &len) ||
      (len < (SK_MEMINFO_DROPS + 1) * sizeof(uint32_t)))
    {
    if (!cur->drops_unreadable)
      KERR("WARNING %s: the kernel drops of the udp socket cannot be read: %s",
           cur->name, strerror(errno));
    cur->drops_unreadable = 1;
    return;
    }
  drops = mem[SK_MEMINFO_DROPS];
  if ((drops != cur->kernel_drops) && say_due(&(cur->drops_say)))
    {
    KERR("WARNING %s: the kernel dropped %u datagram(s) from the peer, its "
         "udp receive buffer full, %u so far", cur->name,
         drops - cur->kernel_drops, drops);
    cur->kernel_drops = drops;
    }
}

static void proxy_free(t_udp_proxy *cur)
{
  if (!cur->used)
    return;
  if (msg_exist_channel(cur->unix_llid))
    msg_delete_channel(cur->unix_llid);
  if (cur->unix_sock != -1)
    close(cur->unix_sock);
  if (cur->udp_sock != -1)
    close(cur->udp_sock);
  if (cur->mtu_sock != -1)
    close(cur->mtu_sock);
  if (cur->timer_abs)
    free(clownix_timeout_del(cur->timer_abs, cur->timer_ref,
                             __FILE__, __LINE__));
  if (cur->unix_dgram_rx[0])
    unlink(cur->unix_dgram_rx);
  if (cur->unix_dgram_tx[0])
    unlink(cur->unix_dgram_tx);
  memset(cur, 0, sizeof(t_udp_proxy));
  cur->udp_sock = -1;
  cur->unix_sock = -1;
  cur->mtu_sock = -1;
}

/* End the proxy of this c2c, and only that one. */
void udp_proxy_end_of(char *name)
{
  t_udp_proxy *cur = proxy_find(name);
  if (!cur)
    KTRC("end asked for the udp proxy of %s, which has none", name);
  else
    proxy_free(cur);
}

void udp_proxy_end(void)
{
  int i;
  for (i=0; i<MAX_C2C; i++)
    {
    if (g_proxy[i].used)
      proxy_free(&(g_proxy[i]));
    }
}

/* Every 10 s while the proxy lives: the drops of its socket, the losses
   of the host, the path mtu. */
static void timer_proxy(void *data)
{
  char *name = (char *) data;
  t_udp_proxy *cur = proxy_find(name);
  int mtu;
  char text[MAX_NAME_LEN];
  if (cur)
    cur->timer_abs = 0;
  if ((!cur) || (cur->udp_sock < 0))
    {
    free(name);
    return;
    }
  udp_kernel_drops(cur);
  snmp_losses();
  dev_losses(cur);
  mtu = path_mtu(cur);
  if (mtu && (mtu != cur->path_mtu))
    {
    cur->path_mtu = mtu;
    snprintf(text, sizeof(text), "cloonix_c2c_mtu %d", mtu);
    to_c2c(cur, text, 0);
    }
  clownix_timeout_add(1000, timer_proxy, (void *) name, &(cur->timer_abs),
                      &(cur->timer_ref));
}

void udp_proxy_dist_udp_ip_port(char *name, uint32_t ip, uint16_t udp_port)
{
  t_udp_proxy *cur = proxy_find(name);
  char *tname;
  if (!cur)
    KERR("ERROR %s: peer address given for a c2c with no udp proxy", name);
  else
    {
    cur->distant_ip = ip;
    cur->distant_udp_port = udp_port;
    int_to_ip_string(cur->distant_ip, cur->distant_ip_string);
    if (cur->mtu_sock >= 0)
      close(cur->mtu_sock);
    cur->mtu_sock = -1;
    memset(cur->dev, 0, sizeof(cur->dev));
    peer_to_c2c(cur);
    if (!cur->timer_abs)
      {
      tname = (char *) malloc(MAX_NAME_LEN);
      memset(tname, 0, MAX_NAME_LEN);
      strncpy(tname, cur->name, MAX_NAME_LEN-1);
      clownix_timeout_add(1000, timer_proxy, (void *) tname,
                          &(cur->timer_abs), &(cur->timer_ref));
      }
    }
}

int udp_proxy_init_for(char *name, char *proxyshare, uint16_t *udp_port,
                       uint16_t c2c_udp_port_low)
{
  int result = -1;
  t_udp_proxy *cur;
  if ((!name) || (!name[0]))
    {
    KERR("ERROR a udp proxy was asked for with no c2c name");
    return -1;
    }
  cur = proxy_find(name);
  if (cur)
    {
    KERR("WARNING %s already had a udp proxy, replacing it", name);
    proxy_free(cur);
    }
  cur = proxy_alloc(name);
  if (cur)
    {
    result = udp_proxy_init(cur, proxyshare, udp_port, c2c_udp_port_low);
    if (result)
      proxy_free(cur);
    }
  return result;
}

static int udp_proxy_init(t_udp_proxy *cur, char *proxyshare,
                          uint16_t *udp_port, uint16_t c2c_udp_port_low)
{
  int df = IP_PMTUDISC_DO, result = -1;
  if (!udp_init_pick_a_free_udp_port(cur, udp_port, c2c_udp_port_low))
    {
    snprintf(cur->unix_dgram_tx, MAX_PATH_LEN-1,
             "%s/dgram_c2c_%hu_tx.sock", proxyshare, *udp_port);
    snprintf(cur->unix_dgram_rx, MAX_PATH_LEN-1,
             "%s/dgram_c2c_%hu_rx.sock", proxyshare, *udp_port);
    if (strlen(cur->unix_dgram_rx) >= 108)
      KOUT("ERROR socket path of %lu chars, too long",
           strlen(cur->unix_dgram_rx));
    if (strlen(cur->unix_dgram_tx) >= 108)
      KOUT("ERROR socket path of %lu chars, too long",
           strlen(cur->unix_dgram_tx));
    cur->unix_sock = util_socket_unix_dgram(cur->unix_dgram_tx);
    if (cur->unix_sock == -1)
      KERR("ERROR %s could not make %s", cur->name, cur->unix_dgram_tx);
    else
      {
      /* df: a frame that does not fit goes in chunks. The c2c sets its
         buffers and waits for room when it sends: it stays blocking */
      if (setsockopt(cur->udp_sock, IPPROTO_IP, IP_MTU_DISCOVER, &df,
                     sizeof(df)))
        KERR("WARNING udp socket without df: %s", strerror(errno));
      nonblock_fd(cur->unix_sock);
      cur->unix_llid = msg_watch_fd(cur->unix_sock, from_box_rx_cb,
                                    from_box_err_cb, "udp_unix");
      if (cur->unix_llid == 0)
        KERR("ERROR %s could not watch its socket %d", cur->name,
             cur->unix_sock);
      else
        result = 0;
      }
    }
  return result; 
}

void udp_proxy_init_all(void)
{
  int i;
  memset(g_proxy, 0, sizeof(g_proxy));
  for (i=0; i<MAX_C2C; i++)
    {
    g_proxy[i].udp_sock = -1;
    g_proxy[i].unix_sock = -1;
    }
}

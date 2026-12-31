/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <linux/ethtool.h>
#include <linux/sockios.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "intf_flags.h"
#include "netns_file.h"
#include "nl_ask.h"
#include "pthexec.h"
#include "box_utils.h"
#include "cnt_eths.h"

/* the kernel at work on other namespaces, a hundred of them ending */
#define ETH_WAIT_S 60
/* the group of the interfaces of a container: this and its vm_id */
#define ETH_GROUP 0x100000

char *get_net_name(void);

static char *net_ns(void)
{
  static char net[MAX_NAME_LEN];
  snprintf(net, sizeof(net), "%s_%s", BASE_NAMESPACE, get_net_name());
  return net;
}

/* The lan end of an eth finishes the checksums and cuts at the mtu: what the
   container receives is as on a cable, and a copy made in user space (an
   af-packet ips) hands on a frame the far end takes. The end inside keeps its
   offloads: a large tcp segment goes whole up to where it leaves the net or
   is delivered. */
static void eth_delivery(int sk, char *port)
{
  struct ethtool_value ev = { .cmd = ETHTOOL_STXCSUM };
  struct ifreq ifr;
  memset(&ifr, 0, sizeof(ifr));
  strncpy(ifr.ifr_name, port, IFNAMSIZ-1);
  ifr.ifr_data = (char *) &ev;
  if (ioctl(sk, SIOCETHTOOL, &ifr) < 0)
    KERR("ERROR %s: checksum offload left on: %s", port, strerror(errno));
}

int cnt_eths_make(char *name, char *nspace, int vm_id, int nb_eth,
                  t_eth_mac *eth_mac)
{
  char path[MAX_PATH_LEN], eth[IFNAMSIZ], *port;
  int i, err, fd, s, sk;
  t_nl_ask q;
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, nspace);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  if ((fd < 0) || netns_enter(net_ns()))
    {
    KERR("ERROR %s: no eth, %s: %s", name, path, strerror(errno));
    return -1;
    }
  s = nl_sock();
  nl_wait(s, ETH_WAIT_S);
  sk = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  for (i = 0; i < nb_eth; i++)
    {
    port = pthexec_lan_port(vm_id, i);
    snprintf(eth, sizeof(eth), "eth%d", i);
    nl_veth(&q, port, NULL, 0, eth, eth_mac[i].mac, fd);
    nl_u32(&q, IFLA_GROUP, ETH_GROUP + vm_id);
    err = nl_go(s, &q, NULL, NULL);
    if (err)
      {
      KERR("ERROR %s %s, %s in the net, refused by the kernel: %s%s", name,
           eth, port, strerror(err), nl_said());
      return -1;
      }
    eth_delivery(sk, port);
    }
  if (setns(fd, CLONE_NEWNET))
    {
    KERR("ERROR %s: %s not entered: %s", name, path, strerror(errno));
    return -1;
    }
  sk = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  for (i = -1; i < nb_eth; i++)
    {
    snprintf(eth, sizeof(eth), (i < 0) ? "lo" : "eth%d", i);
    if (set_intf_flags_iff_up_down(eth, 1))
      {
      KERR("ERROR %s: its %s not up: %s", name, eth, strerror(errno));
      return -1;
      }
    if (i >= 0)
      intf_sctp_whole(sk, eth);
    }
  return 0;
}

/* All those of vm_id in one time of the kernel, 10 ms each otherwise. Left by
   an earlier run or gone with the namespace of the container or of the net:
   absent is as good as deleted. */
void cnt_eths_del(int vm_id)
{
  char path[MAX_PATH_LEN];
  int s, err, own;
  t_nl_ask q;
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, net_ns());
  if (access(path, F_OK))
    return;
  own = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
  if ((own < 0) || netns_enter(net_ns()))
    KERR("ERROR the eths of the net not reached: %s", strerror(errno));
  else
    {
    s = nl_sock();
    nl_wait(s, ETH_WAIT_S);
    nl_link(&q, RTM_DELLINK, 0, 0);
    nl_u32(&q, IFLA_GROUP, ETH_GROUP + vm_id);
    err = nl_go(s, &q, NULL, NULL);
    if (err && (err != ENODEV))
      KERR("ERROR the eths of the container %d not deleted: %s%s", vm_id,
           strerror(err), nl_said());
    close(s);
    if (setns(own, CLONE_NEWNET))
      KOUT("ERROR setns back: %s", strerror(errno));
    }
  if (own >= 0)
    close(own);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-snf, one for each interface captured: the frames of its port of
   the lan, both ways, to those who watch it. Started as root for its packet
   socket in the namespace of the net, then a process of the user. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <sched.h>
#include <unistd.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "pcap_fan.h"
#include "flow_item.h"
#include "flow_stat.h"
#include "eventfull.h"
#include "port_ring.h"

static void ns_enter(char *netns)
{
  int fd = open(netns, O_RDONLY | O_CLOEXEC);
  if ((fd < 0) || setns(fd, CLONE_NEWNET))
    KOUT("ERROR %s: namespace %s: %s", port_ring_label(), netns,
         strerror(errno));
  close(fd);
}

/* the memory of what waits for a receiver, kept for what comes: given back at
   once, its pages are cleared again for each block */
#define KEPT_BYTES (1024 * 1024)

/* net, its work dir, the port, <name>_<num> */
int main(int argc, char *argv[])
{
  t_flow_item it;
  char sock[MAX_PATH_LEN], stat[MAX_PATH_LEN];
  flow_item_args(&it, argc, argv, 4, SNF_DIR);
  mallopt(M_MMAP_THRESHOLD, KEPT_BYTES);
  mallopt(M_TRIM_THRESHOLD, KEPT_BYTES);
  snprintf(sock, sizeof(sock), "%s/%s/%s_pcap_sock", it.root, SNF_DIR,
           argv[4]);
  snprintf(stat, sizeof(stat), "%s/%s/%s.stats", it.root, SNF_DIR, argv[4]);
  port_ring_label_set(it.name, argv[4]);
  msg_mngt_init("snf", IO_MAX_BUF_LEN);
  ns_enter(it.netns);
  port_ring_open();
  eventfull_open(it.name);
  cloonix_drop_root();
  if (msg_mngt_daemon())
    KOUT("ERROR %s: daemon: %s", port_ring_label(), strerror(errno));
  cloonix_set_pid(getpid());
  ctrl_link_who(port_ring_label());
  ctrl_link_add_path(sock);
  flow_thread("snf", -1);
  flow_stat_start(stat, NULL);
  /* before the control link: the main server finds the capture served */
  port_ring_serve(sock);
  eventfull_start();
  ctrl_link_init(it.net, "snf", it.name, type_hop_snf, it.ctrl);
  msg_mngt_loop();
  return 0;
}

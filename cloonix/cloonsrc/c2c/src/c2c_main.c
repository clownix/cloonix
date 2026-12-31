/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "rxtx.h"
#include "ways.h"
#include "flow_item.h"
#include "flow_stat.h"
#include "c2c_wire.h"
#include "udp.h"
#include "packet_arp_mangle.h"

static t_flow_item g_c2c;

void reply_probe_udp(uint8_t probe_idx)
{
  char resp[MAX_PATH_LEN];
  snprintf(resp, MAX_PATH_LEN-1,"c2c_receive_probe_udp %s %hhu",
           g_c2c.name, probe_idx);
  rpct_send_sigdiag_msg(ctrl_link_llid(), type_hop_c2c, resp);
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  static uint8_t last_idx;
  char resp[MAX_PATH_LEN], name[MAX_NAME_LEN], ip[MAX_NAME_LEN];
  uint8_t mac[6], idx;
  uint16_t port;
  if (llid != ctrl_link_llid())
    KERR("ERROR c2c %s: a sigdiag on llid %d, its control link is %d",
         g_c2c.name, llid, ctrl_link_llid());
  if (tid != type_hop_c2c)
    KERR("ERROR c2c %s: a sigdiag of type %d, %d expected", g_c2c.name,
         tid, type_hop_c2c);
  if (!strncmp(line, "c2c_suidroot", strlen("c2c_suidroot")))
    {
    snprintf(resp, sizeof(resp), "c2c_suidroot_ok %s", g_c2c.name);
    rpct_send_sigdiag_msg(llid, tid, resp);
    }
  else if (sscanf(line, "c2c_get_free_udp_port %63s proxybox %hu", name,
                  &port) == 2)
    {
    if (udp_init(g_c2c.net, port))
      {
      snprintf(resp, sizeof(resp), "c2c_get_free_udp_port_ko %s", g_c2c.name);
      KERR("ERROR c2c %s: udp port %hu not opened, refused", g_c2c.name,
           port);
      }
    else
      snprintf(resp, sizeof(resp), "c2c_get_free_udp_port_ok %s udp_port=%hu",
               g_c2c.name, port);
    rpct_send_sigdiag_msg(llid, tid, resp);
    }
  else if (sscanf(line, "c2c_send_probe_udp %63s ip %63s port %hu "
                  "probe_idx %hhu", name, ip, &port, &idx) == 4)
    {
    /* 1 to 255, the index a probe carries */
    if (idx == 0)
      idx = last_idx = (last_idx % 255) + 1;
    udp_set_peer_hint(ip, port);
    snprintf(resp, sizeof(resp), "cloonix_udp_probe %hhu", idx);
    udp_tx_sig_send(strlen(resp) + 1, (uint8_t *) resp);
    }
  else if (sscanf(line, "c2c_enter_traffic_udp %63s probe_idx %hhu", name,
                  &idx) == 2)
    {
    udp_enter_traffic_mngt();
    snprintf(resp, sizeof(resp), "c2c_enter_traffic_udp_ack %s", g_c2c.name);
    rpct_send_sigdiag_msg(llid, tid, resp);
    }
  else if (sscanf(line, "c2c_mac_mangle %63s %hhX:%hhX:%hhX:%hhX:%hhX:%hhX",
                  name, &(mac[0]), &(mac[1]), &(mac[2]), &(mac[3]),
                  &(mac[4]), &(mac[5])) == 7)
    {
    KTRC("%s", line);
    rxtx_mac_mangle(mac);
    }
  else
    KERR("ERROR c2c %s: a sigdiag it does not know: %s", g_c2c.name, line);
}

char *get_c2c_name(void)
{
  return g_c2c.name;
}

int main(int argc, char *argv[])
{
  flow_item_args(&g_c2c, argc, argv, 5, C2C_DIR);
  if (strcmp(argv[5], "master") && strcmp(argv[5], "slave"))
    KOUT("ERROR c2c %s: %s is neither master nor slave", argv[3], argv[5]);
  rxtx_tap_open(g_c2c.netns, argv[4]);
  msg_mngt_init("c2c", TRAF_TAP_BUF_LEN);
  ctrl_link_init(g_c2c.net, "c2c", g_c2c.name, type_hop_c2c, g_c2c.ctrl);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon %s", strerror(errno));
  /* CAP_NET_ADMIN stays until the udp socket is sized */
  udp_drop_root();
  flow_stat_start(g_c2c.stat, udp_stat);
  rxtx_start();
  cloonix_set_pid(getpid());
  msg_mngt_loop();
  return 0;
}

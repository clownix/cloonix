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
#include <linux/tcp.h>
#include <time.h>

#include "io_clownix.h"
#include "stall_detect.h"
#include "proxy_box.h"
#include "c2c_peer.h"
#include "nat_main.h"

static int g_heartbeat_count;
#define BEAT_PERIOD_MS 1000
#define BEAT_LIMIT_MS  20000
#define BEAT_REQ "transbox_proxy_heartbeat_req"
static t_stall g_stall;
static int g_stall_init_done;
void write_start_status_file(int is_ready);

static void sig_process_tx_to_switch(char *msg)
{
  int llid_sig = get_llid_sig();
  if ((llid_sig) && (msg_exist_channel(llid_sig)))
    proxy_sig_tx(llid_sig, strlen(msg)+1, msg);
  else
    KERR("ERROR cannot tell the switch: %s", msg);
}

void sig_process_heartbeat(void)
{
  int llid_sig = get_llid_sig();
  int gap, credit_beats;
  if (!g_stall_init_done)
    {
    stall_init(&g_stall, BEAT_PERIOD_MS, BEAT_LIMIT_MS);
    g_stall_init_done = 1;
    }
  gap = stall_beat(&g_stall);
  if (llid_sig)
    {
    if (!msg_exist_channel(llid_sig))
      rpct_recv_kil_req(0, 0);
    proxy_sig_tx(llid_sig, strlen(BEAT_REQ) + 1, BEAT_REQ);
    /* Say what these mean: the switch is not answering. */
    if (gap > 0)
      KERR("WARNING this loop did not beat for %d ms (%s): %d beat(s) were "
           "never sent, so they are not counted against the switch", gap,
           stall_why(&g_stall), gap / BEAT_PERIOD_MS);
    credit_beats = stall_credit_ms(&g_stall) / BEAT_PERIOD_MS;
    if (g_heartbeat_count == 5 + credit_beats)
      KERR("WARNING the switch has not answered 5 heartbeats (%d forgiven)",
           credit_beats);
    if (g_heartbeat_count >= 20 + credit_beats)
      {
      KERR("WARNING the switch has not answered 20 heartbeats (%d forgiven), "
           "waited for: its end closes the link", credit_beats);
      g_heartbeat_count = 5;
      }
    g_heartbeat_count += 1;
    }
}

void sig_process_proxy_peer_data_to_box(char *name, int len, char *buf)
{
  int hdrlen = (int)(strlen("transbox_proxy_peer_data_to_box ")
                     + MAX_NAME_LEN + 12
                     + strlen(PROXYMARKUP_START)
                     + strlen(PROXYMARKUP_END) + 4);
  int sbuflen = hdrlen + len + 1;
  char *sbuf = (char *) clownix_malloc(sbuflen, 1);
  int written;
  int llid_sig = get_llid_sig();
  memset(sbuf, 0, sbuflen);
  written = snprintf(sbuf, sbuflen,
                     "transbox_proxy_peer_data_to_box %s %d %s",
                     name, len + 1, PROXYMARKUP_START);
  memcpy(sbuf + written, buf, len);
  written += len;
  memcpy(sbuf + written, PROXYMARKUP_END, strlen(PROXYMARKUP_END));
  written += (int)strlen(PROXYMARKUP_END);
  sbuf[written] = 0;
  if (!msg_exist_channel(llid_sig))
    KERR("ERROR c2c %s: the data of the peer net not passed to the switch, "
         "no channel to it", name);
  else
    proxy_sig_tx(llid_sig, written + 1, sbuf);
  clownix_free(sbuf, __FUNCTION__);
}

void sig_process_tx_proxy_callback_connect(char *name, int pair_llid)
{
  char buf[MAX_PATH_LEN];
  memset(buf, 0, MAX_PATH_LEN);
  snprintf(buf, MAX_PATH_LEN-1,
  "transbox_proxy_callback_connect %s %d", name, pair_llid);
  sig_process_tx_to_switch(buf);
}

static void nat_pub_done(char *name, int ko)
{
  char resp[MAX_PATH_LEN];
  memset(resp, 0, MAX_PATH_LEN);
  snprintf(resp, MAX_PATH_LEN-1, "transbox_req_nat_pub_%s %s",
           ko ? "KO" : "OK", name);
  sig_process_tx_to_switch(resp);
}

static void dist_udp_ip_port_ok(char *name, uint32_t ip, uint16_t udp_port)
{   
  char buf[MAX_PATH_LEN];
  memset(buf, 0, MAX_PATH_LEN);
  snprintf(buf, MAX_PATH_LEN-1,
  "transbox_dist_udp_ip_port_OK %s %x %hu", name, ip, udp_port);
  sig_process_tx_to_switch(buf);
}

static void transbox_proxy_data_from_box_status(char *name, int status)
{
  char buf[MAX_PATH_LEN];
  memset(buf, 0, MAX_PATH_LEN);
  snprintf(buf, MAX_PATH_LEN-1, "transbox_proxy_data_from_box_%s %s",
           status ? "ko" : "ok", name);
  sig_process_tx_to_switch(buf);
}

void sig_process_rx(char *proxyshare, char *buf)
{
  char name[MAX_NAME_LEN];
  char ports[NAT_PORTS_LEN];
  char passwd[MSG_DIGEST_LEN];
  uint16_t udp_port, tcp_port;
  uint32_t ip;
  int16_t pmain;
  int16_t pjsweb;
  char *ptrs, *ptre;
  char sbuf[MAX_PATH_LEN];
  int len, max = MAX_PATH_LEN-1;
  uint16_t c2c_udp_port_low;

  if (!strcmp(buf, "transbox_write_start_status_file_ready"))
    {
    write_start_status_file(1);
    }
  else if (!strcmp(buf, "transbox_proxy_heartbeat_resp"))
    {
    g_heartbeat_count = 0;
    stall_answered(&g_stall);
    }
  else if (!strcmp(buf, "transbox_web_close"))
    {
    jsweb_relay_close();
    }
  else if (sscanf(buf,
  "transbox_set_config %63s %hd %hd %31s",
  name, &pmain, &pjsweb, passwd) == 4)
    {
    if (set_config(name, pmain, pjsweb, passwd))
      KOUT("ERROR config of %s refused, proxymous ends", name);
    /* the switch waits for it to be ready */
    proxy_sig_tx(get_llid_sig(), strlen(BEAT_REQ) + 1, BEAT_REQ);
    }
  else if (sscanf(buf,
  "transbox_req_nat_on %63s %511s", name, ports) == 2)
    {
    if (nat_main_request(name, 1, ports, 0))
      {
      /* Tell the switch, not just the local log */
      char resp[MAX_PATH_LEN];
      KERR("ERROR nat %s: could not start with the ports %s", name, ports);
      memset(resp, 0, MAX_PATH_LEN);
      snprintf(resp, MAX_PATH_LEN-1, "transbox_req_nat_on_KO %s", name);
      sig_process_tx_to_switch(resp);
      }
    }
  else if (sscanf(buf,
  "transbox_req_nat_pub %63s %511s", name, ports) == 2)
    {
    nat_pub_done(name, nat_main_request(name, 1, ports, 1));
    }
  else if (sscanf(buf,
  "transbox_req_nat_off %63s", name) == 1)
    {
    if (nat_main_request(name, 0, "none", 0))
      KERR("ERROR nat %s: could not be stopped", name);
    }
  else if (sscanf(buf,
  "transbox_req_c2c_del %63s", name) == 1)
    {
    c2c_peer_delete(name);
    }
  else if (sscanf(buf,
  "transbox_dist_tcp_ip_port %63s %x %hu %31s",name,&ip,&tcp_port,passwd)==4)
    {
    c2c_peer_dist_tcp_ip_port(name, ip, tcp_port, passwd);
    }
  else if (sscanf(buf,
  "transbox_proxy_data_from_box %63s %d", name, &len) == 2)
    {
    ptrs = strstr(buf, PROXYMARKUP_START);
    ptre = strstr(buf, PROXYMARKUP_END);
    if ((!ptrs) || (!ptre))
      {
      KERR("ERROR c2c %s: data from the switch without its markers, "
           "dropped", name);
      transbox_proxy_data_from_box_status(name, -1);
      }
    else
      {
      ptrs = ptrs + strlen(PROXYMARKUP_START);
      ptre[0] = 0;
      if ((int) (strlen(ptrs) + 1) != len)
        {
        KERR("ERROR c2c %s: data from the switch of %d bytes, %d announced, "
             "dropped", name, (int) strlen(ptrs) + 1, len);
        transbox_proxy_data_from_box_status(name, -1);
        }
      else
        transbox_proxy_data_from_box_status(name,
                              c2c_peer_proxy_data_from_box(name, len, ptrs));
      }
    }
  else if (sscanf(buf,
  "transbox_req_udp %63s %hu", name, &c2c_udp_port_low) == 2)
    {
    memset(sbuf, 0, MAX_PATH_LEN);
    if (udp_proxy_init_for(name, proxyshare, &udp_port, c2c_udp_port_low))
      snprintf(sbuf,max,"transbox_req_udp_KO %s", name);
    else
      snprintf(sbuf,max,"transbox_req_udp_OK %s %hu", name, udp_port);
    sig_process_tx_to_switch(sbuf);
    }
  else if (sscanf(buf,
  "transbox_dist_udp_ip_port %63s %x %hu", name, &ip, &udp_port) == 3)
    {
    udp_proxy_dist_udp_ip_port(name, ip, udp_port);
    dist_udp_ip_port_ok(name, ip, udp_port);
    }
  else
    KOUT("ERROR signal message unknown: %.100s", buf);
}

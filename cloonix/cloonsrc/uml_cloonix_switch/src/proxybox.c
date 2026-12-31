/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <pwd.h>
#include <dirent.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "automates.h"
#include "c2c.h"
#include "nat.h"
#include "proxybox.h"
#include "uml_clownix_switch.h"
#include "llid_trace.h"
#include "commun_daemon.h"
#include "c2c.h"
#include "c2c_peer.h"
#include "stall_detect.h"
#include "ack_pending.h"

static int g_llid_proxy_sig;
static char g_proxy_sig_unix[MAX_PATH_LEN];
static char g_passwd[MSG_DIGEST_LEN];
static int g_connect_proxy_ok;
static int g_reconnect_count;

static void timer_proxybox(void *data);
int get_glob_req_self_destruction(void);
/* Wall clock, not beats (a loaded loop beats late); time this process did
   not run is forgiven, as proxymous does. */
static long long g_proxy_seen_ms;
static t_stall g_stall;
#define WATCH_BEAT_MS   500
#define WATCH_LIMIT_MS  30000

static void proxy_beat_seen(void)
{
  g_proxy_seen_ms = stall_now_ms();
  stall_answered(&g_stall);
}

/* How long since proxymous last beat: a verdict on what goes through it
   (the c2c peers) waits while it is not running. */
long long proxybox_silence_ms(void)
{
  return stall_now_ms() - g_proxy_seen_ms;
}

static void timer_watch_proxymous(void *data)
{
  long long silence;
  int credit, gap;
  gap = stall_beat(&g_stall);
  if (gap > 0)
    KERR("WARNING this loop did not beat for %d ms (%s), forgiven to "
         "proxymous", gap, stall_why(&g_stall));
  credit = stall_credit_ms(&g_stall);
  silence = stall_now_ms() - g_proxy_seen_ms;
  if (get_glob_req_self_destruction())
    return;
  if (silence > WATCH_LIMIT_MS + credit)
    {
    KERR("ERROR NO HEARTBEAT FROM PROXYMOUS for %lld ms (%d ms forgiven "
         "as this process was not running). It is gone, "
         "and it holds the c2c peers, the sockets of the nats and the udp "
         "proxies -- so this net cannot work and is being destroyed rather "
         "than left looking alive", silence, credit);
    g_connect_proxy_ok = 0;
    recv_kill_uml_clownix(0, 0);
    return;
    }
  clownix_timeout_every(WATCH_BEAT_MS / 10, timer_watch_proxymous, NULL);
}


static void proxy_peer_data_to_box(char *name, int len, char *buf)
{
  char *ptrs = strstr(buf, PROXYMARKUP_START);
  char *ptre = strstr(buf, PROXYMARKUP_END);
  t_c2c *cur;
  int pair_llid = 0;
  if ((!ptrs) || (!ptre))
    KERR("ERROR c2c %s: data of its peer from proxymous without its markers, "
         "dropped", name);
  else
    {
    ptrs = ptrs + strlen(PROXYMARKUP_START);
    ptre[0] = 0;
    if ((int) (strlen(ptrs) + 1) != len)
      KERR("ERROR c2c %s: data of its peer from proxymous of %d bytes, %d "
           "announced, dropped", name, (int) strlen(ptrs) + 1, len);
    else
      {
      cur = c2c_exists(name);
      if (cur)
        pair_llid = cur->pair_llid;
      if (doors_io_c2c_peer_decoder(pair_llid, len-1, ptrs) == -1)
        KERR("ERROR c2c %s: a message of its peer that is no c2c message, "
             "dropped: %.80s", name, ptrs);
      }
    }
}

static void proxy_sig_err_cb (int llid, int err, int from)
{
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (!get_glob_req_self_destruction())
    {
    /* Losing this socket destroys the net, deliberately */
    KERR("ERROR SIGBOX DISCONNECT TO PROXYMOUS llid=%d err=%d from=%d. "
         "THIS DESTROYS THE WHOLE NET, on purpose: proxymous holds the c2c "
         "peers, the sockets of the nats and the udp proxies, and a restarted "
         "one would have none of them -- the net would look alive with c2c "
         "and nat quietly broken", llid, err, from);
    recv_kill_uml_clownix(0, 0);
    }
}

static void proxy_sig_rx_cb(int llid, int len, char *buf)
{
  char name[MAX_NAME_LEN];
  uint16_t udp_port;
  uint32_t ip;
  int inlen, pair_llid;
  char *beat_resp = "transbox_proxy_heartbeat_resp";
  if ((buf) && (!strcmp(buf, "transbox_proxy_heartbeat_req")) &&
      (msg_exist_channel(g_llid_proxy_sig)) && (llid == g_llid_proxy_sig))
    {
    proxy_beat_seen();
    proxy_sig_tx(g_llid_proxy_sig, strlen(beat_resp)+1, beat_resp);
    if (get_glob_req_self_destruction())
      return;
    }
  if (get_glob_req_self_destruction())
    return;
  if ((!buf) || (strlen(buf) == 0))
    KERR("ERROR an empty message from proxymous (len %d), dropped", len);
  else if (!msg_exist_channel(g_llid_proxy_sig))
    KERR("ERROR a message from proxymous while its channel (llid %d) is "
         "closed, dropped", g_llid_proxy_sig);
  else if (llid != g_llid_proxy_sig)
    KERR("ERROR a message on llid %d, not the channel of proxymous (llid %d), "
         "dropped", llid, g_llid_proxy_sig);
  else
    {
    if (!strcmp(buf, "transbox_proxy_heartbeat_req"))
      {
      if (!g_connect_proxy_ok)
        net_step("proxymous");
      g_connect_proxy_ok = 1;
      }
    else if (!strcmp(buf, "transbox_req_self_destruct"))
      {
      KERR("ERROR PROXYMOUS SAYS THE INSTALLATION DIRECTORY IS GONE, "
           "STOPPING THIS NET (this is proxybox asking, not a client)");
      recv_kill_uml_clownix(0, 0);
      }
    else if (sscanf(buf,
    "transbox_req_nat_on_KO %63s", name) == 1)
      nat_ports_ko(name);
    else if (sscanf(buf,
    "transbox_req_nat_pub_KO %63s", name) == 1)
      nat_publish_ko(name);
    else if (sscanf(buf,
    "transbox_req_nat_pub_OK %63s", name) == 1)
      nat_publish_ok(name);
    else if (sscanf(buf,
    "transbox_req_udp_KO %63s", name) == 1)
      KERR("ERROR c2c %s: proxymous could not open its udp proxy", name);
    else if (sscanf(buf,
    "transbox_req_udp_OK %63s %hu", name, &udp_port) == 2)
      c2c_transmit_get_free_udp_port(name, udp_port);
    else if (sscanf(buf,
    "transbox_dist_udp_ip_port_OK %63s %x %hu", name, &ip, &udp_port) == 3)
      c2c_proxy_dist_udp_ip_port_OK(name, ip, udp_port);
    else if (sscanf(buf,
    "transbox_proxy_callback_connect %63s %d", name, &pair_llid) == 2)
      {
      wrap_proxy_callback_connect(name, pair_llid);
      }
    else if (sscanf(buf,
    "transbox_proxy_peer_data_to_box %63s %d", name, &inlen) == 2)
      proxy_peer_data_to_box(name, inlen, buf);
    else if (sscanf(buf,
    "transbox_proxy_data_from_box_ko %63s", name) == 1)
      peer_doorways_client_tx_status(name, -1);
    else if (sscanf(buf,
    "transbox_proxy_data_from_box_ok %63s", name) == 1)
      peer_doorways_client_tx_status(name, 0);
    else
      KERR("ERROR an unknown message from proxymous, dropped: %s", buf);
    ack_look_now();
    }
}

/* Without the channel, the verb and the name are said, never what follows
   them: a password can. */
static void to_proxymous(int len, char *msg)
{
  char *sp = strchr(msg, ' ');
  int shown = (int) strlen(msg);
  if (sp)
    shown = (int) (sp - msg) + 1 + (int) strcspn(sp + 1, " ");
  if (!msg_exist_channel(g_llid_proxy_sig))
    KERR("ERROR not sent to proxymous, no channel to it: %.*s", shown, msg);
  else
    proxy_sig_tx(g_llid_proxy_sig, len, msg);
}

void proxybox_transmit_write_start_status_file_ready(void)
{
  char *sbuf="transbox_write_start_status_file_ready";
  to_proxymous(strlen(sbuf)+1, sbuf);
}

/* No channel, no config sent yet: proxymous has no web port to close. */
void proxybox_transmit_web_close(void)
{
  char *sbuf="transbox_web_close";
  if (msg_exist_channel(g_llid_proxy_sig))
    proxy_sig_tx(g_llid_proxy_sig, strlen(sbuf)+1, sbuf);
}

void proxybox_transmit_proxy_data(char *name, int len, char *buf)
{
  /* "transbox_proxy_data_from_box <name> <len> " + markups + payload. */
  int hdrlen = (int)(strlen("transbox_proxy_data_from_box ")
                     + MAX_NAME_LEN + 12           /* " %d " */
                     + strlen(PROXYMARKUP_START)
                     + strlen(PROXYMARKUP_END) + 4);
  int sbuflen = hdrlen + len + 1;
  char *sbuf = (char *) clownix_malloc(sbuflen, 1);
  int written;
  memset(sbuf, 0, sbuflen);
  written = snprintf(sbuf, sbuflen,
                     "transbox_proxy_data_from_box %s %d %s",
                     name, len + 1, PROXYMARKUP_START);
  memcpy(sbuf + written, buf, len);
  written += len;
  memcpy(sbuf + written, PROXYMARKUP_END, strlen(PROXYMARKUP_END));
  written += (int)strlen(PROXYMARKUP_END);
  sbuf[written] = 0;
  to_proxymous(written + 1, sbuf);
  clownix_free(sbuf, __FUNCTION__);
}

void proxybox_transmit_c2c_del(char *name)
{
  char buf[MAX_PATH_LEN];
  memset(buf, 0, MAX_PATH_LEN);
  snprintf(buf, MAX_PATH_LEN-1, "transbox_req_c2c_del %s", name);
  to_proxymous(strlen(buf)+1, buf);
}

void proxybox_transmit_dist_tcp_ip_port(char *name, uint32_t ip,
                                         uint16_t port, char *passwd)
{
  char buf[MAX_PATH_LEN];
  memset(buf, 0, MAX_PATH_LEN);
  snprintf(buf, MAX_PATH_LEN-1,
  "transbox_dist_tcp_ip_port %s %x %hu %s", name, ip, port, passwd);
  to_proxymous(strlen(buf)+1, buf);
} 
  
void proxybox_transmit_dist_udp_ip_port(char *name,
                                         uint32_t ip, uint16_t port)
{
  char buf[MAX_PATH_LEN];
  memset(buf, 0, MAX_PATH_LEN); 
  snprintf(buf, MAX_PATH_LEN-1,
  "transbox_dist_udp_ip_port %s %x %hu", name, ip, port);
  to_proxymous(strlen(buf)+1, buf);
}

void proxybox_transmit_req_udp(char *name, int c2c_udp_port_low)
{
  char buf[MAX_PATH_LEN];
  uint16_t port = (uint16_t) c2c_udp_port_low;
  memset(buf, 0, MAX_PATH_LEN); 
  snprintf(buf, MAX_PATH_LEN-1, "transbox_req_udp %s %hu", name, port);
  to_proxymous(strlen(buf)+1, buf);
}

void proxybox_transmit_req_nat(char *name, int on, char *ports)
{
  char buf[2*MAX_PATH_LEN];
  memset(buf, 0, 2*MAX_PATH_LEN);
  if (on)
    snprintf(buf, 2*MAX_PATH_LEN-1, "transbox_req_nat_on %s %s", name,
             ((ports) && (strlen(ports))) ? ports : "none");
  else
    snprintf(buf, 2*MAX_PATH_LEN-1, "transbox_req_nat_off %s", name);
  to_proxymous(strlen(buf)+1, buf);
}

void proxybox_transmit_req_nat_publish(char *name, char *ports)
{
  char buf[2*MAX_PATH_LEN];
  memset(buf, 0, 2*MAX_PATH_LEN);
  snprintf(buf, 2*MAX_PATH_LEN-1, "transbox_req_nat_pub %s %s", name,
           ((ports) && (strlen(ports))) ? ports : "none");
  to_proxymous(strlen(buf)+1, buf);
}

static int proxybox_transmit_config(char *passwd)
{
  char buf[MAX_PATH_LEN];
  int llid, result = -1;
  char *net = cfg_get_cloonix_name();
  int pmain = cfg_get_server_port();
  int pjsweb = cfg_get_web_port();
  llid = proxy_sig_client(g_proxy_sig_unix, proxy_sig_err_cb, proxy_sig_rx_cb);
  if (llid == 0)
    KERR("ERROR proxy signal socket %s: no connect", g_proxy_sig_unix);
  else
    {
    g_llid_proxy_sig = llid;
    llid_trace_alloc(g_llid_proxy_sig);
    memset(buf, 0, MAX_PATH_LEN); 
    snprintf(buf,MAX_PATH_LEN-1,"transbox_set_config %s %d %d %s",
             net,pmain,pjsweb,passwd);
    proxy_sig_tx(g_llid_proxy_sig, strlen(buf)+1, buf);
    result = 0; 
    }
  return result;
}

static void timer_proxybox(void *data)
{
  if (proxybox_transmit_config(g_passwd))
    {
    g_reconnect_count += 1;
    if (g_reconnect_count <= 20)
      clownix_timeout_add(50, timer_proxybox, NULL, NULL, NULL);
    else
      {
      KERR("ERROR IMPOSSIBLE SIGBOX CONNECTION TO PROXYMOUS after %d "
           "tries, giving up", g_reconnect_count);
      if (!get_glob_req_self_destruction())
        recv_kill_uml_clownix(0, 0);
      }
    }
  else if (g_reconnect_count)
    {
    KTRC("connected to proxymous after %d tries", g_reconnect_count);
    g_reconnect_count = 0;
    }
}

int proxybox_connect_proxy_ok(void)
{
  return g_connect_proxy_ok;
}

static void timer_kill_proxybox(void *data)
{
  if ((g_llid_proxy_sig) && (msg_exist_channel(g_llid_proxy_sig)))
    {
    msg_delete_channel(g_llid_proxy_sig);
    g_llid_proxy_sig = 0;
    }
}

void proxybox_kill(void)
{
  if ((g_llid_proxy_sig) && (msg_exist_channel(g_llid_proxy_sig)))
    {
    channel_rx_local_flow_ctrl(g_llid_proxy_sig, 1);
    channel_tx_local_flow_ctrl(g_llid_proxy_sig, 1);
    clownix_timeout_add(50, timer_kill_proxybox, NULL, NULL, NULL);
    }
}

void proxybox_init(char *passwd)
{
  char *net = cfg_get_cloonix_name();
  g_connect_proxy_ok = 0;
  g_llid_proxy_sig = 0;
  g_reconnect_count = 0;
  memset(g_proxy_sig_unix, 0, MAX_PATH_LEN-1);
  snprintf(g_proxy_sig_unix, MAX_PATH_LEN-1,
           "%s_%s/proxymous_sig_stream.sock", PROXYSHARE_IN, net);
  memset(g_passwd, 0, MSG_DIGEST_LEN);
  strncpy(g_passwd, passwd, MSG_DIGEST_LEN-1);
  g_proxy_seen_ms = stall_now_ms();
  stall_init(&g_stall, WATCH_BEAT_MS, WATCH_LIMIT_MS);
  clownix_timeout_add(1, timer_proxybox, NULL, NULL, NULL);
  clownix_timeout_every(WATCH_BEAT_MS / 10, timer_watch_proxymous, NULL);
}

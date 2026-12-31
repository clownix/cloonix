/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* jsweb_relay.c - https front <-> unix relay for the web port (pjsweb). */
#include <stdio.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <ctype.h>
#include <strings.h>
#include <sys/stat.h>

#include "io_clownix.h"
#include "util_sock.h"
#include "proxy_box.h"
#include "proxy_tls.h"
#include "relay_peer.h"

static char g_pjsweb_unix[MAX_PATH_LEN];
static uint16_t g_pjsweb;
static time_t g_start_time;
static int g_llid_listen;
static int g_closed;

/* the browser opens a few; 2 descriptors each, see the doors port. Its
   answers end by a close: 4 s for the browser to read the end. */
static t_relay_port g_web = {.name = "web", .most = 128, .drain_max = 400,
                             .in = &g_ways[way_web_in],
                             .out = &g_ways[way_web_out]};

int jsweb_relay_nb_peers(void)
{
  return g_web.nb;
}

void jsweb_relay_second(void)
{
  relay_peer_second(&g_web);
}

/* each beat with traffic */
void jsweb_relay_flow_beat(void)
{
  relay_peer_beat(&g_web);
}

static void jsweb_err_cb(int llid, int err, int from)
{
  relay_peer_broken(&g_web, llid);
}

/* "Host:" of a request, or the address the client came to: what a
   redirect sends it back to. */
static void http_host(t_relay_peer *cur, int len, char *buf,
                      char *host, int hlen)
{
  struct sockaddr_storage loc;
  socklen_t ll = sizeof(loc);
  char ip[INET6_ADDRSTRLEN];
  int i, j, n = 0;
  for (i = 0; (i + 7 < len) && (!n); i++)
    {
    if ((buf[i] != '\n') || strncasecmp(buf + i + 1, "host:", 5))
      continue;
    for (j = i + 6; (j < len) && (buf[j] == ' '); j++);
    for (; (j < len) && (n < hlen - 1) &&
           (isalnum((unsigned char) buf[j]) ||
            (buf[j] && strchr(".:-[]", buf[j])));
         j++)
      host[n++] = buf[j];
    }
  host[n] = 0;
  if (n)
    return;
  if (getsockname(get_fd_with_llid(cur->llid_front),
                  (struct sockaddr *) &loc, &ll))
    snprintf(host, hlen, "127.0.0.1:%hu", g_pjsweb);
  else if (loc.ss_family == AF_INET6)
    snprintf(host, hlen, "[%s]:%hu", inet_ntop(AF_INET6,
             &((struct sockaddr_in6 *) &loc)->sin6_addr, ip, sizeof(ip)) ?
             ip : "::1", g_pjsweb);
  else
    snprintf(host, hlen, "%s:%hu", inet_ntop(AF_INET,
             &((struct sockaddr_in *) &loc)->sin_addr, ip, sizeof(ip)) ?
             ip : "127.0.0.1", g_pjsweb);
}

/* http:// typed for this https port: sent to https://, the same host. */
static void plain_http_redirect(t_relay_peer *cur, int len, char *buf)
{
  static time_t last;
  static unsigned long nb;
  char host[256], rsp[512];
  int n;
  http_host(cur, len, buf, host, sizeof(host));
  n = snprintf(rsp, sizeof(rsp), "HTTP/1.1 302 Found\r\n"
               "Location: https://%s/\r\nContent-Length: 0\r\n"
               "Connection: close\r\n\r\n", host);
  proxy_traf_tcp_tx(cur->llid_front, n, rsp);
  nb += 1;
  if (time(NULL) - last >= 600)
    {
    last = time(NULL);
    KERR("WARNING web port: plain http from %s, sent to https://%s/ (%lu so "
         "far)", proxy_tls_peer(cur->tls), host, nb);
    }
  relay_peer_drain(cur);
}

static void jsweb_rx_cb(int llid, int len, char *buf)
{
  t_relay_peer *cur = relay_peer_find(&g_web, llid);
  int first;
  if (!cur)
    KERR("ERROR %d bytes on llid %d, which belongs to no web connection",
         len, llid);
  else if (llid == cur->llid_back)
    {
    if ((!cur->known) && (len >= (int) sizeof(WEB_WRONG_PASS)) &&
        (!memcmp(buf, WEB_WRONG_PASS, sizeof(WEB_WRONG_PASS) - 1)))
      KERR("WARNING web port: wrong password from %s",
           proxy_tls_peer(cur->tls));
    relay_peer_from_back(cur, len, buf);
    }
  else if (!cur->drain_beats)
    {
    first = !cur->got_bytes;
    cur->got_bytes = 1;
    /* a tls record starts with 0x14..0x18, a request with its method */
    if (first && (len > 0) && (buf[0] >= 'A') && (buf[0] <= 'Z'))
      plain_http_redirect(cur, len, buf);
    else if (relay_peer_from_front(cur, len, buf))
      relay_peer_broken(&g_web, llid);
    }
}

/* A tab retries every 3 s: one line a minute, with the count. */
static void no_gui_server(char *back)
{
  static time_t last;
  static unsigned long nb;
  nb += 1;
  if (time(NULL) - last < 60)
    return;
  last = time(NULL);
  KERR("WARNING jsweb: a browser came for the canvas and no gui server "
       "listens on %s, died and not yet restarted or never bound "
       "(%lu refusal(s) so far)", back, nb);
}

static void jsweb_connect(int llid_tcp_front)
{
  int llid_unix_back;
  void *tls;
  char *back = g_pjsweb_unix;

  if (!relay_peer_room(&g_web))
    {
    msg_delete_channel(llid_tcp_front);
    return;
    }
  tls = proxy_tls_alloc(get_fd_with_llid(llid_tcp_front));
  if (!tls)
    {
    KERR("WARNING jsweb tls alloc failed");
    msg_delete_channel(llid_tcp_front);
    return;
    }
  llid_unix_back = proxy_traf_unix_client(back, jsweb_err_cb, jsweb_rx_cb);
  if (llid_unix_back == 0)
    {
    no_gui_server(back);
    proxy_tls_free(tls);
    msg_delete_channel(llid_tcp_front);
    }
  else
    {
    msg_mngt_set_callbacks(llid_tcp_front, jsweb_err_cb, jsweb_rx_cb);
    relay_peer_alloc(&g_web, llid_tcp_front, llid_unix_back)->tls = tls;
    channel_rx_local_flow_ctrl(llid_tcp_front, 0);
    channel_rx_local_flow_ctrl(llid_unix_back, 0);
    }
}

static void connect_from_pjsweb_tcp_client(int llid_listen, int llid_tcp_front)
{
  jsweb_connect(llid_tcp_front);
}

static void jsweb_wait_back(void *data)
{
  static int tries, taken;
  struct stat st;
  if (g_closed)
    return;
  tries += 1;
  if (((stat(g_pjsweb_unix, &st)) || (st.st_mtime < g_start_time)) &&
      (tries < 300))
    clownix_timeout_add(10, jsweb_wait_back, NULL, NULL, NULL);
  else
    {
    if (tries >= 300)
      KERR("WARNING %s not bound after %d s, listening to %hu anyway",
           g_pjsweb_unix, tries/10, g_pjsweb);
    if (util_port_busy(g_pjsweb))
      {
      if (!taken)
        KERR("WARNING another program has the port %hu, no canvas until it "
             "is free", g_pjsweb);
      taken = 1;
      tries = 0;
      clownix_timeout_add(100, jsweb_wait_back, NULL, NULL, NULL);
      return;
      }
    if (taken)
      KERR("WARNING port %hu is free now, the canvas answers", g_pjsweb);
    g_llid_listen = proxy_traf_tcp_server(g_pjsweb,
                                          connect_from_pjsweb_tcp_client);
    if (!g_llid_listen)
      KERR("ERROR cannot listen to pjsweb port %hu", g_pjsweb);
    else
      KTRC("PROXYMOUS https on port %hu with %s", g_pjsweb,
           proxy_tls_get_path());
    }
}

/* The net stops: the port closes before the gui server behind it goes. */
void jsweb_relay_close(void)
{
  g_closed = 1;
  if (g_llid_listen && msg_exist_channel(g_llid_listen))
    msg_delete_channel(g_llid_listen);
  g_llid_listen = 0;
}

int jsweb_relay_init(uint16_t pjsweb)
{
  int result = -1;
  char *pox = get_proxyshare();
  g_pjsweb = pjsweb;
  g_start_time = time(NULL) - 1;
  memset(g_pjsweb_unix, 0, MAX_PATH_LEN);
  snprintf(g_pjsweb_unix, MAX_PATH_LEN-1, "%s/proxy_pjsweb.sock", pox);
  if (pjsweb == 0)
    {
    KTRC("PROXYMOUS no cloonix_web port, no canvas");
    result = 0;
    }
  else if (proxy_tls_init())
    KERR("ERROR no usable certificate, no canvas on %hu", pjsweb);
  else
    {
    jsweb_wait_back(NULL);
    result = 0;
    }
  return result;
}

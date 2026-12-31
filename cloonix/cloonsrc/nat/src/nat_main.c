/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "ways.h"
#include "flow_item.h"
#include "flow_stat.h"
#include "stall_detect.h"
#include "rpc_clownix.h"
#include "machine.h"
#include "nat_sock.h"
#include "nat.h"

static int  g_llid_prxy;
static long long g_proxy_fed_ms;
/* The proxymous leg has its own watchdog: a beat a second from here, fed
   by nat_proxy_beat_resp, the limit and the forgiveness of ctrl_link. */
#define PROXY_WATCHDOG_MS 20000
#define PROXY_BEAT_MS 1000
#define PROXY_WATCHDOG_POLL_BEATS 100
static t_stall g_proxy_stall;
static t_flow_item g_nat;
static char g_prxy_path[MAX_PATH_LEN];
static char g_sock_path[MAX_PATH_LEN];

char *get_nat_name(void)
{
  return g_nat.name;
}

static void err_prxy_cb (int llid, int err, int from)
{
  KERR("WARNING nat %s: the proxymous connection closed, stopping",
       get_nat_name());
  ctrl_link_stop();
}

static void rx_prxy_cb (int llid, int len, char *buf)
{
  if (rpct_decoder(llid, len, buf))
    KOUT("ERROR nat %s: a message of proxymous it cannot decode: %s",
         get_nat_name(), buf);
}

static void timer_said(void *data)
{
  (void) data;
  thread_say_flush("nat", get_nat_name());
  clownix_timeout_every(100, timer_said, NULL);
}

/* The server is told that the nat is ready when proxymous answers a hello and
   the engine has the sockets of the host: both asked again until then. */
static int g_ready_asked;
/* asked every 200 ms by the server, for 10 s */
#define ASKED_LONG 25
static int g_asks, g_hellos;

static void timer_prxy(void *data)
{
  char req[MAX_PATH_LEN];
  (void) data;
  if (g_llid_prxy == 0)
    g_llid_prxy = string_client_unix(g_prxy_path, err_prxy_cb, rx_prxy_cb,
                                     "prxy");
  if (g_llid_prxy && g_ready_asked)
    {
    snprintf(req, sizeof(req), "nat_proxy_hello_req %s", get_nat_name());
    rpct_send_sigdiag_msg(g_llid_prxy, 0, req);
    g_hellos += 1;
    }
  if ((!g_llid_prxy) || g_ready_asked)
    clownix_timeout_add(2, timer_prxy, NULL, NULL, NULL);
}

/* The proxy socket is proxymous', made for this nat and gone with it. */
static void prxy_gone(void)
{
  unlink(g_prxy_path);
}

void rpct_recv_poldiag_msg(int llid, int tid, char *line)
{
  char name[MAX_NAME_LEN];
  memset(name, 0, MAX_NAME_LEN);
  if (sscanf(line, "nat_proxy_beat_resp %63s", name) == 1)
    {
    if (!strcmp(get_nat_name(), name))
      {
      g_proxy_fed_ms = stall_now_ms();
      stall_answered(&g_proxy_stall);
      }
    else
      KERR("ERROR nat %s: a beat of proxymous for another nat: %s",
           get_nat_name(), line);
    }
  else
    KERR("ERROR nat %s: a poldiag it does not know: %s", get_nat_name(),
         line);
}

/* proxymous answered the hello: ready with the sockets of the host */
static void from_proxymous(char *line)
{
  char resp[MAX_PATH_LEN], name[MAX_NAME_LEN];
  if (sscanf(line, "nat_proxy_hello_resp %63s", name) != 1)
    KERR("ERROR nat %s: a sigdiag of proxymous it does not know: %s",
         get_nat_name(), line);
  else if (strcmp(name, get_nat_name()))
    KERR("ERROR nat %s: a hello of proxymous for nat %s", get_nat_name(),
         name);
  else
    {
    g_hellos = 0;
    if (g_ready_asked && nat_engine_linked())
      {
      g_ready_asked = 0;
      g_asks = 0;
      snprintf(resp, sizeof(resp), "nat_suidroot_ok %s", get_nat_name());
      rpct_send_sigdiag_msg(ctrl_link_llid(), type_hop_nat_main, resp);
      }
    }
}

static void ready_asked(void)
{
  if (g_llid_prxy && (!g_ready_asked))
    clownix_timeout_add(1, timer_prxy, NULL, NULL, NULL);
  g_ready_asked = 1;
  g_asks += 1;
  if (g_asks == ASKED_LONG)
    KERR("WARNING nat %s: not ready after 5 s: %s, %d hellos to it "
         "unanswered, %s", get_nat_name(),
         g_llid_prxy ? "linked to proxymous" : "no link to proxymous",
         g_hellos, nat_engine_linked() ? "the sockets of the host there" :
         "no link for the sockets of the host");
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  char resp[MAX_PATH_LEN], name[MAX_NAME_LEN], ip[INET_ADDRSTRLEN];
  int num, cli_llid, cli_tid;
  uint32_t addr;
  uint8_t m[6];
  if (llid == g_llid_prxy)
    {
    from_proxymous(line);
    return;
    }
  if (llid != ctrl_link_llid())
    {
    KERR("ERROR nat %s: a sigdiag on llid %d, neither its control link %d "
         "nor proxymous %d", get_nat_name(), llid, ctrl_link_llid(),
         g_llid_prxy);
    return;
    }
  if (tid != type_hop_nat_main)
    KERR("ERROR nat %s: a sigdiag of type %d, %d expected",
         get_nat_name(), tid, type_hop_nat_main);
  if (!strncmp(line, "nat_suidroot", strlen("nat_suidroot")))
    ready_asked();
  else if (!strncmp(line, "nat_machine_begin", strlen("nat_machine_begin")))
    machine_begin();
  else if (sscanf(line, "nat_machine_add %63s eth:%d "
                  "mac:%02hhx:%02hhx:%02hhx:%02hhx:%02hhx:%02hhx", name, &num,
                  &(m[0]), &(m[1]), &(m[2]), &(m[3]), &(m[4]), &(m[5])) == 8)
    machine_add(name, m);
  else if (!strncmp(line, "nat_machine_end", strlen("nat_machine_end")))
    machine_end();
  else if (sscanf(line, "nat_whatip cli_llid=%d cli_tid=%d name=%63s",
                  &cli_llid, &cli_tid, name) == 3)
    {
    /* learned from the frames: network order */
    addr = machine_ip_get(name);
    if (addr)
      snprintf(resp, sizeof(resp),
               "nat_whatip_ok cli_llid=%d cli_tid=%d name=%s ip=%s", cli_llid,
               cli_tid, name, inet_ntop(AF_INET, &addr, ip, sizeof(ip)));
    else
      snprintf(resp, sizeof(resp),
               "nat_whatip_ko cli_llid=%d cli_tid=%d name=%s", cli_llid,
               cli_tid, name);
    rpct_send_sigdiag_msg(llid, tid, resp);
    }
  else
    KERR("ERROR nat %s: a sigdiag it does not know: %s", get_nat_name(),
         line);
}

static void timeout_proxy_watchdog(void *data)
{
  char msg[MAX_PATH_LEN];
  long long silence = stall_now_ms() - g_proxy_fed_ms;
  int gap = stall_beat(&g_proxy_stall);
  int credit = stall_credit_ms(&g_proxy_stall);
  if (gap > 0)
    KERR("WARNING nat %s: this loop did not beat for %d ms (%s), "
         "forgiven to proxymous", get_nat_name(), gap,
         stall_why(&g_proxy_stall));
  if (silence > PROXY_WATCHDOG_MS + credit)
    {
    KERR("WARNING nat %s: proxymous %s for %lld ms (%d ms forgiven), "
         "stopping", get_nat_name(),
         g_llid_prxy ? "said nothing" : "could not be connected",
         silence, credit);
    ctrl_link_stop();
    }
  if (g_llid_prxy)
    {
    memset(msg, 0, MAX_PATH_LEN);
    snprintf(msg, MAX_PATH_LEN-1, "nat_proxy_beat_req %s", get_nat_name());
    rpct_send_poldiag_msg(g_llid_prxy, 0, msg);
    }
  clownix_timeout_every(PROXY_WATCHDOG_POLL_BEATS, timeout_proxy_watchdog, NULL);
}

int main(int argc, char *argv[])
{
  flow_item_args(&g_nat, argc, argv, 4, NAT_MAIN_DIR);
  snprintf(g_prxy_path, MAX_PATH_LEN, "%s_%s/%s/%s", PROXYSHARE_IN,
           g_nat.net, NAT_PROXY_DIR, g_nat.name);
  /* the longest of its sockets, the add of the nat checked it fits */
  if (snprintf(g_sock_path, MAX_PATH_LEN, "%s_sock", g_prxy_path) > 107)
    KOUT("ERROR nat %s: a socket path over 107 characters: %s", g_nat.name,
         g_sock_path);
  msg_mngt_init("nat", TRAF_TAP_BUF_LEN);
  clownix_timeout_every(100, timer_said, NULL);
  clownix_timeout_add(1, timer_prxy, NULL, NULL, NULL);
  ctrl_link_init(g_nat.net, "nat", g_nat.name, type_hop_nat_main, g_nat.ctrl);
  flow_stat_start(g_nat.stat, nat_stat);
  g_proxy_fed_ms = stall_now_ms();
  stall_init(&g_proxy_stall, PROXY_BEAT_MS, PROXY_WATCHDOG_MS);
  clownix_timeout_every(PROXY_WATCHDOG_POLL_BEATS, timeout_proxy_watchdog, NULL);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon %s", strerror(errno));
  atexit(prxy_gone);
  nat_engine_start(g_nat.netns, argv[4], g_sock_path);
  /* The taps are open: root is not needed again, and is not kept. */
  cloonix_drop_root();
  cloonix_set_pid(getpid());
  msg_mngt_loop();
  return 0;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <string.h>
#include <dirent.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>

#include "io_clownix.h"
#include "proxy_box.h"
#include "proxy_tls.h"
#include "relay_peer.h"
#include "stall_detect.h"

static char g_pmain_unix[MAX_PATH_LEN];
static char g_net[MAX_NAME_LEN];
t_relay_way g_ways[way_nb] = { {.name = "doors_in"}, {.name = "doors_out"},
                               {.name = "web_in"}, {.name = "web_out"} };

/* Each connection takes 2 descriptors, these and those of the web port stay
   well under the 1024 of a process. Doorways ends a leg when the program of
   the guest is done: 30 s for its client to read the end. */
static t_relay_port g_doors = {.name = "doors", .most = 256,
                               .drain_max = 3000, .said_refused = 1,
                               .in = &g_ways[way_doors_in],
                               .out = &g_ways[way_doors_out]};

static void err_cb(int llid, int err, int from)
{
  relay_peer_broken(&g_doors, llid);
}

/* First byte: 0x16 is a tls client hello, 0xCA a clear cloonix frame. */
static int sniff_front(t_relay_peer *cur, int len, char *buf)
{
  cur->got_bytes = 1;
  if ((len <= 0) || ((buf[0] & 0xFF) != 0x16))
    return 0;
  cur->tls = proxy_tls_alloc(get_fd_with_llid(cur->llid_front));
  if (!cur->tls)
    {
    KERR("WARNING pmain: tls asked by the client and no certificate could "
         "be found or written here, the client will come back in clear");
    return -1;
    }
  return 0;
}

static void rx_cb(int llid, int len, char *buf)
{
  t_relay_peer *cur = relay_peer_find(&g_doors, llid);
  if (!cur)
    KERR("ERROR %d bytes on llid %d, which belongs to no relayed connection",
         len, llid);
  else if (llid == cur->llid_back)
    relay_peer_from_back(cur, len, buf);
  else if ((!cur->drain_beats) &&      /* else only its last bytes go out */
           (((!cur->got_bytes) && (sniff_front(cur, len, buf))) ||
            relay_peer_from_front(cur, len, buf)))
    relay_peer_broken(&g_doors, llid);
}

static void connect_from_pmain_tcp_client(int llid_listen, int llid_tcp_front)
{
  int llid_unix_back;
  if (!relay_peer_room(&g_doors))
    {
    msg_delete_channel(llid_tcp_front);
    return;
    }
  llid_unix_back = proxy_traf_unix_client(g_pmain_unix, err_cb, rx_cb);
  if (llid_unix_back == 0)
    {
    KERR("ERROR a client dropped, doorways does not answer: dead, or the "
         "net stops");
    msg_delete_channel(llid_tcp_front);
    }
  else
    {
    relay_peer_alloc(&g_doors, llid_tcp_front, llid_unix_back);
    msg_mngt_set_callbacks(llid_tcp_front, err_cb, rx_cb);
    channel_rx_local_flow_ctrl(llid_tcp_front, 0);
    channel_rx_local_flow_ctrl(llid_unix_back, 0);
    }
}

/* The clock of the start deadlines: monotonic, less the stalls of
   proxymous itself, so bytes it had no time to read judge no client. */
static t_stall g_peer_stall;
static long long g_peer_stalled_ms;

long long peer_clock_ms(void)
{
  return stall_now_ms() - g_peer_stalled_ms;
}

static void peer_clock_beat(void)
{
  if (!g_peer_stall.period_ms)
    stall_init(&g_peer_stall, 1000, PEER_START_S * 1000);
  g_peer_stalled_ms += stall_beat(&g_peer_stall);
}

/* each beat with traffic */
void set_config_flow_beat(void)
{
  relay_peer_beat(&g_doors);
}

/* Health line, every six seconds: two descriptors per live peer is normal. */
void set_config_second(void)
{
  static int count;
  static int hi_fd = -1, hi_nb = -1, quiet_beats;
  int nb, nb_fd = 0, new_high;
  DIR *d;
  struct dirent *e;
  peer_clock_beat();
  relay_peer_second(&g_doors);
  count += 1;
  if ((count % 6) != 0)
    return;
  nb = g_doors.nb + jsweb_relay_nb_peers();
  d = opendir("/proc/self/fd");
  if (d)
    {
    while ((e = readdir(d)) != NULL)
      if (e->d_name[0] != '.')
        nb_fd += 1;
    closedir(d);
    }
  new_high = (nb_fd > hi_fd);
  quiet_beats += 1;
  if ((new_high) || (quiet_beats >= 100))
    {
    KTRC("peers alive=%d (max %d), descriptors held=%d (max %d)%s",
         nb, (nb > hi_nb) ? nb : hi_nb, nb_fd, new_high ? nb_fd : hi_fd,
         new_high ? " NEW HIGH" : "");
    quiet_beats = 0;
    }
  if (new_high)
    hi_fd = nb_fd;
  if (nb > hi_nb)
    hi_nb = nb;
  if (nb_fd > (2 * nb) + 100)
    KERR("WARNING TOO MANY DESCRIPTORS: %d descriptors for %d peers "
         "(doors and web)",
         nb_fd, nb);
}

/* a client of this machine and of this user finds its net by its port */
static void name_by_port(char *pox, uint16_t pmain)
{
  char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/doors_%hu.sock", pox, pmain);
  if (symlink("proxy_pmain.sock", path) && (errno != EEXIST))
    KERR("WARNING %s not made, the clients of this machine take tcp: %s",
         path, strerror(errno));
}

int set_config(char *net, uint16_t pmain, uint16_t pjsweb, char *passwd)
{
  int result = -1;
  char *pox = get_proxyshare();
  set_cloonix_name(net);
  relay_stat_start(pox, "proxymous", g_ways, way_nb);
  memset(g_pmain_unix, 0, MAX_PATH_LEN);
  memset(g_net, 0, MAX_NAME_LEN);
  strncpy(g_net, net, MAX_NAME_LEN-1);
  snprintf(g_pmain_unix, MAX_PATH_LEN-1, "%s/proxy_pmain.sock", pox);
  if (proxy_tls_init())
    KERR("WARNING no certificate, the doors port %hu is plain only",
         pmain);
  if (!proxy_traf_tcp_server(pmain, connect_from_pmain_tcp_client))
    KERR("ERROR cannot listen to pmain port %hu", pmain);
  else if (jsweb_relay_init(pjsweb))
    KERR("ERROR cannot start jsweb relay port %hu", pjsweb);
  else
    {
    name_by_port(pox, pmain);
    result = 0;
    }
  return result;
}

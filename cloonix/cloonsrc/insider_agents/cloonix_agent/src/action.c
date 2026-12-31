/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>

#include "glob_common.h"
#include "commun.h"
#include "sock.h"
#include "nonblock.h"

#define MAX_FD_NUM 150
#define CLOWNIX_MAX_CHANNELS 10000
#define MAX_PIPE_NUM 30
/* Queued for the exec server: past PIPE_TX_HIGH the host is told xoff,
   under PIPE_TX_LOW xon; past PIPE_TX_CAP the pipe is closed. */
#define PIPE_TX_HIGH (1024 * 1024)
#define PIPE_TX_LOW  (256 * 1024)
#define PIPE_TX_CAP  (32 * 1024 * 1024)

static t_pipe_ctx *g_ctx[CLOWNIX_MAX_CHANNELS];
static t_pipe_ctx *g_fd_to_ctx[MAX_FD_NUM];
static t_pipe_ctx *g_head_ctx;
static int g_pipe_ctx_num;
/* the fix of the programs of the guest, sent to the host each second */
#define GPS_SENTENCE_MAX 120
static int g_fd_gps_from = -1;
static char g_rmc[GPS_SENTENCE_MAX];
static char g_gga[GPS_SENTENCE_MAX];

#define REBOOT_RESTART   LINUX_REBOOT_CMD_RESTART
#define REBOOT_POWER_OFF LINUX_REBOOT_CMD_POWER_OFF

static void free_ctx(int dido_llid);

static void tell_host_flow(t_pipe_ctx *dctx, int val)
{
  char buf[MAX_ASCII_LEN];
  int headsize = sock_header_get_size();
  char *txt = (val == header_val_xoff) ? "xoff" : "xon";
  strcpy(buf + headsize, txt);
  send_to_virtio(dctx->dido_llid, 0, 0, header_type_ctrl_agent, val,
                 strlen(txt) + 1, buf);
}

static void send_to_pipe(t_pipe_ctx *dctx, char *buf, int len)
{
  int q = nonblock_queued(dctx->fd);
  if (q + len > PIPE_TX_CAP)
    {
    KERR("WARNING byte pipe %d: %d bytes wait for the exec server, past the "
         "cap of %d, the pipe is closed", dctx->dido_llid, q, PIPE_TX_CAP);
    free_ctx(dctx->dido_llid);
    return;
    }
  nonblock_send(dctx->fd, buf, len);
  if ((!dctx->told_xoff) && (q + len > PIPE_TX_HIGH))
    {
    tell_host_flow(dctx, header_val_xoff);
    dctx->told_xoff = 1;
    }
}

/* 0 at the end of a session, -1 with nothing to read yet: the fd of one
   ended in this turn of select is taken by the next one */
static int receive_from_pipe(int fd, char *rx)
{
  int len = read(fd, rx, MAX_A2D_LEN - sock_header_get_size());
  if ((len == -1) && (errno != EAGAIN) && (errno != EINTR))
    {
    /* the exec server closed with data unread: the end of a session */
    if (errno != ECONNRESET)
      KERR("ERROR read of a session pipe: %s", strerror(errno));
    len = 0;
    }
  return len;
}

static void alloc_ctx(int dido_llid, int fd)
{
  t_pipe_ctx *dctx;
  if (g_fd_to_ctx[fd])
    KOUT("ERROR session %d: fd %d taken already", dido_llid, fd);
  dctx = (t_pipe_ctx *) malloc(sizeof(t_pipe_ctx));
  memset(dctx, 0, sizeof(t_pipe_ctx));
  dctx->dido_llid = dido_llid;
  dctx->fd = fd;
  nonblock_add_fd(dctx->fd);
  g_ctx[dido_llid] = dctx;
  g_fd_to_ctx[fd] = dctx;
  if (g_head_ctx)
    g_head_ctx->prev = dctx;
  dctx->next = g_head_ctx;
  g_head_ctx = dctx;
  g_pipe_ctx_num += 1;
}

static t_pipe_ctx *get_ctx(int dido_llid)
{
  if ((dido_llid <= 0) || (dido_llid >= CLOWNIX_MAX_CHANNELS))
    return NULL;
  return (g_ctx[dido_llid]);
}

static void free_ctx(int dido_llid)
{
  char buf[MAX_A2D_LEN];
  int headsize = sock_header_get_size();
  char *payload = buf + headsize;
  t_pipe_ctx *dctx = get_ctx(dido_llid);
  if (dctx)
    {
    memcpy(payload, LABREAK, strlen(LABREAK) + 1);
    send_to_virtio(dido_llid, 0, 0,
                   header_type_ctrl_agent, header_val_del_dido_llid,
                   strlen(LABREAK) + 1, buf);
    nonblock_del_fd(dctx->fd);
    close(dctx->fd);
    if (!g_fd_to_ctx[dctx->fd])
      KOUT("ERROR session %d: fd %d not recorded", dido_llid, dctx->fd);
    g_fd_to_ctx[dctx->fd] = NULL;
    g_ctx[dido_llid] = NULL;
    if (dctx->next)
      dctx->next->prev = dctx->prev;
    if (dctx->prev)
      dctx->prev->next = dctx->next;
    if (dctx == g_head_ctx)
      g_head_ctx = dctx->next;
    free(dctx);
    g_pipe_ctx_num -= 1;
    if (g_pipe_ctx_num < 0)
      KOUT("ERROR session count below zero");
    }
}

/* udp 127.0.0.1 AGENT_GPS_FROM_PORT, for the nmea of a program of the
   guest that knows where the machine is */
static void gps_from_open(void)
{
  struct sockaddr_in a;
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0)
    {
    KERR("WARNING gps: no udp socket for port %d: %s", AGENT_GPS_FROM_PORT,
         strerror(errno));
    return;
    }
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(AGENT_GPS_FROM_PORT);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, (struct sockaddr *) &a, sizeof(a)))
    {
    KERR("WARNING gps: udp %d not bound: %s, the fixes of the guest do not "
         "reach the map", AGENT_GPS_FROM_PORT, strerror(errno));
    close(fd);
    return;
    }
  g_fd_gps_from = fd;
}

/* a line that would come again each second: one a minute */
static int due(time_t *said)
{
  if (time(NULL) < *said)
    return 0;
  *said = time(NULL) + 60;
  return 1;
}

/* the last RMC and GGA of the datagrams, a line each */
static void gps_from_rx(void)
{
  static time_t said;
  char rx[1500], *line, *save = NULL;
  int i, len;
  for (i = 0; i < 16; i++)
    {
    len = recv(g_fd_gps_from, rx, sizeof(rx) - 1, 0);
    if (len <= 0)
      break;
    rx[len] = 0;
    for (line = strtok_r(rx, "\r\n", &save); line;
         line = strtok_r(NULL, "\r\n", &save))
      {
      if ((line[0] != '$') || (strlen(line) < 7))
        continue;
      if ((strlen(line) >= GPS_SENTENCE_MAX) || strchr(line, ' '))
        {
        if (due(&said))
          KERR("WARNING gps: a sentence on udp %d of %d bytes, %d at "
               "most and no space, dropped", AGENT_GPS_FROM_PORT,
               (int) strlen(line), GPS_SENTENCE_MAX - 1);
        continue;
        }
      if (!strncmp(line + 3, "RMC,", 4))
        strcpy(g_rmc, line);
      else if (!strncmp(line + 3, "GGA,", 4))
        strcpy(g_gga, line);
      }
    }
}

/* the RMC and GGA received since the last, once a second */
static void gps_from_tx(void)
{
  char buf[3 * GPS_SENTENCE_MAX + 128];
  int len, headsize = sock_header_get_size();
  if (((!g_rmc[0]) && (!g_gga[0])) || virtio_tx_high())
    return;
  len = snprintf(buf + headsize, sizeof(buf) - headsize, "%s%s%s", g_rmc,
                 (g_rmc[0] && g_gga[0]) ? " " : "", g_gga);
  send_to_virtio(0, 0, 0, header_type_ctrl, header_val_gps_from, len + 1,
                 buf);
  g_rmc[0] = 0;
  g_gga[0] = 0;
}

void action_events(fd_set *infd)
{
  static char buf[MAX_A2D_LEN];
  int len;
  t_pipe_ctx *tst_dctx, *next, *dctx = g_head_ctx;
  if ((g_fd_gps_from >= 0) && FD_ISSET(g_fd_gps_from, infd))
    gps_from_rx();
  while (dctx)
    {
    next = dctx->next;
    if (FD_ISSET(dctx->fd, infd))
      {
      tst_dctx = g_fd_to_ctx[dctx->fd];
      if (tst_dctx != dctx)
        KOUT("ERROR session fd %d: record %p, %p expected", dctx->fd, tst_dctx,
             dctx);
      len = receive_from_pipe(dctx->fd, buf + sock_header_get_size());
      if (len > 0)
        send_to_virtio(dctx->dido_llid, 0, 0, header_type_traffic,
                       header_val_none, len, buf);
      else if (len == 0)
        free_ctx(dctx->dido_llid);
      }
    dctx = next;
    }
}

/* A pipe is read while the host takes its bytes: not past the mark of the
   virtio port, not after an xoff of the host. */
void action_prepare_fd_set(fd_set *infd, fd_set *outfd, int virtio_full)
{
  t_pipe_ctx *dctx = g_head_ctx;
  if (g_fd_gps_from >= 0)
    FD_SET(g_fd_gps_from, infd);
  while (dctx)
    {
    if ((dctx->told_xoff) && (nonblock_queued(dctx->fd) < PIPE_TX_LOW))
      {
      tell_host_flow(dctx, header_val_xon);
      dctx->told_xoff = 0;
      }
    if ((!virtio_full) && (!dctx->host_xoff))
      FD_SET(dctx->fd, infd);
    nonblock_prepare_fd_set(dctx->fd, outfd);
    dctx = dctx->next;
    } 
}

int action_get_biggest_fd(void)
{
  int result = g_fd_gps_from;
  t_pipe_ctx *dctx = g_head_ctx;
  while (dctx)
    {
    if (dctx->fd > result)
      result = dctx->fd;
    dctx = dctx->next;
    }
  return result;
}

/* a reader that closed or reset its end; what it sent is dropped */
static int adsb_gone(int fd)
{
  char b[256];
  int i, r = 1;
  for (i = 0; (i < 16) && (r > 0); i++)
    r = recv(fd, b, sizeof(b), MSG_DONTWAIT);
  return (r == 0) || ((r < 0) && (errno != EAGAIN) && (errno != EWOULDBLOCK));
}

/* the squitters to tcp 127.0.0.1, connected again each second while
   nothing listens, at once for a reader gone; a reader behind is closed,
   its lines would be cut */
static void adsb_tx(char *out, int n)
{
  static int fd = -1, connecting;
  static time_t said;
  struct sockaddr_in a;
  struct pollfd p;
  int w, err = 0;
  socklen_t len = sizeof(err);
  if ((fd >= 0) && (!connecting) && adsb_gone(fd))
    {
    close(fd);
    fd = -1;
    }
  if (fd < 0)
    {
    fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
      {
      if (due(&said))
        KERR("WARNING adsb: no tcp socket: %s", strerror(errno));
      return;
      }
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(AGENT_ADSB_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    err = connect(fd, (struct sockaddr *) &a, sizeof(a)) ? errno : 0;
    connecting = (err == EINPROGRESS);
    }
  if (connecting)
    {
    p.fd = fd;
    p.events = POLLOUT;
    if (poll(&p, 1, 0) <= 0)
      return;
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
    connecting = 0;
    }
  w = err ? 0 : send(fd, out, n, MSG_DONTWAIT | MSG_NOSIGNAL);
  if (w == n)
    return;
  if (w < 0)
    err = errno;
  /* nothing listens, a reader gone: no fault */
  if ((err != ECONNREFUSED) && (err != EPIPE) && (err != ECONNRESET) &&
      due(&said))
    KERR("WARNING adsb: tcp %d: %s, closed", AGENT_ADSB_PORT,
         ((!err) || (err == EAGAIN)) ? "its reader is behind" : strerror(err));
  close(fd);
  fd = -1;
}

/* the sentences, a space between two, a line each on udp 127.0.0.1; the
   squitters, *<hex>;, to adsb_tx */
static void gps_tx(int len, char *rx)
{
  static int fd = -1;
  static char in[MAX_A2D_LEN], out[MAX_A2D_LEN], sq[MAX_A2D_LEN];
  static time_t said;
  struct sockaddr_in a;
  char *tok, *save = NULL;
  int n = 0, k = 0, l, lost = 0;
  snprintf(in, sizeof(in), "%.*s", len, rx);
  for (tok = strtok_r(in, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    {
    l = strlen(tok);
    if ((tok[0] == '*') && (k + l + 1 < MAX_A2D_LEN))
      k += sprintf(sq + k, "%s\n", tok);
    else if ((tok[0] != '*') && (n + l + 4 < MAX_A2D_LEN))
      n += sprintf(out + n, "%s\r\n", tok);
    else
      lost += 1;
    }
  if (lost && due(&said))
    KERR("WARNING gps: %d words past %d bytes dropped", lost, MAX_A2D_LEN);
  if (k)
    adsb_tx(sq, k);
  if (!n)
    return;
  if (fd < 0)
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    {
    KERR("WARNING gps: no udp socket: %s", strerror(errno));
    return;
    }
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(AGENT_GPS_PORT);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if ((sendto(fd, out, n, MSG_DONTWAIT, (struct sockaddr *) &a,
              sizeof(a)) < 0) && (errno != ECONNREFUSED))
    KERR("WARNING gps: udp %d not sent: %s", AGENT_GPS_PORT, strerror(errno));
}

static void helper_rx_virtio_nodido_llid(int type, int val, int len, char *rx)
{
  char buf[MAX_A2D_LEN];
  unsigned int val_id;
  if (type == header_type_ctrl)
    {
    switch (val)
      {
      case header_val_ping:
        if (scan_numbers(rx, LAPING, &val_id))
          {
          memcpy(buf + sock_header_get_size(), rx, len);
          send_to_virtio(0, 0, 0, header_type_ctrl,
                         header_val_ping, len, buf);
          }
        else
          KERR("ERROR ping unreadable: %.100s", rx);
        break;
      case header_val_gps:
        gps_tx(len, rx);
        break;

      default:
        KERR("ERROR control val %d unknown", val);
        break;
      }
    }
  else if (type == header_type_wifi_ctrl)
    wifi_rx_host_ctrl(val, len, rx);
  else if (type == header_type_wifi_frame)
    wifi_rx_host_frame(len, rx);
  else if (type == header_type_bt_ctrl)
    bt_rx_host_ctrl(val, len, rx);
  else if (type == header_type_bt_frame)
    bt_rx_host_frame(len, rx);
  else
    KERR("ERROR message type %d val %d unknown", type, val);
}

static void helper_rx_virtio_noctx(int dido_llid, int type, int val, char *rx)
{
  char buf[MAX_A2D_LEN];
  int headsize = sock_header_get_size();
  char *payload = buf + headsize;
  int fd;
  if ((type == header_type_ctrl_agent) && (val == header_val_add_dido_llid))
    {
    /* a refusal is the answer that is not DBSSH_SERV_DOORS_RESP, its
       reason in a KERR here */
    if ((dido_llid <= 0) || (dido_llid >= CLOWNIX_MAX_CHANNELS))
      KERR("WARNING a byte pipe numbered %d, out of range", dido_llid);
    else if (g_pipe_ctx_num >= MAX_PIPE_NUM)
      {
      KERR("WARNING byte pipe %d refused: %d open already, the most",
           dido_llid, MAX_PIPE_NUM);
      snprintf(payload, MAX_ASCII_LEN-1, "REFUSED %d byte pipes open "
               "already, the most", MAX_PIPE_NUM);
      send_to_virtio(dido_llid, 0, 0, header_type_ctrl_agent,
                     header_val_add_dido_llid, strlen(payload) + 1, buf);
      }
    else if (strncmp(rx, DBSSH_SERV_DOORS_REQ,
                     strcspn(DBSSH_SERV_DOORS_REQ, "%")))
      KERR("WARNING a byte pipe asked with %.100s", rx);
    else
      {
      fd = sock_client_unix(UNIX_CXP_SOCK);
      if ((fd <= 0) || (fd >= MAX_FD_NUM))
        {
        if (fd > 0)
          close(fd);
        KERR("WARNING byte pipe %d refused: no exec server on %s (fd %d)",
             dido_llid, UNIX_CXP_SOCK, fd);
        snprintf(payload, MAX_ASCII_LEN-1, "REFUSED no exec server on %s "
                 "(fd %d)", UNIX_CXP_SOCK, fd);
        send_to_virtio(dido_llid, 0, 0, header_type_ctrl_agent,
                       header_val_add_dido_llid, strlen(payload) + 1, buf);
        }
      else 
        {
        alloc_ctx(dido_llid, fd);
        snprintf(payload, MAX_ASCII_LEN-1, DBSSH_SERV_DOORS_RESP); 
        send_to_virtio(dido_llid, 0, 0, header_type_ctrl_agent,
                       header_val_add_dido_llid, strlen(payload) + 1, buf);
        }
      }
    }
  else if ((type==header_type_ctrl_agent) && (val==header_val_del_dido_llid))
    {
    }
  else if ((type==header_type_ctrl_agent) && (val==header_val_ack))
    {
    }
}

void action_rx_virtio(int dido_llid, int vwifi_base, int vwifi_cid,
                      int type, int val, int len, char *rx)
{
  t_pipe_ctx *dctx;
  if (!dido_llid) 
    helper_rx_virtio_nodido_llid(type, val, len, rx);
  else
    {
    dctx = get_ctx(dido_llid);
    if (!dctx)
      helper_rx_virtio_noctx(dido_llid, type, val, rx);
    else
      {
      if (type == header_type_traffic)
        {
        if (val == header_val_none)
          send_to_pipe(dctx, rx, len);
        else
          KERR("ERROR session %d: traffic val %d unknown", dido_llid, val);
        }
      else if (type == header_type_ctrl_agent)
        {
        if (val == header_val_del_dido_llid)
          free_ctx(dido_llid);
        else if (val == header_val_xoff)
          dctx->host_xoff = 1;
        else if (val == header_val_xon)
          dctx->host_xoff = 0;
        else
          KERR("ERROR session %d: control val %d unknown", dido_llid, val);
        }
      else
        KERR("ERROR session %d: message type %d val %d unknown", dido_llid,
             type, val);
      }
    }
}

void action_heartbeat(int cur_sec)
{
  gps_from_tx();
}

void action_init(void)
{
  gps_from_open();
}


/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */

#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <signal.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/sockios.h>
#include "io_clownix.h"
#include "channel.h"
#include "msg_layer.h"
#include "doorways_sock.h"
#include "util_sock.h"
#include "hmac_cipher.h"
#include "rx_pktbuf.h"

#define MAX_TOT_LEN_WARNING_DOORWAYS_Q 100000000
#define MAX_TOT_LEN_DOORWAYS_Q         500000000
#define MAX_TOT_LEN_DOORWAYS_SOCK_Q     50000000

/* a peer that shows no frame of the password in that time is closed */
#define FIRST_FRAME_MS 30000

static int g_to_exit;

typedef struct t_rx_pktdoors
{
  char doors_bufraw[MAX_DOORWAYS_BUF_LEN];
  int  offset;
  int  idx_hmac;
  int  tid;
  int  paylen;
  int  head_doors_type;
  int  val;
  int  nb_pkt_rx;
  char *payload;
} t_rx_pktdoors;

typedef struct t_llid
{
  int  llid;
  int  register_listen_llid;
  int  fd;
  char fct[MAX_NAME_LEN];
  t_rx_pktdoors rx_pktdoors;
  int  doors_type;
  int  nb_pkt_tx;
  char passwd[MSG_DIGEST_LEN];
  t_doorways_llid cb_llid;
  t_doorways_end cb_end;
  t_doorways_rx cb_rx;
  /* a peer of the server, 0 once a frame passed the hmac */
  uint64_t born_ms;
  /* its frames are not signed, DOORS_UNSIGNED */
  int bare;
} t_llid;

static t_llid *g_llid_data[CLOWNIX_MAX_CHANNELS];
static int g_max_tx_sock_queue_len_reached;
static int g_max_tx_doorway_queue_len_reached;
static int g_init_done;

static void fct_10_sec_timeout(void *data)
{
  if (g_max_tx_sock_queue_len_reached)
    {
    KERR("WARNING socket tx queue at its maximum %d time(s) in 10 s",
         g_max_tx_sock_queue_len_reached);
    g_max_tx_sock_queue_len_reached = 0;
    }
  if (g_max_tx_doorway_queue_len_reached)
    {
    KERR("WARNING doorway tx queue at its maximum %d time(s) in 10 s",
         g_max_tx_doorway_queue_len_reached);
    g_max_tx_doorway_queue_len_reached = 0;
    }

  clownix_timeout_every(1000, fct_10_sec_timeout, NULL);
}

static void fct_stop_writing_timeout(void *data)
{
  unsigned long ul_llid = (unsigned long) data;
  channel_tx_local_flow_ctrl((int) ul_llid, 0);
}

static int max_tx_sock_queue_len_reached(int llid, int cidx, int fd)
{
  t_llid *lid = g_llid_data[llid];
  int used, max_reached = 0;
  unsigned long ul_llid = llid;
  if (!lid)
    KERR("ERROR llid %d has no record", llid);
  else
    {
    if (ioctl(fd, SIOCOUTQ, &used))
      KERR("ERROR SIOCOUTQ on llid %d: %s", llid, strerror(errno));
    else
      {
      if (used > MAX_TOT_LEN_DOORWAYS_SOCK_Q) 
        {
        KERR("WARNING llid %d: %d bytes queued in its socket, above %d, flow control on",
             llid, used, MAX_TOT_LEN_DOORWAYS_SOCK_Q);
        channel_tx_local_flow_ctrl(llid, 1);
        clownix_timeout_add(2, fct_stop_writing_timeout,
                            (void *) ul_llid,NULL,NULL);
        g_max_tx_sock_queue_len_reached += 1;
        max_reached = 1;
        }
      }
    }
  return max_reached;
}

static int tst_port(char *str_port, int *port)
{
  int result = 0;
  unsigned long val;
  char *endptr;
  val = strtoul(str_port, &endptr, 10);
  if ((endptr == NULL)||(endptr[0] != 0))
    result = -1;
  else
    {
    if ((val < 1) || (val > 65535))
      result = -1;
    *port = (int) val;
    }
  return result;
}

static int get_ip_and_port(char *doors, uint32_t *ip, int *port)
{
  int result;
  char *ptr_ip, *ptr_port;
  ptr_ip = doors;
  ptr_port = strchr(doors, ':');
  if (!ptr_port)
    return -1;
  *ptr_port = 0;
  ptr_port++;
  if (ip_string_to_int (ip, ptr_ip))
    result = -1;
  else
    result = tst_port(ptr_port, port);
  return result;
}

void doorways_sock_address_detect(char *doors_client_addr,
                                  uint32_t *ip, int *port)
{
  char doors[MAX_PATH_LEN];
  struct stat stat_file;
  if (strlen(doors_client_addr) >= MAX_PATH_LEN)
    KOUT("ERROR doors address of %d chars, too long",
         (int) strlen(doors_client_addr));
  memset(doors, 0, MAX_PATH_LEN);
  *ip = 0;
  *port = 0;
  strncpy(doors, doors_client_addr, MAX_PATH_LEN-1);
  if (strchr(doors, ':'))
    {
    if (get_ip_and_port(doors, ip, port))
      KOUT("ERROR %s bad ip:port address", doors);
    }
  else if (!stat(doors_client_addr, &stat_file))
    {
    if (!S_ISSOCK(stat_file.st_mode))
      KOUT("ERROR %s not unix socket address", doors);
    }
  else
    KOUT("ERROR %s bad ip:port or not found unix socket address", doors);
}

static void clean_llid(int llid)
{
  t_llid *lid = g_llid_data[llid];
  if (lid)
    {
    g_llid_data[llid] = NULL;
    if (!lid->cb_end)
      KOUT("ERROR llid %d of type %d has no end callback", llid,
           lid->doors_type);
    lid->cb_end(llid);
    clownix_free(lid, __FUNCTION__);
    }
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (g_to_exit)
    exit(0);
}

void called_from_channel_free_llid(int llid)
{
  t_llid *lid = g_llid_data[llid];
  if (lid)
    {
    clean_llid(llid);
    }
}

static t_llid *alloc_llid(int doors_type, int llid, int fd, char *fct)
{
  int cidx;
  t_data_channel *dchan;
  if (!doors_type)
    KOUT("ERROR %s: llid %d given no doors type", fct, llid);
  if (g_llid_data[llid])
    KOUT("ERROR %s: llid %d already holds a record of %s", fct, llid,
         g_llid_data[llid]->fct);
  g_llid_data[llid] = (t_llid *) clownix_malloc(sizeof(t_llid), 9);
  memset(g_llid_data[llid], 0, sizeof(t_llid));
  g_llid_data[llid]->doors_type = doors_type;
  g_llid_data[llid]->llid = llid;
  g_llid_data[llid]->fd = fd;
  strncpy(g_llid_data[llid]->fct, fct, MAX_NAME_LEN - 1);
  cidx = channel_check_llid(llid, __FUNCTION__);
  dchan = get_dchan(cidx);
  memset(dchan, 0, sizeof(t_data_channel));
  dchan->decoding_state = rx_type_doorways;
  dchan->llid = llid;
  dchan->fd = fd;
  dchan->is_stream = tx_fd_is_stream(fd);
  return (g_llid_data[llid]);
}

static void set_hmac_password(int i, char *tx, int len, char *payload)
{
  int j, idx = i;
  char *md = compute_msg_digest(len, payload);
  for (j=0; j<MSG_DIGEST_LEN; j++)
    tx[idx++] = md[j];  
}

static int check_hmac_password(int i, char *rx, int len, char *payload)
{
  int j, diff = 0;
  char *md = compute_msg_digest(len, payload);
  for (j=0; j<MSG_DIGEST_LEN; j++)
    diff |= (rx[i+j] ^ md[j]) & 0xFF;
  if (diff)
    return -1;
  return 0;
}

/* where its hmac goes */
static int local_header_set_info(char *tx, int llid,
                                 int len, int type, int val,
                                 int nb_pkt, char **ntx)
{
  int idx_hmac, i = 0;

  tx[i++] = 0xCA & 0xFF;
  tx[i++] = 0xFE & 0xFF;
  
  tx[i++] = ((llid & 0xFF00) >> 8) & 0xFF;
  tx[i++] = llid & 0xFF;
  tx[i++] = ((len & 0xFF000000) >> 24) & 0xFF;
  tx[i++] = ((len & 0xFF0000) >> 16) & 0xFF;
  tx[i++] = ((len & 0xFF00) >> 8) & 0xFF;
  tx[i++] = len & 0xFF;
  tx[i++] = ((type & 0xFF00) >> 8) & 0xFF;
  tx[i++] = type & 0xFF;
  tx[i++] = ((val & 0xFF00) >> 8) & 0xFF;
  tx[i++] = val & 0xFF;
  tx[i++] = ((nb_pkt & 0xFF00) >> 8) & 0xFF;
  tx[i++] = nb_pkt & 0xFF;
  idx_hmac = i;
  i += MSG_DIGEST_LEN;
  tx[i++] = 0xDE & 0xFF;
  tx[i++] = 0xCA & 0xFF;

  *ntx = &(tx[i++]);
  return idx_hmac;
}

static int local_header_get_info(char *rx, int *llid, int *len, int *type,
                                 int *val, int *nb_pkt, char **nrx)
{
  int idx_hmac, i = 0, result=0;
  /* Not a doorways frame: the reader closes and tells, once. */
  if ((rx[i++] & 0xFF) != 0xCA)
    result = -1;
  else if ((rx[i++] & 0xFF) != 0xFE)
    result = -1;
  else
    {
    *llid = ((rx[i] & 0xFF) << 8) + (rx[i+1] & 0xFF);
    i += 2;
    /* past INT_MAX it turns negative, a length the reader refuses */
    *len = (int) (((uint32_t) (rx[i] & 0xFF) << 24) |
                  ((uint32_t) (rx[i+1] & 0xFF) << 16) |
                  ((uint32_t) (rx[i+2] & 0xFF) << 8) |
                  (uint32_t) (rx[i+3] & 0xFF));
    i += 4;
    *type = ((rx[i] & 0xFF) << 8) + (rx[i+1] & 0xFF);
    i += 2;
    *val  = ((rx[i] & 0xFF) << 8) + (rx[i+1] & 0xFF);
    i += 2;
    *nb_pkt  = ((rx[i] & 0xFF) << 8) + (rx[i+1] & 0xFF);
    i += 2;
    idx_hmac = i;
    i += MSG_DIGEST_LEN;
    if ((rx[i++] & 0xFF) != 0xDE)
      {
      KERR("ERROR doorways frame: byte %02X where a marker was expected", rx[i-1] & 0xFF);
      result = -1; 
      }
    else if ((rx[i++] & 0xFF) != 0xCA)
      {
      KERR("ERROR doorways frame: byte %02X where a marker was expected", rx[i-1] & 0xFF);
      result = -1; 
      }
    else
      {
      result = idx_hmac;
      *nrx  = &(rx[i++]);
      }
    }
  return result;
}

static void err_listen_cb(int llid, int err, int from)
{
  KOUT("ERROR doors listener llid %d failed, error %d", llid, err);
}

static void err_cb(int llid, int err, int from)
{
  clean_llid(llid);
}

static char *peer_of(int fd);

/* A peer gone in the middle of a frame says so. */
static void cut_frame_said(int llid)
{
  t_llid *lid = g_llid_data[llid];
  if ((lid) && (lid->rx_pktdoors.offset))
    KERR("WARNING llid %d from %s: gone after %d bytes of a frame not "
         "complete", llid, peer_of(lid->fd), lid->rx_pktdoors.offset);
}

static void cli_err_cb(int llid, int err, int from)
{
  cut_frame_said(llid);
  clean_llid(llid);
}

static void tx_err_cb(int llid, int err, int from)
{
  clean_llid(llid);
}

static int tx_cb(int llid, int fd)
{
  int cidx, result, correct_send, total_correct_send = 0;
  t_data_channel *dchan;
  t_llid *lid = g_llid_data[llid];
  if (!lid)
    KERR("ERROR a write on llid %d, which has no doors record", llid);
  else
    {
    if (lid->fd != fd)
      KOUT("ERROR a write on fd %d for llid %d, whose fd is %d", fd, llid,
           lid->fd);
    cidx = channel_check_llid(llid, __FUNCTION__);
    if (cidx == 0)
      KERR("ERROR a write on llid %d, which has no channel", llid);
    else
      {
      dchan = get_dchan(cidx);
      if (dchan->llid !=  llid)
        KOUT("ERROR a write on llid %d fd %d, channel %d holds llid %d fd %d",
             llid, fd, cidx, dchan->llid, dchan->fd);
      if (dchan->fd !=  fd)
        KOUT("ERROR a write on fd %d for llid %d, whose channel fd is %d", fd,
             llid, dchan->fd);
      if (channel_get_tx_queue_len(llid))
        {
        if (!dchan->tx)
          KOUT("ERROR llid %d is writable and has no tx", llid);
        do
          {
          if (max_tx_sock_queue_len_reached(llid, cidx, fd))
            result = 0;
          else
            {
            result = tx_try_send(dchan, cidx, &correct_send, tx_err_cb);
            total_correct_send += correct_send;
            }
          } while (result == 1);
        }
      }
    }
  return total_correct_send;
}

static void rx_pktdoors_reset(t_rx_pktdoors *rx)
{
  rx->offset = 0;
  rx->paylen = 0;
  rx->payload = NULL;
  rx->tid = 0;
  rx->head_doors_type = 0;
  rx->val = 0;
}

static int rx_pktdoors_get_paylen(t_rx_pktdoors *rx_pktdoors, char *why)
{
  int nb_pkt, result = 0;
  rx_pktdoors->idx_hmac = local_header_get_info(rx_pktdoors->doors_bufraw, 
                                                &(rx_pktdoors->tid),
                                                &(rx_pktdoors->paylen),
                                                &(rx_pktdoors->head_doors_type),
                                                &(rx_pktdoors->val), 
                                                &(nb_pkt),
                                                &(rx_pktdoors->payload));
  /* The header is read before the hmac is checked: a length the buffer
     cannot hold is the mark of a bad frame, and closes the connection. */
  if ((rx_pktdoors->idx_hmac != -1) &&
      ((rx_pktdoors->paylen <= 0) ||
       (rx_pktdoors->paylen > MAX_DOORWAYS_BUF_LEN - doorways_header_size())))
    {
    snprintf(why, MAX_PATH_LEN-1, "a frame of payload length %d",
             rx_pktdoors->paylen);
    rx_pktdoors->idx_hmac = -1;
    }
  if (rx_pktdoors->idx_hmac == -1)
    {
    result = -1;
    rx_pktdoors_reset(rx_pktdoors);
    }
  else
    {
    if ((nb_pkt-1) != rx_pktdoors->nb_pkt_rx)
      {
      snprintf(why, MAX_PATH_LEN-1, "frame number %d after %d",
               nb_pkt, rx_pktdoors->nb_pkt_rx);
      result = -1;
      }
    if (nb_pkt == 0xFFFF)
      rx_pktdoors->nb_pkt_rx = 0;
    else
      rx_pktdoors->nb_pkt_rx = nb_pkt;
    }
  return result;
}

static int asks_unsigned(t_rx_pktdoors *rx)
{
  int n = sizeof(DOORS_UNSIGNED) - 1;
  return ((rx->val == doors_val_init_link) && (rx->paylen > n) &&
          (!memcmp(rx->payload + rx->paylen - n, DOORS_UNSIGNED, n)));
}

/* 1 when the frame closed its own connection: lid is freed */
static int rx_pktdoors_process(t_llid *lid, t_rx_pktdoors *rx_pktdoors,
                               char *why)
{
  int headsize = doorways_header_size();
  int llid = lid->llid, result = 0;
  if (!lid->cb_rx)
    KOUT("ERROR llid %d has no rx callback", lid->llid);
  if (rx_pktdoors->idx_hmac != 14)
    KOUT("ERROR the hmac of a doors frame at %d, 14 expected",
         rx_pktdoors->idx_hmac);
  if (!rx_pktdoors->payload)
    KOUT("ERROR a doors frame with no payload");
  cipher_change_key(lid->passwd);
  if ((!lid->bare) &&
      check_hmac_password(rx_pktdoors->idx_hmac, rx_pktdoors->doors_bufraw,
                          rx_pktdoors->paylen, rx_pktdoors->payload))
    {
    snprintf(why, MAX_PATH_LEN-1, "a frame failed the hmac, wrong password");
    result = -1;
    }
  else
    {
    if (lid->born_ms)
      lid->bare = asks_unsigned(rx_pktdoors);
    lid->born_ms = 0;
    lid->cb_rx(lid->llid, rx_pktdoors->tid,
               headsize + rx_pktdoors->paylen, rx_pktdoors->doors_bufraw, 
               rx_pktdoors->head_doors_type, rx_pktdoors->val,
               rx_pktdoors->paylen, rx_pktdoors->payload);
    if (g_llid_data[llid] != lid)
      return 1;
    }
  rx_pktdoors_reset(rx_pktdoors);
  return result;
}

static int rx_doorways(t_llid *lid, int len, char *buf, char *why)
{
  t_rx_pktdoors *rx = &(lid->rx_pktdoors);
  int res, in_head, left = len, headsize = doorways_header_size();
  while (left)
    {
    in_head = (rx->offset < headsize);
    if (!rx_fill(rx->doors_bufraw, headsize + (in_head ? 0 : rx->paylen),
                 &(rx->offset), buf + len - left, &left))
      break;
    res = in_head ? rx_pktdoors_get_paylen(rx, why) :
                    rx_pktdoors_process(lid, rx, why);
    if (res)
      return (res < 0) ? -1 : 0;
    }
  return 0;
}

/* "<address>:<port>" of a tcp peer, "a local peer" on a unix socket */
static char *peer_of(int fd)
{
  static char peer[INET6_ADDRSTRLEN + 8];
  struct sockaddr_storage sa;
  socklen_t len = sizeof(sa);
  char host[INET6_ADDRSTRLEN];
  void *addr = NULL;
  int port = 0;
  snprintf(peer, sizeof(peer), "a local peer");
  if (!getpeername(fd, (struct sockaddr *) &sa, &len))
    {
    if (sa.ss_family == AF_INET)
      {
      addr = &(((struct sockaddr_in *) &sa)->sin_addr);
      port = ntohs(((struct sockaddr_in *) &sa)->sin_port);
      }
    else if (sa.ss_family == AF_INET6)
      {
      addr = &(((struct sockaddr_in6 *) &sa)->sin6_addr);
      port = ntohs(((struct sockaddr_in6 *) &sa)->sin6_port);
      }
    if ((addr) && (inet_ntop(sa.ss_family, addr, host, sizeof(host))))
      snprintf(peer, sizeof(peer), "%s:%d", host, port);
    }
  return peer;
}

char *doorways_peer(int llid)
{
  int fd = get_fd_with_llid(llid);
  return (fd < 0) ? "a peer gone" : peer_of(fd);
}

static int rx_cb(int llid, int fd)
{
  int result = -1;
  char buf[MAX_DOORWAYS_BUF_LEN];
  char why[MAX_PATH_LEN];
  t_llid *lid = g_llid_data[llid];
  if (!lid)
    KERR("ERROR llid %d: data on fd %d of a connection with no record",
         llid, fd);
  else
    {
    if (lid->fd != fd)
      KOUT("ERROR llid %d: data on fd %d, its fd is %d", llid, fd, lid->fd);
    result = util_read(buf, MAX_DOORWAYS_BUF_LEN, fd);
    if (result < 0)
      {
      result = 0;
      cut_frame_said(llid);
      clean_llid(llid);
      }
    else 
      {
      snprintf(why, MAX_PATH_LEN-1, "%d bytes that are not a doorways frame",
               result);
      if (rx_doorways(lid, result, buf, why))
        {
        KERR("WARNING llid %d from %s: %s, closed", llid, peer_of(fd), why);
        clean_llid(llid);
        }
      }
    }
  return result;
}

static void timer_first_frame(void *data)
{
  int llid = (int) (unsigned long) data;
  t_llid *lid = g_llid_data[llid];
  if (lid && lid->born_ms &&
      (cloonix_get_msec() - lid->born_ms >= FIRST_FRAME_MS))
    {
    KERR("WARNING llid %d from %s: no frame with the password in %d s, "
         "closed", llid, peer_of(lid->fd), FIRST_FRAME_MS / 1000);
    clean_llid(llid);
    }
}

static int server_new_connect_from_client(int id, int fd)
{
  int fd_new, llid;
  char *little_name;
  t_llid *listen_lid = g_llid_data[id];
  t_llid *lid;
  if (!listen_lid)
    KERR("ERROR listen llid %d has no record", id);
  else
    {
    if (listen_lid->fd != fd)
      KOUT("ERROR a connection on fd %d of listener llid %d, whose fd is %d",
           fd, id, listen_lid->fd);
    util_fd_accept(fd, &fd_new, __FUNCTION__);
    if (fd_new > 0)
      {
      little_name = channel_get_little_name(id);
      llid = channel_create(fd_new, kind_server_doors, little_name, rx_cb,
                            tx_cb, cli_err_cb);
      if (!llid)
        KOUT("ERROR no channel for the doors connection on llid %d", id);
      lid = alloc_llid(doors_type_server, llid, fd_new, (char *)__FUNCTION__);
      lid->cb_end = listen_lid->cb_end;
      lid->cb_rx = listen_lid->cb_rx;
      strncpy(lid->passwd, listen_lid->passwd, MSG_DIGEST_LEN-1);
      if (!listen_lid->cb_llid)
        KOUT("ERROR doors listener llid %d has no connect callback", id);
      lid->born_ms = cloonix_get_msec();
      clownix_timeout_add(FIRST_FRAME_MS / 10 + 10, timer_first_frame,
                          (void *) (unsigned long) llid, NULL, NULL);
      listen_lid->cb_llid(listen_lid->register_listen_llid, llid);
      }
    }
  return 0;
}

int doorways_header_size(void)
{
  return 16 + MSG_DIGEST_LEN ;
}

static int register_listen_fd(int fd, char *passwd, t_doorways_llid cb_llid,
                              t_doorways_end cb_end, t_doorways_rx cb_rx)
{
  int llid;
  const char *fct = __FUNCTION__;
  t_llid *listen_lid;
  llid = channel_create(fd, kind_simple_watch, "doorway_serv",
                        server_new_connect_from_client, NULL, err_listen_cb);
  if (!llid)
    KOUT("ERROR no channel for the doors listener of fd %d", fd);
  listen_lid = alloc_llid(doors_type_listen_server, llid, fd, (char *) fct);
  listen_lid->register_listen_llid = llid;
  listen_lid->cb_llid = cb_llid;
  listen_lid->cb_end = cb_end;
  listen_lid->cb_rx = cb_rx;
  strncpy(listen_lid->passwd, passwd, MSG_DIGEST_LEN-1);
  return llid;
}

void doorways_sock_server(char *net_name, char *passwd, 
                         t_doorways_llid cb_llid, t_doorways_end cb_end,
                         t_doorways_rx cb_rx)
{
  int listen_fd;
  char unix_path[MAX_PATH_LEN];
  if (g_init_done != 777)
    KOUT("ERROR doorways_sock_init was not called");
  memset(unix_path, 0, MAX_PATH_LEN);
  snprintf(unix_path, MAX_PATH_LEN-1, "%s_%s/proxy_pmain.sock",
                                      PROXYSHARE_IN, net_name);
  listen_fd = util_socket_listen_unix(unix_path);
  if (listen_fd < 0)
    KERR("ERROR no listen on %s: %s", unix_path, strerror(errno));
  else
    register_listen_fd(listen_fd, passwd, cb_llid, cb_end, cb_rx);
}

static void doorways_connect_error(int llid, int err, int from)
{
  int fd;
  if (msg_exist_channel(llid))
    {
    fd = get_fd_with_llid(llid);
    channel_delete(llid);
    if (fd != -1)
      close(fd);
    }
}

int doorways_sock_client_unix_start(char *sock_path, t_fd_event conn_rx)
{
  int fd, llid = 0;
  if (g_init_done != 777)
    KOUT("ERROR doorways_sock_init was not called");
  if (!util_nonblock_client_socket_unix(sock_path, &fd))
    {
    llid = channel_create(fd, kind_simple_watch_connect, "connect_wait",
                          conn_rx, conn_rx, doorways_connect_error);
    if (!llid)
      KOUT("ERROR no channel for the doors client of %s", sock_path);
    }
  return llid;
}

int doorways_sock_client_inet_start(uint32_t ip, int port, t_fd_event conn_rx)
{
  int fd, llid = 0;
  if (g_init_done != 777)
    KOUT("ERROR doorways_sock_init was not called");
  fd = util_nonblock_client_socket_inet(ip, port);
  if (fd != -1)
    {
    llid = channel_create(fd, kind_simple_watch_connect, "connect_wait",
                          conn_rx, conn_rx, doorways_connect_error);
    if (!llid)
      KOUT("ERROR no channel for the doors client of %X:%d", ip, port);
    }
  return llid;
}

void doorways_sock_client_inet_delete(int llid)
{
  int fd, connect_wait;
  if (msg_exist_channel(llid))
    {
    fd = get_fd_with_llid(llid);
    connect_wait = channel_is_connect_wait(llid);
    channel_delete(llid);
    if ((connect_wait) && (fd >= 0))
      close(fd);
    }
}

int doorways_sock_client_inet_end(int type, int llid, int fd, 
                                  char *passwd,
                                  t_doorways_end cb_end,
                                  t_doorways_rx cb_rx)
{
  t_llid *lid;
  int err = 0, result = 0;
  unsigned int len = sizeof(err);

  if (!msg_exist_channel(llid))
    KERR("ERROR the connect of llid %d (fd %d) ended with no channel", llid,
         fd);
  else
    {
    channel_delete(llid); 
    if (!getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len))
      {
      if (err == 0)
        {
        result = channel_create(fd, kind_client, "doorways_cli", rx_cb,
                                tx_cb, err_cb);
        if (!result)
          KOUT("ERROR no channel for the doors client of fd %d", fd);
        lid = alloc_llid(type, result, fd, (char *) __FUNCTION__);
        lid->cb_end = cb_end;
        lid->cb_rx = cb_rx;
        strncpy(lid->passwd, passwd, MSG_DIGEST_LEN-1);
        }
      else
        {
        KERR("ERROR the doors client of llid %d did not connect: %s", llid,
             strerror(err));
        util_free_fd(fd);
        }
      }
    else
      {
      KERR("ERROR the doors client of llid %d: SO_ERROR: %s", llid,
           strerror(errno));
      util_free_fd(fd);
      }
    }
  return result;
}

static void doorways_tx_append(t_llid *lid, int cidx, t_data_channel *dchan,
                               int tid, int type, int val, int len, char *buf)
{
  char *payload;
  int idx_hmac, headsize = doorways_header_size();
  int tot_len = len + headsize;
  if (lid->nb_pkt_tx == 0xFFFF) 
    lid->nb_pkt_tx = 1; 
  else
    lid->nb_pkt_tx += 1; 
  idx_hmac = local_header_set_info(buf, tid, len, type, val, lid->nb_pkt_tx,
                                   &payload);
  if (payload != buf + headsize)
    KOUT("ERROR the payload is not after the doors header");
  if (!lid->bare)
    {
    cipher_change_key(lid->passwd);
    set_hmac_password(idx_hmac, buf, len, payload);
    }
  tx_queue(dchan, tot_len, buf);
}

static char *convert_and_copy(char *buf, int len)
{
  int headsize = doorways_header_size();
  char *msg_buf = (char *) clownix_malloc(len + headsize, 9);
  memset(msg_buf, 0, headsize);
  memcpy(msg_buf+headsize, buf, len);
  return msg_buf;
}

static void doorways_tx_split(t_llid *lid, int cidx, t_data_channel *dchan,
                              int tid, int type, int val, int len, char *buf)
{
  int headsize = doorways_header_size();
  int len_max = MAX_DOORWAYS_BUF_LEN - headsize;
  int len_left = len;
  int len_done = 0;
  char *msg_buf;
  while(len_left)
    {
    if (len_left <= len_max)
      {
      msg_buf = convert_and_copy(buf+len_done, len_left);
      doorways_tx_append(lid,cidx,dchan,tid,type,val,len_left,msg_buf);
      len_left = 0;
      }
    else
      {
      msg_buf = convert_and_copy(buf+len_done, len_max);
      doorways_tx_append(lid,cidx,dchan,tid,type,val,len_max,msg_buf);
      len_done += len_max;
      len_left -= len_max;
      }
    }
}

int doorways_tx_or_rx_still_in_queue(int llid)
{
  int result = 0;
  t_data_channel *dchan;
  int cidx = channel_check_llid(llid, __FUNCTION__);
  t_llid *lid = g_llid_data[llid];
  if (cidx == 0)
    KERR("ERROR asked about the queue of llid %d, which has no channel", llid);
  else
    {
    dchan = get_dchan(cidx);
    if (dchan->tot_txq_size)
      result = 1;
    else if (lid)
      {
      if ((lid->rx_pktdoors.offset) || (lid->rx_pktdoors.paylen))
        result = 1;
      }
    }
  return (result);
}

/* Bytes still to send on llid, 0 when it has no channel. */
int doorways_tx_queue_bytes(int llid)
{
  int cidx, result = 0;
  if (msg_exist_channel(llid))
    {
    cidx = channel_check_llid(llid, __FUNCTION__);
    if (cidx)
      result = get_dchan(cidx)->tot_txq_size;
    }
  return result;
}

int doorways_tx_bufraw(int llid,int tid,int type,int val,int len,char *buf)
{
  int cidx, fd, result = -1;
  t_llid *lid;
  t_data_channel *dchan;

  if (g_init_done != 777)
    KOUT("ERROR doorways_sock_init was not called");
  if ((len<0) || (len > MAX_SIZE_BIGGEST_MSG))
    KOUT("ERROR llid %d: %d bytes to send, %d at most", llid, len,
         MAX_SIZE_BIGGEST_MSG);
  if (len == 0)
    {
    KERR("WARNING llid %d: 0 bytes to send, nothing sent", llid);
    return 0;
    }
  if (!llid) 
    KOUT("ERROR %d bytes to send on llid 0", len);
  if (!msg_exist_channel(llid))
    {
    KERR("WARNING llid %d is gone, %d bytes not sent", llid, len);
    return result;
    }
  fd = get_fd_with_llid(llid);
  if (fd == -1)
    KOUT("ERROR llid %d has no fd", llid);
  else
    {
    lid = g_llid_data[llid];
    if (lid == NULL)
      {
      KERR("WARNING doors data for llid %d: its record is gone", llid);
      }
    else
      {
      if (llid != lid->llid)
        KOUT("ERROR llid %d holds the record of llid %d", llid, lid->llid);
      if (lid->doors_type != doors_type_server) 
        {
        if (lid->doors_type != type)
          {
          KERR("ERROR llid %d of doors type %d sends type %d", llid,
               lid->doors_type, type);
          }
        }
      cidx = channel_check_llid(llid, __FUNCTION__);
      if (cidx == 0)
        KERR("ERROR llid %d of doors type %d has no channel", llid,
             lid->doors_type);
      else
        {
        dchan = get_dchan(cidx);
        if (dchan->llid != lid->llid)
          KOUT("ERROR llid %d on a channel of llid %d", llid, dchan->llid);
        if (dchan->tot_txq_size >  MAX_TOT_LEN_WARNING_DOORWAYS_Q)
          g_max_tx_doorway_queue_len_reached += 1;
        if (dchan->tot_txq_size <  MAX_TOT_LEN_DOORWAYS_Q)
          {
          doorways_tx_split(lid, cidx, dchan, tid, type, val, len, buf);
          result = 0;
          }
        else
          {
          KERR("ERROR llid %d: %d bytes queued, %d at most, %d bytes not sent",
               llid, (int) dchan->tot_txq_size, MAX_TOT_LEN_DOORWAYS_Q, len);
          }
        }
      }
    }
  return result;
}

int doorways_sig_bufraw(int llid, int tid, int type, int val, char *buf)
{
return doorways_tx_bufraw(llid, tid, type, val, strlen(buf)+1, buf);
}

void doors_tx_switch_val_c2c(int llid, int len, char *buf)
{
  if (doorways_tx_bufraw(llid,0,doors_type_switch,doors_val_c2c,len,buf))
    KERR("WARNING llid %d: a c2c message not sent: %s", llid, buf);
}

void doorways_clean_llid(int llid)
{
  clean_llid(llid);
}

void doorways_sock_init(int to_exit)
{
  g_to_exit = to_exit;
  cipher_myinit();
  g_init_done = 777;
  memset(g_llid_data, 0, sizeof(t_llid *) * CLOWNIX_MAX_CHANNELS); 
  g_max_tx_sock_queue_len_reached = 0;
  g_max_tx_doorway_queue_len_reached = 0;
  clownix_timeout_every(1000, fct_10_sec_timeout, NULL);
}


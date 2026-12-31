/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <asm/types.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/syscall.h>
#include <time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <pthread.h>

#include "io_clownix.h"
#include "channel.h"
#include "util_sock.h"
#include "msg_layer.h"

#define MAX_TOT_LEN_QSIG 500000000
#define MAX_TOT_LEN_QDAT 1000000000
/* by channel, the fd + 1 */
static t_data_channel dchan[MAX_SELECT_CHANNELS];
static char *first_rx_buf;
static int first_rx_buf_max;
static unsigned long clownix_malloc_nb[MAX_MALLOC_TYPES];
static char g_cloonix_name[MAX_NAME_LEN];
static int g_cloonix_name_set = 0;

/* Which channels hold queued bytes; two allocations per chunk of tx, one for
   what was received. */
void msg_layer_report_queues(char *txt, int txt_len)
{
  int i, nb_tx = 0, nb_rx = 0, worst_tx = 0, worst_rx = 0;
  long long total_tx = 0, allocs = 0;
  t_data_chunk *cur;
  unsigned long live = clownix_malloc_nb[1];
  if ((!txt) || (txt_len < 32))
    return;
  for (i = 1; i < MAX_SELECT_CHANNELS; i++)
    {
    if (!dchan[i].llid)
      continue;
    if (dchan[i].tot_txq_size > dchan[worst_tx].tot_txq_size)
      worst_tx = i;
    if (dchan[i].rx_len > dchan[worst_rx].rx_len)
      worst_rx = i;
    nb_tx += (dchan[i].tot_txq_size > 0);
    nb_rx += (dchan[i].rx != NULL);
    total_tx += dchan[i].tot_txq_size;
    allocs += (dchan[i].rx != NULL);
    for (cur = dchan[i].tx; cur; cur = cur->next)
      allocs += 2;
    }
  snprintf(txt, txt_len, "%d chan with tx (%lld bytes, worst llid %d: %lu), "
           "%d chan with rx (worst llid %d: %d bytes), %lld allocations of "
           "%lu live ident1: %s", nb_tx, total_tx, dchan[worst_tx].llid,
           dchan[worst_tx].tot_txq_size, nb_rx, dchan[worst_rx].llid,
           dchan[worst_rx].rx_len, allocs, live,
           (allocs + 200 < (long long) live) ?
           "ORPHANED, not on any channel" : "accounted for");
}

int get_tot_txq_size(int cidx)
{
  return (dchan[cidx].tot_txq_size);
}

void set_cloonix_name(char *name)
{
  if (name && name[0])
    {
    memset(g_cloonix_name, 0, MAX_NAME_LEN);
    strncpy(g_cloonix_name, name, MAX_NAME_LEN-1);
    g_cloonix_name_set = 1;
    }
}

unsigned long *get_clownix_malloc_nb(void)
{
  return clownix_malloc_nb;
}

int g_i_am_a_clone = 0;
int i_am_a_clone(void)
{
  return g_i_am_a_clone;
}

t_data_channel *get_dchan(int cidx)
{
  return (&(dchan[cidx]));
}

void *clownix_malloc(int size, int ident)
{
  unsigned long *tmp;
  tmp = (unsigned long *) malloc(size + (8 * sizeof(unsigned long)));
  if (!tmp)
    KOUT("ERROR out of memory for %d bytes (type %d)", size, ident);
  if (ident <= 0)
    KOUT("ERROR malloc type %d is not positive", ident);
  if (ident >= MAX_MALLOC_TYPES)
    KOUT("ERROR malloc type %d, %d at most", ident, MAX_MALLOC_TYPES - 1);
  tmp[0] = 0xABCD; 
  tmp[1] = ident; 
  tmp[2] = size/sizeof(unsigned long) + 1;
  tmp[tmp[2]+4] = 0xCAFEDECA;
  tmp[tmp[2]+5] = 0xAACCCCBB;
  __atomic_add_fetch(&(clownix_malloc_nb[0]), 1, __ATOMIC_RELAXED);
  __atomic_add_fetch(&(clownix_malloc_nb[ident]), 1, __ATOMIC_RELAXED);
  return ((void *)(&(tmp[4])));
}

#define FREE_WIPE 256

void clownix_free(void *ptr, const char *caller_ident)
{
  unsigned long *tmp, nb;
  int ident;
  if (ptr)
    {
    tmp = (unsigned long *) ((char *)ptr - 4 * sizeof(unsigned long));
    if (tmp[0] != 0xABCD)
      KOUT("ERROR %s: a free of memory not given by clownix_malloc (head "
           "%08lX)", caller_ident, tmp[0]);
    ident = tmp[1];
    if (ident <= 0)
      KOUT("ERROR %s: a free of a block of type %d", caller_ident, ident);
    if (ident >= MAX_MALLOC_TYPES)
      KOUT("ERROR %s: a free of a block of type %d, %d at most", caller_ident,
           ident, MAX_MALLOC_TYPES - 1);
    if (tmp[tmp[2]+4] != 0xCAFEDECA)
      KOUT("ERROR %s: a block of type %d was written past its end",
           caller_ident, ident);
    if (tmp[tmp[2]+5] != 0xAACCCCBB)
      KOUT("ERROR %s: a block of type %d was written past its end",
           caller_ident, ident);
    /* a record used after its free reads zeros; a buffer is not wiped */
    nb = tmp[2] + 5;
    memset(tmp, 0, ((nb < FREE_WIPE) ? nb : FREE_WIPE) *
                   sizeof(unsigned long));
    free(tmp);
    __atomic_sub_fetch(&(clownix_malloc_nb[0]), 1, __ATOMIC_RELAXED);
    if (__atomic_fetch_sub(&(clownix_malloc_nb[ident]), 1,
                           __ATOMIC_RELAXED) == 0)
      KOUT("ERROR %s: a free of type %d while none is allocated", caller_ident,
           ident);
    }
}

int ip_string_to_int (uint32_t *inet_addr, char *ip_string)
{
  int result = -1;
  unsigned int part[4];
  if (strlen(ip_string) != 0)
    {
    if ((sscanf(ip_string,"%u.%u.%u.%u", 
                          &part[0], &part[1], &part[2], &part[3]) == 4) &&
        (part[0]<=0xFF) && (part[1]<=0xFF) &&
        (part[2]<=0xFF) && (part[3]<=0xFF))
      {
      result = 0;
      *inet_addr = 0;
      *inet_addr += part[0]<<24;
      *inet_addr += part[1]<<16;
      *inet_addr += part[2]<<8;
      *inet_addr += part[3];
      }
    }
  return result;
}

void int_to_ip_string (int addr, char *ip_string)
{
  sprintf(ip_string, "%d.%d.%d.%d", (int) ((addr >> 24) & 0xff),
          (int)((addr >> 16) & 0xff), (int)((addr >> 8) & 0xff),
          (int) (addr & 0xff));
}

static void default_err_kill(int llid, int err, int from)
{
  KOUT("ERROR llid %d failed (error %d from %d) and has no error callback",
       llid, err, from);
}

static void default_rx_callback(int llid, int len, char *str_rx) 
{
  KOUT("ERROR %d bytes on llid %d, which has no rx callback", len, llid);
}

void err_dchan_cb(int llid, int err, int from)
{
  int cidx;
  if (msg_exist_channel(llid))
    {
    cidx = channel_check_llid(llid, __FUNCTION__);
    if (cidx == 0)
      KERR("ERROR llid %d failed and has no channel", llid);
    else
      {
      t_fd_error err_cb_local = dchan[cidx].error_callback;
      if (!dchan[cidx].rx_callback)
        KERR("ERROR no rx callback on llid %d (err=%d from=%d), skipped",
             llid, err, from);
      if (!err_cb_local)
        {
        KERR("ERROR no error callback on llid %d (err=%d from=%d), "
             "deleting the channel: decoding_state=%d rx_cb=%s",
             llid, err, from, dchan[cidx].decoding_state,
             dchan[cidx].rx_callback ? "set" : "null");
        channel_delete(llid);
        }
      else
        err_cb_local(llid, err, from);
      }
    }
}

/* bytes relayed as they come, by proxymous: the callback copies them */
#define TRAF_READ_LEN (64 * 1024)

static int rx_dchan_traf_cb(int llid, int fd)
{
  static char rx_buf[TRAF_READ_LEN];
  int len, cidx, correct_recv = 0;
  cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx == 0)
    KERR("ERROR traffic on llid %d, which has no channel", llid);
  else
    {
    if (!llid || (dchan[cidx].llid != llid))
      KOUT("ERROR traffic on fd %d of channel %d, which belongs to llid %d, "
           "not %d", fd, cidx, dchan[cidx].llid, llid);
    if (dchan[cidx].fd != fd)
      KOUT("ERROR traffic on fd %d for llid %d, whose fd is %d", fd, llid,
           dchan[cidx].fd);
    len = util_read(rx_buf, TRAF_READ_LEN, get_fd_with_cidx(cidx));
    if (len < 0)
      {
      if (errno != EOPNOTSUPP)
        err_dchan_cb(llid, errno, 1132);
      correct_recv = -1;
      }
    else
      {
      correct_recv = len;
      if ((dchan[cidx].decoding_state == rx_type_proxy_traf_unix_start) ||
          (dchan[cidx].decoding_state == rx_type_proxy_traf_tcp_start))
        {
        if (dchan[cidx].rx_callback)
          dchan[cidx].rx_callback(llid, len, rx_buf);
        else
          KERR("ERROR no rx callback on llid %d, %d bytes dropped, "
               "decoding_state=%d", llid, len, dchan[cidx].decoding_state);
        }
      else
        KOUT("ERROR llid %d: a read of %d bytes in decoding state %d", llid,
             len, dchan[cidx].decoding_state);
      }
    }
  return correct_recv;
}

static int rx_dchan_cb(int llid, int fd)
{                         
  int len, cidx, correct_recv = 0;
  cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx == 0)
    KERR("ERROR data on llid %d, which has no channel", llid);
  else
    {
    if (!llid || (dchan[cidx].llid != llid))
      KOUT("ERROR data on fd %d of channel %d, which belongs to llid %d, not "
           "%d", fd, cidx, dchan[cidx].llid, llid);
    if (dchan[cidx].fd != fd)
      KOUT("ERROR data on fd %d for llid %d, whose fd is %d", fd, llid,
           dchan[cidx].fd);
    first_rx_buf = (char *)clownix_malloc(first_rx_buf_max+1, IOCMLC);
    len = util_read(first_rx_buf, first_rx_buf_max, get_fd_with_cidx(cidx));
    if (len < 0)
      {
      clownix_free(first_rx_buf, __FUNCTION__);
      if (errno != EOPNOTSUPP)
        err_dchan_cb(llid, errno, 1132);
      correct_recv = -1;
      }
    else
      { 
      correct_recv = len;
      first_rx_buf[len] = 0;
      if ((dchan[cidx].decoding_state == rx_type_proxy_traf_unix_start) ||
          (dchan[cidx].decoding_state == rx_type_proxy_traf_tcp_start))
        KOUT("ERROR llid %d: framed data while it carries raw traffic", llid);
      if (new_rx_to_process(&(dchan[cidx]), len, first_rx_buf))
        {
        err_dchan_cb(llid, EPROTO, 1133);
        correct_recv = -1;
        }
      }
    }
  return correct_recv;
}

int tx_dchan_cb(int llid, int fd)
{
  int cidx, result, correct_send, total_correct_send = 0;
  cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx == 0)
    KERR("ERROR a write on llid %d, which has no channel", llid);
  else
    {
    if (dchan[cidx].llid !=  llid)
      KOUT("ERROR a write on channel %d of llid %d, not %d", cidx,
           dchan[cidx].llid, llid);
    if (dchan[cidx].fd !=  fd)
      KOUT("ERROR a write on fd %d for llid %d, whose fd is %d", fd, llid,
           dchan[cidx].fd);
    if (channel_get_tx_queue_len(llid))
      {
      if (!dchan[cidx].tx)
        KOUT("ERROR llid %d is writable and has no tx", llid);
      do
        {
        result = tx_try_send(&(dchan[cidx]), cidx, &correct_send,
                             err_dchan_cb);
        total_correct_send += correct_send;
        } while (result == 1);
      }
    }
  return total_correct_send;
}

/* a channel of fd with its data side cleared: its cidx, 0 when
   channel_create refused fd, having said why */
static int chan_open(int fd, int kind, char *name, t_fd_event rx_cb,
                     t_fd_event tx_cb, t_fd_error err_cb)
{
  int cidx, llid = channel_create(fd, kind, name, rx_cb, tx_cb, err_cb);
  if (!llid)
    return 0;
  cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx == 0)
    KOUT("ERROR %s: fd %d has no channel just after its creation", name, fd);
  memset(&dchan[cidx], 0, sizeof(t_data_channel));
  dchan[cidx].llid = llid;
  dchan[cidx].fd = fd;
  dchan[cidx].is_stream = tx_fd_is_stream(fd);
  return cidx;
}

/* a data channel of fd decoding from state */
static int dchan_open(int fd, int kind, char *name, t_fd_event rx_cb,
                      int state)
{
  int cidx = chan_open(fd, kind, name, rx_cb, tx_dchan_cb, err_dchan_cb);
  if (cidx)
    dchan[cidx].decoding_state = state;
  return cidx;
}

/* the connection waiting on listener id opened as a data channel: its cidx
   and in serv the cidx of the listener, 0 when none */
static int dchan_accept(int id, int fd, int kind, t_fd_event rx_cb,
                        int state, int *serv)
{
  int fd_new, cidx = 0;
  *serv = channel_check_llid(id, __FUNCTION__);
  if (*serv == 0)
    KERR("ERROR a connection on listener llid %d, which has no channel", id);
  else if (!dchan[*serv].server_connect_callback)
    KOUT("ERROR listener llid %d has no connect callback", id);
  else
    {
    util_fd_accept(fd, &fd_new, __FUNCTION__);
    if (fd_new >= 0)
      {
      cidx = dchan_open(fd_new, kind, channel_get_little_name(id), rx_cb,
                        state);
      if (cidx == 0)
        {
        KERR("ERROR the connection accepted on llid %d closed, no channel",
             id);
        close(fd_new);
        }
      }
    }
  return cidx;
}

/* a client data channel of fd connected to pname: its llid, 0 when none */
static int dchan_client(char *pname, int fd, char *name, t_fd_event rx_cb,
                        int state, t_fd_error err_cb, t_msg_rx_cb msg_cb)
{
  int cidx;
  if (!err_cb)
    KOUT("ERROR a client of %s with no error callback", pname);
  if (!msg_cb)
    KOUT("ERROR a client of %s with no rx callback", pname);
  cidx = dchan_open(fd, kind_client, name, rx_cb, state);
  if (cidx == 0)
    {
    KERR("ERROR the client of %s closed, no channel", pname);
    close(fd);
    return 0;
    }
  dchan[cidx].error_callback = err_cb;
  dchan[cidx].rx_callback = msg_cb;
  return dchan[cidx].llid;
}

/* a listener of listen_fd whose connections connect_rx accepts for
   connect_cb: its llid, 0 when none */
static int listen_open(int listen_fd, char *name, t_fd_event connect_rx,
                       t_fd_connect connect_cb)
{
  int cidx = chan_open(listen_fd, kind_simple_watch, name, connect_rx, NULL,
                       default_err_kill);
  if (cidx == 0)
    {
    KERR("ERROR the listener %s closed, no channel", name);
    close(listen_fd);
    return 0;
    }
  dchan[cidx].decoding_state = rx_type_listen;
  dchan[cidx].server_connect_callback = connect_cb;
  return dchan[cidx].llid;
}

static int server_has_new_connect_from_client(int id, int fd)
{
  int serv, cidx;
  cidx = dchan_accept(id, fd, kind_server, rx_dchan_cb, rx_type_ascii_start,
                      &serv);
  if (cidx)
    dchan[serv].server_connect_callback(id, dchan[cidx].llid);
  return 0;
}

void msg_delete_channel(int llid)
{
  int cidx;
  cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx == 0)
    KERR("ERROR delete of llid %d, which has no channel", llid);
  else
    {
    channel_delete(llid);
    tx_delete(&(dchan[cidx]));
    rx_delete(&(dchan[cidx]));
    memset(&(dchan[cidx]), 0, sizeof(t_data_channel));
    }
}

void msg_mngt_heartbeat_ms_set (int heartbeat_ms)
{
 channel_heartbeat_ms_set (heartbeat_ms);
}

void msg_mngt_heartbeat_init (t_heartbeat_cb heartbeat)
{
  channel_beat_set (heartbeat);
}

int msg_mngt_get_tx_queue_len(int llid)
{
  return (channel_get_tx_queue_len(llid));
}

/* Past TX_QUEUE_HIGH queued bytes a flow to that llid holds back: a relay
   stops reading until under TX_QUEUE_LOW, a stream of packets drops. */
#define TX_QUEUE_HIGH (8 * 1024 * 1024)
#define TX_QUEUE_LOW  (1 * 1024 * 1024)

int msg_tx_queue_high(int llid)
{
  return (channel_get_tx_queue_len(llid) > TX_QUEUE_HIGH);
}

int msg_tx_queue_low(int llid)
{
  return (channel_get_tx_queue_len(llid) < TX_QUEUE_LOW);
}

/* A relay reads on one llid and writes on another. After each read, for the
   pause, and on a beat, to read again; *paused is the relay's. */
void msg_relay_flow_ctrl(int rx_llid, int tx_llid, int *paused)
{
  unsigned long q;
  if ((!msg_exist_channel(rx_llid)) || (!msg_exist_channel(tx_llid)))
    {
    if ((*paused) && (msg_exist_channel(rx_llid)))
      channel_rx_local_flow_ctrl(rx_llid, 0);
    *paused = 0;
    return;
    }
  q = channel_get_tx_queue_len(tx_llid);
  if ((!(*paused)) && (q > TX_QUEUE_HIGH))
    {
    channel_rx_local_flow_ctrl(rx_llid, 1);
    *paused = 1;
    }
  else if ((*paused) && (q < TX_QUEUE_LOW))
    {
    channel_rx_local_flow_ctrl(rx_llid, 0);
    *paused = 0;
    }
}

int msg_watch_fd(int fd, t_fd_event rx_data,
                 t_fd_error err,  char *little_name)
{
  int cidx;
  if (fd < 0)
    KOUT("ERROR %s: a watch of fd %d", little_name, fd);
  if (!err)
    KOUT("ERROR %s: a watch with no error callback", little_name);
  cidx = dchan_open(fd, kind_simple_watch, little_name, rx_data,
                    rx_type_watch);
  if (cidx == 0)
    return 0;
  dchan[cidx].rx_callback = default_rx_callback;
  dchan[cidx].error_callback = err;
  return dchan[cidx].llid;
}

/* the channel of llid, in one of two states; NULL when it has none */
static t_data_channel *chan_to(int llid, int state, int or_state)
{
  int cidx = channel_check_llid(llid, __FUNCTION__);
  t_data_channel *dc = &(dchan[cidx]);
  if (cidx == 0)
    {
    KERR("ERROR a write for llid %d, which has no channel", llid);
    return NULL;
    }
  if ((dc->llid != llid) ||
      ((dc->decoding_state != state) && (dc->decoding_state != or_state)))
    KOUT("ERROR a write for llid %d, state %d, on channel %d of llid %d, "
         "state %d", llid, state, cidx, dc->llid, dc->decoding_state);
  return dc;
}

static void queue_copy(t_data_channel *dc, int len, char *buf)
{
  char *ntx = (char *) clownix_malloc(len, IOCMLC);
  memcpy(ntx, buf, len);
  tx_queue(dc, len, ntx);
}

static void traf_tx(int llid, int len, char *str_tx, int state, int or_state)
{
  t_data_channel *dc;
  if ((len<=0) || (len > MAX_TOT_LEN_QSIG))
    KOUT("ERROR llid %d: %d bytes of traffic to send, %d at most", llid, len,
         MAX_TOT_LEN_QSIG);
  dc = chan_to(llid, state, or_state);
  if (dc)
    {
    if (dc->tot_txq_size > (2 * MAX_TOT_LEN_QSIG))
      KOUT("ERROR llid %d: %d bytes more on %lu queued, past twice its bound",
           llid, len, dc->tot_txq_size);
    queue_copy(dc, len, str_tx);
    }
}

void proxy_traf_unix_tx(int llid, int len, char *str_tx)
{
  traf_tx(llid, len, str_tx, rx_type_proxy_traf_unix_start, rx_type_doorways);
}

void proxy_traf_tcp_tx(int llid, int len, char *str_tx)
{
  traf_tx(llid, len, str_tx, rx_type_proxy_traf_tcp_start,
          rx_type_proxy_traf_tcp_start);
}

void proxy_sig_tx(int llid, int len, char *str_tx)
{
  t_data_channel *dc;
  char *ntx;
  /* what a distant net sends may be of any length */
  if ((len<=0) || (len > MAX_TOT_LEN_PROXY))
    {
    KERR("ERROR llid %d: a message of %d bytes, %d at most, dropped: %.60s",
         llid, len, MAX_TOT_LEN_PROXY, (len > 0) ? str_tx : "");
    return;
    }
  dc = chan_to(llid, rx_type_proxy_sig_start, rx_type_proxy_sig_start);
  if (dc)
    {
    if (dc->tot_txq_size > MAX_TOT_LEN_QSIG)
      KOUT("ERROR llid %d: %d bytes more on %lu queued, past its bound", llid,
           len, dc->tot_txq_size);
    ntx = (char *) clownix_malloc(len + PROXY_HEADER_LEN, IOCMLC);
    memcpy(ntx + PROXY_HEADER_LEN, str_tx, len);
    ntx[0] = ((len >> 24) & 0xff);
    ntx[1] = ((len >> 16) & 0xff);
    ntx[2] = ((len >> 8) & 0xff);
    ntx[3] = (len & 0xff);
    tx_queue(dc, len + PROXY_HEADER_LEN, ntx);
    }
}

/* rx of a tcp proxy connection held until its callback links it */
static int proxy_traf_server_connect_from_client(int id, int fd)
{
  int serv, cidx;
  cidx = dchan_accept(id, fd, kind_server_proxy_traf_inet, rx_dchan_traf_cb,
                      rx_type_proxy_traf_tcp_start, &serv);
  if (cidx)
    {
    channel_rx_local_flow_ctrl(dchan[cidx].llid, 1);
    dchan[serv].server_connect_callback(id, dchan[cidx].llid);
    }
  return 0;
}

static int proxy_sig_server_connect_from_client(int id, int fd)
{
  int serv, cidx;
  cidx = dchan_accept(id, fd, kind_server_proxy_sig, rx_dchan_cb,
                      rx_type_proxy_sig_start, &serv);
  if (cidx)
    dchan[serv].server_connect_callback(id, dchan[cidx].llid);
  return 0;
}

int proxy_traf_unix_client(char *pname, t_fd_error err_cb, t_msg_rx_cb rx_cb)
{
  int fd;
  if (util_proxy_client_socket_unix(pname, &fd))
    return 0;
  return dchan_client(pname, fd, "proxy", rx_dchan_traf_cb,
                      rx_type_proxy_traf_unix_start, err_cb, rx_cb);
}

int proxy_sig_client(char *pname, t_fd_error err_cb, t_msg_rx_cb rx_cb)
{
  int fd;
  if (util_client_socket_unix(pname, &fd))
    {
    KERR("WARNING no connection to %s", pname);
    return 0;
    }
  return dchan_client(pname, fd, "proxy", rx_dchan_cb,
                      rx_type_proxy_sig_start, err_cb, rx_cb);
}

int  string_client_unix(char *pname, t_fd_error err_cb,
                        t_msg_rx_cb rx_cb, char *little_name)
{
  int fd;
  if (util_client_socket_unix(pname, &fd))
    return 0;
  return dchan_client(pname, fd, little_name, rx_dchan_cb,
                      rx_type_ascii_start, err_cb, rx_cb);
}

int proxy_traf_tcp_server(uint16_t port, t_fd_connect connect_cb)
{
  int listen_fd = util_socket_listen_inet(port);
  if (listen_fd < 0)
    {
    KERR("ERROR no listen on port %hu: %s", port, strerror(errno));
    return 0;
    }
  return listen_open(listen_fd, "proxy",
                     proxy_traf_server_connect_from_client, connect_cb);
}

static int unix_listen(char *pname, char *name, t_fd_event connect_rx,
                       t_fd_connect connect_cb)
{
  int listen_fd = util_socket_listen_unix(pname);
  if (listen_fd < 0)
    {
    KERR("ERROR no listen on %s: %s", pname, strerror(errno));
    return 0;
    }
  return listen_open(listen_fd, name, connect_rx, connect_cb);
}

int proxy_sig_server(char *pname, t_fd_connect connect_cb)
{
  return unix_listen(pname, "proxy", proxy_sig_server_connect_from_client,
                     connect_cb);
}

int string_server_unix(char *pname, t_fd_connect connect_cb,
                        char *little_name)
{
  return unix_listen(pname, little_name, server_has_new_connect_from_client,
                     connect_cb);
}

void  msg_mngt_set_callbacks (int llid, t_fd_error err_cb, 
                              t_msg_rx_cb rx_cb)
{
  int cidx;
  cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx == 0)
    KERR("ERROR callbacks for llid %d, which has no channel", llid);
  else
    {
    if (dchan[cidx].llid !=  llid)
      KOUT("ERROR callbacks for llid %d on channel %d of llid %d", llid, cidx,
           dchan[cidx].llid);
    if (!err_cb)
      KOUT("ERROR llid %d given no error callback", llid);
    if (!rx_cb)
      KOUT("ERROR llid %d given no rx callback", llid);
    dchan[cidx].error_callback = err_cb;
    dchan[cidx].rx_callback = rx_cb;
    }
}

/* dropped past most bytes that wait */
static void bounded_tx(int llid, int len, char *str_tx, int state,
                       unsigned long most)
{
  t_data_channel *dc = chan_to(llid, state, state);
  if (dc && (dc->tot_txq_size < most))
    queue_copy(dc, len, str_tx);
  else if (dc)
    KERR("WARNING llid %d: %lu bytes queued, its peer does not read, a "
         "message of %d bytes dropped", llid, dc->tot_txq_size, len);
}

/* a peer gone meanwhile hears nothing */
void string_tx(int llid, int len, char *str_tx)
{
  if ((len<=0) || (len > MAX_TOT_LEN_QSIG))
    KOUT("ERROR llid %d: a string of %d bytes to send, %d at most", llid, len,
         MAX_TOT_LEN_QSIG);
  if (msg_exist_channel(llid))
    bounded_tx(llid, len, str_tx, rx_type_ascii_start, MAX_TOT_LEN_QSIG);
}

static void ptr_string_tx(int llid, int len, char *str_tx)
{
  if (msg_exist_channel(llid))
    string_tx(llid, len, str_tx);
}

/* the buffers of a socket of a flow to bytes: forced when the process may,
   else what wmem_max and rmem_max give; the sizes got in rcv and snd, the
   errno of the force when one is short, else 0: the caller says it. A
   process that may not force (EPERM: a user, a toy) has what it may: 0 */
int sock_bufs_set(int fd, int bytes, int *rcv, int *snd)
{
  int err = 0;
  socklen_t len = sizeof(int);
  if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &bytes, sizeof(bytes)))
    {
    err = errno;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bytes, sizeof(bytes));
    }
  if (setsockopt(fd, SOL_SOCKET, SO_SNDBUFFORCE, &bytes, sizeof(bytes)))
    {
    err = errno;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bytes, sizeof(bytes));
    }
  *rcv = 0;
  *snd = 0;
  getsockopt(fd, SOL_SOCKET, SO_RCVBUF, rcv, &len);
  len = sizeof(int);
  getsockopt(fd, SOL_SOCKET, SO_SNDBUF, snd, &len);
  if (((*rcv >= bytes) && (*snd >= bytes)) || (err == EPERM))
    err = 0;
  else if (!err)
    err = ENOBUFS;
  return err;
}

/* A message to a watched socket: sent at once if nothing waits before it,
   else, or for the part the socket did not take, queued behind and sent
   as the socket takes more, woken by its EPOLLOUT; a datagram or seqpacket
   socket takes a message whole or not at all. 1 queued, 0 sent, -1 not
   taken with bound bytes queued already, -2 the socket in error. */
int watch_tx_queued(int llid, int len, char *buf, unsigned long bound)
{
  unsigned long queued;
  int sent;
  if ((!msg_exist_channel(llid)) || (len <= 0))
    {
    errno = (len <= 0) ? EINVAL : EBADF;
    return -2;
    }
  queued = channel_get_tx_queue_len(llid);
  if (queued == 0)
    {
    sent = send(get_fd_with_llid(llid), buf, len, MSG_DONTWAIT|MSG_NOSIGNAL);
    if (sent == len)
      return 0;
    if (sent < 0)
      {
      if ((errno != EAGAIN) && (errno != EWOULDBLOCK) &&
          (errno != ENOBUFS) && (errno != EINTR))
        return -2;
      sent = 0;
      }
    watch_tx(llid, len - sent, buf + sent);
    return 1;
    }
  if (queued + len > bound)
    return -1;
  watch_tx(llid, len, buf);
  return 1;
}

void watch_tx(int llid, int len, char *str_tx)
{
  if ((len == 0) || (!msg_exist_channel(llid)))
    KERR("ERROR %d bytes for llid %d, which has no channel, dropped", len,
         llid);
  else if ((len<0) || (len > MAX_TOT_LEN_QDAT))
    KOUT("ERROR llid %d: %d bytes to write, %d at most", llid, len,
         MAX_TOT_LEN_QDAT);
  else
    bounded_tx(llid, len, str_tx, rx_type_watch, MAX_TOT_LEN_QDAT);
}

static void ktrc_asked(int sig)
{
  (void) sig;
  g_ktrc_asked = 1;
}

/* The child has one thread: a lock its parent held stays free. */
static void ktrc_child(void)
{
  signal(SIGURG, SIG_DFL);
  g_ktrc_lock = 0;
  g_kerr_gate_lock = 0;
}

static void ktrc_arm(void)
{
  struct sigaction act;
  memset(&act, 0, sizeof(act));
  act.sa_handler = ktrc_asked;
  act.sa_flags = SA_RESTART;
  sigemptyset(&(act.sa_mask));
  sigaction(SIGURG, &act, NULL);
}

/* daemon() in the loop: the child goes on as the process, its recorder */
/* and its SIGURG kept. */
int msg_mngt_daemon(void)
{
  if (daemon(0, 0))
    return -1;
  g_ktrc_pid = (int) getpid();
  ktrc_arm();
  /* the table of descriptors made larger before the first thread: after it,
     the kernel waits 10 ms for its cpus at each growth */
  close(fcntl(0, F_DUPFD_CLOEXEC, 255));
  channel_watch_start();
  return 0;
}

/* A SIGURG asks the recorder, told at the next beat; ignored by default, */
/* it harms no other process. A forked child ignores it until its loop. */
void msg_mngt_loop(void)
{
  static int atfork;
  ktrc_arm();
  if (!atfork)
    {
    atfork = 1;
    pthread_atfork(NULL, NULL, ktrc_child);
    }
  channel_loop();
}

static void signal_pipe(int no_use)
{
}

#include <ucontext.h>
#ifdef __GLIBC__
#include <execinfo.h>
#endif
static void sigsegv_handler_info(int sig, siginfo_t *info, void *ctx)
{
/* syslog and backtrace_symbols are not signal-safe: best effort, we die. */
  unsigned long addr = (unsigned long) (info ? info->si_addr : 0);

  ktrc_tell(LOG_WAIT_MS);
  if (sig == SIGQUIT)
    KERR("ERROR CRASH signal=%d pid=%d: not a fault, a watchdog found this "
         "process not answering and asks where it is", sig, (int) getpid());
  KERR("ERROR CRASH signal=%d pid=%d faulting_address=0x%lx",
       sig, (int) getpid(), addr);

  if (addr == 0)
    KERR("ERROR CRASH ADDRESS ZERO: a null function pointer was called, or a null "
         "struct dereferenced. The jump to zero destroys the return chain, "
         "so the frames below are usually few or none -- look for a callback "
         "that can be left unset, and use the core dump for the registers");

  if (ctx)
    {
    ucontext_t *uc = (ucontext_t *) ctx;
    unsigned long rip = (unsigned long) uc->uc_mcontext.gregs[REG_RIP];
    unsigned long rsp = (unsigned long) uc->uc_mcontext.gregs[REG_RSP];
    KERR("ERROR CRASH rip=0x%lx rsp=0x%lx", rip, rsp);
    if (rip == 0)
      {
      int k;
      KERR("ERROR CRASH rip is 0, so the CALLER's return address is on the stack. "
           "Run each of the next lines through addr2line -- the first that "
           "resolves inside a cloonix binary is who made the call:");
      for (k = 0; k < 6; k++)
        {
        unsigned long *slot = ((unsigned long *) rsp) + k;
        KERR("ERROR CRASH   stack[%d] = 0x%lx", k, *slot);
        }
      }
    }

#ifdef __GLIBC__
  void *bt[256];
  int i, bt_size = backtrace(bt, 256);
  char **bt_syms;
  KERR("ERROR CRASH backtrace has %d frame(s):", bt_size);
  bt_syms = backtrace_symbols(bt, bt_size);
  if (!bt_syms)
    KERR("ERROR CRASH cannot symbolise the frames (out of memory in the handler)");
  else
    {
    for (i = 0; i < bt_size; i++)
      KERR("ERROR CRASH frame %d: %s", i, bt_syms[i]);
    }
#endif
  KERR("ERROR CRASH to name an address: addr2line -f -C -i -e <binary> 0x<offset> "
       "-- use the offset from the (+0x...) part WITHOUT the plus, and the "
       "binary of cloonix-debug.tar.gz, that doitall leaves beside the "
       "bundle: the offsets only match the exact build that crashed.");

  {
  sigset_t set;
  signal(sig, SIG_DFL);
  sigemptyset(&set);
  sigaddset(&set, sig);
  sigprocmask(SIG_UNBLOCK, &set, NULL);
  }
  raise(sig);
  _exit(1);
}

void msg_mngt_init (char *name, int max_len_per_read)
{
  struct sigaction act;

  {
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_sigaction = sigsegv_handler_info;
  sa.sa_flags = SA_SIGINFO;
  sigemptyset(&(sa.sa_mask));
  sigaction(SIGSEGV, &sa, NULL);
  sigaction(SIGBUS,  &sa, NULL);
  sigaction(SIGFPE,  &sa, NULL);
  sigaction(SIGILL,  &sa, NULL);
  sigaction(SIGQUIT, &sa, NULL);
  }

  pthexec_init();
  memset (clownix_malloc_nb, 0, MAX_MALLOC_TYPES*sizeof(unsigned long));
  if (g_cloonix_name_set == 0)
    strcpy(g_cloonix_name, " ");
  memset(&act, 0, sizeof(act));
  sigfillset(&act.sa_mask);
  act.sa_flags = 0;
  act.sa_handler = signal_pipe;
  sigaction(SIGPIPE, &act, NULL);
  first_rx_buf_max = max_len_per_read;
  memset(dchan, 0, sizeof(dchan));
  channel_init();
  rpct_init(ptr_string_tx);
} 

char *get_cloonix_name(void)
{
  return (g_cloonix_name);
}

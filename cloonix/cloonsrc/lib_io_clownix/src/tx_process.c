/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <asm/types.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/uio.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include "io_clownix.h"
#include "channel.h"
#include "msg_layer.h"

static void tx_first_delete(t_data_channel *dchan)
{
  t_data_chunk *cur = dchan->tx;
  dchan->tx = cur->next;
  if (!dchan->tx)
    dchan->last_tx = NULL;
  clownix_free(cur->chunk, __FUNCTION__);
  clownix_free(cur, __FUNCTION__);
}

void tx_delete(t_data_channel *dchan)
{
  dchan->tot_txq_size = 0;
  while (dchan->tx)
    tx_first_delete(dchan);
}

void tx_queue(t_data_channel *dchan, int len, char *buf)
{
  t_data_chunk *cur;
  cur = (t_data_chunk *) clownix_malloc(sizeof(t_data_chunk), IOCMLC);
  memset(cur, 0, sizeof(t_data_chunk));
  cur->chunk = buf;
  cur->len = len;
  if (dchan->last_tx)
    dchan->last_tx->next = cur;
  else
    dchan->tx = cur;
  dchan->last_tx = cur;
  dchan->tot_txq_size += len;
}

/* A write failed: the queue dropped, the error callback told. A peer that
   closed may have sent its last bytes before: they are read first, the end
   comes by the read. */
static int tx_failed(t_data_channel *dchan, int fd, t_fd_error err_cb)
{
  int err = errno;
  /* the peer gone, a client killed: nominal */
  if ((err == EPIPE) || (err == ECONNRESET))
    KTRC("write on llid %d: the peer closed (%s), dropping "
         "%lu queued bytes", dchan->llid, strerror(err), dchan->tot_txq_size);
  else
    KERR("ERROR write on llid %d failed: %s, dropping %lu queued bytes",
         dchan->llid, strerror(err), dchan->tot_txq_size);
  tx_delete(dchan);
  if (((err == EPIPE) || (err == ECONNRESET)) && channel_bytes_left(fd))
    return 0;
  if (!err_cb)
    KOUT("ERROR llid %d failed a write and has no error callback",
         dchan->llid);
  err_cb(dchan->llid, err, 3);
  return -1;
}

/* Up to TX_GATHER chunks of the queue of a stream socket in one writev, one
   to any other fd: a seqpacket, a tap, a pipe keep their records. 1 all sent
   and more queued, 0 the queue empty or the socket full, 2 a part sent, -1
   failed */
#define TX_GATHER 64
int tx_try_send(t_data_channel *dchan, int cidx, int *correct_send,
                t_fd_error err_cb)
{
  struct iovec iov[TX_GATHER];
  t_data_chunk *cur = dchan->tx;
  int n, left, max = dchan->is_stream ? TX_GATHER : 1;
  ssize_t len;
  iov[0].iov_base = cur->chunk + cur->len_done;
  iov[0].iov_len = cur->len - cur->len_done;
  for (n = 1, cur = cur->next; cur && (n < max); n++, cur = cur->next)
    {
    iov[n].iov_base = cur->chunk;
    iov[n].iov_len = cur->len;
    }
  len = writev(get_fd_with_cidx(cidx), iov, n);
  *correct_send = 0;
  if (len < 0)
    {
    if ((errno == EAGAIN) || (errno == EINTR) || (errno == EINPROGRESS))
      return 0;
    return tx_failed(dchan, get_fd_with_cidx(cidx), err_cb);
    }
  if (len == 0)
    return 0;
  *correct_send = (int) len;
  if (dchan->tot_txq_size < (unsigned long) len)
    KOUT("ERROR %lu bytes queued, %ld sent", dchan->tot_txq_size, (long) len);
  dchan->tot_txq_size -= len;
  while (len > 0)
    {
    left = dchan->tx->len - dchan->tx->len_done;
    if (len < left)
      {
      dchan->tx->len_done += len;
      return 2;
      }
    len -= left;
    tx_first_delete(dchan);
    }
  return (dchan->tx ? 1 : 0);
}

int tx_fd_is_stream(int fd)
{
  int type = 0;
  socklen_t len = sizeof(type);
  return ((!getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &len)) &&
          (type == SOCK_STREAM));
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <poll.h>
#include "glob_common.h"

#define MAX_FD 1000
/* no queue of the agent goes past this: a message beyond is dropped */
#define NONBLOCK_CAP (64 * 1024 * 1024)
/* the messages queued fill pieces of this, a write each: the most a write
   to a virtio port takes */
#define PIECE_LEN (32 * 1024)
typedef struct t_elem
{
  int room;
  int len;
  int len_done;
  struct t_elem *next;
  char buf[];
} t_elem;
typedef struct t_fd_tx
{
  int fd;
  struct t_fd_tx *next;
  t_elem *first;
  t_elem *last;
  int queued;
  unsigned long written;
  unsigned long writes;
} t_fd_tx;
static t_fd_tx *g_fd_tx[MAX_FD];
static t_fd_tx *g_head;

static t_fd_tx *get_fd_tx(int fd)
{
  if ((fd >= MAX_FD) || (fd < 0))
    KOUT("ERROR fd %d out of range", fd);
  return (g_fd_tx[fd]);
}

static void nonblock(int fd)
{
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    KOUT("ERROR fcntl get of fd %d: %s", fd, strerror(errno));
  flags |= O_NONBLOCK|O_NDELAY;
  if (fcntl(fd, F_SETFL, flags) == -1)
    KOUT("ERROR fcntl set of fd %d: %s", fd, strerror(errno));
}

static void do_free_first_elem(t_fd_tx *fd_tx)
{
  t_elem *elem = fd_tx->first;
  fd_tx->first = elem->next;
  if (!fd_tx->first)
    fd_tx->last = NULL;
  free(elem);
}

/* -1 when the fd takes no more now, -2 when its reader is gone */
static int write_first(t_fd_tx *fd_tx, int fd)
{
  t_elem *elem = fd_tx->first;
  int len = write(fd, elem->buf + elem->len_done, elem->len - elem->len_done);
  if (len < 0)
    {
    if ((errno == EPIPE) || (errno == ECONNRESET))
      return -2;
    if ((errno != EAGAIN) && (errno != EINTR))
      KERR("WARNING write on fd %d: %s", fd, strerror(errno));
    return -1;
    }
  fd_tx->written += len;
  fd_tx->writes += 1;
  fd_tx->queued -= len;
  elem->len_done += len;
  if (elem->len_done < elem->len)
    return -1;
  do_free_first_elem(fd_tx);
  return 0;
}

static void continue_writing(int fd)
{
  int res;
  t_fd_tx *fd_tx = get_fd_tx(fd);
  if (fd_tx == NULL)
    KERR("WARNING fd %d: a write event with no queue", fd);
  else if (!fd_tx->first)
    KERR("WARNING fd %d: a write event with nothing queued", fd);
  else
    while (fd_tx->first)
      {
      res = write_first(fd_tx, fd);
      if (res == -2)
        {
        while (fd_tx->first)
          do_free_first_elem(fd_tx);
        fd_tx->queued = 0;
        }
      else if (res)
        break;
      }
}

void nonblock_send(int fd, char *buf, int len)
{
  t_fd_tx *fd_tx = get_fd_tx(fd);
  t_elem *elem = fd_tx ? fd_tx->last : NULL;
  static unsigned long dropped;
  int room;
  if (fd_tx == NULL)
    KERR("WARNING %d bytes for fd %d, which has no queue", len, fd);
  else if (len <= 0)
    KERR("WARNING fd %d: a message of %d bytes", fd, len);
  else if (fd_tx->queued + len > NONBLOCK_CAP)
    {
    dropped += 1;
    KERR("WARNING fd %d: %d bytes queued, past the cap of %d, %lu "
         "message(s) dropped so far", fd, fd_tx->queued, NONBLOCK_CAP,
         dropped);
    }
  else
    {
    if ((!elem) || (elem->len + len > elem->room))
      {
      room = (len > PIECE_LEN) ? len : PIECE_LEN;
      elem = (t_elem *) malloc(sizeof(t_elem) + room);
      if (!elem)
        KOUT("ERROR out of memory, %d bytes for fd %d", len, fd);
      elem->room = room;
      elem->len = 0;
      elem->len_done = 0;
      elem->next = NULL;
      if (fd_tx->last)
        fd_tx->last->next = elem;
      else
        fd_tx->first = elem;
      fd_tx->last = elem;
      }
    memcpy(elem->buf + elem->len, buf, len);
    elem->len += len;
    fd_tx->queued += len;
    }
}

/* KOUT: what is queued for fd goes out, ms at most */
void nonblock_flush(int fd, int ms)
{
  struct pollfd pfd;
  t_fd_tx *fd_tx = get_fd_tx(fd);
  int i;
  for (i = 0; (i < ms / 10) && fd_tx && fd_tx->first; i++)
    {
    pfd.fd = fd;
    pfd.events = POLLOUT;
    if (poll(&pfd, 1, 10) > 0)
      continue_writing(fd);
    }
}

unsigned long nonblock_written(int fd)
{
  t_fd_tx *fd_tx = get_fd_tx(fd);
  return (fd_tx ? fd_tx->written : 0);
}

unsigned long nonblock_writes(int fd)
{
  t_fd_tx *fd_tx = get_fd_tx(fd);
  return (fd_tx ? fd_tx->writes : 0);
}

int nonblock_queued(int fd)
{
  t_fd_tx *fd_tx = get_fd_tx(fd);
  return (fd_tx ? fd_tx->queued : 0);
}

void nonblock_prepare_fd_set(int fd, fd_set *outfd)
{
  t_fd_tx *fd_tx = get_fd_tx(fd);
  if ((fd_tx) && (fd_tx->first))
    {
    FD_SET(fd, outfd);
    }
}

void nonblock_process_events(fd_set *outfd)
{
  t_fd_tx *cur;
  for (cur = g_head; cur; cur = cur->next)
    if (FD_ISSET(cur->fd, outfd))
      continue_writing(cur->fd);
}

void nonblock_del_fd(int fd)
{
  t_fd_tx *fd_tx = get_fd_tx(fd), **at = &g_head;
  if (fd_tx == NULL)
    KERR("WARNING fd %d: removed, but it has no queue", fd);
  else
    {
    while (fd_tx->first)
      do_free_first_elem(fd_tx);
    while (*at != fd_tx)
      at = &((*at)->next);
    *at = fd_tx->next;
    free(fd_tx);
    g_fd_tx[fd] = NULL;
    }
}

void nonblock_add_fd(int fd)
{
  t_fd_tx *fd_tx = get_fd_tx(fd);
  if (fd_tx)
    KERR("WARNING fd %d: added twice", fd);
  else
    {
    nonblock(fd);
    fd_tx = (t_fd_tx *) malloc(sizeof(t_fd_tx));
    memset(fd_tx, 0, sizeof(t_fd_tx));
    fd_tx->fd = fd;
    fd_tx->next = g_head;
    g_head = fd_tx;
    g_fd_tx[fd] = fd_tx;
    }
}

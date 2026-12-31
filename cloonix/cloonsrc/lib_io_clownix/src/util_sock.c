/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <asm/types.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <linux/sockios.h>
#include <stddef.h>

#include "io_clownix.h"
#include "util_sock.h"

void nonblock_fd(int fd)
{
  int flags = fcntl(fd, F_GETFL, 0);
  if ((flags == -1) || (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1))
    KOUT("ERROR fcntl O_NONBLOCK of fd %d: %s", fd, strerror(errno));
}

void nodelay_fd(int fd)
{
  int nodelay = 1;
  setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (void*) &nodelay, sizeof(int));
}

void util_free_fd(int fd)
{
  close (fd);
}

int util_read (char *ptr, int max, int fd)
{
  int rx_len;
  rx_len = read (fd, ptr, max);
  if (rx_len < 0)
    {
    if ((errno == EAGAIN) || (errno == EINTR) || (errno == EINPROGRESS))
      rx_len = 0;
    }
  else if (rx_len == 0)
    rx_len = -1;
  return rx_len;
}

static void tempo_connect(int no_use)
{
  KERR("ERROR connect timed out");
}

/* AF_UNIX stream socket and the address of pname, abstract when off is 1
   (leading zero byte). -1 with a KERR on a bad name or no descriptor.      */
static int unix_sock(char *pname, int off, struct sockaddr_un *addr, int *len)
{
  int sock = -1;
  signal(SIGPIPE, SIG_IGN);
  if ((!pname) || (strlen(pname) == 0) ||
      (strlen(pname) + off >= sizeof(addr->sun_path)))
    KERR("ERROR unix socket name empty or too long: %s", pname ? pname : "");
  else if ((sock = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
    KERR("ERROR socket(AF_UNIX) failed for %s: %s", pname, strerror(errno));
  else
    {
    memset(addr, 0, sizeof(struct sockaddr_un));
    addr->sun_family = AF_UNIX;
    strcpy(addr->sun_path + off, pname);
    *len = off ? offsetof(struct sockaddr_un, sun_path) + strlen(pname) + 1
               : sizeof(struct sockaddr_un);
    }
  return sock;
}

/* Blocking connect bounded by an alarm; the fd is given nonblocking. */
static int timed_connect(int sock, struct sockaddr_un *addr, int len,
                         int seconds, int *fd)
{
  int result;
  struct sigaction act, oldact;
  memset(&act, 0, sizeof(act));
  sigfillset(&act.sa_mask);
  act.sa_handler = tempo_connect;
  sigaction(SIGALRM, &act, &oldact);
  alarm(seconds);
  result = connect(sock, (struct sockaddr *) addr, len);
  sigaction(SIGALRM, &oldact, NULL);
  alarm(0);
  if (result != 0)
    close(sock);
  else
    {
    *fd = sock;
    nonblock_fd(*fd);
    }
  return result;
}

/* -1 silently when pname is absent, with a KERR on anything else wrong. */
static int is_unix_sock(char *pname)
{
  struct stat stat_file;
  int result = -1;
  if ((!pname) || stat(pname, &stat_file))
    {
    if (pname && (errno != ENOENT))
      KERR("ERROR %s cannot be examined: %s", pname, strerror(errno));
    }
  else if (!S_ISSOCK(stat_file.st_mode))
    KERR("ERROR %s exists but is not a socket", pname);
  else
    result = 0;
  return result;
}

int util_nonblock_client_socket_unix(char *pname, int *fd)
{
  int len, sock, result = -1;
  struct sockaddr_un addr;
  if ((is_unix_sock(pname) == 0) &&
      ((sock = unix_sock(pname, 0, &addr, &len)) >= 0))
    {
    nonblock_fd(sock);
    result = connect(sock,(struct sockaddr *) &addr, len);
    if (result == 0)
      *fd = sock;
    else
      {
      if ((errno != ECONNREFUSED) && (errno != ENOENT))
        KERR("ERROR connect to %s failed: %s", pname, strerror(errno));
      close(sock);
      }
    }
  return result;
}

int util_nonblock_client_socket_inet(uint32_t ip, uint16_t port)
{
  int sock, result;
  struct sockaddr_in adresse;
  char ip_string[MAX_NAME_LEN];
  int_to_ip_string (ip, ip_string);
  signal(SIGPIPE, SIG_IGN);
  sock = socket (AF_INET,SOCK_STREAM,0);
  if (sock < 0)
    KOUT("ERROR socket: %s", strerror(errno));
  adresse.sin_family = AF_INET;
  adresse.sin_port = htons(port);
  adresse.sin_addr.s_addr = htonl(ip);
  nonblock_fd(sock);
  result = connect(sock,(struct sockaddr *) &adresse, sizeof(adresse));
  if (result != -1)
    {
    KERR("ERROR a nonblocking connect to %X:%hu returned at once", ip, port);
    result = -1;
    }
  else
    {
    if (errno == EINPROGRESS)
      {
      result = sock;
      }
    else
      {
      if (errno == ENETUNREACH)
        {
        KERR("ERROR %s %hu Network is unreachable", ip_string, port);
        }
      else
        KERR("ERROR connect to %s:%hu: %s", ip_string, port, strerror(errno));
      if (close(sock))
        KERR("ERROR close after a failed connect to %s:%hu: %s", ip_string,
             port, strerror(errno));
      result = -1;
      }
    }
  return result;
}

int util_client_abstract_socket_unix(char *pname, int *fd)
{
  int len, sock, result = -1;
  struct sockaddr_un addr;
  if ((sock = unix_sock(pname, 1, &addr, &len)) >= 0)
    result = timed_connect(sock, &addr, len, 1, fd);
  return result;
}

int util_client_socket_unix(char *pname, int *fd)
{
  int len, sock, result = -1;
  struct sockaddr_un addr;
  if ((is_unix_sock(pname) == 0) &&
      ((sock = unix_sock(pname, 0, &addr, &len)) >= 0))
    result = timed_connect(sock, &addr, len, 5, fd);
  return result;
}

/* File socket first, the abstract one of the same name when it fails. */
int util_proxy_client_socket_unix(char *pname, int *fd)
{
  int len, sock, result = -1;
  struct sockaddr_un addr;
  if ((sock = unix_sock(pname, 0, &addr, &len)) >= 0)
    result = timed_connect(sock, &addr, len, 1, fd);
  if (result)
    result = util_client_abstract_socket_unix(pname, fd);
  return result;
}

/* a unix socket bound to pname, what was there erased first: -1 with a KERR */
static int unix_bound(char *pname, int type)
{
  int err, fd;
  struct sockaddr_un serv;
  signal(SIGPIPE, SIG_IGN);
  if ((!pname) || (strlen(pname) == 0))
    {
    KERR("ERROR a unix socket with no path");
    return -1;
    }
  if (strlen(pname) >= sizeof(serv.sun_path))
    KOUT("ERROR unix path of %d chars, 107 at most: %s", (int) strlen(pname),
         pname);
  fd = socket(AF_UNIX, type, 0);
  if (fd < 0)
    KOUT("ERROR socket for %s: %s", pname, strerror(errno));
  memset(&serv, 0, sizeof(serv));
  serv.sun_family = AF_UNIX;
  strcpy(serv.sun_path, pname);
  unlink(pname);
  err = bind(fd, (struct sockaddr *) &serv,
             sizeof(serv.sun_family) + strlen(pname));
  if ((!err) && (type == SOCK_STREAM))
    err = listen(fd, 50);
  if (!err)
    return fd;
  KERR("ERROR bind or listen %s: %s", pname, strerror(errno));
  close(fd);
  return -1;
}

int util_socket_listen_unix(char *pname)
{
  int fd;
  cloonix_as_caller(1);
  fd = unix_bound(pname, SOCK_STREAM);
  cloonix_as_caller(0);
  return fd;
}

int util_socket_unix_dgram(char *pname)
{
  return unix_bound(pname, SOCK_DGRAM);
}

/* 1 when another program has the port */
int util_port_busy(uint16_t port)
{
  struct sockaddr_in addr;
  int fd, busy, optval = 1;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(port);
  fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    KOUT("ERROR socket: %s", strerror(errno));
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));
  busy = bind(fd, (struct sockaddr *) &addr, sizeof(addr)) ? 1 : 0;
  close(fd);
  return busy;
}

int util_socket_listen_inet( uint16_t port )
{
  struct sockaddr s_addr;
  int fd, optval=1, nodelay=1;
  signal(SIGPIPE, SIG_IGN);
  memset(&s_addr, 0, sizeof(s_addr));
  s_addr.sa_family = AF_INET;
  ((struct sockaddr_in*)&s_addr)->sin_addr.s_addr = htonl(INADDR_ANY);
  ((struct sockaddr_in*)&s_addr)->sin_port = htons( port );
  fd = socket( s_addr.sa_family, SOCK_STREAM, 0 );
  if ( fd < 0 )
    KOUT("ERROR socket: %s", strerror(errno));
  if (setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&optval,sizeof(optval))<0)
    KOUT("ERROR SO_REUSEADDR: %s", strerror(errno));
  if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (void*) &nodelay, sizeof(int)))
    KOUT("ERROR TCP_NODELAY: %s", strerror(errno));
  if ( bind(fd, &s_addr,sizeof(struct sockaddr_in) ) < 0 )
    {
    KERR("ERROR bind port %hu: %s", port, strerror(errno));
    close(fd);
    fd = -1;
    }
  else
    {
    if ( listen(fd, 50) < 0 )
      {
      KERR("ERROR listen port %hu: %s", port, strerror(errno));
      close(fd);
      fd = -1;
      }
    }
  return(fd);
}

/* closed for the accept of a connection that has no descriptor: left in its
   listener, the loop would spin on it; -2: none kept */
static int g_spare_fd = -2;

void util_fd_limit(void)
{
  struct rlimit rl;
  if (getrlimit(RLIMIT_NOFILE, &rl))
    KOUT("ERROR getrlimit: %s", strerror(errno));
  rl.rlim_cur = MAX_SELECT_CHANNELS - 1;
  if (rl.rlim_cur > rl.rlim_max)
    rl.rlim_cur = rl.rlim_max;
  if (setrlimit(RLIMIT_NOFILE, &rl))
    KERR("WARNING the limit of descriptors stays: %s", strerror(errno));
  g_spare_fd = -1;
}

void util_fd_accept(int fd_listen, int *fd, const char *fct)
{
  struct sockaddr s_addr;
  socklen_t sz = sizeof(s_addr);
  int refused;
  if (g_spare_fd == -1)
    g_spare_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
  *fd = accept( fd_listen, &s_addr, &sz );
  if (*fd >= 0)
    {
    nonblock_fd(*fd);
    nodelay_fd(*fd);
    }
  else if ((errno == EMFILE) && (g_spare_fd >= 0))
    {
    close(g_spare_fd);
    refused = accept(fd_listen, NULL, NULL);
    if (refused >= 0)
      close(refused);
    g_spare_fd = -1;
    KERR("ERROR %s: a connection refused, no descriptor is left", fct);
    }
  else if ((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) &&
           (errno != ECONNABORTED))
    KERR("ERROR %s: accept on fd %d: %s", fct, fd_listen, strerror(errno));
}

void lio_clean_all_llid(void)
{
  int llid, nb_chan, i;
  clownix_timeout_del_all();
  nb_chan = get_clownix_channels_nb();
  for (i=0; i<=nb_chan; i++)
    {
    llid = channel_get_llid_with_cidx(i);
    if (llid)
      {
      if (msg_exist_channel(llid))
        msg_delete_channel(llid);
      }
    }
}

/* Blocking write of the whole buffer, EINTR retried; -1 if the peer went. */
int util_write_all(int fd, const char *buf, int len)
{
  int done = 0, n;
  while (done < len)
    {
    n = (int) write(fd, buf + done, len - done);
    if (n <= 0)
      {
      if ((n < 0) && (errno == EINTR))
        continue;
      return -1;
      }
    done += n;
    }
  return 0;
}

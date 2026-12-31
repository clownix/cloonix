/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A crowd that comes and goes at one socket of a loop, 5 ms of work for each,
   and one quiet channel beside: a turn ends at each channel opened or closed,
   the quiet one is served all the same. Built and run by check_io.sh. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include "io_clownix.h"
#include "stall_detect.h"

#define CROWD 8
#define SECS 4
#define LATE_MS 1000
static struct sockaddr_un g_addr;
static int g_pipe[2], g_served, g_came, g_worst;

static void *crowd(void *arg)
{
  int fd;
  (void) arg;
  for (;;)
    {
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    connect(fd, (struct sockaddr *) &g_addr, sizeof(g_addr));
    close(fd);
    }
  return NULL;
}

static void *quiet(void *arg)
{
  long long now;
  (void) arg;
  for (;;)
    {
    usleep(20000);
    now = stall_now_ms();
    if (write(g_pipe[1], &now, sizeof(now)) != sizeof(now))
      exit(1);
    }
  return NULL;
}

static void err(int llid, int no, int from)
{
  (void) no; (void) from;
  msg_delete_channel(llid);
}

static int rx_one(int llid, int fd)
{
  char buf[16];
  if (read(fd, buf, sizeof(buf)) <= 0)
    msg_delete_channel(llid);
  return 1;
}

static int rx_listen(int llid, int fd)
{
  int s = accept4(fd, NULL, NULL, SOCK_NONBLOCK);
  (void) llid;
  usleep(5000);
  g_came += 1;
  if ((s >= 0) && (!msg_watch_fd(s, rx_one, err, "one")))
    close(s);
  return 1;
}

static int rx_quiet(int llid, int fd)
{
  long long then;
  int ms;
  (void) llid;
  if (read(fd, &then, sizeof(then)) == sizeof(then))
    {
    ms = (int) (stall_now_ms() - then);
    if (ms > g_worst)
      g_worst = ms;
    g_served += 1;
    }
  return 1;
}

static void over(void *data)
{
  int bad = (g_worst > LATE_MS) || (g_served < 20);
  (void) data;
  printf("fair_check: %d came and went, the quiet channel served %d times, "
         "%d ms late at the most\n", g_came, g_served, g_worst);
  unlink(g_addr.sun_path);
  exit(bad);
}

int main(int argc, char **argv)
{
  pthread_t t;
  int i, s = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
  (void) argc; (void) argv;
  g_addr.sun_family = AF_UNIX;
  snprintf(g_addr.sun_path, sizeof(g_addr.sun_path), "/tmp/fair_check_%d",
           getpid());
  msg_mngt_init("fair", 10000);
  if (bind(s, (struct sockaddr *) &g_addr, sizeof(g_addr)) || listen(s, 64) ||
      pipe2(g_pipe, O_NONBLOCK) || (!msg_watch_fd(s, rx_listen, err, "all")) ||
      (!msg_watch_fd(g_pipe[0], rx_quiet, err, "quiet")))
    return 1;
  for (i = 0; i < CROWD; i++)
    pthread_create(&t, NULL, crowd, NULL);
  pthread_create(&t, NULL, quiet, NULL);
  clownix_timeout_add(SECS * 100, over, NULL, NULL, NULL);
  msg_mngt_loop();
  return 1;
}

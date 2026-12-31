/* nonblock.c of the agent: messages of 1 byte to 60 kB queued through a
   pipe of 4 kB read slowly, each write gathering the queue; every byte
   arrives, in order, and the queue ends empty. Built by check_io.sh. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/select.h>
#include "nonblock.h"

static char g_src[4000000], g_dst[4000000];

static int drain(int fd, int got, int total, int max)
{
  int n, want = (total - got < max) ? total - got : max;
  if (want <= 0)
    return got;
  n = read(fd, g_dst + got, want);
  return (n > 0) ? got + n : got;
}

static void push(int fd)
{
  fd_set out;
  if (nonblock_queued(fd))
    {
    FD_ZERO(&out);
    FD_SET(fd, &out);
    nonblock_process_events(&out);
    }
}

int main(void)
{
  static char msg[70000];
  int p[2], i, k, len, total = 0, got = 0, loops = 0;
  srand(7);
  if (pipe(p) || (fcntl(p[1], F_SETPIPE_SZ, 4096) < 0) ||
      (fcntl(p[0], F_SETFL, O_NONBLOCK) < 0))
    {
    printf("nonblock_check: no pipe\n");
    return 1;
    }
  nonblock_add_fd(p[1]);
  for (i = 0; i < 3000; i++)
    {
    len = 1 + rand() % ((i % 50 == 0) ? 60000 : 1500);
    if (total + len > (int) sizeof(g_src))
      break;
    for (k = 0; k < len; k++)
      msg[k] = g_src[total + k] = (char) rand();
    nonblock_send(p[1], msg, len);
    total += len;
    if (i % 7 == 0)
      {
      push(p[1]);
      got = drain(p[0], got, total, 3000);
      }
    }
  while ((got < total) && (loops++ < 10000000))
    {
    push(p[1]);
    got = drain(p[0], got, total, 5000);
    }
  if ((got != total) || memcmp(g_src, g_dst, total) ||
      nonblock_queued(p[1]))
    {
    printf("nonblock_check: %d bytes of %d, %s, %d still queued\n", got,
           total, memcmp(g_src, g_dst, got) ? "not the same" : "the same",
           nonblock_queued(p[1]));
    return 1;
    }
  printf("nonblock_check: %d messages, %d bytes in order by %lu writes\n",
         i, total, nonblock_writes(p[1]));
  return 0;
}

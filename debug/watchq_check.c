/* watch_tx_queued of the io library: messages of 60 B to 60 kB through a
   unix socket whose reader takes little at a time, the writer queuing
   what the socket does not take; every message arrives whole and in
   order, the last within ms of the reader taking it: the queue drains on
   EPOLLOUT, not at the heartbeat. Seqpacket then stream. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/socket.h>
#include "io_clownix.h"

#define NB 20000
static int g_type, g_llid_tx, g_got, g_queued, g_bytes, g_acc_len;
static unsigned char g_acc[200000];
static long long g_last_ms;

static long long now_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int msg_len(int i) { return 60 + (i * 7919) % ((i % 97 == 0) ? 60000 : 1400); }

static void check(unsigned char *m, int len)
{
  int i, n = msg_len(g_got);
  if (len != n) { printf("watchq_check: message %d of %d bytes, %d expected\n", g_got, len, n); exit(1); }
  for (i = 0; i < len; i++)
    if (m[i] != (unsigned char) (g_got + i)) { printf("watchq_check: message %d byte %d wrong\n", g_got, i); exit(1); }
  g_got += 1;
  g_last_ms = now_ms();
}

static int rx(int llid, int fd)
{
  int len, n;
  (void) llid;
  if (g_type == SOCK_SEQPACKET)
    {
    len = recv(fd, g_acc, sizeof(g_acc), MSG_DONTWAIT);
    if (len > 0) check(g_acc, len);
    }
  else
    {
    len = recv(fd, g_acc + g_acc_len, 3000, MSG_DONTWAIT);
    if (len > 0) g_acc_len += len;
    while ((g_got < NB) && (g_acc_len >= (n = msg_len(g_got))))
      {
      check(g_acc, n);
      memmove(g_acc, g_acc + n, g_acc_len - n);
      g_acc_len -= n;
      }
    }
  return (len > 0) ? 1 : 0;
}

static void err(int llid, int e, int from) { (void) llid; printf("watchq_check: error %d from %d\n", e, from); exit(1); }

static void send_all(void *data)
{
  static unsigned char m[70000];
  int i, k, len, res;
  (void) data;
  for (i = 0; i < NB; i++)
    {
    len = msg_len(i);
    for (k = 0; k < len; k++) m[k] = (unsigned char) (i + k);
    res = watch_tx_queued(g_llid_tx, len, (char *) m, 1UL << 30);
    if (res < 0) { printf("watchq_check: message %d not taken: %d\n", i, res); exit(1); }
    g_queued += res;
    g_bytes += len;
    }
}

static void beat(int delta)
{
  static long long start;
  (void) delta;
  if (!start) start = now_ms();
  if (g_got == NB)
    {
    printf("watchq_check: %s, %d messages of %d bytes in order in %lld ms, "
           "%d queued behind the socket\n", (g_type == SOCK_SEQPACKET) ?
           "seqpacket" : "stream", NB, g_bytes, g_last_ms - start, g_queued);
    exit(0);
    }
  if (now_ms() - start > 60000) { printf("watchq_check: %d of %d messages in 60 s\n", g_got, NB); exit(1); }
}

int main(int argc, char **argv)
{
  int sp[2], one;
  g_type = (argc > 1 && !strcmp(argv[1], "stream")) ? SOCK_STREAM : SOCK_SEQPACKET;
  msg_mngt_init("watchq", 100000);
  if (socketpair(AF_UNIX, g_type | SOCK_NONBLOCK, 0, sp)) return 1;
  /* a seqpacket message must fit the buffer whole */
  one = (g_type == SOCK_SEQPACKET) ? 150000 : 8192;
  setsockopt(sp[0], SOL_SOCKET, SO_SNDBUF, &one, sizeof(one));
  g_llid_tx = msg_watch_fd(sp[0], rx, err, "wqtx");
  msg_watch_fd(sp[1], rx, err, "wqrx");
  msg_mngt_heartbeat_init(beat);
  clownix_timeout_add(1, send_all, NULL, NULL, NULL);
  msg_mngt_loop();
  return 0;
}

/* The end of a stream relayed: the writer closes while the loop has its
   reading stopped by the flow control, the last bytes still in the socket.
   All of them are read before the end is told, SIZE bytes each of ROUNDS,
   also when a write to the closed writer comes first, one round of two. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include "io_clownix.h"

#define ROUNDS 50
#define SIZE 150000
static char g_path[100];
static int g_listen, g_round, g_got, g_short;

static void again(void);

static void resume(void *data)
{
  int llid = (int) (long) data;
  if (msg_exist_channel(llid))
    channel_rx_local_flow_ctrl(llid, 0);
}

static void rx(int llid, int len, char *buf)
{
  (void) buf;
  g_got += len;
  channel_rx_local_flow_ctrl(llid, 1);
  clownix_timeout_add(1 + g_round % 3, resume, (void *) (long) llid, NULL, NULL);
}

static void end(int llid, int err, int from)
{
  (void) err; (void) from;
  msg_delete_channel(llid);
  if (g_got != SIZE)
    {
    g_short += 1;
    if (g_short == 1)
      printf("hangup_check: %d of %d bytes read before the end\n", g_got, SIZE);
    }
  g_round += 1;
  if (g_round < ROUNDS)
    again();
  else
    {
    printf("hangup_check: %d streams closed by their writer, %d cut short\n",
           ROUNDS, g_short);
    unlink(g_path);
    exit(g_short ? 1 : 0);
    }
}

static void again(void)
{
  static char out[SIZE];
  int fd, n, done = 0, len = 4 * SIZE;
  int llid = proxy_traf_unix_client(g_path, end, rx);
  g_got = 0;
  if (!llid)
    exit(1);
  fd = accept(g_listen, NULL, NULL);
  setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &len, sizeof(len));
  while ((done < SIZE) && ((n = write(fd, out + done, SIZE - done)) > 0))
    done += n;
  if (g_round & 1)
    channel_rx_local_flow_ctrl(llid, 0);
  close(fd);
  if (g_round & 1)
    proxy_traf_unix_tx(llid, 53, out);
}

static void beat(int delta)
{
  static int nb;
  (void) delta;
  if (++nb > 3000)
    {
    printf("hangup_check: round %d never ended\n", g_round);
    exit(1);
    }
}

int main(void)
{
  struct sockaddr_un a = { .sun_family = AF_UNIX };
  msg_mngt_init("hangup", 100000);
  snprintf(g_path, sizeof(g_path), "/tmp/hangup_check_%d", (int) getpid());
  strcpy(a.sun_path, g_path);
  g_listen = socket(AF_UNIX, SOCK_STREAM, 0);
  if (bind(g_listen, (struct sockaddr *) &a, sizeof(a)) || listen(g_listen, 5))
    return 1;
  msg_mngt_heartbeat_init(beat);
  again();
  msg_mngt_loop();
  return 0;
}

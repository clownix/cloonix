/* air_link.c of the io library: the records of a turn through a seqpacket
   socketpair in one message, flushed at the end of the turn or when full;
   every record whole, in order, its type, name and payload; a message cut
   or a record too short refused; a record past the bound of a socket
   refused; past AIR_LINK_QUEUE queued, a record dropped and counted. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>
#include <sys/socket.h>
#include "io_clownix.h"
#include "air_link.h"

#define NB 20000
#define BURST 50
static t_air_batch g_b;
static int g_llid_tx, g_sent, g_got, g_msgs;
static unsigned long g_bytes;

static int rec_len(int i) { return 20 + (i * 7919) % ((i % 61 == 0) ? 9000 : 1500); }

static void rec_name(int i, char *name)
{
  snprintf(name, MAX_NAME_LEN, "k%d", i % 9);
}

static void check(uint8_t *rec, int len)
{
  char name[MAX_NAME_LEN];
  int i, n = rec_len(g_got), type = (g_got % 7) ? AIR_LINK_FRAME : AIR_LINK_PEERS;
  rec_name(g_got, name);
  if ((len != AIR_LINK_HEAD + n) || (rec[0] != type) ||
      strcmp((char *) rec + 1, name))
    {
    printf("airlink_check: record %d of %d bytes, type %d, %s\n", g_got, len,
           rec[0], (char *) rec + 1);
    exit(1);
    }
  for (i = 0; i < n; i++)
    if (rec[AIR_LINK_HEAD + i] != (uint8_t) (g_got + i))
      {
      printf("airlink_check: record %d byte %d wrong\n", g_got, i);
      exit(1);
      }
  g_got += 1;
}

static int rx(int llid, int fd)
{
  static uint8_t buf[AIR_LINK_MSG + 1];
  int len;
  (void) llid;
  len = recv(fd, buf, sizeof(buf), MSG_DONTWAIT);
  if (len > 0)
    {
    g_msgs += 1;
    if ((len > AIR_LINK_MSG) || air_link_records(buf, len, check))
      {
      printf("airlink_check: a message of %d bytes not whole records\n", len);
      exit(1);
      }
    }
  return (len > 0) ? 1 : 0;
}

static void err(int llid, int e, int from)
{
  (void) llid;
  printf("airlink_check: error %d from %d\n", e, from);
  exit(1);
}

static void turn_end(void)
{
  if (air_link_flush(&g_b, g_llid_tx))
    {
    printf("airlink_check: a flush refused\n");
    exit(1);
    }
}

static void burst(void *data)
{
  static uint8_t pay[10000];
  char name[MAX_NAME_LEN];
  int i, k, n, res;
  (void) data;
  for (i = 0; (i < BURST) && (g_sent < NB); i++, g_sent++)
    {
    n = rec_len(g_sent);
    for (k = 0; k < n; k++)
      pay[k] = (uint8_t) (g_sent + k);
    rec_name(g_sent, name);
    res = air_link_put(&g_b, g_llid_tx, (g_sent % 7) ? AIR_LINK_FRAME :
                       AIR_LINK_PEERS, name, pay, n);
    if (res)
      {
      printf("airlink_check: record %d not taken: %d\n", g_sent, res);
      exit(1);
      }
    g_bytes += n;
    }
  if (g_sent < NB)
    clownix_timeout_add(1, burst, NULL, NULL, NULL);
}

/* the cases outside the loop: a message cut, a record too short, a bound */
static int refusals(void)
{
  static t_air_batch b;
  uint8_t msg[64], pay[100];
  int sp[2], i, res = 0, bad = 0;
  memset(msg, 0, sizeof(msg));
  msg[1] = AIR_LINK_HEAD + 10;
  if (!air_link_records(msg, 20, check))
    bad += printf("airlink_check: a cut message taken\n");
  msg[1] = 3;
  if (!air_link_records(msg, 5, check))
    bad += printf("airlink_check: a record shorter than its head taken\n");
  air_link_init(&b, "check");
  air_link_bound(&b, 3000);
  if (air_link_put(&b, 0, AIR_LINK_FRAME, "k1", pay, 3000) != -1)
    bad += printf("airlink_check: a record past the bound taken\n");
  /* a reader that never reads: past AIR_LINK_QUEUE a record is dropped */
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sp))
    return 1;
  i = msg_watch_fd(sp[0], rx, err, "altx");
  air_link_init(&b, "check: the reader");
  memset(pay, 0, sizeof(pay));
  while ((res == 0) && (b.dropped == 0))
    {
    res = air_link_put(&b, i, AIR_LINK_FRAME, "k1", pay, sizeof(pay));
    if (b.len > 20000)
      air_link_flush(&b, i);
    }
  if ((res != -3) || (b.dropped != 1) ||
      (channel_get_tx_queue_len(i) + b.len + 2 + AIR_LINK_HEAD + 100 <=
       AIR_LINK_QUEUE))
    bad += printf("airlink_check: the queue bound: %d, %lu dropped, %lu "
                  "queued\n", res, b.dropped, channel_get_tx_queue_len(i));
  msg_delete_channel(i);
  close(sp[1]);
  return bad;
}

static void beat(int delta)
{
  static long long start;
  struct timespec ts;
  long long now;
  (void) delta;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  now = ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
  if (!start)
    start = now;
  if (g_got == NB)
    {
    printf("airlink_check: %d records of %lu bytes in order in %d messages, "
           "the refusals and the queue bound right\n", NB, g_bytes, g_msgs);
    exit(0);
    }
  if (now - start > 60000)
    {
    printf("airlink_check: %d of %d records in 60 s\n", g_got, NB);
    exit(1);
    }
}

int main(void)
{
  int sp[2];
  msg_mngt_init("airlink", 100000);
  if (refusals())
    return 1;
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, sp))
    return 1;
  air_link_init(&g_b, "check");
  g_llid_tx = msg_watch_fd(sp[0], rx, err, "altx");
  msg_watch_fd(sp[1], rx, err, "alrx");
  channel_turn_end_add(turn_end);
  msg_mngt_heartbeat_init(beat);
  clownix_timeout_add(1, burst, NULL, NULL, NULL);
  msg_mngt_loop();
  return 0;
}

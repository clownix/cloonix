/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* pcap_fan.c of the io library on its loop, built and run by check_io.sh, as
   the snf, the airs, the sat, the lte and the bt use it: a path that is no
   socket refused; nothing recorded with no receiver; the header then whole
   records with the times of the wall clock; a receiver that comes later given
   its own header and what comes after it only; one that does not read losing
   whole records, the others none; the sixteen allowed and no more; one that
   leaves told to its owner; the end seen by all, the socket gone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include "io_clownix.h"
#include "pcap_fan.h"

#define LINK 127
#define BIG 60000

static int g_bad, g_told = -1;
static t_pcap_fan g_p;
static char g_path[100];

#define CHECK(c, ...) do { if (!(c)) { g_bad += 1; \
  printf("pcap_fan_check: "); printf(__VA_ARGS__); printf("\n"); } } \
  while (0)

/* a receiver: what it read, the records in it */
typedef struct t_cli
{
  int fd;
  int end;
  int bad;
  uint8_t *b;
  int len;
  int hdr;
  int nb;
  uint32_t first;
  uint32_t last;
  uint32_t sec;
} t_cli;

static t_cli g_a, g_b, g_slow;

static int sock_to(char *path)
{
  struct sockaddr_un a;
  int s = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
  memset(&a, 0, sizeof(a));
  a.sun_family = AF_UNIX;
  snprintf(a.sun_path, sizeof(a.sun_path), "%s", path);
  if (connect(s, (struct sockaddr *) &a, sizeof(a)))
    {
    close(s);
    return -1;
    }
  return s;
}

static void cli_open(t_cli *c)
{
  memset(c, 0, sizeof(t_cli));
  c->b = malloc(1 << 20);
  c->fd = sock_to(g_path);
  CHECK(c->fd >= 0, "no connection: %s", strerror(errno));
}

/* each record holds its number in its first bytes */
static void cli_read(t_cli *c)
{
  uint32_t w[4], id;
  int n, off, k;
  if (!c->b)
    return;
  while ((n = read(c->fd, c->b + c->len, (1 << 20) - c->len)) != 0)
    {
    if (n < 0)
      break;
    c->len += n;
    off = 0;
    if ((!c->hdr) && (c->len >= 24))
      {
      memcpy(w, c->b, 4);
      memcpy(&id, c->b + 20, 4);
      c->bad |= ((w[0] != 0xa1b2c3d4) || (id != LINK));
      c->hdr = 1;
      off = 24;
      }
    while (c->hdr && (c->len - off >= 16))
      {
      memcpy(w, c->b + off, 16);
      if (w[2] != w[3] || (w[2] < 4) || (w[2] > BIG))
        {
        c->bad = 1;
        return;
        }
      if (c->len - off < 16 + (int) w[2])
        break;
      memcpy(&id, c->b + off + 16, 4);
      for (k = 4; k < (int) w[2]; k += 997)
        c->bad |= (c->b[off + 16 + k] != (uint8_t) id);
      c->bad |= (c->nb && (id <= c->last));
      if (!c->nb)
        c->first = id;
      if (!c->nb)
        c->sec = w[0];
      c->last = id;
      c->nb += 1;
      off += 16 + (int) w[2];
      }
    memmove(c->b, c->b + off, c->len - off);
    c->len -= off;
    }
  c->end |= (n == 0);
}

static void put(uint32_t id, int len)
{
  static uint8_t d[BIG];
  uint8_t h[16];
  memset(d, (uint8_t) id, sizeof(d));
  memset(h, (uint8_t) id, sizeof(h));
  memcpy(h, &id, sizeof(id));
  pcap_fan_put(&g_p, 1000000 + id, h, sizeof(h), d, len - (int) sizeof(h));
}

static void change(int nb)
{
  g_told = nb;
}

static void done(void)
{
  struct stat st;
  pcap_fan_off(&g_p);
  cli_read(&g_a);
  CHECK(g_a.end && (stat(g_path, &st) != 0), "off: its end not seen, or its "
        "socket still there");
  if (!g_bad)
    printf("pcap_fan_check: its receivers, whole records, one behind, the "
           "sixteen, its end: ok\n");
  exit(g_bad ? 1 : 0);
}

static void step(void *data)
{
  static int s, more[FAN_RCV_MAX + 1];
  static uint32_t id = 1;
  int i, k;
  cli_read(&g_a);
  cli_read(&g_b);
  s += 1;
  if (s == 1)
    {
    CHECK(!pcap_fan_takes(&g_p), "a record taken with no receiver");
    put(id++, 200);
    pcap_fan_flush(&g_p);
    cli_open(&g_a);
    }
  else if (s == 5)
    {
    CHECK((g_told == 1) && pcap_fan_takes(&g_p) && g_a.hdr && (!g_a.nb),
          "one receiver: told %d, header %d, %d records", g_told, g_a.hdr,
          g_a.nb);
    for (i = 0; i < 50; i++)
      put(id++, 100 + i);
    pcap_fan_flush(&g_p);
    }
  else if (s == 10)
    {
    CHECK((g_a.nb == 50) && (g_a.first == 2) && (!g_a.bad) &&
          (labs((long) time(NULL) - (long) g_a.sec) < 5),
          "%d records from %u, bad %d, at %u", g_a.nb, g_a.first, g_a.bad,
          g_a.sec);
    cli_open(&g_b);
    cli_open(&g_slow);
    }
  else if ((s >= 15) && (s < 215))
    {
    CHECK((s != 15) || (g_told == 3), "three receivers: told %d", g_told);
    for (i = 0; i < 2; i++)
      put(id++, BIG);
    pcap_fan_flush(&g_p);
    }
  else if (s == 230)
    {
    CHECK((g_a.nb == 450) && (!g_a.bad), "the first beside one that does not "
          "read: %d records, bad %d", g_a.nb, g_a.bad);
    CHECK((g_b.nb == 400) && (g_b.first == 52) && (!g_b.bad), "the second: "
          "%d records from %u, bad %d", g_b.nb, g_b.first, g_b.bad);
    }
  else if ((s > 230) && (s < 330))
    cli_read(&g_slow);
  else if (s == 330)
    {
    CHECK(g_slow.hdr && (g_slow.nb > 60) && (g_slow.nb < 120) &&
          (!g_slow.bad) && (!g_slow.len), "the one behind: %d whole records, "
          "bad %d, %d bytes more", g_slow.nb, g_slow.bad, g_slow.len);
    close(g_slow.fd);
    close(g_b.fd);
    free(g_b.b);
    g_b.b = NULL;
    }
  else if (s == 335)
    {
    CHECK(g_told == 1, "two that left: told %d", g_told);
    for (i = 0; i <= FAN_RCV_MAX - 1; i++)
      more[i] = sock_to(g_path);
    }
  else if (s == 340)
    {
    CHECK(g_told == FAN_RCV_MAX, "one more than allowed: told %d", g_told);
    for (i = 0, k = 0; i <= FAN_RCV_MAX - 1; i++)
      {
      uint8_t b[24];
      int n = read(more[i], b, sizeof(b));
      k += (n == 0);
      }
    CHECK(k == 1, "one more than allowed: %d refused", k);
    done();
    }
  clownix_timeout_every(1, step, NULL);
}

int main(void)
{
  char why[200], file[120];
  int fd;
  set_cloonix_name("check");
  msg_mngt_init("check", IO_MAX_BUF_LEN);
  snprintf(g_path, sizeof(g_path), "/tmp/pcap_fan_check_%d", (int) getpid());
  snprintf(file, sizeof(file), "%s.txt", g_path);
  pcap_fan_init(&g_p, "check");
  g_p.change = change;
  fd = open(file, O_WRONLY | O_CREAT, 0644);
  close(fd);
  CHECK(pcap_fan_on(&g_p, file, LINK, 1000000, why, sizeof(why)) &&
        strstr(why, "is no socket") && (!access(file, F_OK)),
        "a file taken for its socket");
  unlink(file);
  CHECK(pcap_fan_on(&g_p, "/nonexistent/sock", LINK, 1000000, why,
                    sizeof(why)), "a directory not there");
  CHECK((!pcap_fan_on(&g_p, g_path, LINK, 1000000, why, sizeof(why))) &&
        (!pcap_fan_on(&g_p, g_path, LINK, 1000000, why, sizeof(why))),
        "not on: %s", why);
  clownix_timeout_every(1, step, NULL);
  msg_mngt_loop();
  return 1;
}

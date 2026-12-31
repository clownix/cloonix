/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "pcap_fan.h"

#define FAN_QUEUE (4 * 1024 * 1024)
#define FAN_BLOCK (256 * 1024)
#define FAN_SNAPLEN 65535

static t_pcap_fan *g_fans;

void pcap_fan_init(t_pcap_fan *p, const char *label)
{
  memset(p, 0, sizeof(t_pcap_fan));
  snprintf(p->label, sizeof(p->label), "%s", label);
}

/* idx: the receiver of llid, -1 when it is the one that listens */
static t_pcap_fan *fan_of(int llid, int *idx)
{
  t_pcap_fan *p;
  for (p = g_fans; p; p = p->next)
    {
    *idx = -1;
    if (p->llid == llid)
      return p;
    for (*idx = 0; *idx < FAN_RCV_MAX; (*idx)++)
      if (p->rcv[*idx].llid == llid)
        return p;
    }
  return NULL;
}

static void rcv_end(t_pcap_fan *p, int idx)
{
  t_fan_rcv *r = &(p->rcv[idx]);
  if (r->lost)
    KERR("WARNING capture %s: %lu records dropped, their receiver was "
         "behind", p->label, r->lost);
  if (msg_exist_channel(r->llid))
    msg_delete_channel(r->llid);
  memset(r, 0, sizeof(t_fan_rcv));
  p->nb -= 1;
  if (p->change)
    p->change(p->nb);
}

static void rcv_give(t_pcap_fan *p, int idx, uint8_t *buf, int len, int recs)
{
  t_fan_rcv *r = &(p->rcv[idx]);
  int res = watch_tx_queued(r->llid, len, (char *) buf, FAN_QUEUE);
  if (res == -2)
    rcv_end(p, idx);
  else if (res == -1)
    {
    if (!r->lost)
      KERR("WARNING capture %s: a receiver is behind, its queue of %d bytes "
           "is full, records dropped", p->label, FAN_QUEUE);
    r->lost += recs;
    }
}

/* what a receiver sends is nothing, its end excepted */
static int rx_rcv(int llid, int fd)
{
  char buf[256];
  int idx, n = read(fd, buf, sizeof(buf));
  t_pcap_fan *p = fan_of(llid, &idx);
  if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    return 1;
  if ((n <= 0) && p && (idx >= 0))
    rcv_end(p, idx);
  return 1;
}

static void err_rcv(int llid, int err, int from)
{
  int idx;
  t_pcap_fan *p = fan_of(llid, &idx);
  if (p && (idx >= 0))
    rcv_end(p, idx);
}

static void global_hdr(t_pcap_fan *p, uint8_t *h)
{
  uint32_t w[6] = { 0xa1b2c3d4, 2 | (4 << 16), 0, 0, FAN_SNAPLEN, 0 };
  w[5] = p->linktype;
  memcpy(h, w, sizeof(w));
}

static int rx_listen(int llid, int fd)
{
  uint8_t h[24];
  int s, idx, i = 0;
  t_pcap_fan *p = fan_of(llid, &idx);
  s = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if ((s < 0) || (!p))
    {
    if ((s < 0) && (errno != EAGAIN) && (errno != EINTR))
      KERR("WARNING capture %s: a receiver not accepted: %s",
           p ? p->label : "gone", strerror(errno));
    if (s >= 0)
      close(s);
    return 1;
    }
  while ((i < FAN_RCV_MAX) && p->rcv[i].llid)
    i++;
  if (i == FAN_RCV_MAX)
    {
    KERR("ERROR capture %s: a receiver refused, it has the %d allowed",
         p->label, FAN_RCV_MAX);
    close(s);
    return 1;
    }
  /* what waits is older than it */
  pcap_fan_flush(p);
  p->rcv[i].llid = msg_watch_fd(s, rx_rcv, err_rcv, "fan_rcv");
  if (!p->rcv[i].llid)
    {
    KERR("ERROR capture %s: a receiver not watched", p->label);
    close(s);
    return 1;
    }
  p->nb += 1;
  if (p->change)
    p->change(p->nb);
  global_hdr(p, h);
  rcv_give(p, i, h, sizeof(h), 0);
  return 1;
}

static void err_listen(int llid, int err, int from)
{
  int idx;
  t_pcap_fan *p = fan_of(llid, &idx);
  KERR("ERROR capture %s: its socket failed: %d", p ? p->label : "gone", err);
  if (p)
    p->llid = 0;
}

int pcap_fan_on(t_pcap_fan *p, char *path, uint32_t linktype, uint64_t now_us,
                char *why, int len)
{
  struct sockaddr_un a;
  struct stat st;
  struct timeval tv;
  int s;
  if (p->on && (!strcmp(path, p->path)))
    return 0;
  pcap_fan_off(p);
  memset(&a, 0, sizeof(a));
  a.sun_family = AF_UNIX;
  if (snprintf(a.sun_path, sizeof(a.sun_path), "%s", path) >=
      (int) sizeof(a.sun_path))
    {
    snprintf(why, len, "%s is too long for a socket", path);
    return -1;
    }
  if ((!stat(path, &st)) && ((!S_ISSOCK(st.st_mode)) || unlink(path)))
    {
    snprintf(why, len, "%s is no socket of its own", path);
    return -1;
    }
  s = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if ((s < 0) || bind(s, (struct sockaddr *) &a, sizeof(a)) ||
      chmod(path, 0666) || listen(s, FAN_RCV_MAX))
    {
    snprintf(why, len, "no socket %s: %s", path, strerror(errno));
    if (s >= 0)
      close(s);
    return -1;
    }
  p->llid = msg_watch_fd(s, rx_listen, err_listen, "fan");
  p->buf = (uint8_t *) malloc(FAN_BLOCK);
  if ((!p->llid) || (!p->buf))
    KOUT("ERROR capture %s: out of memory", p->label);
  gettimeofday(&tv, NULL);
  snprintf(p->path, sizeof(p->path), "%s", path);
  p->linktype = linktype;
  p->t0 = now_us;
  p->wall0 = (uint64_t) tv.tv_sec * 1000000 + (uint64_t) tv.tv_usec;
  p->on = 1;
  p->next = g_fans;
  g_fans = p;
  return 0;
}

void pcap_fan_off(t_pcap_fan *p)
{
  t_pcap_fan **at = &g_fans;
  int i;
  if (!p->on)
    return;
  for (i = 0; i < FAN_RCV_MAX; i++)
    if (p->rcv[i].llid)
      rcv_end(p, i);
  if (p->llid && msg_exist_channel(p->llid))
    msg_delete_channel(p->llid);
  if (unlink(p->path) && (errno != ENOENT))
    KERR("WARNING capture %s: unlink %s: %s", p->label, p->path,
         strerror(errno));
  while (*at && (*at != p))
    at = &((*at)->next);
  if (*at)
    *at = p->next;
  free(p->buf);
  p->on = p->llid = p->nb = p->len = p->recs = 0;
  p->buf = NULL;
  p->next = NULL;
}

int pcap_fan_takes(t_pcap_fan *p)
{
  return p->on && p->nb;
}

void pcap_fan_flush(t_pcap_fan *p)
{
  int i, len = p->len, recs = p->recs;
  p->len = p->recs = 0;
  for (i = 0; len && (i < FAN_RCV_MAX); i++)
    if (p->rcv[i].llid)
      rcv_give(p, i, p->buf, len, recs);
}

void pcap_fan_put(t_pcap_fan *p, uint64_t now_us, uint8_t *h, int hlen,
                  uint8_t *d, int dlen)
{
  uint64_t us = p->wall0 + (now_us - p->t0);
  uint32_t w[4];
  if (!pcap_fan_takes(p))
    return;
  w[0] = (uint32_t) (us / 1000000);
  w[1] = (uint32_t) (us % 1000000);
  w[3] = (uint32_t) (hlen + dlen);
  if (hlen + dlen > FAN_SNAPLEN)
    dlen = FAN_SNAPLEN - hlen;
  w[2] = (uint32_t) (hlen + dlen);
  if (p->len + (int) sizeof(w) + hlen + dlen > FAN_BLOCK)
    pcap_fan_flush(p);
  if (!p->nb)
    return;
  memcpy(p->buf + p->len, w, sizeof(w));
  p->len += sizeof(w);
  if (hlen)
    memcpy(p->buf + p->len, h, hlen);
  if (dlen)
    memcpy(p->buf + p->len + hlen, d, dlen);
  p->len += hlen + dlen;
  p->recs += 1;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The large segments of a tap: read, cut, joined, written. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <linux/if_tun.h>

#include "io_clownix.h"
#include "glob_common.h"
#include "net_bytes.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "flow_stat.h"

#define TH_PSH 0x08
#define TH_ACK 0x10
#define TH_FIN 0x01
#define TH_CWR 0x80
#define IP_DF  0x40
#define TCP_CSUM 16
#define UDP_CSUM 6
#define GSO_UDP_L4 5
#ifndef TUN_F_USO4
#define TUN_F_USO4 0x20
#define TUN_F_USO6 0x40
#endif

/* the pseudo header of len bytes of tcp, 6, or udp, 17 */
static uint64_t sum_pseudo(const uint8_t *ip, int proto, int len)
{
  uint64_t s = (uint64_t) htons(proto) + htons((uint16_t) len);
  if ((ip[0] >> 4) == 4)
    return sum_add(s, ip + 12, 8);
  return sum_add(s, ip + 8, 32);
}

/* what follows the vlan tags, its type */
static int behind_tags(const uint8_t *f, int *type)
{
  int l3 = 14;
  *type = get16(f + 12);
  while (((*type == 0x8100) || (*type == 0x88a8)) && (l3 < 22))
    {
    *type = get16(f + l3 + 2);
    l3 += 4;
    }
  return l3;
}

/* the ip header behind the vlan tags, 0 for none */
static int l3_of(const uint8_t *f, int len, int *v4)
{
  int l3, type;
  if (len < 34)
    return 0;
  l3 = behind_tags(f, &type);
  *v4 = (type == 0x0800);
  if ((type != 0x0800) && (type != 0x86dd))
    return 0;
  if ((len < l3 + (*v4 ? 20 : 40)) || ((f[l3] >> 4) != (*v4 ? 4 : 6)))
    return 0;
  return l3;
}

/* the length in the ip header, its checksum */
static void ip_len_set(uint8_t *ip, int l4_off, int bytes)
{
  if ((ip[0] >> 4) == 4)
    {
    put16(ip + 2, l4_off + bytes);
    put16(ip + 10, 0);
    sum_put(ip + 10, sum_end(0, ip, (ip[0] & 15) * 4));
    }
  else
    put16(ip + 4, l4_off + bytes - 40);
}

#define TAP_TSO (TUN_F_CSUM | TUN_F_TSO4 | TUN_F_TSO6)
#define TAP_USO (TAP_TSO | TUN_F_USO4 | TUN_F_USO6)
void tap_open_frames(t_tap *t, char *netns, char *name, const char *who)
{
  tap_open_vnet(t, 1, netns, name, who, 1500, TAP_QLEN);
  t->uso = !ioctl(t->fd, TUNSETOFFLOAD, TAP_USO);
  if (ioctl(t->fd, TUNSETOFFLOAD, 0))
    KOUT("ERROR %s: its frames would come in large segments: %s", t->label,
         strerror(errno));
}

void tap_open_ways(t_tap *t, int ways, char *netns, char *name,
                   const char *who, int qlen)
{
  int i, uso;
  tap_open_vnet(t, ways, netns, name, who, LAN_MTU_MAX, qlen);
  uso = !ioctl(t->fd, TUNSETOFFLOAD, TAP_USO);
  if ((!uso) && (ioctl(t->fd, TUNSETOFFLOAD, TAP_TSO) < 0))
    KERR("WARNING %s: no large segments, its frames go one by one: %s",
         t->label, strerror(errno));
  for (i = 0; i < ways; i++)
    t[i].uso = uso;
}

int tap_rx_big(t_tap *t, struct virtio_net_hdr *h, uint8_t *f, int max)
{
  int len;
  flow_step(step_read);
  len = (int) read(t->fd, f - TAP_VHDR, TAP_VHDR + TAP_BIG_MAX) - TAP_VHDR;
  flow_step(step_work);
  memcpy(h, f - TAP_VHDR, TAP_VHDR);
  if ((len > 0) && (len <= TAP_BIG_MAX) && (h->gso_type || (len <= max)))
    {
    FLOW_ADD(reads, 1);
    FLOW_ADD(in, 1);
    FLOW_ADD(bytes, len);
    if (h->gso_type)
      FLOW_ADD(big, 1);
    return len;
    }
  if ((len >= 0) || ((errno != EAGAIN) && (errno != EINTR)))
    tap_failed(t, (len < 0) ? errno : EMSGSIZE);
  return 0;
}

static void written(t_tap *t, int ok)
{
  FLOW_ADD(writes, 1);
  if (!ok)
    {
    FLOW_ADD(full, 1);
    tap_failed(t, errno);
    }
  flow_step(step_work);
}

void tap_tx_iov(t_tap *t, struct iovec *iov, int nb, int len)
{
  flow_step(step_write);
  written(t, writev(t->fd, iov, nb) == len);
}

void tap_tx_big(t_tap *t, const struct virtio_net_hdr *h, uint8_t *f, int len)
{
  FLOW_ADD(out, 1);
  flow_step(step_write);
  memmove(f - TAP_VHDR, h, TAP_VHDR);
  written(t, write(t->fd, f - TAP_VHDR, TAP_VHDR + len) == TAP_VHDR + len);
}

void tap_csum_finish(struct virtio_net_hdr *h, uint8_t *f, int len)
{
  int at = h->csum_start + h->csum_offset;
  uint16_t s;
  if (!(h->flags & VIRTIO_NET_HDR_F_NEEDS_CSUM))
    return;
  h->flags = 0;
  if ((h->csum_start >= len) || (at + 2 > len))
    return;
  s = sum_end(0, f + h->csum_start, len - h->csum_start);
  /* a udp checksum of 0 means none */
  sum_put(f + at, s ? s : 0xffff);
}

/* the same, behind mpls labels too */
static int l3_deep(const uint8_t *f, int len)
{
  int l3, v4, type;
  if (len < 34)
    return 0;
  l3 = behind_tags(f, &type);
  if ((type != 0x8847) && (type != 0x8848))
    return l3_of(f, len, &v4);
  do
    l3 += 4;
  while ((l3 + 4 < len) && (!(f[l3 - 2] & 1)));
  return (((f[l3] >> 4) == 4) || ((f[l3] >> 4) == 6)) ? l3 : 0;
}

/* what follows the ip header at l3, its extensions passed: the offset, 0
   for a header that is not whole */
static int l4_of(const uint8_t *f, int len, int l3, int *proto)
{
  int at, i;
  if (len < l3 + 20)
    return 0;
  if ((f[l3] >> 4) == 4)
    {
    at = l3 + (f[l3] & 15) * 4;
    *proto = f[l3 + 9];
    return ((at < l3 + 20) || (at > len)) ? 0 : at;
    }
  if (((f[l3] >> 4) != 6) || (len < l3 + 40))
    return 0;
  *proto = f[l3 + 6];
  at = l3 + 40;
  for (i = 0; (i < 8) && (at + 8 <= len) &&
              ((*proto == 0) || (*proto == 43) || (*proto == 60)); i++)
    {
    *proto = f[at];
    at += (f[at + 1] + 1) * 8;
    }
  return (at > len) ? 0 : at;
}

/* the ip header inside what is at l4 of a protocol that carries one, 0 for
   none, or for one whose own checksum the kernel would redo */
static int inner_of(const uint8_t *f, int len, int l4, int proto)
{
  int at, v4;
  if ((proto == 4) || (proto == 41))
    return l4;
  if ((proto == 47) && (l4 + 8 <= len) && ((f[l4] & 0xdf) == 0) &&
      ((f[l4 + 1] & 7) == 0))
    {
    at = l4 + ((f[l4] & 0x20) ? 8 : 4);
    if (get16(f + l4 + 2) != 0x6558)
      return at;
    }
  else if ((proto == 17) && (l4 + 16 <= len))
    at = l4 + 16 + ((get16(f + l4 + 2) == 6081) ? (f[l4 + 8] & 63) * 4 : 0);
  else if (proto == 143)
    at = l4;
  else
    return 0;
  if (at >= len)
    return 0;
  v4 = l3_of(f + at, len - at, &v4);
  return v4 ? at + v4 : 0;
}

/* the headers around the one the kernel cuts at, from the first ip */
static int cut_outer(t_cut *c)
{
  int l3 = c->l3, l4, proto = 0;
  c->nb_outer = 0;
  for (;;)
    {
    l4 = l4_of(c->f, c->len, l3, &proto);
    if (l4 == c->l4)
      {
      c->l3 = l3;
      c->proto = proto;
      return ((proto == 6) || (proto == 17)) ? 0 : -1;
      }
    if ((!l4) || (l4 > c->l4) || (c->nb_outer + 2 > TAP_CUT_OUTER))
      return -1;
    c->outer[c->nb_outer++] = l3;
    if (proto == 17)
      c->outer[c->nb_outer++] = -l4;
    l3 = inner_of(c->f, c->len, l4, proto);
    if (!l3)
      return -1;
    }
}

int tap_cut_start(t_cut *c, struct virtio_net_hdr *h, uint8_t *f, int len,
                  int max)
{
  c->f = f;
  c->len = len;
  c->l3 = l3_deep(f, len);
  c->l4 = h->csum_start;
  c->gso = h->gso_size;
  c->off = 0;
  c->nb = 0;
  memset(&(c->h), 0, sizeof(c->h));
  if ((!c->l3) || (!c->gso) || cut_outer(c))
    return -1;
  if (c->proto == 17)
    c->head = c->l4 + 8;
  else if (c->l4 + 20 > len)
    return -1;
  else
    c->head = c->l4 + (f[c->l4 + 12] >> 4) * 4;
  if ((c->head < c->l4 + ((c->proto == 17) ? 8 : 20)) || (c->head >= len) ||
      (c->head > TAP_CUT_HEAD) || (c->head + c->gso > max))
    return -1;
  FLOW_ADD(cut, 1);
  return 0;
}

void tap_cut_left(t_cut *c)
{
  if (c->nb_outer)
    return;
  c->h.flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
  c->h.csum_start = (uint16_t) c->l4;
  c->h.csum_offset = (c->proto == 17) ? UDP_CSUM : TCP_CSUM;
}

/* the headers around, for a frame that ends at end, sum its data's */
static void cut_outer_set(t_cut *c, uint8_t *out, int n, uint64_t sum)
{
  int i, at, ip;
  for (i = c->nb_outer - 1; i >= 0; i--)
    {
    at = c->outer[i];
    if (at > 0)
      {
      if ((out[at] >> 4) == 4)
        put16(out + at + 4, get16(out + at + 4) + c->nb);
      ip_len_set(out + at, c->head - at, n);
      continue;
      }
    at = -at;
    ip = c->outer[i - 1];
    put16(out + at + 4, c->head - at + n);
    if (get16(out + at + 6))
      {
      put16(out + at + 6, 0);
      ip = sum_fold(sum_add(sum_pseudo(out + ip, 17, c->head - at + n) + sum,
                            out + at, c->head - at));
      sum_put(out + at + 6, (ip == 0xffff) ? 0xffff : (uint16_t) ~ip);
      }
    }
}

int tap_cut_head(t_cut *c, uint8_t *out, uint8_t **data)
{
  int n = c->len - c->head - c->off, at, l4_len;
  uint8_t *ip = out + c->l3, *th = out + c->l4;
  uint16_t s;
  uint64_t sum = 0;
  if (n <= 0)
    return 0;
  if (n > c->gso)
    n = c->gso;
  *data = c->f + c->head + c->off;
  if (!c->h.flags)
    sum = sum_fold(sum_add(0, *data, n));
  memcpy(out, c->f, c->head);
  if ((ip[0] >> 4) == 4)
    put16(ip + 4, get16(ip + 4) + c->nb);
  ip_len_set(ip, c->head - c->l3, n);
  l4_len = c->head - c->l4 + n;
  at = c->l4 + UDP_CSUM;
  if (c->proto == 17)
    put16(th + 4, l4_len);
  else
    {
    at = c->l4 + TCP_CSUM;
    put32(th + 4, get32(th + 4) + c->off);
    if (c->off)
      th[13] &= ~TH_CWR;
    if (c->head + c->off + n < c->len)
      th[13] &= ~(TH_FIN | TH_PSH);
    }
  put16(out + at, 0);
  s = sum_fold(sum_pseudo(ip, c->proto, l4_len));
  if (!c->h.flags)
    s = sum_end(sum + s, th, c->head - c->l4);
  sum_put(out + at, ((c->proto == 17) && (!s)) ? 0xffff : s);
  if (c->nb_outer)
    cut_outer_set(c, out, n, sum);
  c->off += n;
  c->nb += 1;
  return n;
}

int tap_cut_next(t_cut *c, uint8_t *out)
{
  uint8_t *data;
  int n = tap_cut_head(c, out, &data);
  if (n)
    memcpy(out + c->head, data, n);
  return n ? c->head + n : 0;
}

/* the checksums of a frame of a run are right, or left to the offload */
static int csum_ok(t_join *j, uint8_t *f, int len)
{
  int l3 = j->l3, l4 = j->l4;
  if (((f[l3] >> 4) == 4) && (sum_fold(sum_add(0, f + l3, l4 - l3)) != 0xffff))
    return 0;
  return j->h.flags || (sum_fold(sum_add(sum_pseudo(f + l3, j->proto,
                                 len - l4), f + l4, len - l4)) == 0xffff);
}

void tap_join_flush(t_join *j)
{
  struct virtio_net_hdr h;
  uint8_t head[14 + 8 + 60 + 60], *ip = head + j->l3, *th = head + j->l4;
  int v4, l4_len = j->head - j->l4 + j->bytes;
  if (j->nb == 1)
    tap_tx_big(j->tap, &(j->h), j->first, j->len);
  else if (j->nb)
    {
    memcpy(head, j->first, j->head);
    v4 = ((ip[0] >> 4) == 4);
    ip_len_set(ip, j->head - j->l3, j->bytes);
    h.flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
    h.hdr_len = (uint16_t) j->head;
    h.gso_size = (uint16_t) j->gso;
    h.csum_start = (uint16_t) j->l4;
    if (j->proto == 17)
      {
      put16(th + 4, l4_len);
      h.csum_offset = UDP_CSUM;
      h.gso_type = GSO_UDP_L4;
      }
    else
      {
      th[13] |= j->last_flags;
      h.csum_offset = TCP_CSUM;
      h.gso_type = v4 ? VIRTIO_NET_HDR_GSO_TCPV4 : VIRTIO_NET_HDR_GSO_TCPV6;
      }
    sum_put(th + h.csum_offset, sum_fold(sum_pseudo(ip, j->proto, l4_len)));
    j->iov[0].iov_base = &h;
    j->iov[0].iov_len = TAP_VHDR;
    j->iov[1].iov_base = head;
    j->iov[1].iov_len = j->head;
    FLOW_ADD(out, j->nb);
    tap_tx_iov(j->tap, j->iov, j->nb + 2,
               TAP_VHDR + j->head + j->bytes);
    }
  j->nb = 0;
}

/* a data segment of a tcp, whole, ACK and PSH its only flags, or a datagram
   of a udp: a run */
static void join_start(t_join *j, const struct virtio_net_hdr *h, uint8_t *f,
                       int len)
{
  int v4 = 0, l3 = l3_of(f, len, &v4), l4, at;
  uint8_t *ip = f + l3, *th;
  j->nb = 1;
  j->first = f;
  j->len = len;
  j->done = 1;
  memset(&(j->h), 0, sizeof(j->h));
  if (h && (h->flags & VIRTIO_NET_HDR_F_NEEDS_CSUM))
    j->h = *h;
  j->h.flags &= VIRTIO_NET_HDR_F_NEEDS_CSUM;
  j->proto = l3 ? ip[v4 ? 9 : 6] : 0;
  if (((j->proto != 6) && ((j->proto != 17) || (!j->tap->uso))) ||
      ((v4 ? get16(ip + 2) : get16(ip + 4) + 40) != len - l3) ||
      (v4 && ((get16(ip + 6) & 0x3fff) || ((ip[0] & 15) < 5))))
    return;
  l4 = l3 + (v4 ? (ip[0] & 15) * 4 : 40);
  at = (j->proto == 6) ? TCP_CSUM : UDP_CSUM;
  if ((len < l4 + ((j->proto == 6) ? 20 : 8)) ||
      (j->h.flags && ((j->h.csum_start != l4) || (j->h.csum_offset != at))))
    return;
  th = f + l4;
  j->l3 = l3;
  j->l4 = l4;
  j->head = l4 + ((j->proto == 6) ? (th[12] >> 4) * 4 : 8);
  j->gso = len - j->head;
  if ((j->gso <= 0) ||
      ((j->proto == 6) && ((j->head < l4 + 20) || (th[13] != TH_ACK))) ||
      ((j->proto == 17) && ((get16(th + 4) != len - l4) || !get16(th + at))))
    return;
  j->bytes = j->gso;
  j->last_flags = 0;
  j->done = 0;
  j->iov[2].iov_base = f + j->head;
  j->iov[2].iov_len = j->gso;
}

/* f continues the run: the headers of its first but the length, the id,
   the sequence that follows, the checksums and PSH */
static int join_follows(t_join *j, const struct virtio_net_hdr *h, uint8_t *f,
                        int len)
{
  uint8_t *a = j->first, *b = f;
  int n = len - j->head, l3 = j->l3, l4 = j->l4;
  int left = h && (h->flags & VIRTIO_NET_HDR_F_NEEDS_CSUM);
  if ((n <= 0) || (n > j->gso) || (j->head - l3 + j->bytes + n > 65535) ||
      memcmp(a, b, l3) || (left != j->h.flags) ||
      (left && ((h->csum_start != l4) ||
                (h->csum_offset != j->h.csum_offset))))
    return 0;
  a += l3;
  b += l3;
  if ((a[0] >> 4) == 4)
    {
    if (memcmp(a, b, 2) || (get16(b + 2) != len - l3) ||
        memcmp(a + 6, b + 6, 4) || memcmp(a + 12, b + 12, l4 - l3 - 12))
      return 0;
    if ((get16(b + 4) != (uint16_t) (get16(a + 4) + j->nb)) &&
        ((!(a[6] & IP_DF)) || memcmp(a + 4, b + 4, 2)))
      return 0;
    }
  else if (memcmp(a, b, 4) || (get16(b + 4) + 40 != len - l3) ||
           memcmp(a + 6, b + 6, 34))
    return 0;
  a = j->first + l4;
  b = f + l4;
  if (j->proto == 17)
    return ((!memcmp(a, b, 4)) && (get16(b + 4) == len - l4) &&
            get16(b + UDP_CSUM));
  return ((!memcmp(a, b, 4)) && (get32(b + 4) == get32(a + 4) + j->bytes) &&
          (!memcmp(a + 8, b + 8, 5)) && ((b[13] & ~TH_PSH) == TH_ACK) &&
          (!memcmp(a + 14, b + 14, 2)) &&
          (!memcmp(a + 18, b + 18, j->head - l4 - 18)));
}

void tap_join_tx(t_join *j, const struct virtio_net_hdr *h, uint8_t *f,
                 int len)
{
  int n;
  if (j->nb && !j->done && join_follows(j, h, f, len) && csum_ok(j, f, len) &&
      ((j->nb > 1) || csum_ok(j, j->first, j->len)))
    {
    n = len - j->head;
    j->nb += 1;
    j->iov[j->nb + 1].iov_base = f + j->head;
    j->iov[j->nb + 1].iov_len = n;
    j->bytes += n;
    j->last_flags = (j->proto == 6) ? f[j->l4 + 13] & TH_PSH : 0;
    j->done = (n < j->gso) || j->last_flags || (j->nb == TAP_JOIN_MAX);
    }
  else
    {
    tap_join_flush(j);
    join_start(j, h, f, len);
    }
}

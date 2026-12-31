/* the large segments of the taps (tap_big.c). By the first byte: any header
   on any bytes is cut or its checksum finished; a stream of frames of a tcp or
   a udp, their checksums done or left to the offload, some made odd, is joined,
   what the kernel would get is cut again, the checksums done or left and done
   after, and must be the same frames, byte for byte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "io_clownix.h"
#include "intf_flags.h"
#include "net_bytes.h"
#include "tap_big.h"

#define MAX_IN 400
static t_tap g_tap;
static int g_sock[2] = { -1, -1 };
static uint8_t *g_in[MAX_IN], *g_left[MAX_IN];
static int g_len[MAX_IN], g_nb, g_seen;

/* of its very size for the sanitizer, the room of its virtio_net_hdr before */
static uint8_t *frame_dup(const uint8_t *f, int len)
{
  uint8_t *p = (uint8_t *) malloc(TAP_VHDR + len) + TAP_VHDR;
  memcpy(p, f, len);
  return p;
}

static void frame_free(uint8_t *p)
{
  if (p)
    free(p - TAP_VHDR);
}

static void bad(const char *what, int i)
{
  fprintf(stderr, "ERROR %s, frame %d of %d\n", what, i, g_nb);
  abort();
}

/* a checksum the slow way, over the bytes of the rfc */
static uint16_t ref_sum(const uint8_t *p, int len, uint32_t s)
{
  int i;
  for (i = 0; i < len; i++)
    s += (i & 1) ? p[i] : (p[i] << 8);
  while (s >> 16)
    s = (s & 0xffff) + (s >> 16);
  return (uint16_t) s;
}

static uint16_t ref_l4(const uint8_t *ip, const uint8_t *th, int proto,
                       int len)
{
  uint32_t s = proto + len;
  if ((ip[0] >> 4) == 4)
    s += ref_sum(ip + 12, 8, 0);
  else
    s += ref_sum(ip + 8, 32, 0);
  return ref_sum(th, len, s);
}

/* flags: of a tcp, -1 for a udp */
static int put_frame(uint8_t *f, int v6, int vlan, int opt, uint32_t seq,
                     int id, int flags, int n, uint8_t fill)
{
  int l3 = 14 + 4 * vlan, l4 = l3 + (v6 ? 40 : 20), i, udp = (flags < 0);
  int head = udp ? 8 : 20 + opt;
  uint8_t *ip = f + l3, *th = f + l4;
  uint16_t s;
  memset(f, 0, l4 + head);
  memset(f, 0x11, 12);
  for (i = 0; i < vlan; i++)
    {
    f[12 + 4 * i] = 0x81;
    f[15 + 4 * i] = 5;
    }
  f[l3 - 2] = v6 ? 0x86 : 0x08;
  f[l3 - 1] = v6 ? 0xdd : 0x00;
  if (v6)
    {
    ip[0] = 0x60;
    put16(ip + 4, head + n);
    ip[6] = udp ? 17 : 6;
    ip[7] = 64;
    memset(ip + 8, 0xfd, 32);
    }
  else
    {
    ip[0] = 0x45;
    put16(ip + 2, 20 + head + n);
    put16(ip + 4, id);
    ip[8] = 64;
    ip[9] = udp ? 17 : 6;
    memset(ip + 12, 10, 8);
    s = (uint16_t) ~ref_sum(ip, 20, 0);
    put16(ip + 10, s);
    }
  th[1] = 80;
  th[3] = 90;
  if (udp)
    put16(th + 4, 8 + n);
  else
    {
    put16(th + 4, seq >> 16);
    put16(th + 6, seq);
    th[12] = (head / 4) << 4;
    th[13] = flags;
    th[14] = 1;
    memset(th + 20, 1, opt);
    }
  for (i = 0; i < n; i++)
    th[head + i] = (uint8_t) (fill + seq + i);
  s = (uint16_t) ~ref_l4(ip, th, udp ? 17 : 6, head + n);
  /* 0 and ffff are one value of the sum: a tcp here never has it, by its
     window */
  if ((!udp) && (!s))
    {
    th[14] += 1;
    s = (uint16_t) ~ref_l4(ip, th, 6, head + n);
    }
  put16(th + (udp ? 6 : 16), s ? s : 0xffff);
  return l4 + head + n;
}

/* what a guest leaves in the checksum: the sum of the pseudo header */
static void left_pseudo(uint8_t *p, int l4, int v6, int udp, int len)
{
  uint8_t *ip = p + l4 - (v6 ? 40 : 20);
  put16(p + l4 + (udp ? 6 : 16),
        ref_sum(v6 ? ip + 8 : ip + 12, v6 ? 32 : 8,
                (udp ? 17 : 6) + len - l4));
}

static void same(uint8_t *f, int len)
{
  if (g_seen >= g_nb)
    bad("a frame more than given", g_seen);
  if ((len != g_len[g_seen]) || memcmp(f, g_in[g_seen], len))
    {
    int i = 0;
    while ((i < len) && (f[i] == g_in[g_seen][i]))
      i++;
    fprintf(stderr, "%d bytes for %d, the first other at %d\n", len,
            g_len[g_seen], i);
    bad("not the frame given", g_seen);
    }
  g_seen += 1;
}

/* what was written to the tap, cut as the kernel does */
static void look(void)
{
  static uint8_t msg[TAP_BIG_MAX + 64], out[TAP_FRAME_MAX];
  struct virtio_net_hdr h;
  uint8_t *f;
  t_cut cut;
  int n, len;
  while ((n = (int) recv(g_sock[1], msg, sizeof(msg), MSG_DONTWAIT)) > 0)
    {
    memcpy(&h, msg, sizeof(h));
    len = n - (int) sizeof(h);
    f = malloc(len);
    memcpy(f, msg + sizeof(h), len);
    tap_csum_finish(&h, f, h.gso_type ? 0 : len);
    if (!h.gso_type)
      same(f, len);
    else if (len > 65535 + 22)
      bad("more than an ip packet", g_seen);
    else if (tap_cut_start(&cut, &h, f, len, TAP_FRAME_MAX))
      bad("a join that cannot be cut", g_seen);
    else
      {
      if (g_seen & 1)
        tap_cut_left(&cut);
      while ((n = tap_cut_next(&cut, out)))
        {
        h = cut.h;
        tap_csum_finish(&h, out, n);
        same(out, n);
        }
      }
    free(f);
    }
  if (g_tap.refused || g_tap.gone)
    bad("a write refused", g_seen);
}

static void stream(const uint8_t *d, size_t size)
{
  static uint8_t f[TAP_FRAME_MAX];
  struct virtio_net_hdr h;
  t_join j;
  uint32_t seq = 0xfffff000;
  int i, n, flags, id = 65500, v6 = d[0] & 1, vlan = (d[0] >> 1) % 3;
  int opt = ((d[0] >> 3) & 3) * 4, mss = 100 + d[1] * 5;
  int udp = (d[0] >> 5) & 1, left = (d[0] >> 6) & 1;
  int l4 = 14 + 4 * vlan + (v6 ? 40 : 20);
  uint8_t *p;
  memset(&j, 0, sizeof(j));
  j.tap = &g_tap;
  g_tap.uso = !(d[0] >> 7);
  g_nb = g_seen = 0;
  for (i = 2; ((size_t) i + 1 < size) && (g_nb < MAX_IN); i += 2)
    {
    n = mss;
    flags = 0x10;
    if (d[i] == 1)
      flags |= 0x08;
    if (d[i] == 2)
      n = d[i + 1];
    if (d[i] == 3)
      seq += d[i + 1];
    if (d[i] == 4)
      id += d[i + 1];
    if (d[i] == 5)
      flags = d[i + 1];
    n = put_frame(f, v6, vlan, opt, seq, id, udp ? -1 : flags, n, d[i + 1]);
    /* a byte anywhere in the headers, a pad, a byte of the data */
    if (d[i] == 6)
      f[d[i + 1] % 94] ^= 0x20;
    if (d[i] == 7)
      memset(f + n, 0, 4);
    if (d[i] == 8)
      f[n - 1] ^= 1;
    g_len[g_nb] = n + ((d[i] == 7) ? 4 : 0);
    g_in[g_nb] = frame_dup(f, g_len[g_nb]);
    g_nb += 1;
    seq += (d[i] == 2) ? d[i + 1] : mss;
    id += 1;
    p = g_in[g_nb - 1];
    memset(&h, 0, sizeof(h));
    /* 10, 11: this one done in a stream of others left to the offload */
    if (left && ((d[i] < 6) || (d[i] == 9) || (d[i] > 11)))
      {
      p = g_left[g_nb - 1] = frame_dup(p, g_len[g_nb - 1]);
      h.flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
      h.csum_start = l4;
      h.csum_offset = udp ? 6 : 16;
      left_pseudo(p, l4, v6, udp, g_len[g_nb - 1]);
      }
    tap_join_tx(&j, (d[i] == 11) ? NULL : &h, p, g_len[g_nb - 1]);
    look();
    if (d[i] == 9)
      {
      tap_join_flush(&j);
      look();
      }
    }
  tap_join_flush(&j);
  look();
  if (g_seen != g_nb)
    bad("a frame less than given", g_seen);
  for (i = 0; i < g_nb; i++)
    {
    frame_free(g_in[i]);
    frame_free(g_left[i]);
    g_left[i] = NULL;
    }
}

/* a large tcp in a vxlan, its outer checksum there or not: every frame cut
   has the four right */
static void tunnel(const uint8_t *d)
{
  static uint8_t f[50 + 134 + 16 * 1000], out[TAP_FRAME_MAX];
  struct virtio_net_hdr h;
  t_cut cut;
  int v6 = d[0] & 1, l4 = 50 + 14 + (v6 ? 40 : 20), mss = 100 + d[1] * 3;
  int n, len, all = 0, data = 1 + ((d[2] << 8) | d[3]) % (16 * mss);
  len = l4 + 20 + data;
  put_frame(f, 0, 0, 0, 0, 3, -1, len - 42, 0);
  put_frame(f + 50, v6, 0, 0, 7, 9, 0x18, data, d[4]);
  put16(f + 36, 4789);
  put16(f + 40, (d[0] & 2) ? 1 : 0);
  memset(f + 42, 0, 8);
  f[42] = 8;
  memset(&h, 0, sizeof(h));
  h.flags = VIRTIO_NET_HDR_F_NEEDS_CSUM;
  h.gso_type = v6 ? VIRTIO_NET_HDR_GSO_TCPV6 : VIRTIO_NET_HDR_GSO_TCPV4;
  h.gso_size = mss;
  h.csum_start = l4;
  h.csum_offset = 16;
  if (tap_cut_start(&cut, &h, f, len, TAP_FRAME_MAX))
    bad("a vxlan that cannot be cut", len);
  tap_cut_left(&cut);
  if (cut.h.flags)
    bad("a vxlan whose checksums are left", len);
  while ((n = tap_cut_next(&cut, out)))
    {
    all += n - l4 - 20;
    if ((ref_sum(out + 14, 20, 0) != 0xffff) ||
        ((!v6) && (ref_sum(out + 64, 20, 0) != 0xffff)) ||
        (ref_l4(out + 64, out + l4, 6, n - l4) != 0xffff) ||
        ((d[0] & 2) && (ref_l4(out + 14, out + 34, 17, n - 34) != 0xffff)) ||
        ((!(d[0] & 2)) && (out[40] || out[41])))
      bad("a frame cut of a vxlan with a wrong checksum", n);
    }
  if (all != data)
    bad("a vxlan cut short", all);
}

static void any(const uint8_t *d, size_t size)
{
  static uint8_t out[TAP_FRAME_MAX];
  struct virtio_net_hdr h, left;
  uint8_t *f;
  t_cut cut;
  int len, n, nb = 0;
  if (size < sizeof(h) + 1)
    return;
  memcpy(&h, d, sizeof(h));
  len = (int) (size - sizeof(h));
  f = malloc(len);
  memcpy(f, d + sizeof(h), len);
  if (!tap_cut_start(&cut, &h, f, len, TAP_FRAME_MAX))
    {
    if (d[size - 1] & 1)
      tap_cut_left(&cut);
    while ((n = tap_cut_next(&cut, out)))
      {
      left = cut.h;
      tap_csum_finish(&left, out, n);
      if ((n > TAP_FRAME_MAX) || (n <= 0) || (++nb > len))
        bad("a cut out of its bounds", nb);
      if (ref_l4(out + cut.l3, out + cut.l4, cut.proto, n - cut.l4) != 0xffff)
        bad("a cut with a wrong checksum", nb);
      }
    }
  tap_csum_finish(&h, f, len);
  free(f);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  int big = 4 * 1024 * 1024;
  if (g_sock[0] < 0)
    {
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, g_sock))
      abort();
    setsockopt(g_sock[0], SOL_SOCKET, SO_SNDBUF, &big, sizeof(big));
    g_tap.fd = g_sock[0];
    }
  if (size < 4)
    return 0;
  if ((data[0] & 3) == 3)
    {
    if (size > 5)
      tunnel(data + 1);
    }
  else if (data[0] & 1)
    any(data + 1, size - 1);
  else
    stream(data + 1, size - 1);
  return 0;
}

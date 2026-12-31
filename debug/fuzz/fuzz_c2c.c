/* build: CLOONSRC/c2c/src/c2c_wire.c CLOONSRC/c2c/src/packet_mss_clamp.c CLOONSRC/c2c/src/packet_arp_mangle.c */
/* the datagrams of a c2c, those of a peer first: any header on any bytes, by
   the reader of the wire, then the mss and the macs of what it gives. Frames
   cut in datagrams for any path and read back, a datagram lost here and
   there, must be the same frames, in their order. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "io_clownix.h"
#include "../../cloonix/cloonsrc/c2c/src/c2c_wire.h"
#include "../../cloonix/cloonsrc/c2c/src/packet_mss_clamp.h"
#include "../../cloonix/cloonsrc/c2c/src/packet_arp_mangle.h"

static t_c2c_rx g_rx;
static uint8_t g_frame[C2C_FRAME_MAX];
static int g_len, g_lose, g_nb, g_lost, g_given;

static void out(uint8_t *dgram, int len)
{
  uint8_t *d = malloc(len), *frame;
  int n, missing;
  memcpy(d, dgram, len);
  g_nb += 1;
  if (g_lose && !(g_nb % g_lose))
    g_lost += 1;
  else if (c2c_wire_rx(&g_rx, d, len, &frame, &n, &missing) == c2c_rx_frame)
    {
    g_given += 1;
    if ((n != g_len) || memcmp(frame, g_frame, n))
      abort();
    }
  free(d);
}

static void any_dgram(const uint8_t *data, int len)
{
  uint8_t *d = malloc(len + 1), *frame, *f;
  int n, missing, res;
  memcpy(d, data, len);
  res = c2c_wire_rx(&g_rx, d, len, &frame, &n, &missing);
  if ((res == c2c_rx_frame) || (res == c2c_rx_probe))
    {
    f = malloc(n);
    memcpy(f, frame, n);
    packet_arp_mangle(1, n, f);
    packet_arp_mangle(0, n, f);
    packet_mss_clamp(n, f);
    free(f);
    }
  free(d);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static uint8_t head[C2C_HDR + 64];
  uint32_t seq;
  int max, i, off, n;
  if (size < 8)
    return 0;
  memset(&g_rx, 0, sizeof(g_rx));
  packet_mss_clamp_frame_max(128 + data[1] * 8);
  if (data[0] & 1)
    {
    for (off = 2; off < (int) size; off += n)
      {
      n = 1 + data[off] % 64;
      if (n > (int) size - off)
        n = size - off;
      memcpy(head, data + off, n);
      /* a header of its own, near enough to pass the first checks */
      if (data[0] & 2)
        {
        head[0] = C2C_MAGIC;
        head[1] = C2C_KIND_DATA;
        }
      any_dgram(head, n);
      }
    return 0;
    }
  max = C2C_PAYLOAD_MIN + ((data[1] << 8) | data[2]) % 9100;
  g_lose = data[3] % 16;
  seq = ((uint32_t) data[4] << 24) - 3;
  g_nb = g_lost = g_given = 0;
  for (i = 0; i < 12; i++)
    {
    g_len = 1 + ((data[5 + (i % 3)] << 6) + i * data[6]) % C2C_FRAME_MAX;
    for (n = 0; n < g_len; n++)
      g_frame[n] = data[(n + i) % size];
    if (c2c_wire_split(C2C_KIND_DATA, seq + i, g_frame, g_len, max, out) < 0)
      return 0;
    }
  if ((g_given < 12 - g_lost) || ((!g_lost) && (g_given != 12)))
    abort();
  return 0;
}

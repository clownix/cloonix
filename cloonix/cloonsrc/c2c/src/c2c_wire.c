/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdint.h>
#include <string.h>

#include "net_bytes.h"
#include "c2c_wire.h"

static void head(uint8_t *d, uint8_t kind, int idx, int count, uint32_t seq,
                 int len, int off)
{
  d[0] = C2C_MAGIC;
  d[1] = kind;
  d[2] = (uint8_t) idx;
  d[3] = (uint8_t) count;
  put32(d + 4, seq);
  put16(d + 8, (uint16_t) len);
  put16(d + 10, (uint16_t) off);
}

void c2c_wire_head(uint8_t *dgram, uint32_t seq, int len)
{
  head(dgram, C2C_KIND_DATA, 0, 1, seq, len, 0);
}

int c2c_wire_split(uint8_t kind, uint32_t seq, uint8_t *frame, int len,
                   int payload_max, t_c2c_out out)
{
  uint8_t dgram[C2C_HDR + C2C_FRAME_MAX];
  int i, count, chunk, off, n;
  if ((len <= 0) || (len > C2C_FRAME_MAX) || (payload_max < C2C_PAYLOAD_MIN))
    return -1;
  count = (len + payload_max - 1) / payload_max;
  if (count > C2C_MAX_CHUNKS)
    return -1;
  /* chunks of equal size, none ending tiny */
  chunk = (len + count - 1) / count;
  for (i = 0, off = 0; i < count; i++, off += n)
    {
    n = (len - off < chunk) ? (len - off) : chunk;
    head(dgram, kind, i, count, seq, len, off);
    memcpy(dgram + C2C_HDR, frame + off, n);
    out(dgram, C2C_HDR + n);
    }
  return count;
}

int c2c_wire_join(uint8_t *d, int len, uint8_t *frame, uint32_t *seq)
{
  memcpy(frame + get16(d + 10), d + C2C_HDR, len - C2C_HDR);
  *seq = get32(d + 4);
  return (d[2] == d[3] - 1) ? get16(d + 8) : 0;
}

static void lost(t_c2c_rx *rx, int nb, int *missing)
{
  rx->missing += nb;
  rx->win_missing += nb;
  *missing += nb;
  if (nb > rx->win_max_gap)
    rx->win_max_gap = nb;
}

static int deliver(t_c2c_rx *rx, uint32_t seq, uint8_t *data, int len,
                   uint8_t **frame, int *flen)
{
  rx->last = seq;
  rx->frames += 1;
  rx->win_frames += 1;
  *frame = data;
  *flen = len;
  return c2c_rx_frame;
}

int c2c_wire_rx(t_c2c_rx *rx, uint8_t *d, int len,
                uint8_t **frame, int *flen, int *missing)
{
  int idx, count, total, off, n, ahead;
  uint32_t seq;
  *frame = NULL;
  *flen = 0;
  *missing = 0;
  if ((len < C2C_HDR + 1) || (d[0] != C2C_MAGIC))
    return c2c_rx_bad;
  idx = d[2];
  count = d[3];
  seq = get32(d + 4);
  total = get16(d + 8);
  off = get16(d + 10);
  n = len - C2C_HDR;
  if ((count < 1) || (count > C2C_MAX_CHUNKS) || (idx >= count) ||
      (total > C2C_FRAME_MAX) || (off + n > total))
    return c2c_rx_bad;
  if (len > rx->win_max_len)
    rx->win_max_len = len;
  if (d[1] == C2C_KIND_PROBE)
    {
    if (count != 1)
      return c2c_rx_bad;
    *frame = d + C2C_HDR;
    *flen = n;
    return c2c_rx_probe;
    }
  if (d[1] != C2C_KIND_DATA)
    return c2c_rx_bad;
  if (!rx->started)
    {
    rx->started = 1;
    rx->last = seq - 1;
    }
  /* a frame not complete when a later one comes lost a chunk */
  if (rx->asm_on && ((int32_t) (seq - rx->asm_seq) > 0))
    {
    rx->asm_on = 0;
    rx->broken += 1;
    lost(rx, 1, missing);
    rx->last = rx->asm_seq;
    }
  ahead = (int32_t) (seq - (rx->last + 1));
  if (ahead < 0)
    {
    /* overtaken or sent twice: a whole one goes on, the sequence stays */
    rx->late += 1;
    if (count == 1)
      {
      rx->frames += 1;
      *frame = d + C2C_HDR;
      *flen = n;
      return c2c_rx_frame;
      }
    return c2c_rx_none;
    }
  if (ahead > 0)
    {
    rx->gaps += 1;
    lost(rx, ahead, missing);
    rx->last = seq - 1;
    }
  if (count == 1)
    return deliver(rx, seq, d + C2C_HDR, n, frame, flen);
  if (!rx->asm_on)
    {
    rx->asm_on = 1;
    rx->asm_seq = seq;
    rx->asm_total = total;
    rx->asm_count = count;
    rx->asm_bytes = 0;
    rx->asm_mask = 0;
    }
  else if ((total != rx->asm_total) || (count != rx->asm_count))
    return c2c_rx_bad;
  if (!(rx->asm_mask & (1U << idx)))
    {
    memcpy(rx->asm_buf + off, d + C2C_HDR, n);
    rx->asm_mask |= (1U << idx);
    rx->asm_bytes += n;
    }
  if (rx->asm_mask != (1U << count) - 1)
    return c2c_rx_none;
  rx->asm_on = 0;
  if (rx->asm_bytes != total)
    {
    rx->last = seq;
    return c2c_rx_bad;
    }
  return deliver(rx, seq, rx->asm_buf, total, frame, flen);
}

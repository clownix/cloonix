/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>

#include "io_clownix.h"
#include "air_link.h"

#define REC_LEN 2

void air_link_init(t_air_batch *b, const char *label)
{
  memset(b, 0, sizeof(t_air_batch));
  snprintf(b->label, sizeof(b->label), "%s", label);
  b->max = AIR_LINK_MSG;
}

void air_link_bound(t_air_batch *b, int snd)
{
  b->max = AIR_LINK_MSG;
  if ((snd > 64) && (snd - 64 < b->max))
    b->max = snd - 64;
}

static void dropped(t_air_batch *b, int nb)
{
  b->dropped += nb;
  if (say_due(&(b->say)))
    KERR("WARNING %s is not taking frames, %d bytes queued, %lu dropped so "
         "far", b->label, AIR_LINK_QUEUE, b->dropped);
}

int air_link_flush(t_air_batch *b, int llid)
{
  int res;
  if (!b->len)
    return 0;
  res = watch_tx_queued(llid, b->len, (char *) b->buf, AIR_LINK_QUEUE);
  if (res == -1)
    dropped(b, b->count);
  b->len = 0;
  b->count = 0;
  return (res < 0) ? res : 0;
}

int air_link_put(t_air_batch *b, int llid, int type, const char *name,
                 const uint8_t *pay, int len)
{
  int rec = REC_LEN + AIR_LINK_HEAD + len;
  uint8_t *p;
  if ((len < 0) || (rec > b->max) || (rec - REC_LEN > 0xffff))
    return -1;
  if (channel_get_tx_queue_len(llid) + b->len + rec > AIR_LINK_QUEUE)
    {
    dropped(b, 1);
    return -3;
    }
  if ((b->len + rec > b->max) && (air_link_flush(b, llid) == -2))
    return -2;
  p = b->buf + b->len;
  p[0] = (uint8_t) ((rec - REC_LEN) >> 8);
  p[1] = (uint8_t) ((rec - REC_LEN) & 0xff);
  memset(p + REC_LEN, 0, AIR_LINK_HEAD);
  p[REC_LEN] = (uint8_t) type;
  strncpy((char *) p + REC_LEN + 1, name, MAX_NAME_LEN - 1);
  if (len)
    memcpy(p + REC_LEN + AIR_LINK_HEAD, pay, len);
  b->len += rec;
  b->count += 1;
  return 0;
}

int air_link_records(uint8_t *msg, int len, void (*rx)(uint8_t *rec, int len))
{
  int off = 0, rl;
  while (off < len)
    {
    if (off + REC_LEN > len)
      return -1;
    rl = (msg[off] << 8) | msg[off + 1];
    if ((rl <= AIR_LINK_HEAD) || (off + REC_LEN + rl > len))
      return -1;
    rx(msg + off + REC_LEN, rl);
    off += REC_LEN + rl;
    }
  return 0;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A full tcp segment fills its frame; a frame over what one datagram
   carries on the path goes in two. The mss of every syn, both ways, is
   lowered so that a full segment fits one datagram (udp.c sets the size). */
#include <stdint.h>

#include "net_bytes.h"
#include "packet_mss_clamp.h"

/* the frame bytes one datagram carries: path mtu less ip, udp, c2c header;
   the threads of both directions read it */
static int g_frame_max = 1500 - 28 - 12;

void packet_mss_clamp_frame_max(int frame_max)
{
  __atomic_store_n(&g_frame_max, frame_max, __ATOMIC_RELAXED);
}

void packet_mss_clamp(int len, uint8_t *data)
{
  int i, l2 = 12, ip, ihl, end, doff, olen, mss_max;
  int frame_max = __atomic_load_n(&g_frame_max, __ATOMIC_RELAXED);
  uint16_t type;
  uint8_t *th;
  if (len < 14)
    return;
  type = get16(data + l2);
  for (i = 0; (i < 2) && ((type == 0x8100) || (type == 0x88A8)); i++)
    {
    l2 += 4;
    if (len < l2 + 2)
      return;
    type = get16(data + l2);
    }
  ip = l2 + 2;
  if (type == 0x0800)
    {
    /* a later fragment has no tcp header */
    if ((len < ip + 20) || ((data[ip] >> 4) != 4) || (data[ip + 9] != 6) ||
        (get16(data + ip + 6) & 0x1FFF))
      return;
    ihl = (data[ip] & 0x0F) * 4;
    end = ip + get16(data + ip + 2);
    mss_max = frame_max - ip - 40;
    }
  else if (type == 0x86DD)
    {
    /* a syn behind extension headers stays as it is */
    if ((len < ip + 40) || ((data[ip] >> 4) != 6) || (data[ip + 6] != 6))
      return;
    ihl = 40;
    end = ip + 40 + get16(data + ip + 4);
    mss_max = frame_max - ip - 60;
    }
  else
    return;
  if ((ihl < 20) || (end > len) || (ip + ihl + 20 > end))
    return;
  th = data + ip + ihl;
  doff = (th[12] >> 4) * 4;
  if ((!(th[13] & 0x02)) || (doff < 20) || (ip + ihl + doff > end))
    return;
  for (i = 20; (i < doff) && (th[i] != 0); i += olen)
    {
    olen = 1;
    if (th[i] == 1)
      continue;
    if ((i + 1 >= doff) || (th[i + 1] < 2) || (i + th[i + 1] > doff))
      return;
    olen = th[i + 1];
    if ((th[i] == 2) && (olen == 4))
      {
      if (get16(th + i + 2) > mss_max)
        tcp_set16(th, i + 2, (uint16_t) mss_max);
      return;
      }
    }
}

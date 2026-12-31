/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The capture of the air: every pdu sent, LINKTYPE_BLUETOOTH_LE_LL_WITH_PHDR
   (256) of pcap, its channel, its rssi, its access address and its CRC of
   vol 6 part B 3.1.1, read by the btle dissector of wireshark, to the
   subscribers of its socket. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "bt.h"

#define BT_NOISE_CAP (-105)

static void put32(uint8_t *p, uint32_t v)
{
  put16(p, v & 0xffff);
  put16(p + 2, v >> 16);
}

/* the CRC of a pdu, its bits from the least significant one, the polynomial
   x^24 + x^10 + x^9 + x^6 + x^4 + x^3 + x + 1, the register loaded with
   the CRCInit its last bit first; sent least significant byte first */
uint32_t ble_crc(uint32_t init, uint8_t *d, int len)
{
  uint32_t state = 0;
  uint8_t cur;
  int i, j, bit;
  for (i = 0; i < 24; i++)
    if (init & (1u << i))
      state |= 1u << (23 - i);
  for (i = 0; i < len; i++)
    {
    cur = d[i];
    for (j = 0; j < 8; j++)
      {
      bit = (state ^ cur) & 1;
      cur >>= 1;
      state >>= 1;
      if (bit)
        {
        state |= 1 << 23;
        state ^= 0x5a6000;
        }
      }
    }
  return state;
}

/* the rf channel of a channel index, 2402 + 2 * rf MHz */
static int rf_of(int ch)
{
  if (ch == 37)
    return 0;
  if (ch == 38)
    return 12;
  if (ch == 39)
    return 39;
  return (ch <= 10) ? ch + 1 : ch + 2;
}

/* a pdu, its header and payload, on channel ch: dir 0 advertising, 2 the
   central to the peripheral, 3 the peripheral to the central, CAP_CLEAR
   an encrypted link: its flag decrypted, read as clear by wireshark */
void cap_pdu(int ch, double rssi, uint32_t aa, uint32_t crc_init,
             int dir, uint8_t *hdr_pdu, int len)
{
  uint8_t r[10 + 4 + 2 + 255 + 3];
  uint32_t crc;
  int n = 10 + 4 + len + 3, flags;
  if ((!sky_takes()) || (len > 2 + 255))
    return;
  r[0] = (uint8_t) rf_of(ch);
  r[1] = (uint8_t) (int8_t) lround(rssi);
  r[2] = (uint8_t) (int8_t) BT_NOISE_CAP;
  r[3] = 0;
  put32(r + 4, aa);
  /* dewhitened, signal and noise valid, reference access address valid,
     the CRC checked and valid, the direction, decrypted */
  flags = 0x0001 | 0x0002 | 0x0004 | 0x0010 | 0x0400 | 0x0800 |
          ((dir & 3) << 7) | ((dir & CAP_CLEAR) ? 0x0008 : 0);
  r[8] = flags & 0xff;
  r[9] = (flags >> 8) & 0xff;
  put32(r + 10, aa);
  memcpy(r + 14, hdr_pdu, len);
  crc = ble_crc(crc_init, hdr_pdu, len);
  r[14 + len] = crc & 0xff;
  r[15 + len] = (crc >> 8) & 0xff;
  r[16 + len] = (crc >> 16) & 0xff;
  sky_put(r, n, NULL, 0);
}

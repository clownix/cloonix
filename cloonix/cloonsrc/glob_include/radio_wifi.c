/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include "radio_wifi.h"

/* the legacy rates of hwsim, 2.4 GHz from 0, 5 GHz from 4: Mb/s, and the
   snr through which half the frames go */
static const double g_leg_mbps[12] = { 1, 2, 5.5, 11, 6, 9, 12, 18, 24, 36,
                                       48, 54 };
static const double g_leg_snr[12] = { 1, 3, 5, 8, 4, 5, 7, 9, 12, 16, 20,
                                      22 };
/* mcs 0..9 of one stream at 20 MHz */
static const double g_mcs_mbps[10] = { 6.5, 13, 19.5, 26, 39, 52, 58.5, 65,
                                       78, 86.7 };
static const double g_mcs_snr[10] = { 4, 7, 9, 12, 16, 20, 21, 23, 28, 30 };

static int width_db(uint16_t flags)
{
  if (flags & RADIO_RC_160)
    return 9;
  if (flags & RADIO_RC_80)
    return 6;
  if (flags & RADIO_RC_40)
    return 3;
  return 0;
}

static double width_mult(uint16_t flags)
{
  if (flags & RADIO_RC_160)
    return 9.0;
  if (flags & RADIO_RC_80)
    return 4.5;
  if (flags & RADIO_RC_40)
    return 2.077;
  return 1.0;
}

/* a rate of hwsim: legacy index, ht mcs 0..31, vht nss-1 << 4 | mcs */
static void rate_of(int idx, uint16_t flags, uint32_t freq, int *leg,
                    int *mcs, int *nss)
{
  *leg = -1;
  *mcs = 0;
  *nss = 1;
  if (idx < 0)
    idx = 0;
  if (flags & RADIO_RC_VHT_MCS)
    {
    *mcs = idx & 0x0f;
    *nss = ((idx >> 4) & 0x07) + 1;
    }
  else if (flags & RADIO_RC_MCS)
    {
    *mcs = idx % 8;
    *nss = (idx / 8) + 1;
    }
  else
    *leg = idx + ((freq >= 3000) ? 4 : 0);
  if (*mcs > 9)
    *mcs = 9;
  if (*leg > 11)
    *leg = 11;
}

double radio_rate_snr(int idx, uint16_t flags, uint32_t freq)
{
  int leg, mcs, nss;
  rate_of(idx, flags, freq, &leg, &mcs, &nss);
  if (leg >= 0)
    return g_leg_snr[leg];
  return g_mcs_snr[mcs] + 3.0 * (nss - 1) + width_db(flags);
}

double radio_rate_mbps(int idx, uint16_t flags, uint32_t freq)
{
  int leg, mcs, nss;
  rate_of(idx, flags, freq, &leg, &mcs, &nss);
  if (leg >= 0)
    return g_leg_mbps[leg];
  return g_mcs_mbps[mcs] * nss * width_mult(flags);
}

/* the rate index of a frame given to hwsim, which drops one past the legacy
   rates of the band: an mcs as the ofdm rate under it */
uint32_t radio_rx_rate(int idx, uint16_t flags, uint32_t freq)
{
  static const int ofdm[10] = { 0, 2, 3, 4, 5, 6, 7, 7, 7, 7 };
  int leg, mcs, nss, low = (freq >= 3000) ? 4 : 0;
  rate_of(idx, flags, freq, &leg, &mcs, &nss);
  if (leg >= 0)
    return (uint32_t) (leg - low);
  return (uint32_t) (4 - low + ofdm[mcs]);
}

/* the share of the frames through: half at the snr of the rate, 95 % two
   dB above, 5 % two dB below */
double radio_through(double snr, int idx, uint16_t flags, uint32_t freq)
{
  double e = 1.0 - 1.5 * (snr - radio_rate_snr(idx, flags, freq)) / 4096;
  int i;
  /* e^x is (1 + x / 4096)^4096: the agent of a kvm goes without libm */
  for (i = 0; i < 12; i++)
    e *= e;
  return 1.0 / (1.0 + e);
}

/* a draw of the fading, dB: a gaussian by the sum of 12 */
double radio_fade(double fading)
{
  double sum = -6.0;
  int i;
  if (fading == 0)
    return 0;
  for (i = 0; i < 12; i++)
    sum += drand48();
  return fading * sum;
}

/* the flags of rate i of HWSIM_ATTR_TX_INFO_FLAGS, packed s8 idx u16 */
uint16_t radio_rate_flags(uint8_t *fl, int flen, int i)
{
  uint16_t v = 0;
  if (fl && (flen >= 3 * (i + 1)))
    memcpy(&v, fl + 3 * i + 1, 2);
  return v;
}

/* a unicast down its chain of rates, each tried its count of times: the
   count of the attempt through written back and the rates after it -1;
   1 through, its rate in idx and flags */
int radio_chain(uint8_t *info, int ilen, uint8_t *fl, int flen, double snr,
                double fading, uint32_t freq, int *idx, uint16_t *flags)
{
  int i, a, n = ilen / 2, done = 0;
  int8_t r;
  uint16_t f;
  *idx = -1;
  *flags = 0;
  if (n > RADIO_MAX_RATES)
    n = RADIO_MAX_RATES;
  for (i = 0; i < n; i++)
    {
    r = (int8_t) info[2 * i];
    if (done)
      {
      info[2 * i] = 0xff;
      info[2 * i + 1] = 0;
      continue;
      }
    if (r < 0)
      break;
    f = radio_rate_flags(fl, flen, i);
    *idx = r;
    *flags = f;
    for (a = 1; a <= info[2 * i + 1]; a++)
      if (drand48() < radio_through(snr + radio_fade(fading), r, f, freq))
        {
        info[2 * i + 1] = (uint8_t) a;
        done = 1;
        break;
        }
    }
  return done;
}

/* the best mcs of one stream at 20 MHz with 90 % of its frames through,
   -1 for none */
int radio_best_mcs(double snr)
{
  int m;
  for (m = 7; m >= 0; m--)
    if (radio_through(snr, m, RADIO_RC_MCS, RADIO_FREQ_DEFAULT) >= 0.9)
      return m;
  return -1;
}

/* an addba request in the clear: its block ack policy set to delayed, its
   receiver declines it; hwsim gives rate control no status of a frame of
   a block ack agreement. 1 when changed */
int radio_addba_delayed(uint8_t *frame, int len)
{
  int h = 24;
  if ((len < 2) || (frame[0] != 0xd0) || (frame[1] & 0x40))
    return 0;
  if (frame[1] & 0x80)
    h += 4;
  if ((len < h + 5) || (frame[h] != 3) || (frame[h + 1] != 0) ||
      (!(frame[h + 3] & 0x02)))
    return 0;
  frame[h + 3] &= (uint8_t) ~0x02;
  return 1;
}

int radio_snr_byte(double snr)
{
  double v = snr + RADIO_SNR_BIAS + 0.5;
  return (v < 0) ? 0 : (v > 254) ? 254 : (int) v;
}

/* the receive buffer of a medium socket: RADIO_MEDIUM_RCVBUF forced past
   rmem_max, else what rmem_max gives (a toy); the bytes got, err the errno
   of the force when they are fewer than asked, else 0 */
int radio_medium_rcvbuf(int fd, int *err)
{
  int sz = RADIO_MEDIUM_RCVBUF, got = 0, force_err = 0;
  socklen_t len = sizeof(got);
  *err = 0;
  if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &sz, sizeof(sz)))
    {
    force_err = errno;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &sz, sizeof(sz));
    }
  getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &got, &len);
  if (got < sz)
    *err = force_err;
  return got;
}

static void nl_send(t_nl_batch *b, int fd, void *buf, int len, int count)
{
  if (send(fd, buf, len, 0) < 0)
    {
    b->lost += count;
    b->err = errno;
    }
}

/* the others run meanwhile; a sleep takes 60 us at least */
static void let_go(int us)
{
  struct timespec t, end;
  if (us > 100)
    usleep(us);
  else
    {
    clock_gettime(CLOCK_MONOTONIC, &end);
    end.tv_nsec += us * 1000;
    do
      {
      sched_yield();
      clock_gettime(CLOCK_MONOTONIC, &t);
      }
    while ((t.tv_sec == end.tv_sec) && (t.tv_nsec < end.tv_nsec));
    }
}

void radio_nl_flush(t_nl_batch *b, int fd)
{
  if (b->wait)
    let_go(b->wait);
  b->waited += b->wait;
  b->wait = 0;
  if (b->len)
    nl_send(b, fd, b->buf, b->len, b->count);
  b->len = 0;
  b->count = 0;
}

void radio_nl_add(t_nl_batch *b, int fd, void *msg, int len)
{
  int room = (len + 3) & ~3;
  if (b->len + room > RADIO_NL_BATCH)
    radio_nl_flush(b, fd);
  if (room > RADIO_NL_BATCH)
    nl_send(b, fd, msg, len, 1);
  else
    {
    memcpy(b->buf + b->len, msg, len);
    memset(b->buf + b->len + len, 0, room - len);
    b->len += room;
    b->count += 1;
    }
}

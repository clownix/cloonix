/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The wifi radio of the map: the signal of a frame from the distance, its
   chance through from its rate and its signal to noise ratio. */
#ifndef RADIO_WIFI_H
#define RADIO_WIFI_H
#include <stdint.h>

/* the signal a radio off the map hears and is heard at */
#define AIR_SIGNAL (-50)
#define RADIO_NOISE_DBM (-94.0)
#define RADIO_POWER_DBM 20
#define RADIO_POWER_MIN 0
#define RADIO_POWER_MAX 30
#define RADIO_FADING_MAX 20
#define RADIO_FREQ_DEFAULT 2437
/* the regulatory domain of a radio, hwsim_world_regdom_custom_01: channels
   1 to 11 and 14, 36 to 48, 149 to 165, 171 to 185 of the ITS at 5.9 GHz,
   whatever the country of the host */
#define RADIO_REGDOM 0
/* the receive buffer of a medium socket, its frames lost past it */
#define RADIO_MEDIUM_RCVBUF (4 * 1024 * 1024)
/* the snr byte of a peer of a kvm radio: snr + 100, 255 off the map */
#define RADIO_SNR_OFF 255
#define RADIO_SNR_BIAS 100

/* the flags of a rate of hwsim */
#define RADIO_RC_MCS     (1 << 3)
#define RADIO_RC_40      (1 << 5)
#define RADIO_RC_VHT_MCS (1 << 8)
#define RADIO_RC_80      (1 << 9)
#define RADIO_RC_160     (1 << 10)
#define RADIO_MAX_RATES  4

double radio_rate_snr(int idx, uint16_t flags, uint32_t freq);
double radio_rate_mbps(int idx, uint16_t flags, uint32_t freq);
uint32_t radio_rx_rate(int idx, uint16_t flags, uint32_t freq);
double radio_through(double snr, int idx, uint16_t flags, uint32_t freq);
double radio_fade(double fading);
uint16_t radio_rate_flags(uint8_t *fl, int flen, int i);
int radio_chain(uint8_t *info, int ilen, uint8_t *fl, int flen, double snr,
                double fading, uint32_t freq, int *idx, uint16_t *flags);
int radio_best_mcs(double snr);
int radio_snr_byte(double snr);
int radio_addba_delayed(uint8_t *frame, int len);
int radio_medium_rcvbuf(int fd, int *err);

/* the netlink messages of a burst to the kernel in one datagram, each
   processed in turn as if alone: one send for the burst; the messages
   lost when a send fails counted in lost, its errno in err; a
   netlink socket sends its buffer less 32 bytes at once at most. wait: us to
   let go before it is sent */
#define RADIO_NL_BATCH (60 * 1024)
typedef struct t_nl_batch
{
  int len;
  int count;
  int err;
  int wait;
  /* us, all of them */
  unsigned long waited;
  unsigned long lost;
  uint8_t buf[RADIO_NL_BATCH];
} t_nl_batch;
void radio_nl_add(t_nl_batch *b, int fd, void *msg, int len);
void radio_nl_flush(t_nl_batch *b, int fd);

#endif

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* kvm radios (mac80211_hwsim wlan0-3): the agent is the guest's medium,
   frames to and from the host tagged with the radio index; raw genl. */
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>

#include "glob_common.h"
#include "radio_wifi.h"
#include "commun.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <linux/sock_diag.h>
#include "hwsim_nl.h"

#define OFF_SAY_MS 5000

typedef struct t_radio
{
  uint8_t mac[6];
  /* the address the kernel names it by, learnt from its first frame */
  uint8_t addr[6];
  /* the addresses on its air: from doorways, which replaces the list at
     each change, plus those heard since; a unicast to one goes through by
     the snr of its link, RADIO_SNR_OFF off the map, always */
  uint8_t peer[KVMWIFI_MAX_PEERS][6];
  uint8_t snr[KVMWIFI_MAX_PEERS];
  int nb_peer;
  int fading;
  /* the frequency of its last frame sent */
  uint32_t freq;
  /* told in STATE_FILE: frames sent, unicasts lost by the snr, unicasts to
     no peer; frames given, refused on its frequency, on another */
  unsigned long sent, lost, nopeer, given, refused, refused_other;
} t_radio;

/* the frames given lately, by the seq of their message: an error of the
   kernel names its seq */
#define GIVEN_RING 256
typedef struct t_given
{
  uint32_t seq;
  uint32_t freq;
  int idx;
} t_given;
static t_given g_given[GIVEN_RING];

/* what wifi_state of the demos reads in the guest */
#define STATE_FILE "/run/cloonix_wifi"
static int g_state_changed;

static int g_fd = -1;
static int g_fam;
static t_radio g_radio[MAX_VWIF];
static int g_nb;
static uint64_t g_off_said;
static unsigned long g_dropped;
/* told in STATE_FILE: the wakeups on the radios and the messages read */
#define RX_BURST 64
static unsigned long g_wakeups, g_msgs_read;
/* waking an agent asleep is an exit of the vm the sender pays at each frame:
   under a flow, frames less than FLOW_US apart, no sleep before LOOK_US */
#define FLOW_US 1000
#define LOOK_US 200
static uint64_t g_frame_us;
static int g_flow;
/* a flow one way, RUN_MIN frames sent with less than one in 128 heard, that
   come less than GAP_US apart: they wait HOLD_US for those behind, one write
   and its wake ups for all. A tcp, a ping hear more than that */
#define RUN_MIN 256
#define GAP_US 100
#define HOLD_US 200
/* at most: hwsim keeps 100 frames with no status, then frees the oldest */
#define HOLD_NB 32
static int g_run, g_held_nb;
static uint64_t g_gap_us, g_held_us;
/* the frames and tx statuses of a turn of the loop, sent at its end */
static t_nl_batch g_nlb;
static unsigned long g_nlb_said;
static uint64_t g_nlb_said_ms;
static uint64_t g_drop_said;
static unsigned long g_rx_fails;
static uint32_t g_drops;
/* tx statuses the kernel refused: sent again, left */
static unsigned long g_again, g_left;
/* the bursts of frames given to the radios, those over BURST_BIG, near the 92
   datagrams a socket holds, those the kernel took LONG_US to take; between
   two frames, the pauses of FLOW_US to PAUSE_US, their us */
#define BURST_BIG 64
#define LONG_US 1000
#define PAUSE_US 20000
static int g_burst_nb;
static unsigned long g_bursts, g_bursts_big, g_bursts_long, g_pauses,
                     g_pauses_us;
static uint64_t g_rx_said;

static uint64_t msec(void)
{
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return ((uint64_t) tv.tv_sec * 1000) + (tv.tv_usec / 1000);
}

static uint64_t usec(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ((uint64_t) ts.tv_sec * 1000000) + (ts.tv_nsec / 1000);
}

static void flow_seen(void)
{
  uint64_t now = usec();
  g_gap_us = now - g_frame_us;
  g_flow = (g_gap_us < FLOW_US);
  if (!g_flow)
    g_run = 0;
  if ((!g_flow) && (g_gap_us < PAUSE_US))
    {
    g_pauses += 1;
    g_pauses_us += g_gap_us;
    }
  g_frame_us = now;
}

/* with one cpu the sender would wait for it */
int wifi_looks(void)
{
  static int cpus;
  uint64_t now = g_flow ? usec() : 0;
  if (!cpus)
    cpus = (int) sysconf(_SC_NPROCESSORS_ONLN);
  if ((!g_flow) || (cpus < 2) || (now - g_frame_us >= LOOK_US))
    return 0;
  return ((g_held_nb) && (g_held_nb < HOLD_NB) && (g_run >= RUN_MIN) &&
          (g_gap_us < GAP_US) && (now - g_held_us < HOLD_US)) ? 2 : 1;
}

static void to_host(int type, int val, int len, char *data)
{
  char buf[MAX_A2D_LEN];
  int headsize = sock_header_get_size();
  if (len > MAX_A2D_LEN - headsize)
    {
    KERR("WARNING wifi: %d bytes do not fit the virtio channel", len);
    return;
    }
  memcpy(buf + headsize, data, len);
  send_to_virtio(0, 0, 0, type, val, len, buf);
}

static void say(int val, char *txt)
{
  to_host(header_type_wifi_ctrl, val, strlen(txt) + 1, txt);
}

/* the medium */
/* A frame given to the radio came from its air: its sender is a peer
   until doorways sends the next list, before the one it may be late with. */
static void peer_heard(t_radio *r, uint8_t *mac)
{
  int i;
  if (mac[0] & 1)
    return;
  for (i = 0; i < r->nb_peer; i++)
    if (!memcmp(r->peer[i], mac, 6))
      return;
  if (r->nb_peer < KVMWIFI_MAX_PEERS)
    {
    memcpy(r->peer[r->nb_peer], mac, 6);
    r->snr[r->nb_peer] = RADIO_SNR_OFF;
    r->nb_peer += 1;
    }
}

static int peer_of(t_radio *r, uint8_t *mac)
{
  int i;
  for (i = 0; i < r->nb_peer; i++)
    if (!memcmp(r->peer[i], mac, 6))
      return i;
  return -1;
}

/* the radio of a transmitter: its mac, or the mac with 0x40 in the first
   byte, per kernel version */
static int radio_of(uint8_t *t)
{
  uint8_t hw[6];
  int i;
  for (i = 0; i < g_nb; i++)
    {
    memcpy(hw, g_radio[i].mac, 6);
    hw[0] |= 0x40;
    if ((!memcmp(t, g_radio[i].mac, 6)) || (!memcmp(t, hw, 6)))
      {
      memcpy(g_radio[i].addr, t, 6);
      return i;
      }
    }
  return -1;
}

static void tx_status(struct nlattr **a, uint32_t flags, int signal)
{
  char m[512];
  uint32_t sig = (uint32_t) signal;
  genl_begin(m, g_fam, 0, HWSIM_CMD_TX_INFO_FRAME);
  if (genl_put(m, sizeof(m), HWSIM_ATTR_ADDR_TRANSMITTER,
               ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]), 6) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_FLAGS, flags) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_SIGNAL, sig) ||
      genl_put(m, sizeof(m), HWSIM_ATTR_TX_INFO,
               ADATA(a[HWSIM_ATTR_TX_INFO]), ALEN(a[HWSIM_ATTR_TX_INFO])) ||
      genl_put(m, sizeof(m), HWSIM_ATTR_COOKIE,
               ADATA(a[HWSIM_ATTR_COOKIE]), 8))
    KERR("WARNING wifi: a tx status does not build");
  else
    radio_nl_add(&g_nlb, g_fd, m, genl_len(m));
}

/* a unicast to a peer down the rate chain, by the snr of the link: 1
   through, its rate in rate and rflags, its signal in sig */
static int unicast(t_radio *r, int p, struct nlattr **a, uint32_t freq,
                   uint32_t *rate, uint16_t *rflags, int *sig)
{
  uint8_t *fl = NULL;
  int flen = 0, ridx, ok;
  if (r->snr[p] == RADIO_SNR_OFF)
    return 1;
  *sig = (int) r->snr[p] - RADIO_SNR_BIAS + (int) RADIO_NOISE_DBM;
  if (a[HWSIM_ATTR_TX_INFO_FLAGS])
    {
    fl = ADATA(a[HWSIM_ATTR_TX_INFO_FLAGS]);
    flen = ALEN(a[HWSIM_ATTR_TX_INFO_FLAGS]);
    }
  ok = radio_chain(ADATA(a[HWSIM_ATTR_TX_INFO]), ALEN(a[HWSIM_ATTR_TX_INFO]),
                   fl, flen, (double) r->snr[p] - RADIO_SNR_BIAS,
                   (double) r->fading, freq ? freq : RADIO_FREQ_DEFAULT,
                   &ridx, rflags);
  *rate = (ridx < 0) ? 0 : (uint32_t) ridx;
  return ok;
}

/* one frame of the radio: to the host, then its status to the kernel */
static void radio_frame(struct nlmsghdr *nh)
{
  struct nlattr *a[HWSIM_ATTR_MAX_USED + 1];
  char buf[MAX_A2D_LEN];
  uint8_t *frame;
  uint32_t flags, freq = 0, rate = 0;
  uint16_t rflags = 0;
  int len, acked, idx, p, lost = 0, sig = AIR_SIGNAL;
  genl_attrs(nh, a, HWSIM_ATTR_MAX_USED);
  if ((!a[HWSIM_ATTR_ADDR_TRANSMITTER]) || (!a[HWSIM_ATTR_FRAME]) ||
      (!a[HWSIM_ATTR_FLAGS]) || (!a[HWSIM_ATTR_TX_INFO]) ||
      (!a[HWSIM_ATTR_COOKIE]))
    {
    KERR("WARNING wifi: a frame from the kernel lacks an attribute");
    return;
    }
  hwsim_frame_seen(a);
  frame = ADATA(a[HWSIM_ATTR_FRAME]);
  len = ALEN(a[HWSIM_ATTR_FRAME]);
  radio_addba_delayed(frame, len);
  flags = *((uint32_t *) ADATA(a[HWSIM_ATTR_FLAGS]));
  if (a[HWSIM_ATTR_FREQ])
    freq = *((uint32_t *) ADATA(a[HWSIM_ATTR_FREQ]));
  if ((ALEN(a[HWSIM_ATTR_TX_INFO]) >= 1) &&
      (((int8_t *) ADATA(a[HWSIM_ATTR_TX_INFO]))[0] > 0))
    rate = ((uint8_t *) ADATA(a[HWSIM_ATTR_TX_INFO]))[0];
  if (a[HWSIM_ATTR_TX_INFO_FLAGS])
    rflags = radio_rate_flags(ADATA(a[HWSIM_ATTR_TX_INFO_FLAGS]),
                              ALEN(a[HWSIM_ATTR_TX_INFO_FLAGS]), 0);
  idx = radio_of(ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]));
  if (idx < 0)
    {
    KERR("WARNING wifi: a frame from a radio not made by cloonix");
    acked = 0;
    }
  else if ((len < 10) || (len + KVMWIFI_FRAME_HEAD > MAX_A2D_LEN - 100))
    {
    KERR("WARNING wifi: a frame of %d bytes, not sent", len);
    acked = 0;
    }
  /* the host behind: lost as on a busy air, no ack, the sender retries */
  else if (virtio_tx_high())
    {
    g_dropped += 1;
    if (msec() - g_drop_said >= OFF_SAY_MS)
      {
      g_drop_said = msec();
      KERR("WARNING wifi: the virtio port is behind, %lu frames of the "
           "radios dropped so far", g_dropped);
      }
    acked = 0;
    }
  else
    {
    p = peer_of(&(g_radio[idx]), frame + 4);
    g_radio[idx].sent += 1;
    g_radio[idx].freq = freq;
    g_state_changed = 1;
    /* never delivered with a status that says it is not */
    if (frame[4] & 1)
      acked = 1;
    else if (p < 0)
      {
      acked = 0;
      lost = 1;
      g_radio[idx].nopeer += 1;
      }
    else if (flags & HWSIM_TX_CTL_NO_ACK)
      acked = 0;
    else
      {
      acked = unicast(&(g_radio[idx]), p, a, freq, &rate, &rflags, &sig);
      lost = !acked;
      g_radio[idx].lost += lost;
      }
    buf[0] = (freq >> 24) & 0xff;
    buf[1] = (freq >> 16) & 0xff;
    buf[2] = (freq >> 8) & 0xff;
    buf[3] = freq & 0xff;
    buf[4] = (rate >> 24) & 0xff;
    buf[5] = (rate >> 16) & 0xff;
    buf[6] = (rate >> 8) & 0xff;
    buf[7] = rate & 0xff;
    buf[8] = (rflags >> 8) & 0xff;
    buf[9] = rflags & 0xff;
    buf[10] = lost;
    buf[11] = idx & 0xff;
    memcpy(buf + KVMWIFI_FRAME_HEAD, frame, len);
    to_host(header_type_wifi_frame, header_val_none,
            len + KVMWIFI_FRAME_HEAD, buf);
    if (g_run < 2 * RUN_MIN)
      g_run += 1;
    if (!g_held_nb++)
      g_held_us = g_frame_us;
    }
  if (acked && !(flags & HWSIM_TX_CTL_NO_ACK))
    flags |= HWSIM_TX_STAT_ACK;
  tx_status(a, flags, sig);
}

/* A frame of another kvm radio, given to the radio of the guest. */
void wifi_rx_host_frame(int len, char *rx)
{
  uint32_t seq;
  static char m[MAX_A2D_LEN + 512];
  uint8_t *p = (uint8_t *) rx, *frame = p + KVMWIFI_FRAME_HEAD;
  uint32_t freq, rate, sig = (uint32_t) AIR_SIGNAL;
  int16_t s16;
  int idx, flen = len - KVMWIFI_FRAME_HEAD;
  uint64_t now;
  if (g_fd < 0)
    {
    now = msec();
    if (now - g_off_said >= OFF_SAY_MS)
      {
      g_off_said = now;
      say(header_val_wifi_off, "no radio");
      }
    return;
    }
  if (flen < 10)
    {
    KERR("WARNING wifi: a frame of %d bytes from the host", len);
    return;
    }
  freq = ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) |
         ((uint32_t) p[2] << 8) | (uint32_t) p[3];
  rate = ((uint32_t) p[4] << 24) | ((uint32_t) p[5] << 16) |
         ((uint32_t) p[6] << 8) | (uint32_t) p[7];
  idx = p[11];
  s16 = (int16_t) ((p[8] << 8) | p[9]);
  if (s16)
    sig = (uint32_t) (int32_t) s16;
  if (idx >= g_nb)
    {
    KERR("WARNING wifi: a frame for radio %d, %d made", idx, g_nb);
    return;
    }
  flow_seen();
  g_run /= 2;
  if (flen >= 16)
    peer_heard(&(g_radio[idx]), frame + 10);
  seq = genl_begin(m, g_fam, 0, HWSIM_CMD_FRAME);
  if (genl_put(m, sizeof(m), HWSIM_ATTR_ADDR_RECEIVER, g_radio[idx].addr, 6) ||
      genl_put(m, sizeof(m), HWSIM_ATTR_FRAME, frame, flen) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_RX_RATE, rate) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_SIGNAL, sig) ||
      ((freq) && genl_u32(m, sizeof(m), HWSIM_ATTR_FREQ, freq)))
    KERR("WARNING wifi: a frame of %d bytes does not build", flen);
  else
    {
    radio_nl_add(&g_nlb, g_fd, m, genl_len(m));
    g_given[seq % GIVEN_RING].seq = seq;
    g_given[seq % GIVEN_RING].freq = freq;
    g_given[seq % GIVEN_RING].idx = idx;
    g_radio[idx].given += 1;
    g_burst_nb += 1;
    g_state_changed = 1;
    }
}

/* -EINVAL of a frame given: hwsim refused it, on the frequency the radio
   last sent on, else on another, nominal for a radio on another channel */
static void given_refused(uint32_t seq)
{
  t_given *g = &(g_given[seq % GIVEN_RING]);
  if ((g->seq != seq) || (g->idx < 0) || (g->idx >= g_nb))
    return;
  if (g->freq && (g->freq == g_radio[g->idx].freq))
    g_radio[g->idx].refused += 1;
  else
    g_radio[g->idx].refused_other += 1;
  g->idx = -1;
  g_state_changed = 1;
}

/* Each second when it changed: per radio its address, frequency, peers
   and counts, for the wifi_state of the demos. */
void wifi_beat(void)
{
  char tmp[] = STATE_FILE ".tmp";
  static uint64_t said_ms;
  static unsigned long fails;
  unsigned long writes, bytes;
  FILE *f;
  int i, j;
  if ((g_fd < 0) || (!g_state_changed))
    return;
  g_state_changed = 0;
  f = fopen(tmp, "w");
  if (!f)
    {
    fails += 1;
    if (msec() - said_ms >= OFF_SAY_MS)
      {
      said_ms = msec();
      KERR("WARNING wifi: %s: %s, %lu so far", tmp, strerror(errno), fails);
      }
    return;
    }
  virtio_tx_stats(&writes, &bytes);
  fprintf(f, "agent: radio wakeups %lu, messages read %lu, dropped with the "
          "virtio port behind %lu; virtio writes %lu, bytes %lu; statuses "
          "refused then sent again %lu, left %lu, waited %lu us; bursts "
          "given %lu, over %d frames %lu, over %d us %lu; pauses %lu, %lu us\n",
          g_wakeups, g_msgs_read, g_dropped, writes, bytes, g_again, g_left,
          g_nlb.waited, g_bursts, BURST_BIG, g_bursts_big, LONG_US,
          g_bursts_long, g_pauses, g_pauses_us);
  for (i = 0; i < g_nb; i++)
    {
    fprintf(f, "radio %d %02x:%02x:%02x:%02x:%02x:%02x freq %u fading %d, "
            "sent %lu, unicasts lost %lu, to no peer %lu; given %lu, "
            "refused on its freq %lu, on another %lu\n", i,
            g_radio[i].addr[0], g_radio[i].addr[1], g_radio[i].addr[2],
            g_radio[i].addr[3], g_radio[i].addr[4], g_radio[i].addr[5],
            g_radio[i].freq, g_radio[i].fading, g_radio[i].sent,
            g_radio[i].lost, g_radio[i].nopeer, g_radio[i].given,
            g_radio[i].refused, g_radio[i].refused_other);
    for (j = 0; j < g_radio[i].nb_peer; j++)
      {
      fprintf(f, "  peer %02x:%02x:%02x:%02x:%02x:%02x ",
              g_radio[i].peer[j][0], g_radio[i].peer[j][1],
              g_radio[i].peer[j][2], g_radio[i].peer[j][3],
              g_radio[i].peer[j][4], g_radio[i].peer[j][5]);
      if (g_radio[i].snr[j] == RADIO_SNR_OFF)
        fprintf(f, "off the map\n");
      else
        fprintf(f, "snr %d\n", (int) g_radio[i].snr[j] - RADIO_SNR_BIAS);
      }
    }
  if (fclose(f) || rename(tmp, STATE_FILE))
    {
    fails += 1;
    if (msec() - said_ms >= OFF_SAY_MS)
      {
      said_ms = msec();
      KERR("WARNING wifi: %s: %s, %lu so far", STATE_FILE, strerror(errno),
           fails);
      }
    }
}

/* the frames the kernel dropped, not read in time */
static void drops_say(void)
{
  static uint64_t said_ms;
  uint32_t mi[SK_MEMINFO_VARS];
  socklen_t len = sizeof(mi);
  if (msec() - said_ms < OFF_SAY_MS)
    return;
  said_ms = msec();
  if (getsockopt(g_fd, SOL_SOCKET, SO_MEMINFO, mi, &len))
    KERR("WARNING wifi: SO_MEMINFO: %s", strerror(errno));
  else if (mi[SK_MEMINFO_DROPS] != g_drops)
    {
    KERR("WARNING wifi: %u frames of the radios dropped, not read in time, "
         "%u so far", mi[SK_MEMINFO_DROPS] - g_drops, mi[SK_MEMINFO_DROPS]);
    g_drops = mi[SK_MEMINFO_DROPS];
    }
}

static void rx_msgs(char *rx, int len)
{
  struct nlmsghdr *nh;
  struct genlmsghdr *gh;
  int err, again;
  for (nh = (struct nlmsghdr *) rx; NLMSG_OK(nh, len);
       nh = NLMSG_NEXT(nh, len))
    {
    if (nh->nlmsg_type == NLMSG_ERROR)
      {
      err = ((struct nlmsgerr *) NLMSG_DATA(nh))->error;
      again = hwsim_status_again(&g_nlb, g_fd, nh);
      g_again += (again == 1);
      g_left += (again == 2);
      if (again)
        g_state_changed = 1;
      else if (err == -EINVAL)
        given_refused(((struct nlmsgerr *) NLMSG_DATA(nh))->msg.nlmsg_seq);
      else if (err)
        KERR("WARNING wifi: the kernel refused a message: %s",
             strerror(-err));
      }
    else if (nh->nlmsg_type == g_fam)
      {
      gh = (struct genlmsghdr *) NLMSG_DATA(nh);
      if (gh->cmd == HWSIM_CMD_FRAME)
        radio_frame(nh);
      }
    }
}

/* after the events of a turn: what they gave the radios, in one send */
void wifi_flush(void)
{
  uint64_t t0 = g_burst_nb ? usec() : 0;
  g_held_nb = 0;
  if (g_fd < 0)
    return;
  hwsim_status_due(&g_nlb, g_fd);
  radio_nl_flush(&g_nlb, g_fd);
  if (g_burst_nb)
    {
    g_bursts += 1;
    g_bursts_big += (g_burst_nb > BURST_BIG);
    g_bursts_long += (usec() - t0 > LONG_US);
    g_burst_nb = 0;
    }
  if ((g_nlb.lost != g_nlb_said) && (msec() - g_nlb_said_ms >= OFF_SAY_MS))
    {
    g_nlb_said_ms = msec();
    KERR("WARNING wifi: %lu frames and tx statuses to the radios did not "
         "go: %s, %lu so far", g_nlb.lost - g_nlb_said, strerror(g_nlb.err),
         g_nlb.lost);
    g_nlb_said = g_nlb.lost;
    }
}

void wifi_events(fd_set *infd)
{
  static char rx[GENL_RX_LEN];
  int i, len;
  if ((g_fd < 0) || (!FD_ISSET(g_fd, infd)))
    return;
  drops_say();
  flow_seen();
  g_wakeups += 1;
  /* as many as the socket holds, RX_BURST at most: their frames leave by
     one write to the virtio port */
  for (i = 0; (i < RX_BURST) && (g_fd >= 0); i++)
    {
    len = recv(g_fd, rx, sizeof(rx), MSG_DONTWAIT);
    if (len < 0)
      {
      if ((errno != EAGAIN) && (errno != EINTR))
        {
        g_rx_fails += 1;
        if (msec() - g_rx_said >= OFF_SAY_MS)
          {
          g_rx_said = msec();
          KERR("WARNING wifi: netlink receive: %s, %lu so far",
               strerror(errno), g_rx_fails);
          }
        }
      return;
      }
    g_msgs_read += 1;
    rx_msgs(rx, len);
    }
}

/* the radio */
/* Keep systemd-networkd off the radios: udev ID_NET_MANAGED_BY (systemd
   255+), else an Unmanaged .network and a reload. */
#define NETWORKD_RUN "/run/systemd/network"
#define UDEV_RUN "/run/udev/rules.d"
static void udev_hands_off(uint8_t *mac, int nb)
{
  char path[MAX_PATH_LEN];
  FILE *fp;
  int i;
  if (access("/run/udev/control", F_OK))
    return;
  if (mkdir(UDEV_RUN, 0755) && (errno != EEXIST))
    {
    KERR("WARNING wifi: mkdir %s: %s", UDEV_RUN, strerror(errno));
    return;
    }
  snprintf(path, MAX_PATH_LEN-1, "%s/00-cloonix-radio.rules", UDEV_RUN);
  fp = fopen(path, "w");
  if (!fp)
    {
    KERR("WARNING wifi: %s: %s", path, strerror(errno));
    return;
    }
  for (i = 0; i < nb; i++)
    fprintf(fp, "SUBSYSTEM==\"net\", ATTR{address}==\"%02x:%02x:%02x:%02x:"
            "%02x:%02x\", ENV{ID_NET_MANAGED_BY}=\"cloonix\"\n", mac[0],
            mac[1], mac[2], mac[3], mac[4], (mac[5] + i) & 0xff);
  fclose(fp);
  if (system("udevadm control --reload >/dev/null 2>&1"))
    KERR("WARNING wifi: udevadm control --reload failed, networkd may "
         "take the radios");
}

static void networkd_hands_off(uint8_t *mac, int nb)
{
  char path[MAX_PATH_LEN];
  FILE *fp;
  int i;
  if (access("/run/systemd/system", F_OK))
    return;
  udev_hands_off(mac, nb);
  if (mkdir(NETWORKD_RUN, 0755) && (errno != EEXIST))
    {
    KERR("WARNING wifi: mkdir %s: %s", NETWORKD_RUN, strerror(errno));
    return;
    }
  snprintf(path, MAX_PATH_LEN-1, "%s/00-cloonix-radio.network", NETWORKD_RUN);
  fp = fopen(path, "w");
  if (!fp)
    {
    KERR("WARNING wifi: %s: %s", path, strerror(errno));
    return;
    }
  fprintf(fp, "[Match]\nPermanentMACAddress=");
  for (i = 0; i < nb; i++)
    fprintf(fp, "%s%02x:%02x:%02x:%02x:%02x:%02x", i ? " " : "", mac[0],
            mac[1], mac[2], mac[3], mac[4], (mac[5] + i) & 0xff);
  fprintf(fp, "\n\n[Link]\nUnmanaged=yes\n");
  fclose(fp);
  /* networkctl needs dbus, absent from a minimal guest: then a restart,
     which applies the same configuration again */
  if ((!access("/run/systemd/netif", F_OK)) &&
      system("networkctl reload >/dev/null 2>&1") &&
      system("systemctl try-restart systemd-networkd >/dev/null 2>&1"))
    KERR("WARNING wifi: networkd not reloaded, it may take wlan0");
}

/* the radios live as long as this socket: wlan0.. in the order made */
static int radios_create(uint8_t *mac, int nb, char *why, int wlen)
{
  char m[256];
  int i, fd, err, one = 1, rcv;
  if (access("/sys/module/mac80211_hwsim", F_OK) &&
      system("modprobe mac80211_hwsim radios=0 >/dev/null 2>&1"))
    {
    snprintf(why, wlen, "modprobe mac80211_hwsim failed in the guest");
    return -1;
    }
  fd = genl_sock();
  if (fd < 0)
    {
    snprintf(why, wlen, "netlink socket: %s", strerror(errno));
    return -1;
    }
  networkd_hands_off(mac, nb);
  g_fam = genl_family(fd, "MAC80211_HWSIM");
  if (g_fam < 0)
    {
    snprintf(why, wlen, "no MAC80211_HWSIM netlink family in the guest");
    close(fd);
    return -1;
    }
  for (i = 0; i < nb; i++)
    {
    memcpy(g_radio[i].mac, mac, 6);
    g_radio[i].mac[5] = (mac[5] + i) & 0xff;
    memcpy(g_radio[i].addr, g_radio[i].mac, 6);
    genl_begin(m, g_fam, NLM_F_ACK, HWSIM_CMD_NEW_RADIO);
    genl_put(m, sizeof(m), HWSIM_ATTR_PERM_ADDR, g_radio[i].mac, 6);
    genl_u32(m, sizeof(m), HWSIM_ATTR_REG_CUSTOM_REG, RADIO_REGDOM);
    genl_put(m, sizeof(m), HWSIM_ATTR_DESTROY_RADIO_ON_CLOSE, NULL, 0);
    err = genl_request(fd, m, NULL, NULL);
    if (err)
      {
      snprintf(why, wlen, "radio %d refused: %s", i, strerror(-err));
      close(fd);
      return -1;
      }
    }
  genl_begin(m, g_fam, NLM_F_ACK, HWSIM_CMD_REGISTER);
  err = genl_request(fd, m, NULL, NULL);
  if (err)
    {
    snprintf(why, wlen, "medium registration refused: %s", strerror(-err));
    close(fd);
    return -1;
    }
  /* lossy as the air: an overflow drops frames, never congests the socket */
  if (setsockopt(fd, SOL_NETLINK, NETLINK_NO_ENOBUFS, &one, sizeof(one)))
    KERR("ERROR wifi: NETLINK_NO_ENOBUFS: %s", strerror(errno));
  rcv = radio_medium_rcvbuf(fd, &err);
  if (err)
    KERR("WARNING wifi: a receive buffer of %d bytes, %d asked: %s", rcv,
         RADIO_MEDIUM_RCVBUF, strerror(err));
  g_drops = 0;
  g_nb = nb;
  g_fd = fd;
  return 0;
}

void wifi_start(void)
{
  say(header_val_wifi_off, "no radio");
}

/* KVMWIFI_ON_REQ: the radios made once, then answered on at each ask */
void wifi_rx_host_ctrl(int val, int len, char *rx)
{
  unsigned int m[7];
  uint8_t mac[6];
  char why[MAX_PATH_LEN];
  int i, nb;
  if (val == header_val_wifi_peers)
    {
    if ((len < 2) || ((len - 2) % KVMWIFI_PEER_LEN) ||
        ((len - 2) / KVMWIFI_PEER_LEN > KVMWIFI_MAX_PEERS) ||
        ((uint8_t) rx[0] >= g_nb))
      KERR("WARNING wifi: peers of %d bytes for radio %d, %d made", len,
           len ? (uint8_t) rx[0] : -1, g_nb);
    else
      {
      i = (uint8_t) rx[0];
      g_radio[i].fading = (uint8_t) rx[1];
      g_radio[i].nb_peer = (len - 2) / KVMWIFI_PEER_LEN;
      for (nb = 0; nb < g_radio[i].nb_peer; nb++)
        {
        memcpy(g_radio[i].peer[nb], rx + 2 + KVMWIFI_PEER_LEN * nb, 6);
        g_radio[i].snr[nb] = (uint8_t) rx[2 + KVMWIFI_PEER_LEN * nb + 6];
        }
      g_state_changed = 1;
      }
    return;
    }
  if (val != header_val_wifi_on)
    {
    KERR("WARNING wifi: control %d from the host", val);
    return;
    }
  if ((!scan_numbers(rx, KVMWIFI_ON_REQ, m)) || (m[0] < 1) ||
      (m[0] > MAX_VWIF))
    {
    KERR("WARNING wifi: bad request %s", rx);
    say(header_val_wifi_ko, "bad request");
    return;
    }
  for (i = 0; i < 6; i++)
    mac[i] = (uint8_t) m[i + 1];
  memset(why, 0, MAX_PATH_LEN);
  if ((g_fd < 0) && radios_create(mac, m[0], why, MAX_PATH_LEN-1))
    {
    KERR("WARNING wifi: %s", why);
    say(header_val_wifi_ko, why);
    }
  else
    say(header_val_wifi_on, "on");
}

int wifi_get_fd(void)
{
  return g_fd;
}


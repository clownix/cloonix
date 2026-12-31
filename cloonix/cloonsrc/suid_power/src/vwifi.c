/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Medium of every air (cnt and kvm radios): frames to the same air only, each
   air written as radiotap pcap to snf/<air>_0_pcap_sock; runs as cloonix-suid-power-air. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <math.h>
#include <net/ethernet.h>
#include <linux/sock_diag.h>
#include <linux/nl80211.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "utils.h"
#include "vwifi.h"
#include "pcap_fan.h"
#include "net_bytes.h"
#include "air_link.h"
#include "agent_wire.h"
#include "map_move.h"
#include "radio_wifi.h"
#include "hwsim_nl.h"
#include "flow_stat.h"

char *get_net_name(void);
char *get_root_path(void);
int get_cloonix_rank(void);

#define MAX_ALIAS 4

typedef struct t_radio
{
  char name[MAX_NAME_LEN];
  int kvm;
  int idx;
  char phy[MAX_NAME_LEN];
  uint8_t mac[6];
  uint8_t hw[6];
  char air[MAX_NAME_LEN];
  /* the frequency of its last frame */
  uint32_t freq;
  uint8_t alias[MAX_ALIAS][6];
  int nb_alias;
  int said_full;
  /* kvm radio: the peers last told its agent, -1 for none told yet */
  uint8_t sent[1 + KVMWIFI_MAX_PEERS * KVMWIFI_PEER_LEN];
  int len_sent;
  /* the socket that made a cnt radio, closed the radio is gone; -1 none */
  int maker;
  struct t_radio *next;
} t_radio;

#define LINKTYPE_RADIOTAP 127

/* an air, there while a radio is on it, and its capture, served on
   <snf_dir>/<air>_0_pcap_sock while it is sniffed */
typedef struct t_air
{
  char name[MAX_NAME_LEN];
  t_pcap_fan cap;
  struct t_air *next;
} t_air;

/* the airs captured, cnf <air> sniff=on: kept by name, a kvm radio may come
   after; off told by the switch when the air is gone */
#define MAX_SNF_AIRS 32
static char g_snf_air[MAX_SNF_AIRS][MAX_NAME_LEN];
/* the answers of the airs that come later */
static int g_fd_async = -1;
/* where the state of a capture is told */
static int g_snf_llid;
static int g_snf_tid;

static int snf_air_on(char *name)
{
  int i;
  for (i = 0; i < MAX_SNF_AIRS; i++)
    if (!strcmp(g_snf_air[i], name))
      return 1;
  return 0;
}

static void snf_air_set(char *name, int on)
{
  int i;
  for (i = 0; i < MAX_SNF_AIRS; i++)
    if (!strcmp(g_snf_air[i], name))
      memset(g_snf_air[i], 0, MAX_NAME_LEN);
  if (!on)
    return;
  for (i = 0; (i < MAX_SNF_AIRS) && (g_snf_air[i][0]); i++);
  if (i == MAX_SNF_AIRS)
    KERR("WARNING air %s: %d airs captured already, not this one", name,
         MAX_SNF_AIRS);
  else
    strncpy(g_snf_air[i], name, MAX_NAME_LEN-1);
}

/* The map: a machine placed is heard by the distance of its radios, one
   off the map by all its air at AIR_SIGNAL. */
typedef struct t_spot
{
  char name[MAX_NAME_LEN];
  double x;
  double y;
  double z;
  int power;
  struct t_spot *next;
} t_spot;

typedef struct t_aenv
{
  char air[MAX_NAME_LEN];
  int env;
  double fading;
  struct t_aenv *next;
} t_aenv;

static t_spot *g_spots;
static t_aenv *g_aenvs;

static t_spot *spot_of(char *name)
{
  t_spot *s = g_spots;
  while (s && strcmp(s->name, name))
    s = s->next;
  return s;
}

static t_aenv *aenv_of(char *air)
{
  t_aenv *e = g_aenvs;
  while (e && strcmp(e->air, air))
    e = e->next;
  return e;
}

static double fading_of(char *air)
{
  t_aenv *e = aenv_of(air);
  return e ? e->fading : 0;
}

/* a to b, their heights counted */
static double spot_metres(t_spot *a, t_spot *b)
{
  return hypot(hypot(a->x - b->x, a->y - b->y), a->z - b->z);
}

/* a to b on the map: the signal at b and its snr, 0 when one is off it */
static int link_of(char *a, char *b, char *air, uint32_t freq, double *sig,
                   double *snr)
{
  t_spot *sa = spot_of(a), *sb = spot_of(b);
  t_aenv *e = aenv_of(air);
  if ((!sa) || (!sb))
    return 0;
  *sig = sa->power - radio_loss_db(spot_metres(sa, sb), freq,
                                   e ? e->env : env_indoor);
  *snr = *sig - RADIO_NOISE_DBM;
  return 1;
}

static void spot_set(char *name, int on, double x, double y, double z,
                     int power)
{
  t_spot *s = g_spots, *prev = NULL;
  while (s && strcmp(s->name, name))
    {
    prev = s;
    s = s->next;
    }
  if ((!on) && s)
    {
    if (prev)
      prev->next = s->next;
    else
      g_spots = s->next;
    free(s);
    }
  else if (on)
    {
    if (!s)
      {
      s = (t_spot *) calloc(1, sizeof(t_spot));
      if (!s)
        KOUT("ERROR air: out of memory");
      strncpy(s->name, name, MAX_NAME_LEN-1);
      s->next = g_spots;
      g_spots = s;
      }
    s->x = x;
    s->y = y;
    s->z = z;
    s->power = power;
    }
}

/* air "-": every setting dropped */
static void aenv_set(char *air, int env, double fading)
{
  t_aenv *e = g_aenvs;
  if (!strcmp(air, "-"))
    {
    while (g_aenvs)
      {
      e = g_aenvs->next;
      free(g_aenvs);
      g_aenvs = e;
      }
    return;
    }
  e = aenv_of(air);
  if (!e)
    {
    e = (t_aenv *) calloc(1, sizeof(t_aenv));
    if (!e)
      KOUT("ERROR air: out of memory");
    strncpy(e->air, air, MAX_NAME_LEN-1);
    e->next = g_aenvs;
    g_aenvs = e;
    }
  e->env = env;
  e->fading = fading;
}

/* Radios deleted lately: the frames they queued before going are dropped
   without a word. */
#define NB_GONE 32
#define GONE_MS 10000
typedef struct t_gone
{
  char name[MAX_NAME_LEN];
  uint8_t mac[6];
  uint8_t hw[6];
  uint64_t at;
} t_gone;
static t_gone g_gone[NB_GONE];
static int g_gone_idx;

static int g_sock = -1;
static int g_fam;
static int g_llid;
static t_radio *g_radios;
static t_air *g_airs;
static int g_module_inserted;
static char g_why[MAX_NAME_LEN];
/* under MAX_NAME_LEN */
#define NO_MODULE "host module missing: sudo modprobe mac80211_hwsim radios=0"
static int g_link_llid;
static t_air_batch g_batch;

static int module_is_loaded(void)
{
  return (!access("/sys/module/mac80211_hwsim", F_OK));
}

/* the airs */
static t_air *air_find(char *name)
{
  t_air *cur = g_airs;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

static int air_used(char *name)
{
  t_radio *r = g_radios;
  while (r && strcmp(r->air, name))
    r = r->next;
  return (r != NULL);
}

static void air_cap_tell(char *name, int on, char *why)
{
  air_line_send(g_fd_async, "resp %d %d cloonsuid_air_snf_resp air=%s on=%d "
                "%s", g_snf_llid, g_snf_tid, name, on, why);
}

static void air_cap_on(t_air *cur)
{
  char path[MAX_PATH_LEN], why[MAX_PATH_LEN];
  int err;
  why[0] = 0;
  snprintf(path, MAX_PATH_LEN-1, "%s/%s/%s_0_pcap_sock", get_root_path(),
           SNF_DIR, cur->name);
  err = pcap_fan_on(&(cur->cap), path, LINKTYPE_RADIOTAP, cloonix_get_usec(),
                    why, sizeof(why));
  air_cap_tell(cur->name, !err, why);
}

static void air_cap_off(t_air *cur)
{
  if (!cur->cap.on)
    return;
  pcap_fan_off(&(cur->cap));
  air_cap_tell(cur->name, 0, "");
}

static void air_ensure(char *name)
{
  t_air *cur;
  char label[2 * MAX_NAME_LEN];
  if ((!name[0]) || air_find(name))
    return;
  cur = (t_air *) malloc(sizeof(t_air));
  if (!cur)
    KOUT("ERROR air: out of memory");
  memset(cur, 0, sizeof(t_air));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  snprintf(label, sizeof(label), "air %s", name);
  pcap_fan_init(&(cur->cap), label);
  cur->next = g_airs;
  g_airs = cur;
  if (snf_air_on(name))
    air_cap_on(cur);
}

static void air_prune(void)
{
  t_air *cur = g_airs, *prev = NULL, *next;
  while (cur)
    {
    next = cur->next;
    if (!air_used(cur->name))
      {
      air_cap_off(cur);
      if (prev)
        prev->next = next;
      else
        g_airs = next;
      free(cur);
      }
    else
      prev = cur;
    cur = next;
    }
}

/* a frame of a sniffed air: a radiotap header, flags, channel and the dbm
   antenna signal, then the frame */
static void air_cap_frame(t_air *air, uint8_t *frame, int len, uint32_t freq)
{
  uint8_t rt[16];
  uint16_t chflags = (freq && (freq < 3000)) ? 0x0080 : 0x0100;
  uint64_t now = cloonix_get_usec();
  memset(rt, 0, sizeof(rt));
  rt[2] = sizeof(rt);
  rt[4] = (1 << 1) | (1 << 3) | (1 << 5);
  rt[10] = freq & 0xff;
  rt[11] = (freq >> 8) & 0xff;
  rt[12] = chflags & 0xff;
  rt[13] = (chflags >> 8) & 0xff;
  rt[14] = (uint8_t) AIR_SIGNAL;
  pcap_fan_put(&(air->cap), now, rt, sizeof(rt), frame, len);
}

/* the medium */
/* The kernel names a radio by its address with or without bit 0x40 of byte
   0, by version: learnt from the first frame. */
static int g_addr_form = -1;

static uint8_t *radio_addr(t_radio *r)
{
  return (g_addr_form == 0) ? r->mac : r->hw;
}

static t_radio *radio_with_addr(uint8_t *a)
{
  t_radio *r;
  for (r = g_radios; r; r = r->next)
    {
    if (r->kvm)
      continue;
    if (!memcmp(r->mac, a, 6) || !memcmp(r->hw, a, 6))
      {
      if (g_addr_form == -1)
        g_addr_form = memcmp(r->mac, a, 6) ? 1 : 0;
      return r;
      }
    }
  return NULL;
}

static void gone_add(t_radio *r)
{
  memset(g_gone[g_gone_idx].name, 0, MAX_NAME_LEN);
  strncpy(g_gone[g_gone_idx].name, r->name, MAX_NAME_LEN-1);
  memcpy(g_gone[g_gone_idx].mac, r->mac, 6);
  memcpy(g_gone[g_gone_idx].hw, r->hw, 6);
  g_gone[g_gone_idx].at = cloonix_get_msec();
  g_gone_idx = (g_gone_idx + 1) % NB_GONE;
}

static int gone_lately(uint8_t *a)
{
  uint64_t now = cloonix_get_msec();
  int i;
  for (i = 0; i < NB_GONE; i++)
    if ((g_gone[i].at) && (now - g_gone[i].at < GONE_MS) &&
        ((!memcmp(g_gone[i].mac, a, 6)) || (!memcmp(g_gone[i].hw, a, 6))))
      return 1;
  return 0;
}

static int gone_name_lately(char *name)
{
  uint64_t now = cloonix_get_msec();
  int i;
  for (i = 0; i < NB_GONE; i++)
    if ((g_gone[i].at) && (now - g_gone[i].at < GONE_MS) &&
        (!strcmp(g_gone[i].name, name)))
      return 1;
  return 0;
}

static t_radio *radio_find(char *name, int idx)
{
  t_radio *r = g_radios;
  while (r && (strcmp(r->name, name) || (r->idx != idx)))
    r = r->next;
  return r;
}

static int radio_has(t_radio *r, uint8_t *a)
{
  int i;
  if ((!memcmp(a, r->mac, 6)) || (!memcmp(a, r->hw, 6)))
    return 1;
  for (i = 0; i < r->nb_alias; i++)
    if (!memcmp(a, r->alias[i], 6))
      return 1;
  return 0;
}

/* the air link */
static int kvm_radio_exists(void)
{
  t_radio *r = g_radios;
  while (r && (!r->kvm))
    r = r->next;
  return (r != NULL);
}

static void link_lost(int llid)
{
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (llid != g_link_llid)
    return;
  g_link_llid = 0;
  g_batch.len = 0;
  g_batch.count = 0;
  if (kvm_radio_exists())
    KERR("WARNING air: doorways left the air link, the kvm radios hear "
         "nothing until it is back");
}

static int link_failed(int res)
{
  if (res == -2)
    {
    KERR("WARNING air: the air link to doorways: %s", strerror(errno));
    link_lost(g_link_llid);
    }
  return res;
}

/* the records of a turn to doorways in one message */
static void link_turn_end(void)
{
  if (g_link_llid)
    link_failed(air_link_flush(&g_batch, g_link_llid));
}

/* One record to doorways, sent at the end of the turn. No link: the kvm
   radios are not heard, said by doorways which connects. */
static int link_tx(int type, char *name, uint8_t *pay, int len)
{
  static t_say say;
  int res;
  if (!g_link_llid)
    return -1;
  res = air_link_put(&g_batch, g_link_llid, type, name, pay, len);
  if ((res == -1) && say_due(&say))
    KERR("WARNING air: a message of %d bytes for %s, too long for the air "
         "link", len, name);
  return link_failed(res);
}

static int kvm_frame_tx(t_radio *to, uint8_t *frame, int len, uint32_t rate,
                        uint32_t freq, int sig)
{
  static uint8_t pay[MAX_A2D_LEN];
  if (len > MAX_A2D_LEN - KVMWIFI_FRAME_HEAD)
    {
    KERR("WARNING air %s: a frame of %d bytes too long for %s %d", to->air,
         len, to->name, to->idx);
    return -1;
    }
  put32(pay, freq);
  put32(pay + 4, rate);
  pay[8] = (uint8_t) ((((uint16_t) (int16_t) sig) >> 8) & 0xff);
  pay[9] = (uint8_t) (((uint16_t) (int16_t) sig) & 0xff);
  pay[10] = 0;
  pay[11] = to->idx & 0xff;
  memcpy(pay + KVMWIFI_FRAME_HEAD, frame, len);
  return link_tx(AIR_LINK_FRAME, to->name, pay, KVMWIFI_FRAME_HEAD + len);
}

/* the addresses of the other radios on the air of r, each with the snr
   byte of the link from r */
static int peers_of(t_radio *r, uint8_t *list)
{
  t_radio *x;
  double sig, snr;
  int i, nb = 0, b;
  if (!r->air[0])
    return 0;
  for (x = g_radios; x; x = x->next)
    {
    if ((x == r) || strcmp(x->air, r->air))
      continue;
    b = RADIO_SNR_OFF;
    if (link_of(r->name, x->name, r->air, r->freq, &sig, &snr))
      b = radio_snr_byte(snr);
    for (i = -1; i < x->nb_alias; i++)
      {
      if (nb == KVMWIFI_MAX_PEERS)
        {
        KERR("WARNING air %s: more than %d addresses, the acks of the "
             "others fail", r->air, KVMWIFI_MAX_PEERS);
        return nb;
        }
      memcpy(list + KVMWIFI_PEER_LEN*nb, (i < 0) ? x->mac : x->alias[i], 6);
      list[KVMWIFI_PEER_LEN*nb + 6] = (uint8_t) b;
      nb += 1;
      }
    }
  return nb;
}

/* The agent of a kvm acks a unicast of a radio when its receiver is a
   peer, by the snr of the link: told, per kvm radio, whenever they
   change. */
static void peers_update(void)
{
  static uint8_t pay[2 + KVMWIFI_PEERS_MAX];
  t_radio *r;
  int nb, len;
  if (!g_link_llid)
    return;
  for (r = g_radios; r; r = r->next)
    {
    if (!r->kvm)
      continue;
    pay[1] = (uint8_t) lround(fading_of(r->air));
    nb = peers_of(r, pay + 2);
    len = 1 + KVMWIFI_PEER_LEN*nb;
    if ((len == r->len_sent) && (!memcmp(pay + 1, r->sent, len)))
      continue;
    pay[0] = r->idx & 0xff;
    if (link_tx(AIR_LINK_PEERS, r->name, pay, 1 + len))
      r->len_sent = -1;
    else
      {
      memcpy(r->sent, pay + 1, len);
      r->len_sent = len;
      }
    }
}

/* A radio address (cnt vif, scan random, kvm sender): frames to it are
   acked as frames to the radio. */
static void alias_add(t_radio *r, uint8_t *m)
{
  if (radio_has(r, m))
    return;
  if (r->nb_alias == MAX_ALIAS)
    {
    if (!r->said_full)
      KERR("WARNING air: %s %d has %d addresses already, the others are "
           "ignored", r->name, r->idx, MAX_ALIAS);
    r->said_full = 1;
    return;
    }
  memcpy(r->alias[r->nb_alias++], m, 6);
  peers_update();
}

static void radio_alias(struct nlattr **a, int add)
{
  t_radio *r;
  uint8_t *m;
  int i;
  if ((!a[HWSIM_ATTR_ADDR_TRANSMITTER]) || (!a[HWSIM_ATTR_ADDR_RECEIVER]))
    {
    KERR("WARNING air: an address change of a radio lacks an address");
    return;
    }
  r = radio_with_addr(ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]));
  m = ADATA(a[HWSIM_ATTR_ADDR_RECEIVER]);
  if (!r)
    {
    uint8_t *t = ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]);
    if (!gone_lately(t))
      KERR("WARNING air: an address change of %02x:%02x:%02x:%02x:%02x:%02x, "
           "not a radio of the net", t[0], t[1], t[2], t[3], t[4], t[5]);
    return;
    }
  if (add)
    {
    alias_add(r, m);
    return;
    }
  for (i = 0; i < r->nb_alias; i++)
    if (!memcmp(r->alias[i], m, 6))
      break;
  if (i < r->nb_alias)
    {
    r->nb_alias -= 1;
    memmove(r->alias[i], r->alias[i+1], (r->nb_alias - i) * 6);
    peers_update();
    }
}

/* the frames and tx statuses of a burst of the medium, sent at its end, its
   captures too */
static t_nl_batch g_nlb;
static unsigned long g_nlb_said;
static t_say g_nlb_say;
/* tx statuses refused: sent again, left */
static unsigned long g_again, g_left;

static void burst_flush(void)
{
  t_air *air;
  if (g_sock >= 0)
    hwsim_status_due(&g_nlb, g_sock);
  if (g_nlb.count)
    {
    FLOW_ADD(writes, 1);
    FLOW_ADD(out, g_nlb.count);
    }
  flow_step(step_write);
  for (air = g_airs; air; air = air->next)
    pcap_fan_flush(&(air->cap));
  if (g_sock >= 0)
    radio_nl_flush(&g_nlb, g_sock);
  if ((g_nlb.lost != g_nlb_said) && say_due(&g_nlb_say))
    {
    KERR("WARNING air: %lu frames and tx statuses to the radios did not go: "
         "%s, %lu so far", g_nlb.lost - g_nlb_said, strerror(g_nlb.err),
         g_nlb.lost);
    g_nlb_said = g_nlb.lost;
    }
  flow_turn();
}

static int send_frame(t_radio *to, uint8_t *frame, int len, uint32_t rate,
                      uint32_t freq, int sig)
{
  static char m[16384];
  if (g_sock < 0)
    return -1;
  genl_begin(m, g_fam, 0, HWSIM_CMD_FRAME);
  if (genl_put(m, sizeof(m), HWSIM_ATTR_ADDR_RECEIVER, radio_addr(to), 6) ||
      genl_put(m, sizeof(m), HWSIM_ATTR_FRAME, frame, len) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_RX_RATE, rate) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_SIGNAL, (uint32_t) sig) ||
      (freq && genl_u32(m, sizeof(m), HWSIM_ATTR_FREQ, freq)))
    {
    KERR("WARNING air: a frame of %d bytes does not fit a netlink message",
         len);
    return -1;
    }
  radio_nl_add(&g_nlb, g_sock, m, genl_len(m));
  return 0;
}

static void send_tx_info(struct nlattr **a, uint32_t flags, int sig)
{
  char m[1024];
  if (g_sock < 0)
    return;
  genl_begin(m, g_fam, 0, HWSIM_CMD_TX_INFO_FRAME);
  if (genl_put(m, sizeof(m), HWSIM_ATTR_ADDR_TRANSMITTER,
               ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]), 6) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_FLAGS, flags) ||
      genl_u32(m, sizeof(m), HWSIM_ATTR_SIGNAL, (uint32_t) sig) ||
      genl_put(m, sizeof(m), HWSIM_ATTR_TX_INFO,
               ADATA(a[HWSIM_ATTR_TX_INFO]), ALEN(a[HWSIM_ATTR_TX_INFO])) ||
      genl_put(m, sizeof(m), HWSIM_ATTR_COOKIE,
               ADATA(a[HWSIM_ATTR_COOKIE]), sizeof(uint64_t)))
    KERR("WARNING air: a tx status does not build");
  else
    radio_nl_add(&g_nlb, g_sock, m, genl_len(m));
}

/* A transmission: its rate chain from the kernel for a cnt sender, the
   rate tried and the outcome at its receiver from the agent of a kvm */
typedef struct t_tx
{
  uint32_t freq;
  uint8_t *info;
  int ilen;
  uint8_t *fl;
  int flen;
  int idx;
  uint16_t flags;
  int decided;
  int lost;
  int no_ack;
} t_tx;

/* the radio of its air with that address */
static t_radio *receiver_of(t_radio *from, uint8_t *a)
{
  t_radio *r;
  if (a[0] & 1)
    return NULL;
  for (r = g_radios; r; r = r->next)
    if ((r != from) && (!strcmp(r->air, from->air)) && radio_has(r, a))
      return r;
  return NULL;
}

/* A frame of a radio, at least 10 bytes, on an air: a unicast down its
   rate chain at its receiver when the two are on the map, decided by the
   agent for a kvm sender; every other radio of the air hears it by its own
   snr, a radio off the map at AIR_SIGNAL; then the capture. 1 when its
   receiver heard it, its signal in sig. */
static int air_deliver(t_radio *from, uint8_t *frame, int len, t_tx *tx,
                       int *sig)
{
  t_radio *r, *dest = receiver_of(from, frame + 4);
  t_air *air;
  double s, snr, fading = fading_of(from->air);
  int went, ok, heard = 0, through = 0, on, rx_sig;
  uint32_t rx_rate;
  *sig = AIR_SIGNAL;
  if (dest)
    {
    on = link_of(from->name, dest->name, from->air, tx->freq, &s, &snr);
    if (on)
      *sig = (int) lround(s);
    if (tx->decided)
      through = !tx->lost;
    else if (!on)
      through = 1;
    else if (tx->no_ack)
      through = (drand48() < radio_through(snr + radio_fade(fading),
                                           tx->idx, tx->flags, tx->freq));
    else
      through = radio_chain(tx->info, tx->ilen, tx->fl, tx->flen, snr, fading,
                            tx->freq, &(tx->idx), &(tx->flags));
    }
  rx_rate = radio_rx_rate(tx->idx, tx->flags, tx->freq);
  for (r = g_radios; r && (!tx->lost); r = r->next)
    {
    if ((r == from) || strcmp(r->air, from->air))
      continue;
    rx_sig = AIR_SIGNAL;
    if (link_of(from->name, r->name, from->air, tx->freq, &s, &snr))
      {
      rx_sig = (int) lround(s);
      if (r == dest)
        ok = through;
      else
        ok = (drand48() < radio_through(snr + radio_fade(fading),
                                        tx->idx, tx->flags, tx->freq));
      }
    else
      ok = (r == dest) ? through : 1;
    if (!ok)
      continue;
    if (r->kvm)
      went = !kvm_frame_tx(r, frame, len, rx_rate, tx->freq, rx_sig);
    else if (send_frame(r, frame, len, rx_rate, tx->freq, rx_sig))
      {
      went = 0;
      KERR("WARNING air %s: a frame to %s %d did not go", r->air, r->name,
           r->idx);
      }
    else
      went = 1;
    if (went && (r == dest))
      heard = 1;
    }
  if (snf_air_on(from->air))
    {
    air = air_find(from->air);
    if (air)
      air_cap_frame(air, frame, len, tx->freq);
    else
      KERR("WARNING air %s: no capture record for it", from->air);
    }
  return heard;
}

/* A message of the medium: a frame a cnt radio sent, to its air, then its
   status; an address of a radio; or a refusal, -EINVAL when a receiver is
   down or on another channel, nominal. */
static void medium_msg(struct nlmsghdr *nh)
{
  struct genlmsghdr *gh = (struct genlmsghdr *) NLMSG_DATA(nh);
  struct nlattr *a[HWSIM_ATTR_MAX_USED + 1];
  t_radio *from;
  t_tx tx;
  uint8_t *frame;
  uint32_t flags;
  int len, err, again, sig = AIR_SIGNAL, acked = 0;
  if (nh->nlmsg_type == NLMSG_ERROR)
    {
    err = ((struct nlmsgerr *) NLMSG_DATA(nh))->error;
    again = (g_sock < 0) ? 0 : hwsim_status_again(&g_nlb, g_sock, nh);
    g_again += (again == 1);
    g_left += (again == 2);
    if (err && (err != -EINVAL))
      KERR("WARNING air: the kernel refused a message of the medium: %s",
           strerror(-err));
    return;
    }
  if (nh->nlmsg_type != g_fam)
    return;
  genl_attrs(nh, a, HWSIM_ATTR_MAX_USED);
  if ((gh->cmd == HWSIM_CMD_ADD_MAC_ADDR) ||
      (gh->cmd == HWSIM_CMD_DEL_MAC_ADDR))
    {
    radio_alias(a, gh->cmd == HWSIM_CMD_ADD_MAC_ADDR);
    return;
    }
  if (gh->cmd != HWSIM_CMD_FRAME)
    {
    KERR("WARNING air: hwsim command %d on the medium socket, ignored",
         gh->cmd);
    return;
    }
  if ((!a[HWSIM_ATTR_ADDR_TRANSMITTER]) || (!a[HWSIM_ATTR_FRAME]) ||
      (!a[HWSIM_ATTR_FLAGS]) || (!a[HWSIM_ATTR_TX_INFO]) ||
      (!a[HWSIM_ATTR_COOKIE]))
    {
    KERR("WARNING air: a frame from the kernel lacks an attribute");
    return;
    }
  hwsim_frame_seen(a);
  frame = ADATA(a[HWSIM_ATTR_FRAME]);
  len = ALEN(a[HWSIM_ATTR_FRAME]);
  FLOW_ADD(in, 1);
  radio_addba_delayed(frame, len);
  flags = AU32(a[HWSIM_ATTR_FLAGS]);
  memset(&tx, 0, sizeof(t_tx));
  tx.freq = RADIO_FREQ_DEFAULT;
  if (a[HWSIM_ATTR_FREQ])
    tx.freq = AU32(a[HWSIM_ATTR_FREQ]);
  tx.info = ADATA(a[HWSIM_ATTR_TX_INFO]);
  tx.ilen = ALEN(a[HWSIM_ATTR_TX_INFO]);
  if (a[HWSIM_ATTR_TX_INFO_FLAGS])
    {
    tx.fl = ADATA(a[HWSIM_ATTR_TX_INFO_FLAGS]);
    tx.flen = ALEN(a[HWSIM_ATTR_TX_INFO_FLAGS]);
    }
  tx.idx = (tx.ilen >= 1) ? ((int8_t *) tx.info)[0] : 0;
  if (tx.idx < 0)
    tx.idx = 0;
  tx.flags = radio_rate_flags(tx.fl, tx.flen, 0);
  tx.no_ack = (flags & HWSIM_TX_CTL_NO_ACK) ? 1 : 0;
  from = radio_with_addr(ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]));
  if (!from)
    {
    uint8_t *t = ADATA(a[HWSIM_ATTR_ADDR_TRANSMITTER]);
    if (!gone_lately(t))
      KERR("WARNING air: a frame from %02x:%02x:%02x:%02x:%02x:%02x, not a "
           "radio of the net", t[0], t[1], t[2], t[3], t[4], t[5]);
    }
  else if (len < 10)
    KERR("WARNING air: a frame of %d bytes from %s %d", len, from->name,
         from->idx);
  /* a radio on no air: nobody hears it */
  else if (from->air[0])
    {
    from->freq = tx.freq;
    acked = air_deliver(from, frame, len, &tx, &sig) || (frame[4] & 1);
    }
  if (acked && !(flags & HWSIM_TX_CTL_NO_ACK))
    flags |= HWSIM_TX_STAT_ACK;
  send_tx_info(a, flags, sig);
}

/* as many frames as the socket holds, MEDIUM_BURST at most, their
   deliveries and statuses sent at the end. ENOBUFS when the radios send
   faster than this reads: the kernel lost frames, a line when say_due */
#define MEDIUM_BURST 64
static int medium_fd_rx(int llid, int fd)
{
  static char rx[GENL_RX_LEN] __attribute__((aligned(NLMSG_ALIGNTO)));
  static unsigned long fails;
  static t_say say;
  struct nlmsghdr *nh;
  int i, len;
  flow_step(step_work);
  for (i = 0; (i < MEDIUM_BURST) && (g_sock >= 0); i++)
    {
    len = recv(fd, rx, sizeof(rx), MSG_DONTWAIT);
    if ((len < 0) && (errno != EAGAIN) && (errno != EINTR))
      {
      fails += 1;
      if (say_due(&say))
        KERR("WARNING air: netlink receive: %s, %lu so far", strerror(errno),
             fails);
      }
    if (len <= 0)
      break;
    FLOW_ADD(reads, 1);
    FLOW_ADD(bytes, len);
    for (nh = (struct nlmsghdr *) rx; NLMSG_OK(nh, len);
         nh = NLMSG_NEXT(nh, len))
      medium_msg(nh);
    }
  burst_flush();
  return 1;
}

static int medium_open(void);

/* A radio medium loses what it cannot read in time, as the air: the socket
   is NETLINK_NO_ENOBUFS, never congested; its drops said on the beat. */
static uint32_t g_drops_said;

static void medium_drops(void)
{
  uint32_t mi[SK_MEMINFO_VARS];
  socklen_t len = sizeof(mi);
  if (g_sock < 0)
    return;
  if (getsockopt(g_sock, SOL_SOCKET, SO_MEMINFO, mi, &len))
    KERR("WARNING air: SO_MEMINFO of the medium: %s", strerror(errno));
  else if (mi[SK_MEMINFO_DROPS] != g_drops_said)
    {
    KERR("WARNING air: %u frames of the radios dropped, not read in time by "
         "the medium, %u so far", mi[SK_MEMINFO_DROPS] - g_drops_said,
         mi[SK_MEMINFO_DROPS]);
    g_drops_said = mi[SK_MEMINFO_DROPS];
    }
}

static void medium_reopen(void *data)
{
  if (medium_open())
    clownix_timeout_add(100, medium_reopen, NULL, NULL, NULL);
  else
    KERR("WARNING air: the medium of the net is registered again");
}

/* the kernel took the radios back from cloonix: registered again */
static void medium_err(int llid, int err, int from)
{
  KERR("ERROR air: the medium socket closed (err %d from %d), registering "
       "again", err, from);
  g_llid = 0;
  g_nlb.len = 0;
  g_nlb.count = 0;
  close(g_sock);
  g_sock = -1;
  clownix_timeout_add(100, medium_reopen, NULL, NULL, NULL);
}

/* One frame a kvm radio sent, relayed by doorways: to its air. Its agent
   acked it, or not, by the snr of the peers it was told. */
static void kvm_frame_rx(char *name, uint8_t *p, int len)
{
  t_radio *from;
  t_tx tx;
  uint8_t *frame = p + KVMWIFI_FRAME_HEAD;
  int idx, sig, flen = len - KVMWIFI_FRAME_HEAD;
  if (flen < 10)
    {
    KERR("WARNING air: a frame of %d bytes from %s", len, name);
    return;
    }
  idx = p[11];
  from = radio_find(name, idx);
  if ((!from) || (!from->kvm))
    {
    if (!gone_name_lately(name))
      KERR("WARNING air: a frame from %s %d, not a kvm radio of the net",
           name, idx);
    return;
    }
  /* a probe request may come from a random address */
  if ((flen >= 16) && (frame[0] != 0x40) && (!(frame[10] & 1)))
    alias_add(from, frame + 10);
  memset(&tx, 0, sizeof(t_tx));
  tx.freq = get32(p) ? get32(p) : RADIO_FREQ_DEFAULT;
  tx.idx = (int) get32(p + 4);
  tx.flags = get16(p + 8);
  tx.lost = p[10] ? 1 : 0;
  tx.decided = 1;
  from->freq = tx.freq;
  FLOW_ADD(in, 1);
  if (from->air[0])
    air_deliver(from, frame, flen, &tx, &sig);
}

static void link_err(int llid, int err, int from)
{
  link_lost(llid);
}

/* one record of doorways: a frame of a kvm radio */
static void link_rx_rec(uint8_t *rec, int len)
{
  char name[MAX_NAME_LEN];
  if (rec[0] != AIR_LINK_FRAME)
    {
    KERR("WARNING air: a record of %d bytes, type %d, on the air link", len,
         rec[0]);
    return;
    }
  memcpy(name, rec + 1, MAX_NAME_LEN);
  name[MAX_NAME_LEN-1] = 0;
  kvm_frame_rx(name, rec + AIR_LINK_HEAD, len - AIR_LINK_HEAD);
}

static int link_rx(int llid, int fd)
{
  static uint8_t buf[AIR_LINK_MSG + 1];
  int i, len;
  flow_step(step_work);
  for (i = 0; i < AIR_LINK_RX; i++)
    {
    len = recv(fd, buf, sizeof(buf), MSG_DONTWAIT);
    if ((len < 0) && ((errno == EAGAIN) || (errno == EINTR)))
      break;
    if (len <= 0)
      {
      if (len < 0)
        KERR("WARNING air: the air link from doorways: %s", strerror(errno));
      link_lost(llid);
      break;
      }
    FLOW_ADD(reads, 1);
    FLOW_ADD(bytes, len);
    if ((len > AIR_LINK_MSG) || air_link_records(buf, len, link_rx_rec))
      KERR("WARNING air: a message of %d bytes on the air link, not whole "
           "records", len);
    }
  burst_flush();
  return i;
}

/* doorways connects: every kvm radio gets its peers told again */
static int link_listen_rx(int llid, int fd)
{
  t_radio *r;
  int nfd = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  int err, rcv, snd;
  if (nfd < 0)
    {
    KERR("WARNING air: accept on the air link: %s", strerror(errno));
    return 0;
    }
  if (g_link_llid)
    {
    KERR("WARNING air: doorways connects again, the former air link closed");
    msg_delete_channel(g_link_llid);
    }
  if ((err = sock_bufs_set(nfd, AIR_LINK_BUF, &rcv, &snd)) != 0)
    KERR("WARNING air: air link buffers of %d bytes in, %d out, %d asked: %s",
         rcv, snd, AIR_LINK_BUF, strerror(err));
  g_batch.len = 0;
  g_batch.count = 0;
  air_link_bound(&g_batch, snd);
  g_link_llid = msg_watch_fd(nfd, link_rx, link_err, "airlink");
  if (g_link_llid <= 0)
    {
    KERR("ERROR air: the air link is not watched, the kvm radios hear "
         "nothing");
    close(nfd);
    g_link_llid = 0;
    return 0;
    }
  for (r = g_radios; r; r = r->next)
    r->len_sent = -1;
  peers_update();
  return 1;
}

static void link_listen_err(int llid, int err, int from)
{
  KERR("ERROR air: the air link listen socket closed (err %d from %d), the "
       "kvm radios hear nothing now", err, from);
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

static void link_listen(void)
{
  struct sockaddr_un addr;
  int fd;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s", get_root_path(),
           AIR_LINK_SOCK);
  unlink(addr.sun_path);
  fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0)
    KOUT("ERROR air: socket for %s: %s", addr.sun_path, strerror(errno));
  if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) || listen(fd, 4))
    KOUT("ERROR air: listen on %s: %s", addr.sun_path, strerror(errno));
  if (chmod(addr.sun_path, S_IRUSR | S_IWUSR))
    KERR("ERROR chmod %s: %s", addr.sun_path, strerror(errno));
  if (msg_watch_fd(fd, link_listen_rx, link_listen_err, "airl") <= 0)
    KOUT("ERROR air: the air link listen socket is not watched");
}

/* The path of cloonix_<net>: its radios are a netgroup. */
static char *ns_of_net(void)
{
  static char ns[MAX_PATH_LEN];
  snprintf(ns, MAX_PATH_LEN-1, "%s%s_%s", PATH_NAMESPACE, BASE_NAMESPACE,
           get_net_name());
  return ns;
}

/* A genl socket made inside the namespace of that path, -1 if none. */
static int genl_in(char *ns, char *family, int *fam)
{
  int sock, self, net;
  *fam = -1;
  self = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
  net = open(ns, O_RDONLY | O_CLOEXEC);
  if ((self < 0) || (net < 0) || setns(net, CLONE_NEWNET))
    {
    KERR("ERROR air: cannot enter %s: %s", ns, strerror(errno));
    strncpy(g_why, "no_net_namespace", MAX_NAME_LEN-1);
    if (self >= 0) close(self);
    if (net >= 0) close(net);
    return -1;
    }
  sock = genl_sock();
  if (setns(self, CLONE_NEWNET))
    KOUT("ERROR air: cannot come back to the namespace of suid_power");
  close(self);
  close(net);
  if (sock >= 0)
    *fam = genl_family(sock, family);
  if ((sock >= 0) && (*fam < 0))
    {
    close(sock);
    sock = -1;
    }
  if (sock < 0)
    KERR("ERROR air: no %s netlink family in %s", family, ns);
  return sock;
}

static int genl_in_net(void)
{
  int sock = genl_in(ns_of_net(), "MAC80211_HWSIM", &g_fam);
  if (sock < 0)
    strncpy(g_why, NO_MODULE, MAX_NAME_LEN-1);
  return sock;
}

/* The wiphy index of a phy of cloonix_<net>, asked of nl80211 there: its
   name cannot be looked up, sysfs shows the phys of another namespace. */
typedef struct { char *phy; int idx; } t_wiphy_find;

static void wiphy_each(struct nlmsghdr *nh, void *d)
{
  t_wiphy_find *w = (t_wiphy_find *) d;
  struct nlattr *a[NL80211_ATTR_WIPHY_NAME + 1];
  genl_attrs(nh, a, NL80211_ATTR_WIPHY_NAME);
  if (a[NL80211_ATTR_WIPHY] && a[NL80211_ATTR_WIPHY_NAME] &&
      (!strcmp((char *) ADATA(a[NL80211_ATTR_WIPHY_NAME]), w->phy)))
    w->idx = (int) AU32(a[NL80211_ATTR_WIPHY]);
}

static int wiphy_index(char *phy)
{
  t_wiphy_find w = { phy, -1 };
  char m[128];
  int fam, err, sock = genl_in(ns_of_net(), "nl80211", &fam);
  if (sock < 0)
    return -1;
  /* split: a wiphy of hwsim does not fit one message */
  genl_begin(m, fam, NLM_F_DUMP, NL80211_CMD_GET_WIPHY);
  genl_put(m, sizeof(m), NL80211_ATTR_SPLIT_WIPHY_DUMP, NULL, 0);
  err = genl_request(sock, m, wiphy_each, &w);
  if (err)
    KERR("WARNING air: nl80211 dump for %s: %s", phy, strerror(-err));
  close(sock);
  if (w.idx < 0)
    KERR("ERROR air: no wiphy %s in the namespace of the net", phy);
  return w.idx;
}

/* An order of nl80211 for a wiphy, given inside the namespace ns: moved to
   the namespace to, or an interface of that name made on it. */
static int wiphy_order(char *ns, int cmd, int wiphy, int to, char *ifname)
{
  char m[256];
  int fam, err, sock = genl_in(ns, "nl80211", &fam);
  if (sock < 0)
    return -1;
  genl_begin(m, fam, NLM_F_ACK, cmd);
  genl_u32(m, sizeof(m), NL80211_ATTR_WIPHY, wiphy);
  if (to >= 0)
    genl_u32(m, sizeof(m), NL80211_ATTR_NETNS_FD, to);
  if (ifname)
    {
    genl_put(m, sizeof(m), NL80211_ATTR_IFNAME, ifname, strlen(ifname) + 1);
    genl_u32(m, sizeof(m), NL80211_ATTR_IFTYPE, NL80211_IFTYPE_STATION);
    }
  err = genl_request(sock, m, NULL, NULL);
  if (err)
    KERR("ERROR air: wiphy %d, %s %s: %s", wiphy,
         ifname ? ifname : "not moved from", ns, strerror(-err));
  close(sock);
  return err;
}

int vwifi_radio_move(int wiphy, char *nspacebox, int idx)
{
  char path[MAX_PATH_LEN], name[20];
  int err, fd;
  snprintf(path, MAX_PATH_LEN-1, "%s%s", PATH_NAMESPACE, nspacebox);
  snprintf(name, sizeof(name), "wlan%d", idx);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    {
    KERR("ERROR air: %s: %s", path, strerror(errno));
    return -1;
    }
  err = wiphy_order(ns_of_net(), NL80211_CMD_SET_WIPHY_NETNS, wiphy, fd, NULL);
  close(fd);
  if (err)
    return -1;
  return wiphy_order(path, NL80211_CMD_NEW_INTERFACE, wiphy, -1, name);
}

/* The medium of the netgroup: every frame of its radios comes here. */
static int medium_open(void)
{
  char m[128];
  int err, fd, one = 1, rcv;
  if (g_sock >= 0)
    return 0;
  g_sock = genl_in_net();
  if (g_sock < 0)
    return -1;
  genl_begin(m, g_fam, NLM_F_ACK, HWSIM_CMD_REGISTER);
  err = genl_request(g_sock, m, NULL, NULL);
  if (err < 0)
    {
    KERR("ERROR air: registering as the medium of the net: %s",
         strerror(-err));
    strncpy(g_why, "medium_registration_refused", MAX_NAME_LEN-1);
    close(g_sock);
    g_sock = -1;
    return -1;
    }
  g_drops_said = 0;
  if (setsockopt(g_sock, SOL_NETLINK, NETLINK_NO_ENOBUFS, &one, sizeof(one)))
    KERR("ERROR air: NETLINK_NO_ENOBUFS on the medium: %s, an overflow "
         "stops the air until it is read empty", strerror(errno));
  rcv = radio_medium_rcvbuf(g_sock, &err);
  if (err)
    KERR("WARNING air: a receive buffer of %d bytes on the medium, %d "
         "asked: %s", rcv, RADIO_MEDIUM_RCVBUF, strerror(err));
  /* the channel closes its own copy */
  fd = dup(g_sock);
  if (fd < 0)
    KERR("ERROR air: dup of the medium socket: %s", strerror(errno));
  else
    {
    g_llid = msg_watch_fd(fd, medium_fd_rx, medium_err, "air");
    if (g_llid <= 0)
      {
      KERR("ERROR air: the medium socket is not watched");
      close(fd);
      }
    }
  return 0;
}

/* the radios */
static void radio_phy(char *phy, int vm_id, int idx)
{
  memset(phy, 0, MAX_NAME_LEN);
  snprintf(phy, MAX_NAME_LEN-1, "cl%d_%d_%d", get_cloonix_rank(), vm_id, idx);
}

static void radio_mac(uint8_t *mac, uint8_t *base, int nb, int i)
{
  memcpy(mac, base, 6);
  if (nb != 1)
    mac[5] = i;
}

/* In the maker child: one radio made in cloonix_<net>, its socket, closed
   the radio goes; its wiphy index in *wiphy. -1 if none, g_why says why. */
static int radio_make(char *cnt, int vm_id, int idx, uint8_t *mac, int *wiphy)
{
  char m[256], phy[MAX_NAME_LEN];
  int err, maker = genl_in_net();
  if (maker < 0)
    return -1;
  radio_phy(phy, vm_id, idx);
  genl_begin(m, g_fam, NLM_F_ACK, HWSIM_CMD_NEW_RADIO);
  genl_put(m, sizeof(m), HWSIM_ATTR_PERM_ADDR, mac, ETH_ALEN);
  genl_put(m, sizeof(m), HWSIM_ATTR_RADIO_NAME, phy, strlen(phy) + 1);
  genl_u32(m, sizeof(m), HWSIM_ATTR_REG_CUSTOM_REG, RADIO_REGDOM);
  genl_put(m, sizeof(m), HWSIM_ATTR_NO_VIF, NULL, 0);
  genl_put(m, sizeof(m), HWSIM_ATTR_DESTROY_RADIO_ON_CLOSE, NULL, 0);
  err = genl_request(maker, m, NULL, NULL);
  /* the radio may be made and its answer lost: the phys of the net say */
  if (err == -ETIMEDOUT)
    KERR("WARNING air: no answer for the radio %s of %s, looked for among "
         "the phys of the net", phy, cnt);
  else if (err < 0)
    {
    KERR("ERROR air: the radio %s of %s was refused: %s", phy, cnt,
         strerror(-err));
    close(maker);
    return -1;
    }
  *wiphy = wiphy_index(phy);
  if (*wiphy >= 0)
    return maker;
  KERR("ERROR air: the radio %s of %s has no wiphy", phy, cnt);
  /* closed, its socket takes the radio with it */
  close(maker);
  return -1;
}

static t_radio *radio_new(char *name, int idx, uint8_t *mac)
{
  t_radio *r = (t_radio *) calloc(1, sizeof(t_radio));
  if (!r)
    KOUT("ERROR air: out of memory");
  strncpy(r->name, name, MAX_NAME_LEN-1);
  r->idx = idx;
  r->maker = -1;
  memcpy(r->mac, mac, 6);
  memcpy(r->hw, mac, 6);
  r->next = g_radios;
  g_radios = r;
  return r;
}

/* A radio the maker child made, in the radios of the medium. */
static void radio_link(char *cnt, int vm_id, int idx, uint8_t *mac,
                       int maker)
{
  t_radio *r = radio_new(cnt, idx, mac);
  radio_phy(r->phy, vm_id, idx);
  r->maker = maker;
  r->hw[0] |= 0x40;
  strncpy(r->air, CNTWIFI_LAN, MAX_NAME_LEN-1);
  air_ensure(r->air);
}

/* The radios of a cnt or kvm. The socket that made a cnt radio: closed,
   the radio is gone. */
static void radios_delete(char *name)
{
  t_radio *r = g_radios, *prev = NULL, *next;
  while (r)
    {
    next = r->next;
    if (!strcmp(r->name, name))
      {
      gone_add(r);
      if (r->maker >= 0)
        close(r->maker);
      if (prev)
        prev->next = next;
      else
        g_radios = next;
      free(r);
      }
    else
      prev = r;
    r = next;
    }
  air_prune();
  peers_update();
}

/* What a create needs before its radios are made, g_why says what lacks. */
static int radios_check(char *cnt, int nb)
{
  memset(g_why, 0, MAX_NAME_LEN);
  strncpy(g_why, "no_radio", MAX_NAME_LEN-1);
  if (!g_module_inserted)
    {
    strncpy(g_why, NO_MODULE, MAX_NAME_LEN-1);
    KERR("ERROR cannot add a vwifi interface: the mac80211_hwsim module is "
         "not loaded, and cloonix does not load it for you. For wifi "
         "emulation: sudo modprobe mac80211_hwsim radios=0");
    return -1;
    }
  if ((nb < 1) || (nb > MAX_VWIF))
    {
    strncpy(g_why, "bad_number_of_radios", MAX_NAME_LEN-1);
    KERR("ERROR %s: %d radios asked, 1 to %d", cnt, nb, MAX_VWIF);
    return -1;
    }
  return medium_open();
}

/* The air of one radio, "" for none. A kvm radio is told its peers even
   when they are the same: it clears what it heard on its former air. */
static void radio_air_set(t_radio *r, char *air)
{
  memset(r->air, 0, MAX_NAME_LEN);
  strncpy(r->air, air, MAX_NAME_LEN-1);
  r->len_sent = -1;
  air_ensure(r->air);
  air_prune();
  peers_update();
}

static int cnt_radio_air(char *cnt, int idx, char *air)
{
  t_radio *r = radio_find(cnt, idx);
  if ((!r) || (r->kvm))
    {
    KERR("ERROR air: %s has no radio wlan%d", cnt, idx);
    return -1;
    }
  radio_air_set(r, air);
  return 0;
}

/* A kvm radio, told by the switch at each declaration of its kvm and at
   each air change: made the first time. */
static int kvm_radio(char *name, int idx, uint8_t *mac, char *air)
{
  t_radio *r = radio_find(name, idx);
  if ((idx < 0) || (idx >= MAX_VWIF) || ((r) && (!r->kvm)))
    return -1;
  if (!r)
    r = radio_new(name, idx, mac);
  r->kvm = 1;
  radio_air_set(r, air);
  return 0;
}

static int g_fd_sync = -1;

/* the reach of a link for a reader: the best mcs, else the lowest rate */
static void reach_word(double snr, uint32_t freq, char *out, int len)
{
  int m = radio_best_mcs(snr);
  if (m >= 0)
    snprintf(out, len, "mcs %d, %g Mb/s", m, radio_rate_mbps(m, RADIO_RC_MCS,
                                                             freq));
  else if (radio_through(snr, 0, 0, freq) >= 0.9)
    snprintf(out, len, "%g Mb/s only", radio_rate_mbps(0, 0, freq));
  else if (radio_through(snr, 0, 0, freq) >= 0.01)
    snprintf(out, len, "%d %% of the frames at %g Mb/s",
             (int) lround(100 * radio_through(snr, 0, 0, freq)),
             radio_rate_mbps(0, 0, freq));
  else
    snprintf(out, len, "out of reach");
}

/* the radios of an air, their places and each link heard, lines cut by |
   to fit one answer */
static void air_show(char *air, char *out, int len)
{
  t_radio *a, *b;
  t_spot *s;
  t_aenv *e = aenv_of(air);
  char reach[MAX_NAME_LEN], alt[32];
  double sig, snr, d;
  int n, nb = 0;
  n = snprintf(out, len, "air %s env=%s fading=%g noise=%g dBm", air,
               radio_env_name(e ? e->env : env_indoor), e ? e->fading : 0,
               RADIO_NOISE_DBM);
  for (a = g_radios; a && (n < len - 200); a = a->next)
    {
    if (strcmp(a->air, air))
      continue;
    nb += 1;
    s = spot_of(a->name);
    alt[0] = 0;
    if (s && (s->z > 0))
      snprintf(alt, sizeof(alt), "alt=%.1f ", s->z);
    if (s)
      n += snprintf(out + n, len - n, "|%s wlan%d x=%.1f y=%.1f %spower=%d "
                    "%u MHz", a->name, a->idx, s->x, s->y, alt, s->power,
                    a->freq ? a->freq : RADIO_FREQ_DEFAULT);
    else
      n += snprintf(out + n, len - n, "|%s wlan%d off the map, heard by all "
                    "at %d dBm", a->name, a->idx, AIR_SIGNAL);
    }
  if (!nb)
    n += snprintf(out + n, len - n, "|no radio on it");
  for (a = g_radios; a && (n < len - 200); a = a->next)
    for (b = g_radios; b && (n < len - 200); b = b->next)
      {
      if ((a == b) || strcmp(a->air, air) || strcmp(b->air, air) ||
          (!link_of(a->name, b->name, air, a->freq ? a->freq :
                    RADIO_FREQ_DEFAULT, &sig, &snr)))
        continue;
      d = spot_metres(spot_of(a->name), spot_of(b->name));
      reach_word(snr, a->freq ? a->freq : RADIO_FREQ_DEFAULT, reach,
                 MAX_NAME_LEN);
      n += snprintf(out + n, len - n, "|%s wlan%d to %s wlan%d: %.0f m, "
                    "%.0f dBm, snr %.0f dB, %s", a->name, a->idx, b->name,
                    b->idx, d, sig, snr, reach);
      }
  if (n >= len - 200)
    snprintf(out + len - 200, 200, "|... cut, the air has more links");
}

/* the map or an env set, told to who asked */
static void air_set_told(int llid, int tid, const char *what, int id)
{
  peers_update();
  if (id)
    air_line_send(g_fd_async, "resp %d %d cloonsuid_air_%s_resp id=%d ok",
                  llid, tid, what, id);
}

/* the air of a radio set, or why it is not */
static void air_radio_told(int llid, int tid, const char *kind, char *name,
                           int idx, char *air, const char *why)
{
  if (why)
    air_line_send(g_fd_async, "resp %d %d cloonsuid_air_%s_resp_ko name=%s "
                  "idx=%d reason=%s", llid, tid, kind, name, idx, why);
  else
    air_line_send(g_fd_async, "resp %d %d cloonsuid_air_%s_resp_ok name=%s "
                  "idx=%d air=%s", llid, tid, kind, name, idx,
                  air[0] ? air : "-");
}

/* The orders of the switch, answered through suid-power. */
static void air_msg(int llid, int tid, char *line)
{
  char show[AIR_LINE_BUF - 200];
  double x, y, z, fading;
  int id, power, env;
  char name[MAX_NAME_LEN], air[MAX_NAME_LEN];
  unsigned int m[6];
  uint8_t mac[6];
  int i, idx, ko;
  t_air *cur;
  memset(name, 0, MAX_NAME_LEN);
  memset(air, 0, MAX_NAME_LEN);
  if (sscanf(line, "cloonsuid_air_map id=%d name=%63s x=%lf y=%lf z=%lf "
             "power=%d", &id, name, &x, &y, &z, &power) == 6)
    {
    spot_set(name, 1, x, y, z, power);
    air_set_told(llid, tid, "map", id);
    }
  else if (sscanf(line, "cloonsuid_air_map id=%d name=%63s off", &id,
                  name) == 2)
    {
    spot_set(name, 0, 0, 0, 0, 0);
    air_set_told(llid, tid, "map", id);
    }
  else if (sscanf(line, "cloonsuid_air_env id=%d air=%63s env=%d fading=%lf",
                  &id, air, &env, &fading) == 4)
    {
    aenv_set(air, env, fading);
    air_set_told(llid, tid, "env", id);
    }
  else if (sscanf(line, "cloonsuid_air_show id=%d air=%63s", &id, air) == 2)
    {
    memset(show, 0, sizeof(show));
    air_show(air, show, sizeof(show) - 1);
    air_line_send(g_fd_async, "resp %d %d cloonsuid_air_show_resp id=%d ok %s",
                  llid, tid, id, show);
    }
  else if ((sscanf(line, "cloonsuid_air_snf air=%63s on=%d", air, &idx) == 2)
           && (!name_is_sane(air)))
    KERR("ERROR REFUSED the capture of the air %s, a bad name", air);
  else if (sscanf(line, "cloonsuid_air_snf air=%63s on=%d", air, &idx) == 2)
    {
    snf_air_set(air, idx);
    g_snf_llid = llid;
    g_snf_tid = tid;
    cur = air_find(air);
    /* no radio on it yet: told with the first */
    if (cur && idx)
      air_cap_on(cur);
    else if (cur)
      air_cap_off(cur);
    }
  else if (sscanf(line, "cloonsuid_air_cnt name=%63s idx=%d air=%63s", name, &idx,
             air) == 3)
    {
    if (!strcmp(air, "-"))
      air[0] = 0;
    ko = cnt_radio_air(name, idx, air);
    air_radio_told(llid, tid, "cnt", name, idx, air,
                   ko ? "no_such_radio" : NULL);
    }
  else if (sscanf(line, "cloonsuid_air_kvm_del name=%63s", name) == 1)
    radios_delete(name);
  else if (sscanf(line, "cloonsuid_air_kvm name=%63s idx=%d "
                  "mac=%02x:%02x:%02x:%02x:%02x:%02x air=%63s", name, &idx,
                  &m[0], &m[1], &m[2], &m[3], &m[4], &m[5], air) == 9)
    {
    for (i = 0; i < 6; i++)
      mac[i] = m[i] & 0xff;
    if (!strcmp(air, "-"))
      air[0] = 0;
    ko = kvm_radio(name, idx, mac, air);
    if (ko)
      KERR("ERROR air: %s %d is not a kvm radio", name, idx);
    air_radio_told(llid, tid, "kvm", name, idx, air,
                   ko ? "not_a_kvm_radio" : NULL);
    }
  else
    KERR("ERROR air message unknown: %.100s", line);
}

/* the process */
static void medium_beat(void *data)
{
  peers_update();
  medium_drops();
  if ((!g_module_inserted) && module_is_loaded())
    {
    KTRC("mac80211_hwsim has been loaded, wifi emulation is available "
         "from now on");
    g_module_inserted = 1;
    }
  clownix_timeout_every(600, medium_beat, NULL);
}

/* A create: its radios made by a child, the netlink calls of a new radio
   waiting on the kernel, rtnl among others; frames do not wait with them.
   One at a time, suid-power waits for each answer. */
typedef struct t_making
{
  char cnt[MAX_NAME_LEN];
  int vm_id;
  int nb;
  uint8_t mac[6];
  pid_t pid;
  int llid;
} t_making;
static t_making g_making;

/* The child: the radios made, "ok <wiphy>..." and their sockets back, or
   "ko <why>". Exits, closing what it made when it sends nothing. */
static void maker_child(int fd)
{
  int maker;
  struct msghdr msg;
  struct iovec iov;
  struct cmsghdr *c;
  char line[AIR_LINE_BUF], ctl[CMSG_SPACE(sizeof(int) * MAX_VWIF)];
  uint8_t mac[6];
  int fds[MAX_VWIF], i, wiphy, len;
  /* it takes the port made of the pid: an older kernel takes a radio away when
     a socket of the port of its maker closes, in any container */
  genl_in_net();
  len = snprintf(line, sizeof(line), "ok");
  for (i = 0; i < g_making.nb; i++)
    {
    radio_mac(mac, g_making.mac, g_making.nb, i);
    maker = radio_make(g_making.cnt, g_making.vm_id, i, mac, &wiphy);
    if (maker < 0)
      {
      snprintf(line, sizeof(line), "ko %s", g_why);
      if (send(fd, line, strlen(line) + 1, MSG_NOSIGNAL) < 0)
        KERR("ERROR air: the ko of %s not sent: %s", g_making.cnt,
             strerror(errno));
      _exit(0);
      }
    fds[i] = maker;
    len += snprintf(line + len, sizeof(line) - len, " %d", wiphy);
    }
  memset(&msg, 0, sizeof(msg));
  memset(ctl, 0, sizeof(ctl));
  iov.iov_base = line;
  iov.iov_len = strlen(line) + 1;
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = ctl;
  msg.msg_controllen = CMSG_SPACE(sizeof(int) * g_making.nb);
  c = CMSG_FIRSTHDR(&msg);
  c->cmsg_level = SOL_SOCKET;
  c->cmsg_type = SCM_RIGHTS;
  c->cmsg_len = CMSG_LEN(sizeof(int) * g_making.nb);
  memcpy(CMSG_DATA(c), fds, sizeof(int) * g_making.nb);
  if (sendmsg(fd, &msg, MSG_NOSIGNAL) < 0)
    KERR("ERROR air: the radios of %s not sent: %s", g_making.cnt,
         strerror(errno));
  _exit(0);
}

/* The answer of a create, from what the child sent: line NULL, it sent
   nothing. */
static void maker_done(char *line, int *fds, int nfd)
{
  char ans[AIR_LINE_BUF], *s;
  uint8_t mac[6];
  int i, n, wiphy[MAX_VWIF], ok = 0, taken = 0;
  if (!g_making.pid)
    return;
  if (line && (!strncmp(line, "ok", 2)) && (nfd == g_making.nb))
    {
    s = line + 2;
    for (ok = 1, i = 0; ok && (i < g_making.nb); i++)
      {
      n = 0;
      ok = (sscanf(s, " %d%n", &wiphy[i], &n) == 1);
      s += n;
      }
    }
  for (; ok && (taken < nfd); taken++)
    {
    radio_mac(mac, g_making.mac, g_making.nb, taken);
    radio_link(g_making.cnt, g_making.vm_id, taken, mac, fds[taken]);
    }
  if (ok)
    {
    peers_update();
    n = snprintf(ans, sizeof(ans), "ok");
    for (i = 0; i < g_making.nb; i++)
      n += snprintf(ans + n, sizeof(ans) - n, " %d", wiphy[i]);
    air_line_send(g_fd_sync, "%s", ans);
    }
  else
    {
    /* the sockets not taken: closed, their radios gone */
    for (i = taken; i < nfd; i++)
      close(fds[i]);
    if (line && (!strncmp(line, "ko ", 3)))
      air_line_send(g_fd_sync, "%s", line);
    else
      {
      KERR("ERROR air: the maker of the radios of %s gave: %s", g_making.cnt,
           line ? line : "nothing");
      air_line_send(g_fd_sync, "ko radio_maker_failed");
      }
    }
  msg_delete_channel(g_making.llid);
  if ((g_making.pid > 0) && (waitpid(g_making.pid, NULL, 0) < 0))
    KERR("WARNING air: the maker of %s not waited: %s", g_making.cnt,
         strerror(errno));
  memset(&g_making, 0, sizeof(g_making));
}

static int maker_rx(int llid, int fd)
{
  struct msghdr msg;
  struct iovec iov;
  struct cmsghdr *c;
  char line[AIR_LINE_BUF], ctl[CMSG_SPACE(sizeof(int) * MAX_VWIF)];
  int fds[MAX_VWIF], nfd = 0, n;
  memset(&msg, 0, sizeof(msg));
  memset(line, 0, sizeof(line));
  memset(ctl, 0, sizeof(ctl));
  iov.iov_base = line;
  iov.iov_len = sizeof(line) - 1;
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = ctl;
  msg.msg_controllen = sizeof(ctl);
  n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
  if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    return 0;
  for (c = (n > 0) ? CMSG_FIRSTHDR(&msg) : NULL; c; c = CMSG_NXTHDR(&msg, c))
    {
    if ((c->cmsg_level == SOL_SOCKET) && (c->cmsg_type == SCM_RIGHTS))
      {
      nfd = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
      memcpy(fds, CMSG_DATA(c), sizeof(int) * nfd);
      }
    }
  maker_done((n > 0) ? line : NULL, fds, nfd);
  return 1;
}

static void maker_err(int llid, int err, int from)
{
  maker_done(NULL, NULL, 0);
}

/* create <cnt> <vm_id> <nb> <mac>: answered ok <wiphy>... or ko <why> */
static void sync_line(char *line)
{
  unsigned int m[6];
  int i, sp[2];
  t_making mk;
  memset(&mk, 0, sizeof(mk));
  if ((sscanf(line, "create %63s %d %d %02x%02x%02x%02x%02x%02x", mk.cnt,
              &mk.vm_id, &mk.nb, &m[0], &m[1], &m[2], &m[3], &m[4],
              &m[5]) != 9) || (mk.nb < 1) || (mk.nb > MAX_VWIF))
    {
    KERR("ERROR air: a request not understood: %s", line);
    air_line_send(g_fd_sync, "ko bad_request");
    return;
    }
  if (g_making.pid)
    {
    KERR("ERROR air: create %s while the radios of %s are made", mk.cnt,
         g_making.cnt);
    air_line_send(g_fd_sync, "ko radios_already_being_made");
    return;
    }
  for (i = 0; i < 6; i++)
    mk.mac[i] = m[i] & 0xff;
  if (radios_check(mk.cnt, mk.nb))
    {
    air_line_send(g_fd_sync, "ko %s", g_why);
    return;
    }
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sp))
    {
    KERR("ERROR air: socketpair for the radios of %s: %s", mk.cnt,
         strerror(errno));
    air_line_send(g_fd_sync, "ko no_socketpair");
    return;
    }
  g_making = mk;
  g_making.pid = fork();
  if (g_making.pid == 0)
    {
    close(sp[0]);
    maker_child(sp[1]);
    }
  close(sp[1]);
  if (g_making.pid < 0)
    {
    KERR("ERROR air: fork for the radios of %s: %s", mk.cnt, strerror(errno));
    close(sp[0]);
    memset(&g_making, 0, sizeof(g_making));
    air_line_send(g_fd_sync, "ko no_fork");
    return;
    }
  g_making.llid = msg_watch_fd(sp[0], maker_rx, maker_err, "airmk");
  if (g_making.llid <= 0)
    KOUT("ERROR air: the maker of the radios of %s is not watched", mk.cnt);
}

/* delete <name>, suidroot, air <llid> <tid> <line> */
static void async_line(char *line)
{
  char name[MAX_NAME_LEN];
  int llid, tid, n;
  if (sscanf(line, "delete %63s", name) == 1)
    {
    radios_delete(name);
    air_line_send(g_fd_async, "gone %s", name);
    }
  else if (!strcmp(line, "suidroot"))
    g_module_inserted = module_is_loaded();
  else if (sscanf(line, "air %d %d %n", &llid, &tid, &n) == 2)
    air_msg(llid, tid, line + n);
  else
    KERR("ERROR air: a message not understood: %s", line);
}

static void parent_gone(int llid, int err, int from)
{
  exit(0);
}

static int sync_rx(int llid, int fd)
{
  static char buf[AIR_LINE_BUF];
  static int len;
  if (air_lines(fd, buf, &len, sync_line))
    exit(0);
  return 1;
}

static int async_rx(int llid, int fd)
{
  static char buf[AIR_LINE_BUF];
  static int len;
  if (air_lines(fd, buf, &len, async_line))
    exit(0);
  return 1;
}

/* of flow_stat.h: its tx statuses, the frames it was too late to read */
static void air_stat(char *buf, int len)
{
  snprintf(buf, len, "status_again %lu status_left %lu waited_us %lu "
           "dropped %u", g_again, g_left, g_nlb.waited, g_drops_said);
}

/* The process of the medium: root, but for its files; its end when
   suid-power ends. */
void medium_main(int fd_sync, int fd_async)
{
  char stat[MAX_PATH_LEN];
  if (setgid(0) || setuid(0))
    KOUT("ERROR air: not root: %s", strerror(errno));
  cloonix_as_caller(1);
  g_fd_sync = fd_sync;
  g_fd_async = fd_async;
  g_module_inserted = module_is_loaded();
  g_radios = NULL;
  g_airs = NULL;
  g_link_llid = 0;
  if ((msg_watch_fd(fd_sync, sync_rx, parent_gone, "airs") <= 0) ||
      (msg_watch_fd(fd_async, async_rx, parent_gone, "aira") <= 0))
    KOUT("ERROR air: the pipes of suid-power are not watched");
  air_link_init(&g_batch, "air: doorways");
  channel_turn_end_add(link_turn_end);
  link_listen();
  clownix_timeout_every(600, medium_beat, NULL);
  flow_thread("air", -1);
  snprintf(stat, sizeof(stat), "%s/snf/air.stats", get_root_path());
  unlink(stat);
  flow_stat_start(stat, air_stat);
  cloonix_set_pid(getpid());
  /* not a daemon: its late loops say where it waited, as the others' */
  channel_watch_start();
  msg_mngt_loop();
}

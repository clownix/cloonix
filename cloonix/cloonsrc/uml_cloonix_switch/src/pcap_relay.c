/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The byte stream of a capture turned into pcap_traffic messages. Its server,
   a snf, an air or an item, listens on <root>/snf/<n>_<num>_pcap_sock, one
   connection per subscriber. The records of a read go in one message to a
   client that takes them so, else a message each; a read ending mid record is
   kept. Past msg_tx_queue_high on the doors connection, packets are dropped
   for that subscriber and counted. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "util_sock.h"
#include "pcap_relay.h"
#include "llid_trace.h"
#include "pcap_filter.h"
#include "cnt.h"
#include "snf.h"
#include "tap.h"
#include "nat.h"
#include "a2b.h"
#include "c2c.h"
#include "phy.h"
#include "sat.h"
#include "lte.h"
#include "item.h"
#include "wifi_air.h"
#include "automates.h"
#include "ack_pending.h"

#define PCAP_HDR_LEN      24
#define PCAP_MAGIC        0xa1b2c3d4
#define PCAP_ACC_MAX      (2 * MAX_PCAP_PKT_LEN)
#define PCAP_READ_MAX     (64 * 1024)
/* in base64 with its message, still one frame of the doors */
#define PCAP_BATCH_MAX    (32 * 1024)

typedef struct t_pcap_rec
{
  uint32_t sec;
  uint32_t usec;
  uint32_t caplen;
  uint32_t len;
} t_pcap_rec;

typedef struct t_pcap_sub
{
  char name[MAX_NAME_LEN];
  int  num;
  int  cli_llid;
  int  cli_tid;
  int  sock_llid;
  int  hdr_sent;
  int  batch;
  unsigned int pkt_nb;
  unsigned int dropped;
  unsigned int filtered;
  t_pcap_filter *filter;
  int  acc_len;
  char *acc;
  struct t_pcap_sub *prev;
  struct t_pcap_sub *next;
} t_pcap_sub;

static t_pcap_sub *g_head_sub;

static t_pcap_sub *find_by_sock(int sock_llid)
{
  t_pcap_sub *cur = g_head_sub;
  while (cur)
    {
    if (cur->sock_llid == sock_llid)
      return cur;
    cur = cur->next;
    }
  return NULL;
}

static t_pcap_sub *find_sub(int cli_llid, char *name, int num)
{
  t_pcap_sub *cur = g_head_sub;
  while (cur)
    {
    if ((cur->cli_llid == cli_llid) && (cur->num == num) &&
        (!strcmp(cur->name, name)))
      return cur;
    cur = cur->next;
    }
  return NULL;
}

static void sub_free(t_pcap_sub *cur)
{
  if (cur->sock_llid)
    {
    llid_trace_free_if_exists(cur->sock_llid);
    if (msg_exist_channel(cur->sock_llid))
      msg_delete_channel(cur->sock_llid);
    cur->sock_llid = 0;
    }
  CHAIN_OUT(g_head_sub, cur);
  KTRC("%s %d: subscription ended, %u relayed, %u dropped",
       cur->name, cur->num, cur->pkt_nb, cur->dropped);
  if (cur->dropped)
    KERR("WARNING pcap %s %d ended having dropped %u packets, the client "
         "could not keep up", cur->name, cur->num, cur->dropped);
  pcap_filter_free(cur->filter);
  free(cur->acc);
  free(cur);
}

static void sub_sock_path(char *path, int len, char *name, int num)
{
  snprintf(path, len, "%s/%s_%d_pcap_sock",
           utils_get_snf_pcap_dir(), name, num);
}

/* nb records to the client. Numbered before the drop decision: a packet
   dropped here is a gap in the numbers, the one sign the client gets. */
static void relay(t_pcap_sub *cur, char *data, int len, int nb)
{
  unsigned int first = cur->pkt_nb + 1;
  t_pcap_rec r;
  cur->pkt_nb += nb;
  if (msg_tx_queue_high(cur->cli_llid))
    {
    if (cur->dropped == 0)
      KERR("WARNING pcap %s %d: the client is behind, dropping packets",
           cur->name, cur->num);
    cur->dropped += nb;
    return;
    }
  if (first == 1)
    KTRC("%s %d: first packet relayed, the chain works end to end",
         cur->name, cur->num);
  else if ((first / 10000) != ((first + nb) / 10000))
    KTRC("%s %d: %u packets relayed, %u dropped",
         cur->name, cur->num, cur->pkt_nb, cur->dropped);
  if (cur->batch)
    send_pcap_records(cur->cli_llid, cur->cli_tid, cur->name, cur->num,
                      first, nb, len, (uint8_t *) data);
  else
    {
    memcpy(&r, data, sizeof(r));
    send_pcap_traffic(cur->cli_llid, cur->cli_tid, cur->name, cur->num,
                      PCAP_TYPE_PACKET, first, r.sec, r.usec, (int) r.caplen,
                      (int) r.len, (uint8_t *) data + sizeof(r));
    }
}

/* -1: not a capture of this machine, the stream unusable */
static int consume_hdr(t_pcap_sub *cur)
{
  uint32_t w[PCAP_HDR_LEN / 4];
  memcpy(w, cur->acc, PCAP_HDR_LEN);
  if (w[0] != PCAP_MAGIC)
    {
    KERR("ERROR pcap %s %d: 0x%08x is not a pcap file header",
         cur->name, cur->num, w[0]);
    return -1;
    }
  /* the filter reads ethernet only: on another link type, all passes */
  if (cur->filter && (w[5] != 1))
    {
    KERR("WARNING pcap %s %d: link type %u is not ethernet, the filter is "
         "not applied", cur->name, cur->num, w[5]);
    pcap_filter_free(cur->filter);
    cur->filter = NULL;
    }
  /* the capture hears from its header on: the open is answered now */
  send_status_ok(cur->cli_llid, cur->cli_tid, "OK");
  /* Link type, snaplen and byte order: nothing decodes without it. */
  send_pcap_traffic(cur->cli_llid, cur->cli_tid, cur->name, cur->num,
                    PCAP_TYPE_HEADER, 0, 0, 0,
                    PCAP_HDR_LEN, PCAP_HDR_LEN, (uint8_t *) cur->acc);
  cur->hdr_sent = 1;
  return 0;
}

/* The whole units at the front of the accumulator: 0 carry on, -1 stream
   unusable. The records of one message lie side by side from first to end,
   one that follows a record filtered out is moved there. */
static int consume(t_pcap_sub *cur)
{
  t_pcap_rec r;
  char *acc = cur->acc;
  int used, nb = 0, off = 0, first, end;
  if (!cur->hdr_sent)
    {
    if (cur->acc_len < PCAP_HDR_LEN)
      return 0;
    if (consume_hdr(cur))
      return -1;
    off = PCAP_HDR_LEN;
    }
  first = end = off;
  while (cur->acc_len - off >= (int) sizeof(r))
    {
    memcpy(&r, acc + off, sizeof(r));
    if (r.caplen > MAX_PCAP_PKT_LEN)
      {
      KERR("ERROR pcap %s %d: a record announces %u bytes, the limit is %d",
           cur->name, cur->num, r.caplen, MAX_PCAP_PKT_LEN);
      return -1;
      }
    used = (int) (sizeof(r) + r.caplen);
    if (cur->acc_len - off < used)
      break;
    if (cur->filter && !pcap_filter_match(cur->filter,
                          (uint8_t *) (acc + off + sizeof(r)), (int) r.caplen))
      cur->filtered++;
    else
      {
      if (nb && ((!cur->batch) || (end - first + used > PCAP_BATCH_MAX)))
        {
        relay(cur, acc + first, end - first, nb);
        first = end = off;
        nb = 0;
        }
      if (end != off)
        memmove(acc + end, acc + off, used);
      end += used;
      nb += 1;
      }
    off += used;
    }
  if (nb)
    relay(cur, acc + first, end - first, nb);
  cur->acc_len -= off;
  memmove(acc, acc + off, cur->acc_len);
  return 0;
}

static void pcap_err_cb(int llid, int err, int from)
{
  t_pcap_sub *cur = find_by_sock(llid);
  (void) err;
  (void) from;
  if (cur)
    {
    KERR("WARNING pcap %s %d: the connection of its capture ended", cur->name,
         cur->num);
    send_status_ko(cur->cli_llid, cur->cli_tid, "pcap stream ended");
    sub_free(cur);
    }
}

/* 2 served, 1 wanted, being started or started again, 0 off: an eth, a side,
   the air of radios, the medium of an item */
static int capture_state(char *name, int num)
{
  int sky = (num == ITEM_SKY_NUM) ? item_sky_on(name) : -1;
  if (sky >= 0)
    return item_sky_up(name) ? 2 : sky;
  if (wifi_air_in_use(name))
    return wifi_air_is_up(name) ? 2 : wifi_air_snf_on(name);
  if (!snf_wanted(name, num))
    return 0;
  return (snf_state(name, num) == 2) ? 2 : 1;
}

static int pcap_rx_cb(int llid, int fd)
{
  t_pcap_sub *cur = find_by_sock(llid);
  int len, room;

  if (!cur)
    {
    KERR("ERROR pcap data on llid %d with no subscription behind it, "
         "closing: a subscription was freed without its channel", llid);
    if (msg_exist_channel(llid))
      msg_delete_channel(llid);
    return 0;
    }
  if (!msg_exist_channel(cur->cli_llid))
    {
    KTRC("%s %d: the client is gone, unsubscribing", cur->name, cur->num);
    sub_free(cur);
    return 0;
    }
  room = PCAP_ACC_MAX - cur->acc_len;
  if (room > PCAP_READ_MAX)
    room = PCAP_READ_MAX;
  if (room <= 0)
    {
    KERR("ERROR pcap %s %d: nothing consumed a whole record, giving up",
         cur->name, cur->num);
    send_status_ko(cur->cli_llid, cur->cli_tid, "pcap stream out of step");
    sub_free(cur);
    return 0;
    }
  len = util_read(cur->acc + cur->acc_len, room, fd);
  if (len <= 0)
    {
    /* a stop of the net ends every capture, a stop of the capture its own */
    if (get_killing_cloonix() || get_glob_req_self_destruction() ||
        (!capture_state(cur->name, cur->num)))
      KTRC("%s %d: end of the capture, stopped", cur->name, cur->num);
    else
      KERR("WARNING pcap %s %d: end of the capture", cur->name, cur->num);
    /* closed before its first byte: FAN_RCV_MAX receivers are there */
    send_status_ko(cur->cli_llid, cur->cli_tid, cur->hdr_sent ?
                   "pcap stream ended" : "too many sniffs of it already");
    sub_free(cur);
    return 0;
    }
  cur->acc_len += len;
  if (consume(cur))
    {
    KERR("ERROR pcap %s %d: the stream of its capture is not usable",
         cur->name, cur->num);
    send_status_ko(cur->cli_llid, cur->cli_tid, "pcap stream not usable");
    sub_free(cur);
    }
  return len;
}

/* Why name num has no capture socket, as the client is to read it. */
static void why_no_capture(char *name, int num, char *why)
{
  t_vm *vm = cfg_get_vm(name);
  t_cnt *cnt = find_cnt(name);
  t_eth_table *eth = NULL;
  char (*airs)[MAX_NAME_LEN] = NULL;
  int nb_eth = 0, nb_vwif = 0;
  memset(why, 0, MAX_PATH_LEN);
  if (vm)
    {
    eth = vm->kvm.eth_table;
    nb_eth = vm->kvm.nb_tot_eth;
    nb_vwif = vm->kvm.nb_tot_nb_vwif;
    airs = vm->kvm.vwif_air;
    }
  else if (cnt)
    {
    eth = cnt->cnt.eth_table;
    nb_eth = cnt->cnt.nb_tot_eth;
    nb_vwif = cnt->cnt.nb_tot_nb_vwif;
    airs = cnt->cnt.vwif_air;
    }
  if (wifi_air_in_use(name) && !wifi_air_snf_on(name))
    snprintf(why, MAX_PATH_LEN-1, "the air %s is not captured: cnf %s "
             "sniff=on captures it", name, name);
  else if (wifi_air_in_use(name))
    snprintf(why, MAX_PATH_LEN-1, "the capture of the air %s is not up "
             "yet, try again in a moment", name);
  else if (eth && (num >= nb_eth) && (num < nb_eth + nb_vwif) &&
           (airs[num - nb_eth][0]))
    snprintf(why, MAX_PATH_LEN-1, "%s wlan%d is captured with its air: "
             "sniff %s", name, num - nb_eth, airs[num - nb_eth]);
  else if (eth && (num >= nb_eth) && (num < nb_eth + nb_vwif))
    snprintf(why, MAX_PATH_LEN-1, "%s wlan%d is on no air: nothing to "
             "capture", name, num - nb_eth);
  else if (eth && ((num < 0) || (num >= nb_eth)) && (nb_eth == 0))
    snprintf(why, MAX_PATH_LEN-1, "%s has no eth%d, it has no eth",
             name, num);
  else if (eth && ((num < 0) || (num >= nb_eth)))
    snprintf(why, MAX_PATH_LEN-1, "%s has no eth%d, its eths are eth0 "
             "to eth%d", name, num, nb_eth - 1);
  else if (eth && (eth[num].endp_type != endp_type_eths))
    snprintf(why, MAX_PATH_LEN-1, "eth%d of %s is not sniffed: cnf %s "
             "eth%d sniff=on sniffs it", num, name, name, num);
  else if (snf_state(name, num) == 1)
    snprintf(why, MAX_PATH_LEN-1, "the capture of %s%s is starting or "
             "stopping, try again in a moment", name,
             wifi_air_iface(name, num));
  else if (eth || tap_exists(name) || nat_exists(name) ||
           a2b_exists(name) || c2c_exists(name) ||
           phy_exists_vhost(name))
    snprintf(why, MAX_PATH_LEN-1, "%s%s is not sniffed: cnf %s%s sniff=on "
             "sniffs it", name, wifi_air_iface(name, num), name,
             wifi_air_iface(name, num));
  else
    snprintf(why, MAX_PATH_LEN-1, "no item and no air called %s", name);
}

/* An open, or a webshark of the canvas, waits for a capture not served yet. */
#define OPEN_WAIT_MS 10000
typedef struct t_open
{
  int num;
  int batch;
  int web;
  int renewed;
  char name[MAX_NAME_LEN];
  t_pcap_filter *flt;
} t_open;

static void open_refused(int llid, int tid, t_open *w, int state)
{
  char err[MAX_PATH_LEN];
  if (w->web)
    {
    KERR("WARNING wireshark on %s %d refused: %s", w->name, w->num,
         state ? "its capture did not start" : "not captured");
    send_sync_wireshark_resp(llid, tid, w->name, w->num, 1);
    return;
    }
  if (state && (!wifi_air_in_use(w->name)))
    snf_state_explain(w->name, w->num, err);
  else
    why_no_capture(w->name, w->num, err);
  if (state)
    KERR("ERROR pcap_open %s %d: its capture not up after %d s: %s", w->name,
         w->num, OPEN_WAIT_MS / 1000, err);
  else
    KERR("ERROR pcap_open %s %d refused: %s", w->name, w->num, err);
  send_status_ko(llid, tid, err);
}

/* 0 when it is subscribed, its filter taken */
static int subscribe(int llid, int tid, t_open *w)
{
  char path[MAX_PATH_LEN];
  t_pcap_sub *cur;
  int fd = -1, sock_llid;
  sub_sock_path(path, sizeof(path), w->name, w->num);
  if (util_nonblock_client_socket_unix(path, &fd) || (fd <= 0))
    {
    KERR("WARNING pcap_open %s %d: its capture is up and %s is not: %s",
         w->name, w->num, path, strerror(errno));
    return -1;
    }
  sock_llid = msg_watch_fd(fd, pcap_rx_cb, pcap_err_cb, "pcap");
  if (sock_llid == 0)
    {
    KERR("ERROR pcap_open %s %d: cannot watch the socket", w->name, w->num);
    close(fd);
    return -1;
    }
  llid_trace_alloc(sock_llid);
  cur = (t_pcap_sub *) malloc(sizeof(t_pcap_sub));
  if (!cur)
    KOUT("ERROR pcap_open %s %d: out of memory", w->name, w->num);
  memset(cur, 0, sizeof(t_pcap_sub));
  cur->acc = (char *) malloc(PCAP_ACC_MAX);
  if (!cur->acc)
    KOUT("ERROR pcap_open %s %d: out of memory", w->name, w->num);
  strncpy(cur->name, w->name, MAX_NAME_LEN-1);
  cur->num = w->num;
  cur->cli_llid = llid;
  cur->cli_tid = tid;
  cur->sock_llid = sock_llid;
  cur->filter = w->flt;
  cur->batch = w->batch;
  w->flt = NULL;
  CHAIN_IN(g_head_sub, cur);
  KTRC("open %s %d: subscribed, relaying %s", cur->name, cur->num,
       cur->filter ? pcap_filter_text(cur->filter) : "all");
  return 0;
}

static int open_ready(void *ctx)
{
  t_open *w = (t_open *) ctx;
  return (capture_state(w->name, w->num) != 1);
}

static void open_go(int llid, int tid, void *ctx)
{
  t_open *w = (t_open *) ctx;
  int state = capture_state(w->name, w->num);
  if (!llid)
    KTRC("%s %d: its client left while its open waited", w->name, w->num);
  else if (state < 2)
    open_refused(llid, tid, w, state);
  else if (w->web)
    send_sync_wireshark_resp(llid, tid, w->name, w->num, 2);
  else if (find_sub(llid, w->name, w->num))
    {
    KERR("ERROR pcap_open %s %d: already subscribed on this client", w->name,
         w->num);
    send_status_ko(llid, tid, "already subscribed");
    }
  else if (subscribe(llid, tid, w))
    {
    if ((!w->renewed) && (!snf_renew(w->name, w->num)))
      {
      w->renewed = 1;
      go_when(llid, tid, OPEN_WAIT_MS, "pcap_open", open_ready, open_go, w,
              sizeof(t_open));
      return;
      }
    KERR("ERROR pcap_open %s %d refused: its capture did not take this client",
         w->name, w->num);
    send_status_ko(llid, tid, "its capture did not take this client");
    }
  if (w->flt)
    pcap_filter_free(w->flt);
}

static void open_ask(int llid, int tid, char *name, int num, int batch,
                     int web, t_pcap_filter *flt)
{
  t_open w = {num, batch, web, 0, "", flt};
  strncpy(w.name, name, MAX_NAME_LEN-1);
  go_when(llid, tid, OPEN_WAIT_MS, "pcap_open", open_ready, open_go, &w,
          sizeof(t_open));
}

void pcap_relay_open(int llid, int tid, char *name, int num, char *filter,
                     int batch)
{
  char ferr[MAX_PATH_LEN], err[MAX_PATH_LEN];
  t_pcap_filter *flt = NULL;
  if (filter && filter[strspn(filter, " \t")])
    {
    flt = pcap_filter_compile(filter, ferr, sizeof(ferr));
    if (!flt)
      {
      KERR("ERROR pcap_open %s %d: bad filter '%s': %s", name, num, filter,
           ferr);
      snprintf(err, sizeof(err), "bad filter: %s", ferr);
      send_status_ko(llid, tid, err);
      return;
      }
    }
  open_ask(llid, tid, name, num, batch, 0, flt);
}

/* a webshark of the canvas: told once its capture is served */
void pcap_relay_web(int llid, int tid, char *name, int num)
{
  open_ask(llid, tid, name, num, 0, 1, NULL);
}

void pcap_relay_close(int llid, int tid, char *name, int num)
{
  t_pcap_sub *cur = find_sub(llid, name, num);
  if (!cur)
    {
    KERR("ERROR pcap_close %s %d: no such subscription", name, num);
    send_status_ko(llid, tid, "not subscribed");
    return;
    }
  KTRC("close %s %d: %u relayed, %u filtered out, %u dropped",
       name, num, cur->pkt_nb, cur->filtered, cur->dropped);
  sub_free(cur);
  send_status_ok(llid, tid, "OK");
}

/* A capture stops: its subscribers end. */
void pcap_relay_gone(char *name, int num)
{
  t_pcap_sub *cur = g_head_sub, *next;
  while (cur)
    {
    next = cur->next;
    if ((cur->num == num) && (!strcmp(cur->name, name)))
      {
      KTRC("pcap %s %d: the capture is going, ending the subscription",
           name, num);
      if (msg_exist_channel(cur->cli_llid))
        send_status_ko(cur->cli_llid, cur->cli_tid, "the capture was "
                       "stopped");
      sub_free(cur);
      }
    cur = next;
    }
}

/* A gone client on a silent interface is only found here. */
void pcap_relay_beat(void)
{
  t_pcap_sub *cur = g_head_sub, *next;
  while (cur)
    {
    next = cur->next;
    if (!msg_exist_channel(cur->cli_llid))
      {
      KTRC("%s %d: the client left, unsubscribing", cur->name, cur->num);
      sub_free(cur);
      }
    cur = next;
    }
}

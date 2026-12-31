/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A Bluetooth air: the controllers of its kvm, Bluetooth Low Energy only,
   their HCI of the Core Specification 5.0 vol 4 part E, as the kernel of a
   guest drives it through /dev/vhci in the H4 framing, and the radio
   between them: advertising on channels 37 to 39, scanning, the
   connection, its events and their acknowledgements, the supervision
   timeout, the control procedures of the link layer (vol 6 part B). The
   commands a controller answers are those of an LE-only controller of the
   emulator of BlueZ, btdev.c, the test modes and P-256 aside. */
#ifndef BT_H
#define BT_H
#include <stdint.h>
#include "../../sat/src/radio_item.h"

#define BT_MAX_CTRL 16
#define BT_MAX_CONN 4
#define BT_MAX_LINK (BT_MAX_CTRL * BT_MAX_CONN / 2)
/* LE Read Buffer Size: an acl packet of the host is one pdu of the air */
#define BT_ACL_MTU 27
#define BT_ACL_PKTS 8
/* the pdus queued at an end of a link, past it dropped and warned */
#define BT_TXQ_MAX 64
#define BT_AL_MAX 16
#define BT_DUP_MAX 32
#define BT_H4_MAX 300

/* H4 packet types */
enum { h4_cmd = 1, h4_acl = 2, h4_evt = 4 };

/* the channels of the air */
#define BT_ADV_CH0 37
#define BT_NB_DATA_CH 37

/* the error codes of vol 1 part F */
enum
{
  bt_ok = 0x00,
  bt_unknown_cmd = 0x01,
  bt_unknown_conn = 0x02,
  bt_key_missing = 0x06,
  bt_memory = 0x07,
  bt_conn_timeout = 0x08,
  bt_cmd_disallowed = 0x0c,
  bt_invalid_params = 0x12,
  bt_remote_user = 0x13,
  bt_local_host = 0x16,
  bt_unsupported_remote = 0x1a,
  bt_mic_failure = 0x3d,
  bt_conn_fail = 0x3e,
};

/* the pdu types of the advertising channels */
enum
{
  pdu_adv_ind = 0, pdu_adv_direct_ind = 1, pdu_adv_nonconn_ind = 2,
  pdu_scan_req = 3, pdu_scan_rsp = 4, pdu_connect_ind = 5,
  pdu_adv_scan_ind = 6,
};

/* the opcodes of the control pdus of the link layer */
enum
{
  ll_conn_update_ind = 0x00, ll_terminate_ind = 0x02, ll_enc_req = 0x03,
  ll_enc_rsp = 0x04, ll_start_enc_req = 0x05, ll_start_enc_rsp = 0x06,
  ll_feature_req = 0x08, ll_feature_rsp = 0x09, ll_version_ind = 0x0c,
  ll_reject_ext_ind = 0x11, ll_peripheral_feature_req = 0x0e,
};

/* the llid of a data pdu */
enum { llid_cont = 1, llid_start = 2, llid_ctrl = 3 };

typedef struct t_pdu
{
  struct t_pdu *next;
  uint8_t llid;
  uint8_t len;
  /* from an acl packet of the host: its completion told once acked */
  uint8_t host;
  uint8_t d[BT_ACL_MTU];
} t_pdu;

/* one connection, its central end 0, its peripheral end 1 */
typedef struct t_link
{
  int used;
  int c[2];
  uint16_t handle[2];
  int alive[2];
  uint32_t aa;
  uint32_t crc_init;
  /* units of 1.25 ms, of 10 ms */
  int interval;
  int latency;
  int timeout;
  double anchor_ms;
  int chan;
  int hop;
  uint64_t last_rx_ms[2];
  /* a pdu received at all, a pdu of the queue in the air awaiting its
     acknowledgement */
  int got_any[2];
  int sent_q[2];
  t_pdu *txq[2];
  int nq[2];
  /* the bits of the acknowledgements: what each end sends, expects */
  int sn[2];
  int nesn[2];
  /* a procedure under way at each end: its request awaits an answer */
  int feat_wait[2];
  int ver_sent[2];
  int ver_wait[2];
  /* a connection update at its instant, its event counter: 1 sent, 2
     received */
  int upd_on;
  uint16_t upd_instant;
  int upd_interval;
  int upd_latency;
  int upd_timeout;
  uint16_t evt_count;
  /* encryption: 0 none, 1 ltk asked of the peripheral, 2 started, 3 on;
     enc_ok the ltk of the peripheral that of the central */
  int enc;
  int enc_ok;
  uint8_t ltk[16];
  uint8_t rand[8];
  uint16_t ediv;
  /* a termination sent by an end; received by an end, which leaves once its
     acknowledgement sent, the reason told to its host */
  int term_by;
  int term_rx[2];
} t_link;

typedef struct t_ctrl
{
  int on;
  uint8_t addr[6];
  uint8_t rnd[6];
  int rnd_set;
  double x;
  double y;
  int tx_dbm;
  uint8_t evmask[8];
  uint8_t le_evmask[8];
  /* advertising */
  int adv_on;
  int adv_type;
  int adv_own;
  int adv_imin;
  uint8_t adv_data[31];
  int adv_len;
  uint8_t rsp_data[31];
  int rsp_len;
  double adv_next_ms;
  /* scanning */
  int scan_on;
  int scan_active;
  int scan_int;
  int scan_win;
  int scan_own;
  int scan_filter;
  int scan_dup;
  double scan_t0_ms;
  /* the last ones heard */
  uint8_t dup[BT_DUP_MAX][8];
  unsigned int nb_dup;
  /* initiating */
  int init_on;
  int init_filter;
  int init_peer_type;
  uint8_t init_peer[6];
  int init_own;
  int init_int;
  int init_win;
  int init_imin;
  int init_latency;
  int init_timeout;
  double init_t0_ms;
  /* the accept list */
  uint8_t al[BT_AL_MAX][7];
  int nb_al;
  int link[BT_MAX_CONN];
  int next_handle;
  /* counted for show */
  uint64_t adv_sent;
  uint64_t reports;
  uint64_t pdus_sent;
  uint64_t pdus_lost;
  uint64_t acl_rx;
  uint64_t acl_tx;
} t_ctrl;

typedef struct t_bt
{
  int nb;
  t_ctrl c[BT_MAX_CTRL];
  t_link l[BT_MAX_LINK];
  double now_ms;
  int env;
  /* the H4 packets to the host of controller c */
  void (*to_host)(int c, uint8_t *h4, int len);
} t_bt;

extern t_bt g_bt;

/* bt_hci.c */
void hci_rx(int c, uint8_t *h4, int len);
void hci_event(int c, uint8_t code, uint8_t *p, int len);
void hci_le_event(int c, uint8_t sub, uint8_t *p, int len);
void hci_reset(int c);
void hci_disconn_complete(int c, uint16_t handle, uint8_t reason);
void hci_completed(int c, uint16_t handle, int n);
void hci_acl_to_host(int c, uint16_t handle, int llid, uint8_t *d, int len);
extern const uint8_t g_bt_le_features[8];

/* bt_ll.c */
void bt_init(int nb, void (*to_host)(int c, uint8_t *h4, int len));
void bt_tick(double now_ms);
double bt_due(void);
double bt_rssi(int from, int to);
void ll_adv_enable(int c, int on);
void ll_scan_enable(int c, int on, int dup);
void ll_init_start(int c);
int ll_init_cancel(int c);
t_link *ll_link_of(int c, uint16_t handle, int *end);
int ll_acl_from_host(int c, uint16_t handle, int pb, uint8_t *d, int len);
int ll_ctrl_send(t_link *l, int end, uint8_t *d, int len);
int ll_disconnect(t_link *l, int end, uint8_t reason);
void ll_ltk_reply(t_link *l, uint8_t *ltk);
int ll_conn_update(t_link *l, int interval, int latency, int timeout);
void ll_drop_all(int c);
int ll_al_has(int c, int type, uint8_t *a);

/* bt_cap.c */
/* dir of cap_pdu: a pdu of an encrypted link, sent in clear by the air */
#define CAP_CLEAR 0x10
void cap_pdu(int ch, double rssi, uint32_t aa, uint32_t crc_init,
             int dir, uint8_t *hdr_pdu, int len);
uint32_t ble_crc(uint32_t init, uint8_t *d, int len);


/* the fields of bluetooth, the low byte first */
static inline void put16(uint8_t *p, int v)
{
  p[0] = v & 0xff;
  p[1] = (v >> 8) & 0xff;
}

static inline int get16(uint8_t *p)
{
  return p[0] | (p[1] << 8);
}

/* bt_run.c */
int bt_run(char **argv);

#endif

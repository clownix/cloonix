/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* sat: a satellite system, gateways and terminals, DVB-S2/S2X forward link,
   DVB-RCS2 return link, frames built byte for byte. */
#include "radio_item.h"
#include "net_bytes.h"

/* SAT_MAX_GW, SAT_MAX_ST, SAT_MAX_SIDE, SAT_SKY_NUM: glob_common.h */
#define SAT_GW_TAL 0
#define SAT_BCAST 31
#define SAT_OBP 32
#define SAT_NB_QOS 5
#define SAT_NB_GRP 4
#define SAT_NB_VCM 4
#define SAT_LABEL 6
#define SAT_BBHDR 10
#define SAT_BBF_MAX 7274
/* the payload of a burst of 1616 symbols in 16QAM-5/6, 597 bytes, rounded */
#define SAT_BURST_MAX 640
/* that of a burst: an aloha header, the smallest ppdu that starts a frame */
#define SAT_BURST_MIN 22
#define SAT_ETH_MAX 1600
#define SAT_GSE_PTYPE 0x6558
#define SAT_NB_MC 67
#define SAT_NB_WF 23
#define SAT_NB_MAC 256
#define SAT_SA_MAX_SLOTS 4096
#define SAT_SIM_MAX 1000
/* as cra= rbdc= vbdc= of a terminal */
#define SAT_SIM_KBPS 1000000
#define SAT_EVT_MAX 512

enum { qos_nm = 0, qos_ef, qos_sig, qos_af, qos_be };
enum { acc_dama = 0, acc_aloha, acc_scpc };
enum { fa_rbdc = 0, fa_vbdc, fa_cra, fa_aloha };
enum { md_transparent = 0, md_bbframe, md_ip };
enum { st_off = 0, st_logon_sent, st_on };
enum { it_bbf = 1, it_burst, it_sa, it_ctl };
enum { ctl_logon_req = 1, ctl_logon_resp, ctl_ttp, ctl_sac, ctl_sa_ack,
       ctl_cni, ctl_logoff };
enum { fade_none = 0, fade_const, fade_onoff, fade_tri, fade_file };
enum { boff_beb = 0, boff_eied, boff_mimd };
enum { sim_off = 0, sim_random, sim_file };
enum { ev_logon = 1, ev_cr, ev_logoff };

/* the sky capture: kinds, links, verdicts of a reception */
enum { sk_bbf = 1, sk_burst, sk_sa, sk_scpc, sk_ctl };
enum { lk_fwd = 1, lk_rtn, lk_mesh, lk_obp, lk_feeder, lk_up };
enum { vd_ok = 0, vd_lost, vd_uplink, vd_coll };

/* a modcod of DVB-S2/S2X (fwd), or a waveform of DVB-RCS2 (rtn) */
typedef struct t_mc
{
  int id;
  const char *name;
  double eff;
  double esn0;
  int kbch;
  int burst;
} t_mc;

/* bytes shared by the receivers of one transmission */
typedef struct t_buf
{
  int ref;
  int len;
  uint8_t d[];
} t_buf;

/* a transmission on a hop, a t_due: a BBFrame, a burst, a control message; obp: of
   the on board processor, regenerated */
typedef struct t_it
{
  struct t_it *next;
  uint64_t due;
  uint64_t sent;
  uint32_t seq;
  /* a BBFrame: a bit per destination of its packets, SAT_BCAST for all */
  uint32_t dmask;
  int kind;
  int spot;
  int st;
  int mc;
  int obp;
  int vcm;
  double cn_up;
  int ctl;
  int v1;
  int v2;
  int v3;
  double x;
  t_buf *buf;
} t_it;

/* time series: seconds and values, linear between points */
typedef struct t_ser
{
  int nb;
  int loop;
  double *t;
  double *v;
} t_ser;

typedef struct t_fade
{
  int kind;
  double db;
  uint64_t on;
  uint64_t off;
  uint64_t per;
  uint64_t t0;
  t_ser *ser;
  char file[160];
} t_fade;

/* the radio of a ground station: clear sky c/n, fades, propagation, the
   least c/n it decodes, a constant in place of that of the modcod */
typedef struct t_node
{
  double up;
  double down;
  t_fade fup;
  t_fade fdown;
  double delay_ms;
  t_ser *dser;
  uint64_t dt0;
  char dfile[160];
  int min_cn_on;
  double min_cn;
  /* the last node_cn_total: up, down, its result */
  double tot[3];
  t_dq q_up;
  t_dq q_down;
} t_node;

/* the lan side of a station: pcp to fifo, the pcp of a frame with no tag,
   the dscp of an ip frame with no tag, the fifo sizes */
typedef struct t_qos
{
  int map[8];
  int dflt;
  int dscp;
  int size[SAT_NB_QOS];
} t_qos;

/* gse: a pdu leaving in fragments */
typedef struct t_gse_tx
{
  t_pk *pk;
  int off;
  int frag;
  uint32_t crc;
} t_gse_tx;

typedef struct t_gse_ctx
{
  int used;
  int total;
  int got;
  int dst;
  int src;
  uint8_t *d;
  uint64_t lost;
} t_gse_ctx;

/* who: the station of what it receives, as warn_bound names it */
typedef struct t_gse_rx
{
  t_gse_ctx ctx[256];
  int who;
} t_gse_rx;

/* rle: one alpdu leaving in ppdus, per frag id */
typedef struct t_rle_tx
{
  t_pk *pk;
  int off;
  int seq;
  int cut_crc;
  uint32_t crc;
} t_rle_tx;

/* mark: g_sat_lost at the last end of an alpdu of the frag id */
typedef struct t_rle_rx
{
  int used[8];
  int total[8];
  int got[8];
  int crc[8];
  int seq_ok[8];
  uint8_t seq[8];
  uint8_t *d[8];
  uint64_t mark[8];
  int who;
} t_rle_rx;

typedef struct t_bbf
{
  int mc;
  int len;
  uint32_t dmask;
  uint8_t d[SAT_BBF_MAX];
} t_bbf;

/* the forward scheduling: per carrier, frames per modcod, symbols left */
typedef struct t_fsch
{
  t_pq *q;
  t_bbf *inc[SAT_NB_MC];
  int order[SAT_NB_MC];
  int nb_order;
  t_bbf *pend[64];
  int nb_pend;
  double remain;
  t_gse_tx gse;
  int frag_next;
  /* the frag ids: its own, or those of the spot for every carrier its
     terminals hear */
  int *fragp;
} t_fsch;

/* a VCM part of a forward carrier: a modcod, a share, the fifo it serves */
typedef struct t_vcm
{
  int mc;
  int pct;
  int qos;
  t_pq q[SAT_NB_QOS];
  t_fsch fsch;
  uint64_t c_bbf;
} t_vcm;

typedef struct t_sa_pkt
{
  int used;
  int id;
  int len;
  int tries;
  int wait;
  int sent_frame;
  uint8_t d[SAT_BURST_MAX];
} t_sa_pkt;

/* a mac and the station it is behind, SAT_GW_TAL for the gateway */
typedef struct t_mac
{
  int used;
  uint8_t mac[6];
  int tal;
  uint64_t t;
} t_mac;

/* a simulated terminal of a gateway, random or of a trace: a load on the
   dama of no lan */
typedef struct t_sim
{
  int id;
  int cra;
  int rbdc_max;
  int vbdc_max;
  double rbdc_req;
  int rbdc_expire;
  double vbdc_vol;
  int alloc;
} t_sim;

/* the events of the dama, as a trace: logon, cr, logoff */
typedef struct t_ev
{
  int sf;
  int kind;
  int id;
  int a;
  int b;
  int c;
} t_ev;

typedef struct t_st
{
  int tal;
  int spot;
  int access;
  int group;
  int power;
  int state;
  t_node rf;
  t_qos qos;
  /* terminal settings */
  int cra;
  int rbdc_max;
  int vbdc_max;
  int msl;
  double scpc_bw;
  int scpc_ms;
  int replicas;
  int sa_max;
  int sa_timeout;
  int sa_retry;
  int boff;
  int cw_max;
  int cw_mult;
  int fifo_acc[SAT_NB_QOS];
  /* terminal side */
  t_pq q[SAT_NB_QOS];
  uint64_t logon_t;
  uint64_t sac_t;
  double fwd_cn_seen;
  int fwd_cn_known;
  int ttp_slots;
  int ttp_wf;
  int ttp_new;
  double rbdc_prev[8];
  int rbdc_nprev;
  t_rle_tx rle[SAT_NB_QOS];
  t_gse_rx gse_rx;
  t_fsch scpc;
  int scpc_mc;
  uint64_t scpc_t;
  t_sa_pkt sa[64];
  int sa_id;
  int cw;
  int boff_wait;
  /* mesh: the bursts of each terminal it hears */
  t_rle_rx mesh_rx[SAT_MAX_ST + 1];
  /* gateway view */
  int gw_logged;
  double rtn_cn;
  int rtn_cn_known;
  int fwd_mc;
  int rtn_wf;
  double rbdc_req;
  int rbdc_expire;
  double vbdc_vol;
  int alloc_slots;
  t_rle_rx rle_rx;
  t_gse_rx scpc_rx;
  t_rle_rx sa_rle_rx;
  int sa_next;
  /* ids the terminal gave up, bit id % 64 */
  uint64_t sa_gone;
  t_buf *sa_hold[64];
  uint64_t reset_t;
  uint64_t sync_t;
  /* on board, rtn_mode=ip: its bursts and scpc frames put back whole */
  t_rle_rx obp_rle;
  t_gse_rx obp_scpc;
  /* counters */
  uint64_t c_fwd_ok;
  uint64_t c_fwd_lost;
  uint64_t c_rtn_ok;
  uint64_t c_rtn_lost;
  uint64_t c_tx_pk;
  uint64_t c_rx_pk;
  uint64_t c_sa_ok;
  uint64_t c_sa_coll;
  uint64_t c_sa_drop;
  uint64_t c_mesh_ok;
  uint64_t c_mesh_lost;
  uint64_t c_tx_bytes;
  uint64_t c_rx_bytes;
} t_st;

typedef struct t_sa_rx
{
  int st;
  int id;
  int slot;
  uint32_t seq;
  uint64_t sent;
  double cn;
  t_buf *buf;
} t_sa_rx;

typedef struct t_spot
{
  t_node rf;
  t_qos qos;
  int fwd_mode;
  int rtn_mode;
  double fwd_bw;
  double fwd_ro;
  double rtn_bw;
  double rtn_ro;
  int burst;
  int fca;
  uint8_t fwd_mc_ok[SAT_NB_MC];
  uint8_t rtn_wf_ok[SAT_NB_WF];
  int fwd_grp[SAT_NB_GRP];
  int rtn_grp[SAT_NB_GRP];
  t_pq fq[SAT_NB_GRP][SAT_NB_QOS];
  t_fsch fsch[SAT_NB_GRP];
  int frag_next;
  int rr[SAT_NB_GRP];
  t_vcm vcm[SAT_NB_VCM];
  int nb_vcm;
  double aloha_bw;
  int aloha_dsa;
  int aloha_simu;
  int aloha_simu_rep;
  int sa_frame;
  int isl;
  uint64_t fwd_t;
  uint64_t rtn_t;
  int sf;
  /* the macs of the lans of its stations */
  t_mac mac[SAT_NB_MAC];
  t_dq q_isl_fwd;
  t_dq q_isl_rtn;
  t_sa_rx *sa_rx;
  int nb_sa_rx;
  int sa_rx_frame;
  uint64_t sa_rx_due;
  /* the on board processor, ip: down to the terminals, down to the
     gateway, the frames of the gateway put back whole */
  t_pq obq[SAT_NB_QOS];
  t_fsch obp;
  t_pq fdq[SAT_NB_QOS];
  t_fsch fdr;
  t_gse_rx obp_rx;
  t_gse_rx fdr_rx;
  double up_cn;
  int up_cn_known;
  int up_mc;
  double fdr_cn;
  int fdr_cn_known;
  int fdr_mc;
  uint64_t acm_t;
  /* simulated terminals and the trace of the dama */
  int sim_mode;
  int sim_par[6];
  char sim_file[160];
  char *sim_text;
  int sim_line;
  int sim_sf0;
  t_sim *sim;
  int nb_sim;
  t_ev ev[SAT_EVT_MAX];
  int nb_ev;
  int ev_next;
  /* counters */
  uint64_t c_bbf;
  uint64_t c_fwd_drop;
  uint64_t c_obp_bbf;
  uint64_t c_fdr_bbf;
  uint64_t c_fdr_ok;
  uint64_t c_fdr_lost;
  uint64_t c_obp_pk;
  uint64_t c_tx_bytes;
  uint64_t c_rx_bytes;
} t_spot;

typedef struct t_sat
{
  int nb_gw;
  int nb_st;
  int mesh;
  double fwd_ms;
  double rtn_ms;
  int sync_ms;
  double fwd_margin;
  double rtn_margin;
  int rle_crc;
  double isl_ms;
  t_ser *isl_ser;
  uint64_t isl_t0;
  char isl_file[160];
  char mc_file[160];
  char wf_file[160];
  uint32_t seq;
  t_spot spot[SAT_MAX_GW + 1];
  t_st st[SAT_MAX_ST + 1];
  uint64_t now;
} t_sat;

/* sat_tab.c */
extern t_mc g_s2[SAT_NB_MC];
extern t_mc g_rcs2[SAT_NB_WF];
t_mc *mc_get(int id);
t_mc *wf_get(int id);
int mc_required(uint8_t *ok, double cn);
int mc_robust(void);
int wf_required(uint8_t *ok, int burst, double cn);
int wf_payload(int id);
double mc_bbf_sym(int id);
int mc_bbf_data(int id);
int ids_parse(char *v, int lo, int hi, uint8_t *ok);
int ids_word(uint8_t *ok, int lo, int hi, char *out, int len);
int table_parse(char *text, int wf, int apply, char *err, int len);
void table_default(int wf);
uint32_t crc32_mpeg(uint32_t crc, uint8_t *d, int len);
uint8_t crc8_s2(uint8_t *d, int len);
double cn_total(double up, double down);
t_buf *buf_new(int len);
t_buf *buf_ref(t_buf *b);
void buf_unref(t_buf *b);
t_it *it_new(int kind, int spot, int st);
t_it *it_copy(t_it *it);
void it_free(t_it *it);
t_pk *pk_for(uint8_t *d, int len, int src, int dst, int qos);
void pq_init(t_pq *q, int *size);
void pq_resize(t_pq *q, int *size);
int pq_nb(t_pq *q);
uint64_t pq_drops(t_pq *q);
double fade_db(t_fade *f, uint64_t now);
double node_cn_up(t_node *n, uint64_t now);
double node_cn_down(t_node *n, uint64_t now);
double node_cn_total(t_node *n, double up, double down);
uint64_t node_delay(t_node *n, uint64_t now);
double ser_at(t_ser *s, double sec);
t_ser *ser_parse(char *text, double lo, double hi, char *err, int len);
void ser_free(t_ser *s);
t_ser *ser_copy(t_ser *s);
void qos_defaults(t_qos *q);
int qos_of_frame(t_qos *q, uint8_t *d, int len);
extern uint64_t g_sat_lost;
void sat_lost(void);

/* sat_gse.c */
extern uint64_t g_reasm_drop;
int gse_put(t_gse_tx *tx, uint8_t *out, int room, t_pk *pk, int *frag_next,
            int *done);
/* a pdu put back whole; src: its station in a gse, 0 in an rle */
typedef void t_pdu_cb(int src, uint8_t *pdu, int len, void *ctx);
void gse_rx_frame(t_gse_rx *rx, uint8_t *d, int len, int me,
                  t_pdu_cb *cb, void *ctx);
void gse_rx_flush(t_gse_rx *rx);
void bbf_header(t_bbf *f, int ro_bits);
int bbf_check(uint8_t *d, int len, int *dfl);
int rle_put(t_rle_tx *tx, int frag, uint8_t *out, int room, t_pk *pk,
            int crc, int *done);
int rle_rx_burst(t_rle_rx *rx, uint8_t *d, int len,
                 t_pdu_cb *cb, void *ctx);
void rle_rx_flush(t_rle_rx *rx);
void label_put(uint8_t *d, int src, int dst, int qos);

/* sat_fwd.c */
void fsch_init(t_fsch *s, t_pq *q);
void fsch_free(t_fsch *s);
int fsch_run(t_fsch *s, double cap_sym, int (*mc_of)(int dst, void *ctx),
             void *ctx, void (*emit)(t_bbf *f, void *ctx), int ro_bits);
double carrier_symrate(double bw_khz, double ro);
int ro_bits(double ro);

/* sat_rtn.c */
void dama_ctrl(t_sat *a, int spot);
void dama_agent_sac(t_sat *a, t_st *s, int *rbdc, int *vbdc);
int rtn_bursts(t_sat *a, t_st *s, int slots, int wf,
               void (*emit)(t_st *s, uint8_t *d, int len, int wf, int k));
int rtn_slots(t_sat *a, int spot);
int sa_slots(t_sat *a, int spot);
int st_uses_aloha(t_st *s);
void sa_agent_frame(t_sat *a, t_st *s, int frame,
                    void (*emit)(t_st *s, int id, int slot, int frame,
                                 uint8_t *d, int len, int replicas));
void sa_agent_ack(t_st *s, int id);
void sa_agent_tick(t_st *s, int frame);
int sa_resolve(t_sa_rx *rx, int nb, int dsa, int simu, int replicas,
               int slots, int *ok);

/* sat_sim.c */
int sim_check(char *spec, char *text, char *why, int len);
void sim_set(t_spot *p, char *spec, char *text);
void sim_tick(t_spot *p, int spot);
void ev_add(t_spot *p, int kind, int id, int a, int b, int c);
int ev_show(char *out, int len);

/* sat_sky.c */
void sky_rx(t_it *it, int kind, int link, int verdict, int rx, double cn,
            double thr);

/* sat_core.c */
extern t_sat g_sat;
void sat_init(int nb_gw, int nb_st);
void sat_rx(int side, uint8_t *d, int len, uint64_t now);
void sat_tick(uint64_t now);
int sat_show(char *out, int len);
void sat_counts(char *buf, int len);
void sat_reset_st(t_st *s);
void sa_gw_gone(t_st *s, int id);
void sat_power(t_st *s, int on);
int side_of_st(int tal);
void spot_groups(t_spot *p);

/* sat_cnf.c */
int sat_cnf(char *line, char *why, int len, uint64_t now);


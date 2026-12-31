/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* lte: an LTE system, its cells, its user equipments and its core: the
   MAC, RLC, PDCP, RRC and NAS of each side, frames built byte for byte;
   nr: the same for the 5G of TS 38 and TS 24.501, its own functions where
   it differs, in the table g_rat; an lte with en-gnbs, EN-DC of TS 37.340:
   its cells of the nr after its enbs, the nr side of ue u, its leg, ue
   nb_ue + u, g_rat that of the cell or the ue at work. */
#include "map_move.h"
#include "net_bytes.h"
#include "../../sat/src/radio_item.h"

/* LTE_MAX_ENB, LTE_MAX_PDN, LTE_MAX_UE, LTE_MAX_SIDE, LTE_SKY_NUM:
   glob_common.h */
/* the processes of harq: 16 down, as TDD and NR need; 8 up, the one of a
   slot t % 8 as the synchronous harq of FDD */
#define LTE_DL_HARQ 16
#define LTE_UL_HARQ 8
#define LTE_NB_LC 5
#define LTE_SRB0 0
#define LTE_SRB1 1
#define LTE_SRB2 2
#define LTE_DRB 3
#define LTE_DRB2 4
#define LTE_EBI 5
#define LTE_EBI2 6
#define LTE_SDU_MAX 1600
#define LTE_TB_MAX 18900
/* the prbs of a cell: 100 in lte, 273 in nr */
#define LTE_PRB_MAX 275
/* the uplink maps of a cell, the slots ahead its grants reach */
#define LTE_UL_RING 64
#define LTE_LI_MAX 32
#define LTE_PARTS 16
#define LTE_SN 1024
#define LTE_WIN 512
/* of an authentication failure */
#define CAUSE_MAC_FAIL 20
#define CAUSE_SYNCH_FAIL 21
#define LTE_RLC_Q 512
#define LTE_ULQ_MAX 1000
#define LTE_PAGQ_MAX 100
#define LTE_EVT_MAX 512
#define LTE_LATE_MAX 200
/* the antenna of a cell above a ue, the 25 m and 1.5 m of TR 36.873 */
#define LTE_MAST_M 23.5
#define LTE_ARP_MAX 64
#define LTE_PEND_MAX 64
#define LTE_NAT_MAX 4096
#define LTE_FRAG_MAX 16
#define LTE_TAP_MAX 9
#define LTE_SUB_MAX 13
#define LTE_SOS 8
#define LTE_NAS_MAX 512
#define LTE_RRC_MAX 1024
#define T3411_US 10000000ULL
/* n crossings of S1 or X2, s1_ms each */
#define S1_US(n) ((uint64_t) ((n) * g_lte.s1_ms * 1000.0))

/* the ces of the mac by their lcid of TS 36.321, those of the engine: the
   nr builds and reads its own on the air */
#define LC_CR 28
#define LC_TA 29
#define LC_PHR 26
#define LC_CRNTI 27
#define LC_TBSR 28
#define LC_SBSR 29
#define LC_LBSR 30
#define LC_PAD 31

enum { sch_pf = 0, sch_rr };
enum { pl_urban = 0, pl_rural, pl_free, pl_uma, pl_rma, pl_umi };
/* indoor=: the walls of TR 38.901 7.4.3 */
enum { o2i_off = 0, o2i_low, o2i_high };
enum { fd_off = 0, fd_epa5, fd_eva70, fd_etu300 };

/* rrc of a ue */
enum { rrc_off = 0, rrc_idle, rrc_ra, rrc_conn, rrc_ho, rrc_inactive };
/* ra of a ue */
enum { ra_none = 0, ra_pre, ra_wait_rar, ra_msg3, ra_wait_msg4 };
/* rrc of an enb context */
enum { cx_msg3 = 1, cx_setup, cx_conn, cx_ho_in, cx_ho_out, cx_gone,
       cx_inactive, cx_resume };
/* emm of the core and of the ue */
enum { emm_dereg = 0, emm_auth, emm_smc, emm_accept, emm_reg };
/* rlc modes */
enum { rlc_tm = 0, rlc_am, rlc_um };

/* rrc messages: dl-ccch, ul-ccch, dl-dcch, ul-dcch, pcch; the resume of
   an nr */
enum { rr_setup = 1, rr_resume,
       rr_request = 16, rr_resume_req,
       rr_dl_info = 32, rr_smc, rr_cap_enq, rr_reconf, rr_release,
       rr_complete = 48, rr_ul_info, rr_smc_complete, rr_cap_info,
       rr_reconf_complete, rr_meas, rr_resume_complete, rr_meas_nr,
       rr_scg_fail,
       rr_paging = 64 };

/* s1, x2 and the user plane between the cells and the core */
enum { s1_initial_ue = 1, s1_dl_nas, s1_ul_nas, s1_ctx_setup,
       s1_ctx_setup_resp, s1_release_req, s1_release_cmd,
       s1_release_complete, s1_paging, s1_path_switch, s1_path_switch_ack,
       x2_ho_req, x2_ho_ack, x2_sn_status, x2_release, x2_fwd, s1_gtpu,
       s1_erab_setup, s1_erab_setup_resp, s1_pdu_setup, s1_pdu_setup_resp,
       x2_sgnb_add, x2_sgnb_add_ack, x2_sgnb_reconf, x2_sgnb_release,
       x2_sgnb_release_req, s1_erab_mod, s1_erab_mod_cfm };

/* the sky capture: kinds, verdicts */
enum { sk_dl = 1, sk_ul, sk_prach, sk_pucch, sk_s1, sk_gtpu };
enum { vd_ok = 0, vd_lost, vd_coll, vd_miss };
/* rnti kinds of a dl transmission */
enum { rk_c = 0, rk_ra, rk_p, rk_si, rk_tc };

/* the events of show events */
enum { ev_attach = 1, ev_detach, ev_rrc_setup, ev_release, ev_paging,
       ev_service, ev_ho, ev_rlf, ev_reject, ev_auth_fail, ev_ra_fail,
       ev_session, ev_inactive, ev_resume, ev_ran_paging, ev_scg_add,
       ev_scg_release };

/* an amd pdu sent and not acknowledged: its data field and its sdus */
typedef struct t_amtx
{
  int len;
  int end;
  int fi;
  int nli;
  int li[LTE_LI_MAX];
  int retx;
  int pend;
  int so;
  uint8_t *d;
} t_amtx;

/* a pdu of the receive window, put back from its segments */
typedef struct t_amrx
{
  /* nr: its sn and when its first segment came */
  int sn;
  uint64_t t;
  int full;
  int len;
  int cap;
  int fi_first;
  int fi_last;
  int nr;
  int ra[LTE_PARTS];
  int rb[LTE_PARTS];
  int nb;
  int bnd[LTE_LI_MAX];
  uint8_t *d;
} t_amrx;

/* an rlc entity of one side of a bearer */
typedef struct t_rlc
{
  int mode;
  int lcid;
  int who;
  t_pq sdu;
  int sdu_off;
  /* am and um transmit */
  int vt_a;
  int vt_s;
  int poll_sn;
  int pdu_wo_poll;
  int byte_wo_poll;
  uint64_t t_poll;
  int status_due;
  uint64_t t_prohibit;
  int nb_pend;
  t_amtx *tx[LTE_SN];
  /* am and um receive */
  int vr_r;
  int vr_x;
  int vr_ms;
  int vr_h;
  uint64_t t_reord;
  t_amrx *rx[LTE_SN];
  uint8_t *as;
  int as_len;
  int as_ok;
  int as_skip;
  /* the parameters of its qci */
  int t_poll_retx;
  int poll_pdu;
  int poll_byte;
  int max_retx;
  int t_reordering;
  int t_status_prohibit;
  int discard_ms;
  int fail;
  /* nr: the sn of the um sdu in segments, -1 none */
  int seg_sn;
  uint32_t epoch;
  uint64_t sdu_lost;
  void (*deliver)(void *owner, int lcid, uint8_t *d, int len);
  void *owner;
} t_rlc;

/* a pdcp entity of one side of a bearer */
typedef struct t_pdcp
{
  int srb;
  int dl;
  uint32_t tx_count;
  uint32_t rx_count;
  int cipher;
  int integ;
  /* the algorithms of its keys, eea 0 to 3, eia 1 to 3 */
  int ealg;
  int ialg;
  /* nr: a drb of en-dc, its core the epc, no sdap header */
  int nosdap;
  uint8_t k_enc[16];
  uint8_t k_int[16];
} t_pdcp;

typedef struct t_rb
{
  int on;
  t_rlc rlc;
  t_pdcp pdcp;
} t_rb;

/* a harq process: its tb, its transmissions, the sinr they gathered */
typedef struct t_harq
{
  int busy;
  int ntx;
  int mcs;
  int nprb;
  int prb0;
  int nre;
  int tbs;
  int ndi;
  int rank;
  int fb;
  int grant;
  uint64_t tti;
  uint64_t due;
  uint64_t rtx;
  double comb;
  int len;
  uint8_t d[LTE_TB_MAX];
} t_harq;

/* a fading channel, sum of sinusoids per tap */
typedef struct t_fad
{
  int on;
  double fd;
  double phi[LTE_TAP_MAX][LTE_SOS];
  double cosa[LTE_TAP_MAX][LTE_SOS];
  double psi[LTE_TAP_MAX][LTE_SOS];
} t_fad;

/* a transmission on the air of this tti */
typedef struct t_tx
{
  int c;
  int u;
  int rk;
  int rnti;
  int harq;
  int ndi;
  int ntx;
  int mcs;
  int nprb;
  int prb0;
  int nre;
  int tbs;
  int rank;
  int al;
  double sinr;
  int len;
  uint8_t *d;
} t_tx;

/* a preamble heard by a cell */
typedef struct t_prx
{
  int u;
  int preamble;
  double snr;
} t_prx;

/* the context of a ue in a cell */
typedef struct t_ctx
{
  int cell;
  int ue;
  int rnti;
  /* the id of its connection to the core, a resume keeps it */
  int conn;
  int state;
  t_rb rb[LTE_NB_LC];
  t_harq dl[LTE_DL_HARQ];
  t_harq ul[LTE_UL_HARQ];
  int dl_ndi[LTE_DL_HARQ];
  int cqi;
  int ri;
  double cqi_off;
  double ul_snr;
  double ul_off;
  int bsr[4];
  int sr;
  int msg3_harq;
  double pf_dl;
  double pf_ul;
  int pf_ndl;
  int pf_nul;
  int dl_kos;
  uint64_t act_t;
  uint64_t state_t;
  uint8_t kenb[32];
  uint32_t teid_ul;
  /* its own teid of the default bearer down */
  uint32_t teid_dl;
  /* en-dc, at the enb: the secondary node 0 none, 1 asked, 2 told to the
     ue, 3 up, its gnb, its teid down, the counter of S-KgNB; at the gnb:
     the reconfiguration of the ue done */
  int sn;
  int sn_cell;
  uint32_t sn_teid;
  int sn_count;
  int qci2;
  int erab;
  /* nr: its pdu session set up 1, done 2 */
  int pdu;
  uint32_t teid_ul2;
  uint32_t teid_dl2;
  int ho_peer;
  int ho_pending;
  int msg4_due;
  uint8_t cr_id[6];
  /* nr: the i-rnti of its suspension, the sdus of its drbs held for the
     resume, the paging of the ran under way */
  uint32_t irnti;
  t_pq hold[2];
  int ran_paged;
  int rlf_t;
  int step;
  int setup;
  int detach;
  int nas_len;
  uint8_t nas[LTE_NAS_MAX];
  uint64_t gone_t;
  uint64_t tx_bytes;
  uint64_t rx_bytes;
} t_ctx;

/* a random access response waiting in a cell */
typedef struct t_rar
{
  int used;
  int preamble;
  int tc_rnti;
  uint64_t t_prach;
  int ue;
  int ta;
} t_rar;

/* a cell */
typedef struct t_enb
{
  /* an en-gnb of an lte */
  int nr;
  int power;
  double x;
  double y;
  double tx_dbm;
  double gain;
  double az;
  double tilt;
  int bw10;
  int nprb;
  /* the earfcn of the lte, the nr-arfcn of the nr, and its band */
  int earfcn;
  int band;
  /* its pattern of tdd, D, S and U slots, kept in fdd; its period, 0 in
     fdd; of an lte, its configuration of TS 36.211 */
  char tdd[24];
  int tdd_n;
  int tdd_cfg;
  /* of an nr: its band and width of FR1 while the item is in FR2; its ssb
     beams, 1 none */
  int back_band;
  int back_bw10;
  int back_beams;
  int beams;
  int tm;
  int cfi_fix;
  int pci;
  int load;
  t_ctx *ctx[LTE_MAX_UE + 1];
  /* when it lost its last context of each ue */
  uint64_t lost_t[LTE_MAX_UE + 1];
  t_ctx *tctx[8];
  int rnti_next;
  t_rar rar[8];
  int page[LTE_MAX_UE + 1];
  uint64_t page_until[LTE_MAX_UE + 1];
  int dl_used;
  double dl_load;
  double ul_ifc;
  double ul_ifc_next;
  uint8_t ulmap[LTE_UL_RING][LTE_PRB_MAX];
  t_prx prx[LTE_MAX_UE];
  int nb_prx;
  t_tx ultx[LTE_MAX_UE];
  int nb_ultx;
  int ncce;
  int cce_used;
  uint8_t dlmap[LTE_PRB_MAX];
  int rr_dl;
  int rr_ul;
  int cfi;
  int cfi_spare;
  uint64_t dl_tb;
  uint64_t dl_lost;
  uint64_t ul_tb;
  uint64_t ul_lost;
  /* the first transmissions of uplink blocks and those lost: the bler the
     link adaptation aims at, checked by the selftest */
  uint64_t ul_first;
  uint64_t ul_first_lost;
  uint64_t dl_bytes;
  uint64_t prach;
  uint64_t coll;
  uint64_t ho_in;
  uint64_t ho_out;
  uint64_t pdcch_full;
  double dl_rate;
  double ul_rate;
  uint64_t rate_dl_b;
  uint64_t rate_ul_b;
} t_enb;

/* the security of nas: keys, counts */
typedef struct t_nsec
{
  int on;
  uint8_t kasme[32];
  uint8_t k_enc[16];
  uint8_t k_int[16];
  uint32_t ul;
  uint32_t dl;
  int eea;
  int eia;
} t_nsec;

/* the dedicated bearer of a pdn, of a ue: its qci, 0 none, and the ports
   of its packet filters, its own or its peer's, of one protocol, 0 any;
   of the nr, the 5qi of the second qos flow of its pdu session */
typedef struct t_tft
{
  int qci;
  int proto;
  int lo;
  int hi;
} t_tft;

/* a user equipment: the radio, rrc, mac, rlc, pdcp, nas, usim and the
   modem its lan sees */
typedef struct t_ue
{
  int power;
  int id;
  t_move mv;
  double loss;
  int indoor;
  /* the ssb beams: the best of each cell and its gain, dB; the beam it
     reported to its cell, its gain now, the time of its report, the
     switches */
  int bbest[LTE_MAX_ENB + 1];
  double gbest[LTE_MAX_ENB + 1];
  int beam;
  int beam_cell;
  double gserv;
  uint64_t beam_t;
  uint64_t bsw;
  int fading;
  t_fad fd_dl[2];
  t_fad fd_ul;
  int nsub;
  /* its cell and the time at the head of the tti; the gains made or not */
  int fad_c, gdl_ok, gul_ok;
  uint64_t fad_t;
  double gdl[LTE_SUB_MAX];
  double gul[LTE_SUB_MAX];
  int qout_ms;
  int qin_ms;
  int rlf_on;
  int rlf_off;
  uint64_t rlf_t0;
  double rsrp[LTE_MAX_ENB + 1];
  double pl[LTE_MAX_ENB + 1];
  int meas_ok;
  int a3_cell;
  uint64_t a3_t;
  int meas_sent;
  /* a handover command, applied at the next tti */
  int ho_to;
  int ho_rnti;
  int ho_pre;
  /* rrc */
  int rrc;
  int cell;
  int rnti;
  uint64_t rrc_t;
  int cause;
  int t310;
  uint64_t t310_t;
  t_rb rb[LTE_NB_LC];
  t_harq dl[LTE_DL_HARQ];
  t_harq ul[LTE_UL_HARQ];
  int dl_ndi[LTE_DL_HARQ];
  int dl_fb[LTE_DL_HARQ];
  uint64_t dl_fb_t[LTE_DL_HARQ];
  /* mac */
  int sr;
  int sr_count;
  uint64_t bsr_t;
  int bsr_due;
  int ul_nack[LTE_UL_HARQ];
  /* random access */
  int ra;
  int ra_try;
  int preamble;
  int ra_dedicated;
  uint64_t ra_t;
  int tc_rnti;
  uint8_t cr_id[6];
  /* nr inactive: its i-rnti, the cell that suspended it, a resume asked */
  uint32_t irnti;
  int anchor;
  int resuming;
  int susp_reest;
  uint64_t backoff_t;
  /* nas and usim */
  int emm;
  t_nsec nsec;
  /* nr: the scheme of its suci 0 null 1 a 2 b, the slice it asks, its
     pdu session 0 none 1 asked 2 up, KAUSF and KSEAF of the last 5G AKA */
  int suci;
  int sst;
  int sess;
  uint8_t kseaf[32];
  uint8_t reg[128];
  int reg_len;
  char imsi[16];
  uint8_t k[16];
  uint8_t opc[16];
  uint8_t usim_k[16];
  int usim_k_set;
  uint64_t sqn;
  uint32_t mtmsi;
  int guti;
  uint32_t ip;
  uint32_t ip_static;
  int apn;
  t_tft tft;
  int ip6on;
  uint8_t iid[8];
  uint8_t pfx6[8];
  uint64_t nas_t;
  int nas_try;
  int nas_len;
  uint8_t nas[LTE_NAS_MAX];
  uint64_t off_t;
  int going_off;
  int on_again;
  uint8_t kenb[32];
  /* the modem of its lan */
  uint8_t mac[6];
  /* its host, the downlink to all until known */
  uint8_t peer_mac[6];
  int peer_known;
  t_pq ulq;
  uint64_t tx_bytes;
  uint64_t rx_bytes;
  uint64_t tx_pk;
  uint64_t rx_pk;
  uint64_t spoof;
  uint64_t noconn;
  uint64_t v6;
  double dl_rate;
  double ul_rate;
  uint64_t rate_dl_b;
  uint64_t rate_ul_b;
  uint64_t ho;
  uint64_t rlf;
  uint64_t b_tx;
  uint64_t b_rx;
  uint64_t b_late;
  /* en-dc: of a ue its leg, of a leg its ue; the secondary cell group 0
     none, 1 its leg on its random access, 2 up, its gnb; the event B1 of
     its measurements, its threshold, the cell over it since b1_t; the key
     of the gnb and its counter */
  int leg;
  int of;
  int scg;
  int scg_cell;
  int b1_on;
  double b1_thr;
  int b1_cell;
  uint64_t b1_t;
  int b1_sent;
  uint8_t skgnb[32];
  int scg_count;
  uint64_t scg_add;
  uint64_t scg_lost;
} t_ue;

/* the core of a ue: mme, hss and the bearer of the gateway */
typedef struct t_emm
{
  int state;
  int enb;
  int s1;
  int conn;
  uint8_t rand[16];
  uint8_t xres[8];
  uint8_t autn[16];
  uint8_t kasme[32];
  /* nr: XRES* and HXRES*, KSEAF; the pdu session 0 none 1 set up 2 up,
     its id, its slice */
  uint8_t xres_star[16];
  uint8_t hxres[16];
  uint8_t kseaf[32];
  int sess;
  int psi;
  int sst;
  t_nsec nsec;
  uint64_t sqn;
  uint32_t mtmsi;
  uint32_t ip;
  int apn;
  int v6;
  uint32_t teid_ul;
  uint32_t teid_dl;
  int ded;
  t_tft tft;
  uint32_t teid_ul2;
  uint32_t teid_dl2;
  int dl_enb;
  /* en-dc: the gnb its default bearer goes down, 0 the enb, its teid */
  int scg;
  uint32_t teid_scg;
  t_pq pagq;
  int paging;
  uint64_t page_t;
  uint64_t paged;
  uint64_t page_lost;
} t_emm;

/* the ip of a neighbour of a pdn lan */
typedef struct t_arp
{
  uint32_t ip;
  uint8_t mac[6];
  uint64_t t;
} t_arp;

/* a neighbour of a pdn lan in ipv6 */
typedef struct t_nd
{
  uint8_t ip6[16];
  uint8_t mac[6];
  int ok;
  uint64_t t;
} t_nd;

/* a nat binding: a ue address and port, the public port */
typedef struct t_nat
{
  int used;
  int proto;
  uint32_t ue_ip;
  uint16_t ue_port;
  uint16_t pub;
  uint64_t t;
} t_nat;

/* the gateway of a pdn: its lan side, the pool of its ues */
typedef struct t_pdn
{
  char apn[32];
  uint32_t ip;
  int plen;
  uint32_t gw;
  uint32_t dns;
  uint32_t pool;
  int pool_len;
  int nat;
  t_tft bearer;
  /* nr: the slice of its data network, sd -1 none */
  int sst;
  int sd;
  int v6;
  uint8_t ip6[16];
  uint8_t pool6[16];
  uint8_t gw6[16];
  t_nd nd[LTE_ARP_MAX];
  t_pq pend6;
  uint8_t mac[6];
  t_arp arp[LTE_ARP_MAX];
  t_pq pend;
  t_nat nt[LTE_NAT_MAX];
  uint16_t nat_next;
  uint32_t frag_ip[LTE_FRAG_MAX];
  uint16_t frag_id[LTE_FRAG_MAX];
  uint32_t frag_ue[LTE_FRAG_MAX];
  int frag_next;
  uint64_t tx_bytes;
  uint64_t rx_bytes;
  uint64_t drops;
} t_pdn;

/* a message between the cells and the core, a packet of the s1-u */
typedef struct t_s1
{
  struct t_s1 *next;
  uint64_t due;
  int kind;
  int enb;
  int peer;
  int ue;
  int v1;
  int v2;
  uint32_t teid;
  int len;
  uint8_t d[];
} t_s1;

typedef struct t_lte
{
  /* its cells, the en-gnbs the last nb_gnb; its ues, their legs past
     nb_ue up to nb_uex */
  int nb_enb;
  int nb_gnb;
  int nb_pdn;
  int nb_ue;
  int nb_uex;
  /* en-dc on, the threshold of B1 */
  int endc;
  double b1;
  int sched;
  double pf;
  uint32_t seed;
  int pathloss;
  double shadow;
  int inactivity;
  /* nr: ms of no packet before RRC_INACTIVE, 0 never */
  int inactive;
  int eea;
  double s1_ms;
  int ho;
  double a3;
  double hyst;
  int ttt;
  int mcc;
  int mnc;
  int tac;
  t_enb enb[LTE_MAX_ENB + 1];
  t_pdn pdn[LTE_MAX_PDN + 1];
  t_ue ue[LTE_MAX_UE + 1];
  t_emm emm[LTE_MAX_UE + 1];
  double shd[LTE_MAX_UE + 1][LTE_MAX_ENB + 1];
  t_dq s1q;
  uint32_t teid_next;
  uint64_t now;
  /* the slots counted, 1000 >> mu us each: the tti of the lte, mu 0 */
  uint64_t tti;
  uint64_t tti_t;
  int mu;
  int late;
} t_lte;

/* what an lte and an nr do each their way */
typedef struct t_rat
{
  const char *name;
  const char *cell;
  const char *net;
  const char *ue_net;
  const char *ue_id;
  int linktype;
  int magic;
  /* the bytes before a nas message protected, its sequence number the last,
     its mac the 4 before */
  int nas_hdr;
  /* of the sn of the rlc */
  int sn_mask;
  /* the bytes before the pdu of an srb, one more on a drb; the BEARER of
     the first drb */
  int pdcp_hdr;
  int drb_bearer;
  /* the pucch in the special slot of tdd: nr, not lte */
  int s_pucch;
  const double *cqi_eff;
  int (*cqi_of_sinr)(double sinr);
  int (*mcs_select)(int cqi, int nprb, int nre, int ul, int *tbs);
  int (*tb_bits)(int mcs, int nprb, int nre, int ul);
  int (*nre_dl)(int nprb, int prb0, int n, int cfi, int ports, int sf);
  int (*nre_ul)(int n);
  int (*ul_nprb_ok)(int n);
  int (*rbg_size)(int nprb);
  int (*nb_cce)(int nprb, int cfi);
  double (*arfcn_mhz)(int arfcn);
  int (*mac_pdu_build)(t_rb *rb, int room, uint8_t *out, int *ce, int nce,
                       uint8_t *ced, int *cel, uint64_t now);
  int (*mac_pdu_parse)(uint8_t *d, int len, int ul,
                       void (*sdu)(void *, int, uint8_t *, int),
                       void (*ce)(void *, int, uint8_t *, int), void *ctx);
  int (*bsr_ce)(int *b, uint8_t *d, int *lcid);
  void (*bsr_read)(int lcid, uint8_t *d, int len, int *bsr);
  int (*sib_put)(uint8_t *sib, int c, int sib1);
  void (*sky_hdr)(uint8_t *h, int verdict, int nprb, int prb0, int flags);
  int (*rar_put)(uint8_t *pdu, int n, int *rapid, int *ta, uint32_t *grant,
                 int *tc_rnti);
  int (*rar_get)(uint8_t *d, int len, int preamble, uint32_t *grant,
                 int *tc_rnti);
  uint32_t (*grant_of)(int nprb, int prb0, int len, int mcs);
  int (*grant_dec)(int nprb, uint32_t grant, int *start, int *len, int *mcs);
  int (*rlc_pending)(t_rlc *r, uint64_t now);
  int (*rlc_build)(t_rlc *r, uint8_t *out, int room, uint64_t now);
  void (*rlc_rx)(t_rlc *r, uint8_t *d, int len, uint64_t now);
  void (*rlc_timers)(t_rlc *r, uint64_t now);
  void (*key_alg)(uint8_t *k, int type, int alg, uint8_t *out);
  void (*kenb_of)(uint8_t *k, uint32_t ul_count, uint8_t *out);
  void (*kenb_star)(uint8_t *kenb, int pci, int arfcn, uint8_t *out);
  int (*nas_attach_req)(int u, uint8_t *out);
  int (*nas_service_req)(int u, uint8_t *out);
  int (*nas_detach_req)(int u, uint8_t *out);
  void (*nas_ue_rx)(int u, uint8_t *d, int len);
  void (*core_initial)(int c, int u, uint8_t *nas, int len);
  void (*core_ul_nas)(int c, int u, uint8_t *nas, int len);
  void (*core_ctx_setup_resp)(int c, int u, uint32_t teid_dl,
                              uint32_t teid_dl2);
  int (*gtpu_hdr)(uint8_t *b, int up, int qfi, uint32_t teid, int len);
  void (*defaults)(void);
  /* its own keys: of the item, a cell, a net, a ue */
  const struct t_key *keys[4];
  const char *(*ev_word)(int k);
} t_rat;

extern const t_rat *g_rat;
extern const t_rat g_rat_lte;
extern const t_rat g_rat_nr;

/* lte_tab.c */
extern const double g_cqi_eff[16];
extern const double g_cqi_snr[16];
int tbs_bits(int itbs, int nprb);
int mcs_itbs(int mcs, int ul);
int mcs_qm(int mcs, int ul);
int mcs_select(int cqi, int nprb, int nre, int ul, int *tbs);
int cqi_of_sinr(double sinr);
double s10_of_eff(double eff);
double bler(double sinr, int tbs, int nre);
int nprb_of_bw(int bw10);
int rbg_size(int nprb);
int ul_nprb_ok(int n);
int nre_dl(int nprb, int prb0, int n, int cfi, int ports, int sf);
int prb_common(int p0, int n, int c0, int nc);
int nre_ul(int n);
int nb_cce(int nprb, int cfi);
int cce_al(double cqi_eff);
int qci_prio(int qci);
int qci_pdb(int qci);
int qci_gbr(int qci);
int qci_mode(int qci);
int tft_match(t_tft *t, uint8_t *ip, int len);
char *tft_word(t_tft *t, char *w, int len);
int tft_parse(char *v, t_tft *t);
int bsr_index(int bytes);
int bsr_bytes(int idx);
double earfcn_mhz(int earfcn);
int earfcn_tdd(int earfcn);
const char *lte_tdd_pattern(int cfg);
void enb_tdd_set(t_enb *e);
uint32_t rnd(void);
double rnd_u(void);
double rnd_n(void);
void rnd_seed(uint32_t s);
extern uint64_t g_lte_lost;
void lte_lost(void);
int ip_parse(char *s, uint32_t *ip, int *plen);
char *ip_str(uint32_t ip, char *s);
uint16_t ip_csum(uint8_t *d, int len, uint32_t sum);

/* lte_sec.c */
void milenage(uint8_t *k, uint8_t *opc, uint8_t *rand, uint8_t *sqn,
              uint8_t *amf, uint8_t *mac_a, uint8_t *mac_s, uint8_t *res,
              uint8_t *ck, uint8_t *ik, uint8_t *ak, uint8_t *akstar);
void aka_vector(t_ue *ue, t_emm *m, uint8_t *ck, uint8_t *ik);
int aka_resync(t_ue *ue, t_emm *m, uint8_t *auts);
int aka_usim(int u, uint8_t *rand, uint8_t *autn, uint8_t *res, uint8_t *ck,
             uint8_t *ik, uint8_t *fail);
void kdf(const uint8_t *key, uint8_t *out, int fc, ...);
void kasme_of(uint8_t *ck, uint8_t *ik, uint8_t *sqn_ak, int mcc, int mnc,
              uint8_t *out);
void key_alg(uint8_t *k, int type, int alg, uint8_t *out);
void kenb_of(uint8_t *kasme, uint32_t ul_count, uint8_t *out);
void kenb_star(uint8_t *kenb, int pci, int earfcn, uint8_t *out);
void skgnb_of(uint8_t *kenb, int count, uint8_t *out);
void eia2(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len, uint8_t *mac);
void eea2(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len);
void eea1(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len);
void eia1(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len, uint8_t *mac);
void eea3(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len);
void eia3(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len, uint8_t *mac);
int eia_of(int eea);
void eea(int alg, uint8_t *key, uint32_t count, int bearer, int dir,
         uint8_t *d, int len);
void eia(int alg, uint8_t *key, uint32_t count, int bearer, int dir,
         uint8_t *d, int len, uint8_t *mac);
void cmac(uint8_t *key, uint8_t *d, int len, uint8_t *mac);
void plmn_bytes(int mcc, int mnc, uint8_t *d);

/* lte_rlc.c */
void rlc_init(t_rlc *r, int mode, int lcid, int who,
              void (*deliver)(void *, int, uint8_t *, int), void *owner);
void rlc_free(t_rlc *r);
int rlc_sdu(t_rlc *r, uint8_t *d, int len, uint64_t now);
int rlc_pending(t_rlc *r, uint64_t now);
int rlc_build(t_rlc *r, uint8_t *out, int room, uint64_t now);
void rlc_rx(t_rlc *r, uint8_t *d, int len, uint64_t now);
void rlc_timers(t_rlc *r, uint64_t now);
int rlc_unacked(t_rlc *r, t_pq *out);
void rlc_late_drop(t_rlc *r, uint64_t now);
int rlc_poll_needed(t_rlc *r, int bytes, int flying);
void rlc_poll_set(t_rlc *r, int sn, uint64_t now);
int rx_part(t_rlc *r, t_amrx *x, int a, int b);
int rlc_in_win(int sn, int base);
int rlc_full(t_rlc *r, int sn);
void rlc_rx_free(t_rlc *r, int sn);
void rlc_reord_start(t_rlc *r, uint64_t now);
void rlc_am_seen(t_rlc *r, int sn);
void rlc_am_moved(t_rlc *r);
int rlc_reord_due(t_rlc *r, uint64_t now);
int rlc_poll_due(t_rlc *r, uint64_t now);
int rlc_status_now(t_rlc *r, uint64_t now);
int rlc_tm_build(t_rlc *r, uint8_t *out, int room);
int rlc_tm_rx(t_rlc *r, uint8_t *d, int len);

/* lte_pdcp.c */
void pdcp_init(t_pdcp *p, int srb, int dl);
int pdcp_tx(t_pdcp *p, int lcid, uint8_t *sdu, int len, uint8_t *out);
int pdcp_rx(t_pdcp *p, int lcid, uint8_t *pdu, int len, uint8_t *out);
void pdcp_keys(t_pdcp *p, uint8_t *kenb, int eea, int srb);
int rb_send(t_rb *rb, int lcid, uint8_t *sdu, int len, uint64_t now);
void rb_init(t_rb *rb, int lcid, int dl, int who,
             void (*deliver)(void *, int, uint8_t *, int), void *owner);
void rb_init_ded(t_rb *rb, int qci, int dl, int who,
                 void (*deliver)(void *, int, uint8_t *, int), void *owner);
void rb_free(t_rb *rb);
void rb_reestablish(t_rb *rb, int lcid, uint8_t *kenb, int eea, int srb_keep,
                    int *nb);
int rb_failed(t_rb *rb);
int rb_unwrap(t_rb *rb, int lcid, t_pq *out);

/* lte_mac.c */
int mac_gather(t_rb *rb, int room, int *ce, int nce, uint8_t *ced, int *cel,
               uint64_t now, int (*subh)(int lcid, int len), uint8_t *body,
               int *lc, int *ln, int *used);
int riv(int n, int start, int len);
int riv_dec(int n, int v, int *start, int *len);
int lte_bsr_ce(int *b, uint8_t *d, int *lcid);
void lte_bsr_read(int lcid, uint8_t *d, int len, int *bsr);
uint32_t lte_grant_of(int nprb, int prb0, int len, int mcs);
int lte_grant_dec(int nprb, uint32_t grant, int *start, int *len, int *mcs);
int lte_rar_put(uint8_t *pdu, int n, int *rapid, int *ta, uint32_t *grant,
                int *tc_rnti);
int lte_rar_get(uint8_t *d, int len, int preamble, uint32_t *grant,
                int *tc_rnti);
int lte_sib_put(uint8_t *sib, int c, int sib1);
uint64_t ms_now(void);
int sf_first(void);
int slot_now(void);
int mac_pdu_build(t_rb *rb, int room, uint8_t *out, int *ce, int nce,
                  uint8_t *ced, int *cel, uint64_t now);
int mac_pdu_parse(uint8_t *d, int len, int ul,
                  void (*sdu)(void *, int, uint8_t *, int),
                  void (*ce)(void *, int, uint8_t *, int), void *ctx);
void enb_tti(int c);
void ue_tti_tx(int u);
void ue_rx_dl(t_tx *tx);
void ue_mac_tti(int u);
void ue_deliver(void *owner, int lcid, uint8_t *d, int len);
void ctx_deliver(void *owner, int lcid, uint8_t *d, int len);
void ue_mac_reset(int u);
void ctx_free(t_ctx *x);
t_ctx *ctx_new(int c, int u, int rnti);
void ctx_place(t_ctx *x, int u);
int rnti_alloc(int c);

/* lte_radio.c */
void radio_tick(void);
void radio_fading(int u);
double dl_sinr(int u, int c, int scheduled);
double ul_snr_re(int u, int c, int nprb);
double rsrp_of(int u, int c);
double prach_snr(int u, int c, int try);
double ul_ifc_mw(int u, int c, int nprb, int cell_nprb);
double pucch_snr(int u, int c);
int link_cut(int u);
void ue_fad_init(t_ue *ue, int model);
int radio_link_lost(int u);
void measure_tick(int u);

/* lte_rrc.c */
void ue_dcch(int u, int type, uint8_t *p, int len);
void enb_dcch(t_ctx *x, int type, uint8_t *p, int len);
void ue_rrc_tti(int u);
void ue_rrc_rx(int u, int lcid, uint8_t *d, int len);
void enb_rrc_rx(int c, t_ctx *x, int lcid, uint8_t *d, int len);
void enb_rrc_tti(int c);
void enb_s1_rx(t_s1 *m);
void ue_power(int u, int on);
void ue_nas_up(int u, uint8_t *nas, int len);
void enb_ran_page(int c, int u);
void enb_power(int c, int on);
void enb_restart(int c);
void ue_ra_start(int u, int dedicated);
void ue_paging(int u, uint8_t *d, int len);
void ue_ra_failed(int u);
void ue_ra_done(int u);
void ul_ifc_update(void);

/* lte_nas.c */
void nas_ue_rx(int u, uint8_t *d, int len);
int nas_attach_req(int u, uint8_t *out);
int nas_service_req(int u, uint8_t *out);
int nas_detach_req(int u, uint8_t *out);
const char *nas_why(int n);
/* the bytes given put at n of d, n after them; those of a number */
#define PUT(d, n, ...) do { const uint8_t _b[] = { __VA_ARGS__ }; \
  memcpy((d) + (n), _b, sizeof(_b)); (n) += (int) sizeof(_b); } while (0)
#define B16(v) (uint8_t) ((v) >> 8), (uint8_t) (v)
#define B32(v) B16((v) >> 16), B16(v)
/* the components of a packet filter */
#define TFT_ALL 0x01
#define TFT_PROTO 0x30
#define TFT_LOCAL 0x41
#define TFT_REMOTE 0x51
/* TS 24.007 11.2.3.1: the protocols of nas */
#define PD_EMM 0x07
#define EPD_MM 0x7e
#define EPD_SM 0x2e
int filters_get(uint8_t *d, int len, int nf, int head, t_tft *t);
int guti_put(int type, uint32_t core, uint32_t tmsi, uint8_t *d);
uint32_t tmsi_new(int u);
/* a ue at cell c: the s1 it had elsewhere released */
void core_at(int c, int u);
int nas_protect(t_nsec *s, int sht, int dl, uint8_t *plain, int len,
                uint8_t *out);
int nas_unprotect(t_nsec *s, int dl, uint8_t *d, int len, uint8_t *out);
void nas_keys(t_nsec *s, uint8_t *kasme, int eea);
void ue_send_nas(int u, uint8_t *plain, int len, int sht);
void core_send_nas(int u, uint8_t *plain, int len, int sht);
void ue_nas_refused(int u, int msg);
int apn_put(char *apn, uint8_t *d);
uint32_t core_ue_ip(int u, int pn);
void core_detach(int u, int notify);
void mme_initial(int c, int u, uint8_t *nas, int len);
void mme_ul_nas(int c, int u, uint8_t *nas, int len);
void mme_ctx_setup_resp(int c, int u, uint32_t teid_dl, uint32_t teid_dl2);
void mme_erab_setup_resp(int c, int u, uint32_t teid_dl2);
void mme_release_req(int c, int u, int conn);
void mme_connected(int c, int u, int conn);
void mme_path_switch(int c, int u, int conn, uint32_t teid_dl,
                     uint32_t teid_dl2);
void mme_detach_local(int u);
void mme_tick(void);
void usim_defaults(t_ue *ue, int k);

/* lte_epc.c */
int lte_gtpu_hdr(uint8_t *b, int up, int qfi, uint32_t teid, int len);
void s1_send(int kind, int enb, int peer, int ue, int v1, int v2,
             uint32_t teid, uint8_t *d, int len);
void s1_tick(void);
void sgw_ul(int u, uint8_t *ip, int len);
void sgw_dl(int u, uint8_t *ip, int len);
void sgw_flush_paging(int u);
void enb_gtpu_dl(int c, int u, uint32_t teid, uint8_t *ip, int len);
void pdn_rx(int p, uint8_t *d, int len);
void pdn_plugged(int side);
void pdn_tick(int p);
void modem_rx(int u, uint8_t *d, int len);
void modem_host(t_ue *ue, uint8_t *mac);
void modem_tx_ip(int u, uint8_t *ip, int len);
void modem_flush(int u);
uint32_t pool_ip(int p, int u);
void pdn_defaults(t_pdn *p, int k);
void ue_mac_addr(t_ue *ue, int k);

/* lte_ip6.c */
void ip6_defaults(t_pdn *p, int k);
void ip6_iid(int u, uint8_t *iid);
void ip6_prefix(int pn, int u, uint8_t *out);
char *ip6_str(uint8_t *a, char *s, int len);
void ip6_ue_attached(int u);
int ip6_modem_dl(int u, uint8_t *ip, int len);
void ip6_modem_rx(int u, uint8_t *src, uint8_t *ip, int len);
void ip6_sgw_ul(int u, uint8_t *ip, int len);
void ip6_pdn_rx(int pn, uint8_t *d, int len);
void ip6_pdn_tick(int pn);
void ip6_pdn_flush(t_pdn *p);
void ue_ip_up(int u, uint8_t *ip, int len);
void eth_frame(int side, uint8_t *dst, uint8_t *src, int et, uint8_t *d,
               int len, int who);

/* lte_core.c */
extern t_lte g_lte;
void lte_init(int nb_enb, int nb_gnb, int nb_pdn, int nb_ue);
void lte_rx(int side, uint8_t *d, int len);
void lte_tick(uint64_t now);
int lte_show(char *out, int len);
void lte_counts(char *buf, int len);
int side_of_pdn(int p);
int side_of_ue(int u);
void ev_add(int kind, int ue, int enb, int v);
int ev_show(char *out, int len);
uint64_t tti_now(void);
int sf_now(void);
int sfn_now(void);
const char *word_of(const char **w, int nb, int k, const char *what);

/* lte_cnf.c */
int lte_cnf(char *line, char *why, int len, uint64_t now);
char *cnf_peer(const char *k);
/* its type: a number, a whole one, one of words, by its fct alone. lo..hi of
   a number; at: its place in the item, the cell, the net or the ue, -1 none;
   want: said to a value refused; words: those of kt_word, their place its
   value, or, of a number, the word for -1 or, whole, 0; fct: NULL or what is
   wrong, called to check then to apply, before the value is stored */
enum { if_lte = 0, if_enb, if_pdn, if_ue };
enum { kt_num = 0, kt_int, kt_word, kt_own };
struct t_key;
typedef struct t_val
{
  const struct t_key *t;
  int i;
  char *v;
  double d;
  void *at;
  int apply;
} t_val;
typedef struct t_key
{
  const char *name;
  int type;
  double lo;
  double hi;
  int at;
  const char *want;
  const char *words;
  const char *(*fct)(t_val *a);
} t_key;
extern const t_key g_lte_item_keys[], g_lte_cell_keys[], g_lte_net_keys[],
                   g_lte_ue_keys[];
const char *key_unknown(int kind, int idx, const char *k, const char *more);
const char *pdn_apn(t_val *a);
const char *pdn_tft(t_val *a);
const char *ue_net(t_val *a);
const char *ue_imsi(t_val *a);

/* lte_sky.c */
void lte_sky_hdr(uint8_t *h, int verdict, int nprb, int prb0, int flags);
void nr_sky_hdr(uint8_t *h, int verdict, int nprb, int prb0, int flags);
void sky_rec(int kind, int verdict, int enb, int rnti, int ue, int harq,
             int ntx, int mcs, int nprb, int prb0, double sinr, int flags,
             int tbs, uint32_t extra, uint8_t *d, int len);

/* lte_endc.c */
extern const t_rat *g_rat_item;
int cell_gnb(int c);
int gnb_k(int c);
const char *cell_name(int c, char *s, int len);
int ue_main(int u);
int ue_at(int c, int u);
void rat_cell(int c);
void rat_ue(int u);
void rat_item(void);
void endc_init(void);
void endc_set(int on, double b1);
void leg_radio(int l);
void leg_tti(int l);
void leg_fail(int l, int why);
void ue_b1(int u);
void ue_scg_add(int u, uint8_t *p, int len);
void ue_scg_release(int u, int report);
int ue_scg_up(int u);
void ue_scg_ip(int u, uint8_t *ip, int len);
void enb_meas_nr(int c, t_ctx *x, uint8_t *p, int len);
void enb_scg_fail(int c, t_ctx *x, uint8_t *p, int len);
void enb_sn_release(int c, t_ctx *x, int tell_ue);
void enb_sn_done(int c, t_ctx *x);
void gnb_ue_connected(int g, t_ctx *x);
void gnb_tti(int g);
void endc_s1_rx(t_s1 *m);
int endc_show_ue(int u, char *out, int n, int len);



/* nr_tab.c */
extern const double g_nr_cqi_eff[16];
int nr_band_arfcn(int band);
int nr_band_fr2(int band);
int nr_band_beams_ok(int band, int n);
int nr_band_lmax(int band);
int nr_band_bw_ok(int band, int bw);
int nr_band_tdd(int band);
int nr_tdd_bad(const char *p, int mu);
double nr_arfcn_mhz(int n);
int nr_nprb_of_bw(int bw, int mu);
int nr_tb_bits(int mcs, int nprb, int nre, int ul);
int nr_mcs_select(int cqi, int nprb, int nre, int ul, int *tbs);
int nr_cqi_of_sinr(double sinr);
int nr_nre_dl(int nprb, int prb0, int n, int cfi, int ports, int sf);
int nr_nre_ul(int n);
int nr_ul_nprb_ok(int n);
int nr_rbg_size(int nprb);
int nr_nb_cce(int nprb, int cfi);
uint32_t nr_grant_of(int nprb, int prb0, int len, int mcs);
int nr_grant_dec(int nprb, uint32_t grant, int *start, int *len, int *mcs);
int nr_rar_put(uint8_t *pdu, int n, int *rapid, int *ta, uint32_t *grant,
               int *tc_rnti);
int nr_rar_get(uint8_t *d, int len, int preamble, uint32_t *grant,
               int *tc_rnti);
int nr_bsr_ce(int *b, uint8_t *d, int *lcid);
void nr_bsr_read(int lcid, uint8_t *d, int len, int *bsr);
int nr_sib_put(uint8_t *sib, int c, int sib1);

/* nr_mac.c */
int nr_mac_pdu_build(t_rb *rb, int room, uint8_t *out, int *ce, int nce,
                     uint8_t *ced, int *cel, uint64_t now);
int nr_mac_pdu_parse(uint8_t *d, int len, int ul,
                     void (*sdu)(void *, int, uint8_t *, int),
                     void (*ce)(void *, int, uint8_t *, int), void *ctx);

/* nr_rlc.c */
int nr_rlc_pending(t_rlc *r, uint64_t now);
int nr_rlc_build(t_rlc *r, uint8_t *out, int room, uint64_t now);
void nr_rlc_rx(t_rlc *r, uint8_t *d, int len, uint64_t now);
void nr_rlc_timers(t_rlc *r, uint64_t now);

/* nr_sec.c */
void nr_kausf(uint8_t *ck, uint8_t *ik, uint8_t *sqn_ak, uint8_t *out);
void nr_res_star(uint8_t *ck, uint8_t *ik, uint8_t *rand, uint8_t *res,
                 uint8_t *out);
void nr_hres_star(uint8_t *rand, uint8_t *res_star, uint8_t *out);
void nr_kseaf(uint8_t *kausf, uint8_t *out);
void nr_kamf(uint8_t *kseaf, char *supi, uint8_t *out);
void nr_key_alg(uint8_t *k, int type, int alg, uint8_t *out);
void nr_kgnb_of(uint8_t *kamf, uint32_t ul_count, uint8_t *out);
void nr_kgnb_star(uint8_t *kgnb, int pci, int arfcn, uint8_t *out);
int nr_suci_conceal(int scheme, uint8_t *eph, uint8_t *msin, int mlen,
                    uint8_t *out);
int nr_suci_reveal(int scheme, uint8_t *in, int len, uint8_t *msin);

/* nr_nas.c */
int nr_nas_reg_req(int u, uint8_t *out);
int nr_nas_service_req(int u, uint8_t *out);
int nr_nas_dereg_req(int u, uint8_t *out);
void nr_nas_ue_rx(int u, uint8_t *d, int len);
void amf_initial(int c, int u, uint8_t *nas, int len);
void amf_ul_nas(int c, int u, uint8_t *nas, int len);
void amf_ctx_setup_resp(int c, int u, uint32_t teid_dl, uint32_t teid_dl2);


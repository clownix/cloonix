/* packet-lte.c
 * The air and the core of a cloonix lte (cloonix-lte), link type 148
 * (USER1): one record per reception, the cloonix lte header of 32 bytes
 * then the bytes sent: a MAC PDU of TS 36.321 (DL-SCH, UL-SCH, a random
 * access response), its RLC (TS 36.322) and PDCP (TS 36.323), the rrc of
 * the cloonix lte, the NAS of TS 24.301, a preamble, the uplink control,
 * an s1 or x2 message of the cloonix lte, a GTP-U packet. The SDUs of the
 * RLC are put back whole per bearer and receiver, the ip packets inside
 * given to the ip dissector. Field names follow the wireshark dissectors
 * where they exist: mac-lte.*, rlc-lte.*, pdcp-lte.*, nas-eps.*, gtp.*.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <stdio.h>
#include <string.h>
#include <epan/packet.h>
#include <epan/proto_data.h>
#include <epan/address.h>
#include <epan/column-utils.h>
#include <wsutil/array.h>
#include <wsutil/wmem/wmem_map.h>
#include <wiretap/wtap.h>

void proto_register_lte(void);
void proto_reg_handoff_lte(void);

#define LTE_HDR 32
#define LTE_MAGIC 0x4C
/* a record of an en-gnb of the lte, for the nr dissector */
#define NR_MAGIC 0x4E
#define LTE_SN 1024
#define LTE_WIN 512
#define LTE_STALE 2000
#define LTE_LI_MAX 64
#define LTE_DRB 3
#define LTE_DRB2 4
#define CIPH_DRB2 0x20
#define CIPH_UM 0x40
#define KEY_DUP 0x10000

enum { sk_dl = 1, sk_ul, sk_prach, sk_pucch, sk_s1, sk_gtpu };
enum { vd_ok = 0, vd_lost, vd_coll, vd_miss };
enum { rk_c = 0, rk_ra, rk_p, rk_si, rk_tc };
enum { rr_setup = 1, rr_resume,
       rr_request = 16, rr_resume_req,
       rr_dl_info = 32, rr_smc, rr_cap_enq, rr_reconf, rr_release,
       rr_complete = 48, rr_ul_info, rr_smc_complete, rr_cap_info,
       rr_reconf_complete, rr_meas, rr_resume_complete, rr_meas_nr,
       rr_scg_fail,
       rr_paging = 64 };
enum { s1_initial_ue = 1, s1_dl_nas, s1_ul_nas, s1_ctx_setup,
       s1_ctx_setup_resp, s1_release_req, s1_release_cmd,
       s1_release_complete, s1_paging, s1_path_switch, s1_path_switch_ack,
       x2_ho_req, x2_ho_ack, x2_sn_status, x2_release, x2_fwd, s1_gtpu,
       s1_erab_setup, s1_erab_setup_resp, s1_pdu_setup, s1_pdu_setup_resp,
       x2_sgnb_add, x2_sgnb_add_ack, x2_sgnb_reconf, x2_sgnb_release,
       x2_sgnb_release_req, s1_erab_mod, s1_erab_mod_cfm };

#define LC_PHR 26
#define LC_CRNTI 27
#define LC_CR 28
#define LC_TBSR 28
#define LC_TA 29
#define LC_SBSR 29
#define LC_LBSR 30
#define LC_DRX 30
#define LC_PAD 31

static int proto_lte, proto_mac, proto_rlc, proto_pdcp, proto_rrc;
static int proto_nas, proto_s1, proto_gtp;

static int hf_kind, hf_verdict, hf_enb, hf_ue, hf_rnti, hf_harq, hf_ntx;
static int hf_mcs, hf_nprb, hf_prb0, hf_rk, hf_ndi, hf_rank2, hf_pucch;
static int hf_down, hf_sinr, hf_sfn, hf_sf, hf_cipher, hf_tbs, hf_dup;
static int hf_preamble, hf_cqi, hf_peer, hf_tti, hf_sdu_len;

static int hf_mac_dl_lcid, hf_mac_ul_lcid, hf_mac_ext, hf_mac_format;
static int hf_mac_length, hf_mac_crnti, hf_mac_cr, hf_mac_ta, hf_mac_tag;
static int hf_mac_lcg, hf_mac_bs, hf_mac_lbs, hf_mac_phr, hf_mac_padding;
static int hf_mac_bad, hf_rar_ext, hf_rar_type, hf_rar_rapid, hf_rar_ta;
static int hf_rar_grant, hf_rar_hop, hf_rar_riv, hf_rar_mcs, hf_rar_tpc;
static int hf_rar_delay, hf_rar_csi, hf_rar_tcrnti;

static int hf_rlc_dc, hf_rlc_rf, hf_rlc_p, hf_rlc_fi, hf_rlc_e, hf_rlc_sn;
static int hf_rlc_lsf, hf_rlc_so, hf_rlc_li_e, hf_rlc_li, hf_rlc_cpt;
static int hf_rlc_ack, hf_rlc_nack, hf_rlc_e1, hf_rlc_e2, hf_rlc_so_start;
static int hf_rlc_so_end, hf_rlc_data, hf_rlc_bad, hf_rlc_dup;

static int hf_pdcp_sn, hf_pdcp_mac, hf_pdcp_dc, hf_pdcp_ciphered;

static int hf_rrc_type, hf_rrc_tid, hf_rrc_cause, hf_rrc_stmsi;
static int hf_rrc_ue_id, hf_rrc_eea, hf_rrc_eia, hf_rrc_cat, hf_rrc_drb;
static int hf_rrc_meas, hf_rrc_mob, hf_rrc_nas, hf_rrc_target;
static int hf_rrc_rnti, hf_rrc_preamble, hf_rrc_a3, hf_rrc_hyst;
static int hf_rrc_ttt, hf_rrc_rel, hf_rrc_srsrp, hf_rrc_ncell;
static int hf_rrc_nrsrp, hf_rrc_records, hf_rrc_mtmsi, hf_rrc_si;
static int hf_rrc_mcc, hf_rrc_mnc, hf_rrc_tac, hf_rrc_cell, hf_rrc_pci;
static int hf_rrc_earfcn, hf_rrc_drb2, hf_rrc_qci, hf_rrc_tdd_sa;
static int hf_rrc_tdd_ssp, hf_rrc_scg, hf_rrc_scg_rel, hf_rrc_b1;
static int hf_rrc_b1_thr, hf_rrc_gnb, hf_rrc_scg_count, hf_rrc_nr_rsrp;
static int hf_rrc_scg_cause;

static int hf_nas_sht, hf_nas_pd, hf_nas_mac, hf_nas_seq, hf_nas_emm;
static int hf_nas_esm, hf_nas_ksi, hf_nas_att_type, hf_nas_att_res;
static int hf_nas_imsi, hf_nas_mtmsi, hf_nas_mmegi, hf_nas_mmec;
static int hf_nas_mcc, hf_nas_mnc, hf_nas_tac, hf_nas_cause, hf_nas_toc;
static int hf_nas_toi, hf_nas_rand, hf_nas_autn, hf_nas_res, hf_nas_auts;
static int hf_nas_cap, hf_nas_sec_cap, hf_nas_t3412, hf_nas_det_type, hf_nas_switch_off;
static int hf_nas_short_mac, hf_nas_short_seq, hf_nas_ebi, hf_nas_pti;
static int hf_nas_pdn_type, hf_nas_pdn_req, hf_nas_req_type, hf_nas_apn;
static int hf_nas_qci, hf_nas_lbi, hf_nas_mbr_ul, hf_nas_mbr_dl;
static int hf_nas_gbr_ul, hf_nas_gbr_dl, hf_nas_tft_op, hf_nas_tft_nb;
static int hf_nas_tft_dir, hf_nas_tft_id, hf_nas_tft_prec, hf_nas_tft_proto;
static int hf_nas_tft_lo, hf_nas_tft_hi, hf_nas_tft_local;
static int hf_nas_ipv4, hf_nas_dns, hf_nas_ciphered, hf_nas_esm_len;
static int hf_nas_iid;

static int hf_s1_kind, hf_s1_enb, hf_s1_peer, hf_s1_ue, hf_s1_teid;
static int hf_s1_cause, hf_s1_detach, hf_s1_nas, hf_s1_rnti;
static int hf_s1_preamble, hf_s1_dl_count, hf_s1_ul_count, hf_s1_kenb;
static int hf_s1_qci, hf_s1_teid2, hf_s1_dl_count2, hf_s1_ul_count2;
static int hf_s1_ded, hf_s1_skgnb, hf_s1_scg_count, hf_s1_sn_cause;
static int hf_s1_down_at;

static int hf_gtp_flags, hf_gtp_version, hf_gtp_pt, hf_gtp_type;
static int hf_gtp_length, hf_gtp_teid;

static int ett_lte, ett_mac, ett_subh, ett_ce, ett_rar, ett_grant, ett_rlc;
static int ett_piece, ett_status, ett_pdcp, ett_rrc, ett_nas, ett_nas_ie;
static int ett_s1, ett_gtp, ett_sdu;

static dissector_handle_t lte_handle, ip_handle, ipv6_handle, data_handle;
static dissector_handle_t nr_handle;

/* the pdus of each bearer as its receiver got them, for the sdus cut
   across them */
static wmem_map_t *g_flows;

typedef struct lte_slot_t {
  uint8_t *d;
  int len;
  int np;
  int off[LTE_LI_MAX + 2];
  int fi;
  uint32_t tti;
} lte_slot_t;

typedef struct lte_flow_t {
  lte_slot_t *s[LTE_SN];
} lte_flow_t;

/* an sdu put back whole, kept with the record that closed it */
typedef struct lte_whole_t {
  uint8_t *d;
  int len;
} lte_whole_t;

typedef struct lte_ctx_t {
  packet_info *pinfo;
  proto_tree *top;
  int kind;
  int ul;
  int enb;
  int ue;
  int decoded;
  int cipher;
  uint32_t tti;
  int ends;
  int rlcs;
  int inner;
  int frags;
} lte_ctx_t;

static const int g_dup_mark = 1;

static const value_string kind_vals[] = {
  { sk_dl, "Downlink transport block" }, { sk_ul, "Uplink transport block" },
  { sk_prach, "Random access preamble" }, { sk_pucch, "Uplink control" },
  { sk_s1, "S1 or X2 message" }, { sk_gtpu, "GTP-U packet" }, { 0, NULL }
};

static const value_string verdict_vals[] = {
  { vd_ok, "decoded" }, { vd_lost, "lost, its crc failed after combining" },
  { vd_coll, "collided" },
  { vd_miss, "missed, not detected or not awaited" }, { 0, NULL }
};

static const value_string verdict_short[] = {
  { vd_ok, "ok" }, { vd_lost, "LOST" }, { vd_coll, "COLLIDED" },
  { vd_miss, "MISSED" }, { 0, NULL }
};

static const value_string rk_vals[] = {
  { rk_c, "C-RNTI" }, { rk_ra, "RA-RNTI" }, { rk_p, "P-RNTI" },
  { rk_si, "SI-RNTI" }, { rk_tc, "TC-RNTI" }, { 0, NULL }
};

static const value_string pucch_vals[] = {
  { 1, "CQI report" }, { 2, "Scheduling request" }, { 0, NULL }
};

static const value_string dl_lcid_vals[] = {
  { 0, "CCCH" }, { 1, "SRB1" }, { 2, "SRB2" }, { 3, "DRB of the default "
  "bearer" }, { 4, "DRB of the dedicated bearer" }, { 5, "LCID 5" },
  { 6, "LCID 6" },
  { 7, "LCID 7" }, { 8, "LCID 8" }, { 9, "LCID 9" }, { 10, "LCID 10" },
  { LC_CR, "UE Contention Resolution Identity" },
  { LC_TA, "Timing Advance" }, { LC_DRX, "DRX Command" },
  { LC_PAD, "Padding" }, { 0, NULL }
};

static const value_string ul_lcid_vals[] = {
  { 0, "CCCH" }, { 1, "SRB1" }, { 2, "SRB2" }, { 3, "DRB of the default "
  "bearer" }, { 4, "DRB of the dedicated bearer" }, { 5, "LCID 5" },
  { 6, "LCID 6" },
  { 7, "LCID 7" }, { 8, "LCID 8" }, { 9, "LCID 9" }, { 10, "LCID 10" },
  { LC_PHR, "Power Headroom Report" }, { LC_CRNTI, "C-RNTI" },
  { LC_TBSR, "Truncated BSR" }, { LC_SBSR, "Short BSR" },
  { LC_LBSR, "Long BSR" }, { LC_PAD, "Padding" }, { 0, NULL }
};

static const value_string fi_vals[] = {
  { 0, "first byte the first of an sdu, last byte the last of one" },
  { 1, "first byte the first of an sdu, last byte not the last of one" },
  { 2, "first byte not the first of an sdu, last byte the last of one" },
  { 3, "first byte not the first of an sdu, last byte not the last of one" },
  { 0, NULL }
};

static const value_string dc_vals[] = {
  { 0, "Control PDU" }, { 1, "Data PDU" }, { 0, NULL }
};

static const value_string rrc_vals[] = {
  { rr_setup, "RRCConnectionSetup" }, { rr_request, "RRCConnectionRequest" },
  { rr_dl_info, "DLInformationTransfer" },
  { rr_smc, "SecurityModeCommand" }, { rr_cap_enq, "UECapabilityEnquiry" },
  { rr_reconf, "RRCConnectionReconfiguration" },
  { rr_release, "RRCConnectionRelease" },
  { rr_complete, "RRCConnectionSetupComplete" },
  { rr_ul_info, "ULInformationTransfer" },
  { rr_smc_complete, "SecurityModeComplete" },
  { rr_cap_info, "UECapabilityInformation" },
  { rr_reconf_complete, "RRCConnectionReconfigurationComplete" },
  { rr_meas, "MeasurementReport" },
  { rr_meas_nr, "MeasurementReport, B1 of NR" },
  { rr_scg_fail, "SCGFailureInformationNR" }, { rr_paging, "Paging" },
  { 0, NULL }
};

static const value_string scg_cause_vals[] = {
  { 1, "t310-Expiry" }, { 2, "randomAccessProblem" },
  { 3, "synchReconfigFailureSCG" }, { 4, "rlc-MaxNumRetx" },
  { 5, "scg-ChangeFailure" }, { 0, NULL }
};

static const value_string sn_cause_vals[] = {
  { 1, "the gnb cannot take the ue" }, { 2, "the ue never reached it" },
  { 3, "radio connection with the ue lost" }, { 4, "the gnb off" },
  { 0, NULL }
};

static const value_string est_vals[] = {
  { 0, "emergency" }, { 1, "highPriorityAccess" }, { 2, "mt-Access" },
  { 3, "mo-Signalling" }, { 4, "mo-Data" }, { 0, NULL }
};

static const value_string si_vals[] = {
  { 1, "SystemInformationBlockType1" }, { 2, "SystemInformation" },
  { 0, NULL }
};

static const value_string rel_vals[] = {
  { 0, "other" }, { 1, "the ue detached" }, { 0, NULL }
};

static const value_string eea_vals[] = {
  { 0, "EEA0, null ciphering" }, { 1, "128-EEA1" }, { 2, "128-EEA2" },
  { 3, "128-EEA3" }, { 0, NULL }
};

static const value_string eia_vals[] = {
  { 0, "EIA0, null integrity" }, { 1, "128-EIA1" }, { 2, "128-EIA2" },
  { 3, "128-EIA3" }, { 0, NULL }
};

static const value_string sht_vals[] = {
  { 0, "Plain NAS message, not security protected" },
  { 1, "Integrity protected" },
  { 2, "Integrity protected and ciphered" },
  { 3, "Integrity protected with new EPS security context" },
  { 4, "Integrity protected and ciphered with new EPS security context" },
  { 12, "Security header for the SERVICE REQUEST message" }, { 0, NULL }
};

static const value_string pd_vals[] = {
  { 2, "EPS session management messages" },
  { 7, "EPS mobility management messages" }, { 0, NULL }
};

static const value_string emm_vals[] = {
  { 0x41, "Attach request" }, { 0x42, "Attach accept" },
  { 0x43, "Attach complete" }, { 0x44, "Attach reject" },
  { 0x45, "Detach request" }, { 0x46, "Detach accept" },
  { 0x48, "Tracking area update request" },
  { 0x49, "Tracking area update accept" },
  { 0x4a, "Tracking area update complete" },
  { 0x4b, "Tracking area update reject" },
  { 0x4c, "Extended service request" }, { 0x4e, "Service reject" },
  { 0x50, "GUTI reallocation command" },
  { 0x51, "GUTI reallocation complete" },
  { 0x52, "Authentication request" }, { 0x53, "Authentication response" },
  { 0x54, "Authentication reject" }, { 0x55, "Identity request" },
  { 0x56, "Identity response" }, { 0x5c, "Authentication failure" },
  { 0x5d, "Security mode command" }, { 0x5e, "Security mode complete" },
  { 0x5f, "Security mode reject" }, { 0x60, "EMM status" },
  { 0x61, "EMM information" }, { 0x62, "Downlink NAS transport" },
  { 0x63, "Uplink NAS transport" }, { 0, NULL }
};

static const value_string esm_vals[] = {
  { 0xc1, "Activate default EPS bearer context request" },
  { 0xc2, "Activate default EPS bearer context accept" },
  { 0xc3, "Activate default EPS bearer context reject" },
  { 0xc5, "Activate dedicated EPS bearer context request" },
  { 0xc6, "Activate dedicated EPS bearer context accept" },
  { 0xcd, "Deactivate EPS bearer context request" },
  { 0xce, "Deactivate EPS bearer context accept" },
  { 0xd0, "PDN connectivity request" }, { 0xd1, "PDN connectivity reject" },
  { 0xd2, "PDN disconnect request" }, { 0xd9, "ESM information request" },
  { 0xda, "ESM information response" }, { 0xe8, "ESM status" }, { 0, NULL }
};

static const value_string emm_cause_vals[] = {
  { 2, "IMSI unknown in HSS" }, { 3, "Illegal UE" }, { 6, "Illegal ME" },
  { 7, "EPS services not allowed" },
  { 9, "UE identity cannot be derived by the network" },
  { 10, "Implicitly detached" }, { 11, "PLMN not allowed" },
  { 12, "Tracking Area not allowed" },
  { 15, "No Suitable Cells In tracking area" }, { 20, "MAC failure" },
  { 21, "Synch failure" }, { 26, "Non-EPS authentication unacceptable" },
  { 111, "Protocol error, unspecified" }, { 0, NULL }
};

static const value_string att_type_vals[] = {
  { 1, "EPS attach" }, { 2, "combined EPS/IMSI attach" },
  { 6, "EPS emergency attach" }, { 0, NULL }
};

static const value_string att_res_vals[] = {
  { 1, "EPS only" }, { 2, "combined EPS/IMSI attach" }, { 0, NULL }
};

static const value_string det_type_vals[] = {
  { 1, "EPS detach" }, { 2, "IMSI detach" }, { 3, "combined EPS/IMSI detach" },
  { 0, NULL }
};

static const value_string pdn_type_vals[] = {
  { 1, "IPv4" }, { 2, "IPv6" }, { 3, "IPv4v6" }, { 0, NULL }
};

static const value_string req_type_vals[] = {
  { 1, "initial request" }, { 2, "handover" }, { 4, "emergency" },
  { 0, NULL }
};

static const value_string s1_vals[] = {
  { s1_initial_ue, "InitialUEMessage" },
  { s1_dl_nas, "DownlinkNASTransport" }, { s1_ul_nas, "UplinkNASTransport" },
  { s1_ctx_setup, "InitialContextSetupRequest" },
  { s1_ctx_setup_resp, "InitialContextSetupResponse" },
  { s1_release_req, "UEContextReleaseRequest" },
  { s1_release_cmd, "UEContextReleaseCommand" },
  { s1_release_complete, "UEContextReleaseComplete" },
  { s1_paging, "Paging" }, { s1_path_switch, "PathSwitchRequest" },
  { s1_path_switch_ack, "PathSwitchRequestAcknowledge" },
  { x2_ho_req, "HandoverRequest" },
  { x2_ho_ack, "HandoverRequestAcknowledge" },
  { x2_sn_status, "SNStatusTransfer" }, { x2_release, "UEContextRelease" },
  { x2_fwd, "Data forwarding" }, { s1_erab_setup, "E-RABSetupRequest" },
  { s1_erab_setup_resp, "E-RABSetupResponse" },
  { x2_sgnb_add, "SgNBAdditionRequest" },
  { x2_sgnb_add_ack, "SgNBAdditionRequestAcknowledge" },
  { x2_sgnb_reconf, "SgNBReconfigurationComplete" },
  { x2_sgnb_release, "SgNBReleaseRequest" },
  { x2_sgnb_release_req, "SgNBReleaseRequired" },
  { s1_erab_mod, "E-RABModificationIndication" },
  { s1_erab_mod_cfm, "E-RABModificationConfirm" }, { 0, NULL }
};

static const value_string tft_dir_vals[] = {
  { 0, "pre-Rel-7" }, { 1, "downlink only" }, { 2, "uplink only" },
  { 3, "bidirectional" }, { 0, NULL }
};

static const value_string tft_op_vals[] = {
  { 1, "Create new TFT" }, { 2, "Delete existing TFT" },
  { 3, "Add packet filters to existing TFT" },
  { 4, "Replace packet filters in existing TFT" },
  { 5, "Delete packet filters from existing TFT" }, { 0, NULL }
};

static const value_string s1_cause_vals[] = {
  { 0, "user inactivity" }, { 1, "radio connection with ue lost" },
  { 0, NULL }
};

static const value_string gtp_type_vals[] = {
  { 0xff, "T-PDU" }, { 0, NULL }
};

static uint32_t bits(tvbuff_t *tvb, int bit, int n)
{
  uint32_t v = 0;
  int i;
  for (i = 0; i < n; i++, bit++)
    v = (v << 1) | ((tvb_get_uint8(tvb, bit >> 3) >> (7 - (bit & 7))) & 1);
  return v;
}

static double centi_db(tvbuff_t *tvb, int off, int *known)
{
  int v = tvb_get_ntohs(tvb, off);
  *known = (v != 0x8000);
  if (v & 0x8000)
    v -= 0x10000;
  return v / 100.0;
}

static double deci(tvbuff_t *tvb, int off)
{
  int v = tvb_get_ntohs(tvb, off);
  if (v & 0x8000)
    v -= 0x10000;
  return v / 10.0;
}

static const char *station(const char *pre, int k)
{
  return wmem_strdup_printf(wmem_packet_scope(), "%s%d", pre, k);
}

/* a cell of a message: an en-gnb k is 0x80 | k */
static const char *cell_station(int b)
{
  return (b & 0x80) ? station("gnb", b & 0x7f) : station("enb", b);
}

/* the x2 messages, from a cell to another */
static int s1_x2(int k)
{
  return ((k >= x2_ho_req) && (k <= x2_fwd)) ||
         ((k >= x2_sgnb_add) && (k <= x2_sgnb_release_req));
}

/* the signalling of a record after its summary */
static void info_add(lte_ctx_t *c, const char *s)
{
  col_append_str(c->pinfo->cinfo, COL_INFO, " | ");
  col_append_str(c->pinfo->cinfo, COL_INFO, s);
  col_set_fence(c->pinfo->cinfo, COL_INFO);
}

/* an ip packet inside, given to the ip dissector */
static void pdu_ip(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb);
  if (!c->inner)
    {
    col_append_str(c->pinfo->cinfo, COL_INFO, " | ");
    col_set_fence(c->pinfo->cinfo, COL_INFO);
    }
  c->inner += 1;
  proto_tree_add_uint(tree, hf_sdu_len, tvb, 0, 0, len);
  if ((len >= 20) && ((tvb_get_uint8(tvb, 0) >> 4) == 4))
    call_dissector(ip_handle, tvb, c->pinfo, c->top);
  else if ((len >= 40) && ((tvb_get_uint8(tvb, 0) >> 4) == 6))
    call_dissector(ipv6_handle, tvb, c->pinfo, c->top);
  else
    call_dissector(data_handle, tvb, c->pinfo, tree);
}

static const char *plmn_str(tvbuff_t *tvb, int off, int *mcc, int *mnc)
{
  int a = tvb_get_uint8(tvb, off), b = tvb_get_uint8(tvb, off + 1);
  int d = tvb_get_uint8(tvb, off + 2);
  *mcc = (a & 0x0f) * 100 + (a >> 4) * 10 + (b & 0x0f);
  if ((b >> 4) == 0x0f)
    *mnc = (d & 0x0f) * 10 + (d >> 4);
  else
    *mnc = (d & 0x0f) * 100 + (d >> 4) * 10 + (b >> 4);
  return ((b >> 4) == 0x0f) ?
         wmem_strdup_printf(wmem_packet_scope(), "%03d-%02d", *mcc, *mnc) :
         wmem_strdup_printf(wmem_packet_scope(), "%03d-%03d", *mcc, *mnc);
}

/* ---------------------------------------------------------------- nas */

static void plmn_tree(tvbuff_t *tvb, proto_tree *t, int off, int hmcc,
                      int hmnc)
{
  int mcc, mnc;
  plmn_str(tvb, off, &mcc, &mnc);
  proto_tree_add_uint(t, hmcc, tvb, off, 2, mcc);
  proto_tree_add_uint(t, hmnc, tvb, off + 1, 2, mnc);
}

/* TS 24.301 9.9.3.12: an imsi or a guti */
static void mobile_id(tvbuff_t *tvb, proto_tree *tree, int off, int len)
{
  char d[20];
  int i, k = 0, b;
  if (len < 1)
    return;
  b = tvb_get_uint8(tvb, off);
  if (((b & 7) == 1) && (len <= 8))
    {
    d[k++] = (char) ('0' + (b >> 4));
    for (i = 1; i < len; i++)
      {
      b = tvb_get_uint8(tvb, off + i);
      d[k++] = (char) ('0' + (b & 0x0f));
      if ((b >> 4) != 0x0f)
        d[k++] = (char) ('0' + (b >> 4));
      }
    d[k] = 0;
    proto_tree_add_string(tree, hf_nas_imsi, tvb, off, len, d);
    }
  else if (((b & 7) == 6) && (len == 11))
    {
    plmn_tree(tvb, tree, off + 1, hf_nas_mcc, hf_nas_mnc);
    proto_tree_add_item(tree, hf_nas_mmegi, tvb, off + 4, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(tree, hf_nas_mmec, tvb, off + 6, 1, ENC_NA);
    proto_tree_add_item(tree, hf_nas_mtmsi, tvb, off + 7, 4, ENC_BIG_ENDIAN);
    }
}

static void apn_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  char s[256];
  int k = 0, p = 0, n, i;
  while ((p < len) && (k < 250))
    {
    n = tvb_get_uint8(tvb, off + p);
    p += 1;
    if (k)
      s[k++] = '.';
    for (i = 0; (i < n) && (p < len) && (k < 250); i++)
      s[k++] = (char) tvb_get_uint8(tvb, off + p++);
    }
  s[k] = 0;
  proto_tree_add_string(t, hf_nas_apn, tvb, off, len, s);
}

/* the protocol configuration options: the dns of container 0x000d */
static void pco_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  int p = 1, id, l;
  while (p + 3 <= len)
    {
    id = tvb_get_ntohs(tvb, off + p);
    l = tvb_get_uint8(tvb, off + p + 2);
    if (p + 3 + l > len)
      break;
    if ((id == 0x000d) && (l == 4))
      proto_tree_add_item(t, hf_nas_dns, tvb, off + p + 3, 4, ENC_BIG_ENDIAN);
    p += 3 + l;
    }
}

/* the bit rate of TS 24.008 10.5.6.5, kbit/s */
static int kbps(int v)
{
  return (v < 64) ? v : (v < 128) ? 64 + (v - 64) * 8 : 576 + (v - 128) * 64;
}

/* the eps qos of TS 24.301 9.9.4.3: qci, then the 4 bit rates of a gbr */
static void qos_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  int i, *hf[4] = { &hf_nas_mbr_ul, &hf_nas_mbr_dl, &hf_nas_gbr_ul,
                    &hf_nas_gbr_dl };
  if (len >= 1)
    proto_tree_add_item(t, hf_nas_qci, tvb, off, 1, ENC_NA);
  for (i = 0; (i < 4) && (1 + i < len); i++)
    proto_tree_add_uint(t, *hf[i], tvb, off + 1 + i, 1,
                        kbps(tvb_get_uint8(tvb, off + 1 + i)));
}

/* the tft of TS 24.008 10.5.6.12: its packet filters, their protocol and
   their port ranges */
static void tft_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  int nf, f, p = off + 1, cl, e, ty;
  proto_tree *ft;
  if (len < 1)
    return;
  proto_tree_add_item(t, hf_nas_tft_op, tvb, off, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_tft_nb, tvb, off, 1, ENC_NA);
  nf = tvb_get_uint8(tvb, off) & 0x0f;
  for (f = 0; (f < nf) && (p + 3 <= off + len); f++)
    {
    cl = tvb_get_uint8(tvb, p + 2);
    ft = proto_tree_add_subtree_format(t, tvb, p, 3 + cl, ett_nas_ie, NULL,
                                       "Packet filter %d",
                                       tvb_get_uint8(tvb, p) & 0x0f);
    proto_tree_add_item(ft, hf_nas_tft_dir, tvb, p, 1, ENC_NA);
    proto_tree_add_item(ft, hf_nas_tft_id, tvb, p, 1, ENC_NA);
    proto_tree_add_item(ft, hf_nas_tft_prec, tvb, p + 1, 1, ENC_NA);
    for (p += 3, e = p + cl; (p < e) && (e <= off + len); )
      {
      ty = tvb_get_uint8(tvb, p++);
      if ((ty == 0x30) && (p + 1 <= e))
        proto_tree_add_item(ft, hf_nas_tft_proto, tvb, p++, 1, ENC_NA);
      else if (((ty == 0x41) || (ty == 0x51)) && (p + 4 <= e))
        {
        proto_tree_add_boolean(ft, hf_nas_tft_local, tvb, p - 1, 1,
                               ty == 0x41);
        proto_tree_add_item(ft, hf_nas_tft_lo, tvb, p, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(ft, hf_nas_tft_hi, tvb, p + 2, 2,
                            ENC_BIG_ENDIAN);
        p += 4;
        }
      else
        break;
      }
    p = e;
    }
}

static void dissect_esm(tvbuff_t *tvb, proto_tree *tree, const char **name)
{
  int len = tvb_reported_length(tvb), type, p = 3, l, iei;
  proto_tree *t;
  if (len < 3)
    return;
  type = tvb_get_uint8(tvb, 2);
  *name = val_to_str_const(type, esm_vals, "ESM message");
  t = proto_tree_add_subtree(tree, tvb, 0, len, ett_nas_ie, NULL, *name);
  proto_tree_add_item(t, hf_nas_ebi, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_pd, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_pti, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_esm, tvb, 2, 1, ENC_NA);
  if ((type == 0xd0) && (p < len))
    {
    proto_tree_add_item(t, hf_nas_pdn_req, tvb, p, 1, ENC_NA);
    proto_tree_add_item(t, hf_nas_req_type, tvb, p, 1, ENC_NA);
    p += 1;
    }
  else if (type == 0xc1)
    {
    if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
      {
      if (l >= 1)
        proto_tree_add_item(t, hf_nas_qci, tvb, p + 1, 1, ENC_NA);
      p += 1 + l;
      }
    if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
      {
      apn_tree(tvb, t, p + 1, l);
      p += 1 + l;
      }
    if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
      {
      if ((l == 5) && ((tvb_get_uint8(tvb, p + 1) & 7) == 1))
        {
        proto_tree_add_item(t, hf_nas_pdn_type, tvb, p + 1, 1, ENC_NA);
        proto_tree_add_item(t, hf_nas_ipv4, tvb, p + 2, 4, ENC_BIG_ENDIAN);
        }
      else if ((l == 13) && ((tvb_get_uint8(tvb, p + 1) & 7) == 3))
        {
        proto_tree_add_item(t, hf_nas_pdn_type, tvb, p + 1, 1, ENC_NA);
        proto_tree_add_item(t, hf_nas_iid, tvb, p + 2, 8, ENC_NA);
        proto_tree_add_item(t, hf_nas_ipv4, tvb, p + 10, 4, ENC_BIG_ENDIAN);
        }
      p += 1 + l;
      }
    }
  else if ((type == 0xc5) && (p < len))
    {
    proto_tree_add_item(t, hf_nas_lbi, tvb, p, 1, ENC_NA);
    p += 1;
    if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
      {
      qos_tree(tvb, t, p + 1, l);
      p += 1 + l;
      }
    if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
      {
      tft_tree(tvb, t, p + 1, l);
      p += 1 + l;
      }
    }
  else
    return;
  while (p + 2 <= len)
    {
    iei = tvb_get_uint8(tvb, p);
    l = tvb_get_uint8(tvb, p + 1);
    if (p + 2 + l > len)
      break;
    if (iei == 0x28)
      apn_tree(tvb, t, p + 2, l);
    else if (iei == 0x27)
      pco_tree(tvb, t, p + 2, l);
    p += 2 + l;
    }
}

/* the esm message container of 2 bytes of length */
static int esm_container(tvbuff_t *tvb, proto_tree *t, int p, int len,
                         const char **esm)
{
  int l;
  if (p + 2 > len)
    return len;
  l = tvb_get_ntohs(tvb, p);
  proto_tree_add_item(t, hf_nas_esm_len, tvb, p, 2, ENC_BIG_ENDIAN);
  if (p + 2 + l > len)
    return len;
  dissect_esm(tvb_new_subset_length(tvb, p + 2, l), t, esm);
  return p + 2 + l;
}

/* the ies of an emm message, TS 24.301 8.2 */
static void emm_ies(tvbuff_t *tvb, proto_tree *t, int type, int ul,
                    const char **esm)
{
  int len = tvb_reported_length(tvb), p = 2, l, iei;
  switch (type)
    {
    case 0x41:
      if (p >= len)
        return;
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p, 1,
                          (tvb_get_uint8(tvb, p) >> 4) & 7);
      proto_tree_add_item(t, hf_nas_att_type, tvb, p, 1, ENC_NA);
      p += 1;
      if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
        {
        mobile_id(tvb, t, p + 1, l);
        p += 1 + l;
        }
      if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
        {
        proto_tree_add_item(t, hf_nas_cap, tvb, p + 1, l, ENC_NA);
        p += 1 + l;
        }
      esm_container(tvb, t, p, len, esm);
      break;
    case 0x42:
      if (p + 2 > len)
        return;
      proto_tree_add_item(t, hf_nas_att_res, tvb, p, 1, ENC_NA);
      proto_tree_add_item(t, hf_nas_t3412, tvb, p + 1, 1, ENC_NA);
      p += 2;
      if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
        {
        if (l == 6)
          {
          plmn_tree(tvb, t, p + 2, hf_nas_mcc, hf_nas_mnc);
          proto_tree_add_item(t, hf_nas_tac, tvb, p + 5, 2, ENC_BIG_ENDIAN);
          }
        p += 1 + l;
        }
      p = esm_container(tvb, t, p, len, esm);
      while (p + 2 <= len)
        {
        iei = tvb_get_uint8(tvb, p);
        l = tvb_get_uint8(tvb, p + 1);
        if (p + 2 + l > len)
          break;
        if (iei == 0x50)
          mobile_id(tvb, t, p + 2, l);
        p += 2 + l;
        }
      break;
    case 0x43:
      esm_container(tvb, t, p, len, esm);
      break;
    case 0x44:
    case 0x4e:
      if (p < len)
        proto_tree_add_item(t, hf_nas_cause, tvb, p, 1, ENC_NA);
      break;
    case 0x45:
      if (p >= len)
        return;
      proto_tree_add_item(t, hf_nas_switch_off, tvb, p, 1, ENC_NA);
      proto_tree_add_item(t, hf_nas_det_type, tvb, p, 1, ENC_NA);
      p += 1;
      if (ul && (p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
        mobile_id(tvb, t, p + 1, l);
      else if ((!ul) && (p + 2 <= len) && (tvb_get_uint8(tvb, p) == 0x53))
        proto_tree_add_item(t, hf_nas_cause, tvb, p + 1, 1, ENC_NA);
      break;
    case 0x52:
      if (p + 18 > len)
        return;
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p, 1,
                          tvb_get_uint8(tvb, p) & 7);
      proto_tree_add_item(t, hf_nas_rand, tvb, p + 1, 16, ENC_NA);
      p += 17;
      l = tvb_get_uint8(tvb, p);
      if (p + 1 + l <= len)
        proto_tree_add_item(t, hf_nas_autn, tvb, p + 1, l, ENC_NA);
      break;
    case 0x53:
      if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
        proto_tree_add_item(t, hf_nas_res, tvb, p + 1, l, ENC_NA);
      break;
    case 0x5c:
      if (p >= len)
        return;
      proto_tree_add_item(t, hf_nas_cause, tvb, p, 1, ENC_NA);
      p += 1;
      if ((p + 2 <= len) && (tvb_get_uint8(tvb, p) == 0x30) &&
          (p + 2 + (l = tvb_get_uint8(tvb, p + 1)) <= len))
        proto_tree_add_item(t, hf_nas_auts, tvb, p + 2, l, ENC_NA);
      break;
    case 0x5d:
      if (p + 2 > len)
        return;
      proto_tree_add_item(t, hf_nas_toc, tvb, p, 1, ENC_NA);
      proto_tree_add_item(t, hf_nas_toi, tvb, p, 1, ENC_NA);
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p + 1, 1,
                          tvb_get_uint8(tvb, p + 1) & 7);
      p += 2;
      if ((p < len) && (p + 1 + (l = tvb_get_uint8(tvb, p)) <= len))
        proto_tree_add_item(t, hf_nas_sec_cap, tvb, p + 1, l, ENC_NA);
      break;
    default:
      break;
    }
}

/* a plain message: emm or esm */
static void nas_plain(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *t, int ul)
{
  int len = tvb_reported_length(tvb), pd, type;
  const char *esm = NULL, *name;
  proto_item *it;
  if (len < 2)
    return;
  pd = tvb_get_uint8(tvb, 0) & 0x0f;
  if (pd == 2)
    {
    dissect_esm(tvb, t, &esm);
    if (esm)
      info_add(c, wmem_strdup_printf(wmem_packet_scope(), "NAS %s", esm));
    return;
    }
  if (pd != 7)
    return;
  type = tvb_get_uint8(tvb, 1);
  name = val_to_str_const(type, emm_vals, "EMM message");
  proto_tree_add_item(t, hf_nas_sht, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_pd, tvb, 0, 1, ENC_NA);
  it = proto_tree_add_item(t, hf_nas_emm, tvb, 1, 1, ENC_NA);
  emm_ies(tvb, t, type, ul, &esm);
  if (esm)
    proto_item_append_text(it, ", %s", esm);
  info_add(c, wmem_strdup_printf(wmem_packet_scope(), "NAS %s", name));
}

static void dissect_nas(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                        int ul)
{
  int len = tvb_reported_length(tvb), sht, pd;
  proto_item *it;
  proto_tree *t;
  if (len < 2)
    return;
  sht = tvb_get_uint8(tvb, 0) >> 4;
  pd = tvb_get_uint8(tvb, 0) & 0x0f;
  it = proto_tree_add_item(tree, proto_nas, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_nas);
  if ((pd != 7) || (sht == 0))
    {
    nas_plain(c, tvb, t, ul);
    return;
    }
  proto_tree_add_item(t, hf_nas_sht, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_pd, tvb, 0, 1, ENC_NA);
  if ((sht == 12) && (len >= 4))
    {
    proto_tree_add_uint(t, hf_nas_ksi, tvb, 1, 1,
                        tvb_get_uint8(tvb, 1) >> 5);
    proto_tree_add_item(t, hf_nas_short_seq, tvb, 1, 1, ENC_NA);
    proto_tree_add_item(t, hf_nas_short_mac, tvb, 2, 2, ENC_BIG_ENDIAN);
    info_add(c, "NAS Service request");
    return;
    }
  if ((sht > 4) || (len < 8))
    return;
  proto_tree_add_item(t, hf_nas_mac, tvb, 1, 4, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_nas_seq, tvb, 5, 1, ENC_NA);
  if (((sht == 2) || (sht == 4)) && (c->cipher & 0x10))
    {
    proto_tree_add_item(t, hf_nas_ciphered, tvb, 6, len - 6, ENC_NA);
    info_add(c, "NAS ciphered");
    return;
    }
  nas_plain(c, tvb_new_subset_remaining(tvb, 6), t, ul);
}

/* ---------------------------------------------------------------- rrc */

static void flows_reset(lte_ctx_t *c, int enb);

static void dissect_rrc(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), type, k, n, f, i;
  proto_item *it;
  proto_tree *t;
  if (len < 1)
    return;
  type = tvb_get_uint8(tvb, 0);
  it = proto_tree_add_item(tree, proto_rrc, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", %s", val_to_str_const(type, rrc_vals, "?"));
  t = proto_item_add_subtree(it, ett_rrc);
  proto_tree_add_item(t, hf_rrc_type, tvb, 0, 1, ENC_NA);
  info_add(c, wmem_strdup_printf(wmem_packet_scope(), "RRC %s",
                                 val_to_str_const(type, rrc_vals, "?")));
  if (type == rr_paging)
    {
    if (len < 2)
      return;
    proto_tree_add_item(t, hf_rrc_records, tvb, 1, 1, ENC_NA);
    n = tvb_get_uint8(tvb, 1);
    for (i = 0; (i < n) && (2 + 5 * i + 5 <= len); i++)
      proto_tree_add_item(t, hf_rrc_mtmsi, tvb, 2 + 5 * i + 1, 4,
                          ENC_BIG_ENDIAN);
    return;
    }
  if (len < 2)
    return;
  if ((type == rr_request) || (type == rr_setup))
    flows_reset(c, c->enb);
  if (type == rr_request)
    {
    if (len < 6)
      return;
    proto_tree_add_item(t, hf_rrc_stmsi, tvb, 1, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_cause, tvb, 1, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_ue_id, tvb, 2, 4, ENC_BIG_ENDIAN);
    return;
    }
  proto_tree_add_item(t, hf_rrc_tid, tvb, 1, 1, ENC_NA);
  switch (type)
    {
    case rr_dl_info:
    case rr_ul_info:
    case rr_complete:
      if (len > 2)
        dissect_nas(c, tvb_new_subset_remaining(tvb, 2), t,
                    type != rr_dl_info);
      break;
    case rr_smc:
      if (len < 4)
        break;
      proto_tree_add_item(t, hf_rrc_eea, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_eia, tvb, 3, 1, ENC_NA);
      break;
    case rr_cap_info:
      if (len >= 3)
        proto_tree_add_item(t, hf_rrc_cat, tvb, 2, 1, ENC_NA);
      break;
    case rr_reconf:
      if (len < 3)
        break;
      f = tvb_get_uint8(tvb, 2);
      proto_tree_add_item(t, hf_rrc_drb, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_meas, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_mob, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_nas, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_drb2, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_scg, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_scg_rel, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_b1, tvb, 2, 1, ENC_NA);
      if ((f & 32) && (len >= 8))
        {
        proto_tree_add_item(t, hf_rrc_gnb, tvb, 3, 1, ENC_NA);
        proto_tree_add_item(t, hf_rrc_rnti, tvb, 4, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_rrc_preamble, tvb, 6, 1, ENC_NA);
        proto_tree_add_item(t, hf_rrc_scg_count, tvb, 7, 1, ENC_NA);
        break;
        }
      if (f & 64)
        break;
      if ((f & 4) && (len >= 7))
        {
        proto_tree_add_item(t, hf_rrc_target, tvb, 3, 1, ENC_NA);
        proto_tree_add_item(t, hf_rrc_rnti, tvb, 4, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_rrc_preamble, tvb, 6, 1, ENC_NA);
        break;
        }
      k = 3;
      if ((f & 2) && (len >= 7))
        {
        proto_tree_add_double(t, hf_rrc_a3, tvb, 3, 1,
                              ((int8_t) tvb_get_uint8(tvb, 3)) / 2.0);
        proto_tree_add_double(t, hf_rrc_hyst, tvb, 4, 1,
                              tvb_get_uint8(tvb, 4) / 2.0);
        proto_tree_add_item(t, hf_rrc_ttt, tvb, 5, 2, ENC_BIG_ENDIAN);
        k = 7;
        }
      if ((f & 16) && (len > k))
        proto_tree_add_item(t, hf_rrc_qci, tvb, k++, 1, ENC_NA);
      if ((f & 128) && (len > k))
        proto_tree_add_int(t, hf_rrc_b1_thr, tvb, k, 1,
                           tvb_get_uint8(tvb, k) - 156);
      if (f & 128)
        k++;
      if ((f & 8) && (len > k))
        dissect_nas(c, tvb_new_subset_remaining(tvb, k), t, 0);
      break;
    case rr_release:
      if (len >= 3)
        proto_tree_add_item(t, hf_rrc_rel, tvb, 2, 1, ENC_NA);
      break;
    case rr_meas:
      if (len < 7)
        break;
      proto_tree_add_double(t, hf_rrc_srsrp, tvb, 2, 2, deci(tvb, 2));
      proto_tree_add_item(t, hf_rrc_ncell, tvb, 4, 1, ENC_NA);
      proto_tree_add_double(t, hf_rrc_nrsrp, tvb, 5, 2, deci(tvb, 5));
      break;
    case rr_meas_nr:
      if (len < 5)
        break;
      proto_tree_add_item(t, hf_rrc_gnb, tvb, 2, 1, ENC_NA);
      proto_tree_add_double(t, hf_rrc_nr_rsrp, tvb, 3, 2, deci(tvb, 3));
      break;
    case rr_scg_fail:
      if (len < 4)
        break;
      proto_tree_add_item(t, hf_rrc_gnb, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_scg_cause, tvb, 3, 1, ENC_NA);
      break;
    default:
      break;
    }
}

/* the system information of the cloonix lte: plmn, tac, cell, pci,
   earfcn; the tdd-Config of a sib1 of band 40 */
static void dissect_si(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), type;
  proto_item *it;
  proto_tree *t;
  if (len < 14)
    return;
  type = tvb_get_uint8(tvb, 0);
  it = proto_tree_add_item(tree, proto_rrc, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", %s", val_to_str_const(type, si_vals, "?"));
  t = proto_item_add_subtree(it, ett_rrc);
  proto_tree_add_item(t, hf_rrc_si, tvb, 0, 1, ENC_NA);
  plmn_tree(tvb, t, 1, hf_rrc_mcc, hf_rrc_mnc);
  proto_tree_add_item(t, hf_rrc_tac, tvb, 4, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_rrc_cell, tvb, 6, 4, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_rrc_pci, tvb, 10, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_rrc_earfcn, tvb, 12, 2, ENC_BIG_ENDIAN);
  if ((type == 1) && (len >= 16))
    {
    proto_item_append_text(it, ", TDD sa%u",
                           (unsigned) tvb_get_uint8(tvb, 14));
    proto_tree_add_item(t, hf_rrc_tdd_sa, tvb, 14, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_tdd_ssp, tvb, 15, 1, ENC_NA);
    }
  info_add(c, wmem_strdup_printf(wmem_packet_scope(), "RRC %s",
                                 val_to_str_const(type, si_vals, "?")));
}

/* --------------------------------------------------------------- pdcp */

static void dissect_pdcp(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                         int lcid)
{
  int len = tvb_reported_length(tvb), ciph;
  proto_item *it;
  proto_tree *t;
  ciph = (lcid == LTE_DRB2) ? ((c->cipher & CIPH_DRB2) != 0) :
         ((c->cipher >> lcid) & 1);
  it = proto_tree_add_item(tree, proto_pdcp, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_pdcp);
  if (lcid < LTE_DRB)
    {
    if (len < 5)
      return;
    proto_tree_add_uint(t, hf_pdcp_sn, tvb, 0, 1,
                        tvb_get_uint8(tvb, 0) & 0x1f);
    if (ciph)
      {
      proto_tree_add_item(t, hf_pdcp_ciphered, tvb, 1, len - 1, ENC_NA);
      info_add(c, "RRC ciphered");
      return;
      }
    proto_tree_add_item(t, hf_pdcp_mac, tvb, len - 4, 4, ENC_BIG_ENDIAN);
    dissect_rrc(c, tvb_new_subset_length(tvb, 1, len - 5), t);
    return;
    }
  if (len < 2)
    return;
  proto_tree_add_item(t, hf_pdcp_dc, tvb, 0, 1, ENC_NA);
  if (!(tvb_get_uint8(tvb, 0) & 0x80))
    return;
  proto_tree_add_uint(t, hf_pdcp_sn, tvb, 0, 2,
                      tvb_get_ntohs(tvb, 0) & 0x0fff);
  if (len == 2)
    return;
  if (ciph)
    proto_tree_add_item(t, hf_pdcp_ciphered, tvb, 2, len - 2, ENC_NA);
  else
    pdu_ip(c, tvb_new_subset_remaining(tvb, 2), t);
}

/* an sdu of the rlc: rrc on srb0, pdcp else */
static void rlc_sdu(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree, int lcid)
{
  if (lcid == 0)
    dissect_rrc(c, tvb, tree);
  else
    dissect_pdcp(c, tvb, tree, lcid);
}

/* ---------------------------------------------------------------- rlc */

static uint64_t flow_key(int ul, int enb, int ue, int lcid)
{
  return ((uint64_t) ul << 24) | ((uint64_t) enb << 16) |
         ((uint64_t) ue << 8) | (uint64_t) lcid;
}

static lte_flow_t *flow_of(lte_ctx_t *c, int lcid)
{
  uint64_t key = flow_key(c->ul, c->enb, c->ue, lcid), *k;
  lte_flow_t *f = (lte_flow_t *) wmem_map_lookup(g_flows, &key);
  if (f)
    return f;
  f = wmem_new0(wmem_file_scope(), lte_flow_t);
  k = wmem_new(wmem_file_scope(), uint64_t);
  *k = key;
  wmem_map_insert(g_flows, k, f);
  return f;
}

static int stale(lte_ctx_t *c, lte_slot_t *s)
{
  return (!s) || ((uint32_t) (c->tti - s->tti) > LTE_STALE);
}

static void slot_drop(lte_flow_t *f, int sn)
{
  if (!f->s[sn])
    return;
  wmem_free(wmem_file_scope(), f->s[sn]->d);
  wmem_free(wmem_file_scope(), f->s[sn]);
  f->s[sn] = NULL;
}

static void slot_put(lte_ctx_t *c, lte_flow_t *f, int sn, tvbuff_t *tvb,
                     int off, int len, int fi, int np, int *po)
{
  lte_slot_t *s;
  slot_drop(f, sn);
  slot_drop(f, (sn + LTE_WIN) % LTE_SN);
  s = wmem_new0(wmem_file_scope(), lte_slot_t);
  s->d = (uint8_t *) wmem_alloc(wmem_file_scope(), len);
  tvb_memcpy(tvb, s->d, off, len);
  s->len = len;
  s->np = np;
  memcpy(s->off, po, sizeof(int) * (np + 1));
  s->fi = fi;
  s->tti = c->tti;
  f->s[sn] = s;
}

/* a new connection, a handover: the rlc of the ue at the cell anew */
static void flows_reset(lte_ctx_t *c, int enb)
{
  uint64_t key;
  lte_flow_t *f;
  int ul, l, sn;
  if (PINFO_FD_VISITED(c->pinfo))
    return;
  for (ul = 0; ul < 2; ul++)
    for (l = 1; l <= LTE_DRB; l++)
      {
      key = flow_key(ul, enb, c->ue, l);
      f = (lte_flow_t *) wmem_map_lookup(g_flows, &key);
      for (sn = 0; f && (sn < LTE_SN); sn++)
        slot_drop(f, sn);
      }
}

static int piece_start(lte_slot_t *s, int i)
{
  return (i > 0) || !(s->fi & 2);
}

static int piece_end(lte_slot_t *s, int i)
{
  return (i < s->np - 1) || !(s->fi & 1);
}

/* the sdu of piece i of the pdu sn, whole if every piece of it is there */
static lte_whole_t *sdu_whole(lte_ctx_t *c, lte_flow_t *f, int sn, int i)
{
  lte_whole_t *w;
  lte_slot_t *p;
  int ks = sn, is = i, ke = sn, ie = i, k, j, n = 0, steps = 0, a, b;
  while (!piece_start(f->s[ks], is))
    {
    k = (ks + LTE_SN - 1) % LTE_SN;
    p = f->s[k];
    if (stale(c, p) || !(p->fi & 1) || (++steps > LTE_WIN))
      return NULL;
    ks = k;
    is = p->np - 1;
    }
  while (!piece_end(f->s[ke], ie))
    {
    k = (ke + 1) % LTE_SN;
    p = f->s[k];
    if (stale(c, p) || !(p->fi & 2) || (++steps > LTE_WIN))
      return NULL;
    ke = k;
    ie = 0;
    }
  for (k = ks, j = is;; )
    {
    p = f->s[k];
    n += p->off[j + 1] - p->off[j];
    if ((k == ke) && (j == ie))
      break;
    if (j + 1 < p->np)
      j += 1;
    else
      {
      k = (k + 1) % LTE_SN;
      j = 0;
      }
    }
  w = wmem_new0(wmem_file_scope(), lte_whole_t);
  w->d = (uint8_t *) wmem_alloc(wmem_file_scope(), n ? n : 1);
  for (k = ks, j = is, n = 0;; )
    {
    p = f->s[k];
    a = p->off[j];
    b = p->off[j + 1];
    memcpy(w->d + n, p->d + a, b - a);
    n += b - a;
    if ((k == ke) && (j == ie))
      break;
    if (j + 1 < p->np)
      j += 1;
    else
      {
      k = (k + 1) % LTE_SN;
      j = 0;
      }
    }
  w->len = n;
  return w;
}

static void dissect_status(tvbuff_t *tvb, proto_tree *t, proto_item *top)
{
  int len = tvb_reported_length(tvb), bit = 4, e1, e2, nn = 0;
  proto_tree_add_item(t, hf_rlc_cpt, tvb, 0, 1, ENC_NA);
  if (len < 2)
    return;
  proto_tree_add_uint(t, hf_rlc_ack, tvb, 0, 2, bits(tvb, bit, 10));
  proto_item_append_text(top, ", STATUS ACK_SN %u", bits(tvb, bit, 10));
  bit += 10;
  e1 = (int) bits(tvb, bit, 1);
  proto_tree_add_uint(t, hf_rlc_e1, tvb, bit >> 3, 1, e1);
  bit += 1;
  while (e1 && ((bit + 12 + 7) / 8 <= len))
    {
    proto_tree_add_uint(t, hf_rlc_nack, tvb, bit >> 3, 2, bits(tvb, bit, 10));
    e1 = (int) bits(tvb, bit + 10, 1);
    e2 = (int) bits(tvb, bit + 11, 1);
    proto_tree_add_uint(t, hf_rlc_e1, tvb, (bit + 10) >> 3, 1, e1);
    proto_tree_add_uint(t, hf_rlc_e2, tvb, (bit + 11) >> 3, 1, e2);
    bit += 12;
    nn += 1;
    if (e2)
      {
      if ((bit + 30 + 7) / 8 > len)
        break;
      proto_tree_add_uint(t, hf_rlc_so_start, tvb, bit >> 3, 2,
                          bits(tvb, bit, 15));
      proto_tree_add_uint(t, hf_rlc_so_end, tvb, (bit + 15) >> 3, 2,
                          bits(tvb, bit + 15, 15));
      bit += 30;
      }
    }
  if (nn)
    proto_item_append_text(top, ", %d NACK", nn);
}

/* an am data pdu: its header, its pieces, the sdus whole in it or put
   back from the pdus before and after it */
/* an amd pdu, or an umd pdu of 10 bit sn: its fi, e and sn at the same
   bits, no rf and no p */
static void dissect_am(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *t,
                       proto_item *top, int lcid, int um)
{
  int len = tvb_reported_length(tvb), rf, fi, e, sn, hdr, bit, nli = 0;
  int li[LTE_LI_MAX], po[LTE_LI_MAX + 2], i, tot = 0, np, dup = 0, st, en;
  lte_flow_t *f;
  lte_whole_t *w;
  proto_tree *pt;
  tvbuff_t *s;
  const char *what;
  rf = um ? 0 : (tvb_get_uint8(tvb, 0) >> 6) & 1;
  fi = (tvb_get_uint8(tvb, 0) >> 3) & 3;
  e = (tvb_get_uint8(tvb, 0) >> 2) & 1;
  sn = tvb_get_ntohs(tvb, 0) & 0x3ff;
  if (!um)
    {
    proto_tree_add_item(t, hf_rlc_rf, tvb, 0, 1, ENC_NA);
    proto_tree_add_item(t, hf_rlc_p, tvb, 0, 1, ENC_NA);
    }
  proto_tree_add_item(t, hf_rlc_fi, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_rlc_e, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_rlc_sn, tvb, 0, 2, ENC_BIG_ENDIAN);
  proto_item_append_text(top, ", SN %d", sn);
  hdr = 2;
  if (rf)
    {
    if (len < 4)
      goto bad;
    proto_tree_add_item(t, hf_rlc_lsf, tvb, 2, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_rlc_so, tvb, 2, 2, ENC_BIG_ENDIAN);
    proto_item_append_text(top, " segment SO %d",
                           tvb_get_ntohs(tvb, 2) & 0x7fff);
    hdr = 4;
    }
  bit = hdr * 8;
  while (e)
    {
    if ((nli >= LTE_LI_MAX) || ((bit + 12 + 7) / 8 > len))
      goto bad;
    e = (int) bits(tvb, bit, 1);
    li[nli] = (int) bits(tvb, bit + 1, 11);
    proto_tree_add_uint(t, hf_rlc_li_e, tvb, bit >> 3, 1, e);
    proto_tree_add_uint(t, hf_rlc_li, tvb, bit >> 3, 2, li[nli]);
    if (li[nli] <= 0)
      goto bad;
    nli += 1;
    bit += 12;
    }
  if (nli & 1)
    bit += 4;
  hdr = bit / 8;
  po[0] = 0;
  for (i = 0; i < nli; i++)
    {
    tot += li[i];
    po[i + 1] = tot;
    }
  if (hdr + tot >= len)
    goto bad;
  np = nli + 1;
  po[np] = len - hdr;
  if (c->decoded && (!rf))
    {
    if (!PINFO_FD_VISITED(c->pinfo))
      {
      f = flow_of(c, lcid);
      if (!stale(c, f->s[sn]))
        {
        dup = 1;
        p_add_proto_data(wmem_file_scope(), c->pinfo, proto_lte,
                         KEY_DUP + c->rlcs, (void *) &g_dup_mark);
        }
      else
        slot_put(c, f, sn, tvb, hdr, len - hdr, fi, np, po);
      }
    else
      dup = (p_get_proto_data(wmem_file_scope(), c->pinfo, proto_lte,
                              KEY_DUP + c->rlcs) != NULL);
    }
  c->rlcs += 1;
  if (dup)
    proto_tree_add_boolean(t, hf_rlc_dup, tvb, 0, 2, true);
  for (i = 0; i < np; i++)
    {
    st = (i > 0) || !(fi & 2);
    en = (i < np - 1) || !(fi & 1);
    what = (st && en) ? "an sdu" : st ? "the first piece of an sdu" :
           en ? "the last piece of an sdu" : "a middle piece of an sdu";
    pt = proto_tree_add_subtree_format(t, tvb, hdr + po[i],
                                       po[i + 1] - po[i], ett_piece, NULL,
                                       "Data, %s, %d bytes", what,
                                       po[i + 1] - po[i]);
    proto_tree_add_item(pt, hf_rlc_data, tvb, hdr + po[i], po[i + 1] - po[i],
                        ENC_NA);
    if ((!c->decoded) || dup)
      continue;
    if (st && en)
      {
      rlc_sdu(c, tvb_new_subset_length(tvb, hdr + po[i], po[i + 1] - po[i]),
              pt, lcid);
      continue;
      }
    c->frags += 1;
    if (rf || ((i > 0) && (i < np - 1)))
      continue;
    if (!PINFO_FD_VISITED(c->pinfo))
      {
      w = sdu_whole(c, flow_of(c, lcid), sn, i);
      if (w)
        p_add_proto_data(wmem_file_scope(), c->pinfo, proto_lte, c->ends, w);
      }
    w = (lte_whole_t *) p_get_proto_data(wmem_file_scope(), c->pinfo,
                                         proto_lte, c->ends);
    c->ends += 1;
    if (w)
      {
      s = tvb_new_child_real_data(tvb, w->d, w->len, w->len);
      add_new_data_source(c->pinfo, s, "SDU put back whole");
      pt = proto_tree_add_subtree_format(pt, s, 0, -1, ett_sdu, NULL,
                                         "SDU put back whole, %d bytes",
                                         w->len);
      rlc_sdu(c, s, pt, lcid);
      }
    }
  return;
bad:
  proto_tree_add_item(t, hf_rlc_bad, tvb, 0, len, ENC_NA);
}

static void dissect_rlc(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                        int lcid)
{
  int len = tvb_reported_length(tvb);
  proto_item *it;
  proto_tree *t;
  it = proto_tree_add_item(tree, proto_rlc, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_rlc);
  if (lcid == 0)
    {
    proto_item_append_text(it, ", TM, %d bytes", len);
    if (c->decoded)
      rlc_sdu(c, tvb, t, lcid);
    return;
    }
  if ((lcid == LTE_DRB2) && (c->cipher & CIPH_UM))
    {
    proto_item_append_text(it, ", UM, %s",
                           val_to_str_const(lcid, dl_lcid_vals, "?"));
    if (len < 2)
      proto_tree_add_item(t, hf_rlc_bad, tvb, 0, len, ENC_NA);
    else
      dissect_am(c, tvb, t, it, lcid, 1);
    return;
    }
  proto_item_append_text(it, ", AM, %s", val_to_str_const(lcid, dl_lcid_vals,
                                                          "?"));
  if (len < 1)
    return;
  proto_tree_add_item(t, hf_rlc_dc, tvb, 0, 1, ENC_NA);
  if (!(tvb_get_uint8(tvb, 0) & 0x80))
    dissect_status(tvb, t, it);
  else if (len < 2)
    proto_tree_add_item(t, hf_rlc_bad, tvb, 0, len, ENC_NA);
  else
    dissect_am(c, tvb, t, it, lcid, 0);
}

/* ---------------------------------------------------------------- mac */

static int ce_len(int ul, int lcid)
{
  if (ul)
    return (lcid == LC_PHR) ? 1 : (lcid == LC_CRNTI) ? 2 :
           ((lcid == LC_TBSR) || (lcid == LC_SBSR)) ? 1 :
           (lcid == LC_LBSR) ? 3 : -1;
  return (lcid == LC_CR) ? 6 : (lcid == LC_TA) ? 1 : (lcid == LC_DRX) ? 0 :
         -1;
}

static void dissect_ce(lte_ctx_t *c, tvbuff_t *tvb, int off, int l,
                       int lcid, proto_tree *tree)
{
  proto_tree *t;
  int i;
  t = proto_tree_add_subtree(tree, tvb, off, l, ett_ce, NULL,
                             val_to_str_const(lcid, c->ul ? ul_lcid_vals :
                                              dl_lcid_vals, "CE"));
  if (!c->ul)
    {
    if (lcid == LC_CR)
      proto_tree_add_item(t, hf_mac_cr, tvb, off, 6, ENC_NA);
    else if (lcid == LC_TA)
      {
      proto_tree_add_item(t, hf_mac_tag, tvb, off, 1, ENC_NA);
      proto_tree_add_item(t, hf_mac_ta, tvb, off, 1, ENC_NA);
      }
    return;
    }
  if (lcid == LC_PHR)
    proto_tree_add_item(t, hf_mac_phr, tvb, off, 1, ENC_NA);
  else if (lcid == LC_CRNTI)
    proto_tree_add_item(t, hf_mac_crnti, tvb, off, 2, ENC_BIG_ENDIAN);
  else if ((lcid == LC_TBSR) || (lcid == LC_SBSR))
    {
    proto_tree_add_item(t, hf_mac_lcg, tvb, off, 1, ENC_NA);
    proto_tree_add_item(t, hf_mac_bs, tvb, off, 1, ENC_NA);
    }
  else if (lcid == LC_LBSR)
    for (i = 0; i < 4; i++)
      proto_tree_add_uint_format_value(t, hf_mac_lbs, tvb, off + (6 * i) / 8,
                                       ((6 * i) % 8 > 2) ? 2 : 1,
                                       bits(tvb, off * 8 + 6 * i, 6),
                                       "%u, LCG %d",
                                       bits(tvb, off * 8 + 6 * i, 6), i);
}

/* the subheaders, then each sdu and ce, the padding last */
static void dissect_mac(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), p = 0, e = 1, ne = 0, lc[64], ln[64];
  int i, l, tot = 0, lcid, b, s;
  proto_item *it, *hi;
  proto_tree *t, *h;
  it = proto_tree_add_item(tree, proto_mac, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_mac);
  while (e && (p < len) && (ne < 64))
    {
    b = tvb_get_uint8(tvb, p);
    e = (b >> 5) & 1;
    lcid = b & 0x1f;
    s = p;
    h = proto_tree_add_subtree_format(t, tvb, p, 1, ett_subh, &hi,
          "Subheader, %s", val_to_str_const(lcid, c->ul ? ul_lcid_vals :
                                            dl_lcid_vals, "reserved"));
    proto_tree_add_item(h, c->ul ? hf_mac_ul_lcid : hf_mac_dl_lcid, tvb, p, 1,
                        ENC_NA);
    proto_tree_add_item(h, hf_mac_ext, tvb, p, 1, ENC_NA);
    p += 1;
    if (lcid == LC_PAD)
      l = e ? 0 : -1;
    else if (lcid <= 10)
      {
      if (!e)
        l = -1;
      else if (p >= len)
        goto bad;
      else if (tvb_get_uint8(tvb, p) & 0x80)
        {
        if (p + 1 >= len)
          goto bad;
        l = tvb_get_ntohs(tvb, p) & 0x7fff;
        proto_tree_add_item(h, hf_mac_format, tvb, p, 1, ENC_NA);
        proto_tree_add_uint(h, hf_mac_length, tvb, p, 2, l);
        p += 2;
        }
      else
        {
        l = tvb_get_uint8(tvb, p);
        proto_tree_add_item(h, hf_mac_format, tvb, p, 1, ENC_NA);
        proto_tree_add_uint(h, hf_mac_length, tvb, p, 1, l);
        p += 1;
        }
      }
    else if ((l = ce_len(c->ul, lcid)) < 0)
      goto bad;
    proto_item_set_len(hi, p - s);
    lc[ne] = lcid;
    ln[ne++] = l;
    }
  for (i = 0; i < ne; i++)
    {
    l = ln[i];
    if (l < 0)
      l = (lc[i] == LC_PAD) ? 0 : len - p - tot;
    if ((l < 0) || (p + tot + l > len))
      goto bad;
    if ((lc[i] <= 10) && l)
      dissect_rlc(c, tvb_new_subset_length(tvb, p + tot, l), t, lc[i]);
    else if (lc[i] != LC_PAD)
      dissect_ce(c, tvb, p + tot, l, lc[i], t);
    tot += l;
    }
  if (p + tot < len)
    proto_tree_add_uint(t, hf_mac_padding, tvb, p + tot, len - p - tot,
                        len - p - tot);
  return;
bad:
  proto_tree_add_item(t, hf_mac_bad, tvb, 0, len, ENC_NA);
}

/* TS 36.321 6.1.5: E T RAPID subheaders, then TA, the grant, TC-RNTI */
static void dissect_rar(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), p = 0, n = 0, k, b, rapid[64];
  uint32_t g;
  proto_item *it, *gi;
  proto_tree *t, *r, *gt;
  it = proto_tree_add_item(tree, proto_mac, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", Random Access Response");
  t = proto_item_add_subtree(it, ett_mac);
  while ((p < len) && (n < 64))
    {
    b = tvb_get_uint8(tvb, p);
    proto_tree_add_item(t, hf_rar_ext, tvb, p, 1, ENC_NA);
    proto_tree_add_item(t, hf_rar_type, tvb, p, 1, ENC_NA);
    proto_tree_add_item(t, hf_rar_rapid, tvb, p, 1, ENC_NA);
    rapid[n++] = b & 0x3f;
    p += 1;
    if (!(b & 0x80))
      break;
    }
  for (k = 0; (k < n) && (p + 6 <= len); k++, p += 6)
    {
    r = proto_tree_add_subtree_format(t, tvb, p, 6, ett_rar, NULL,
          "RAR, RAPID %d, TC-RNTI 0x%04x", rapid[k],
          tvb_get_ntohs(tvb, p + 4));
    proto_tree_add_item(r, hf_rar_ta, tvb, p, 2, ENC_BIG_ENDIAN);
    gi = proto_tree_add_item(r, hf_rar_grant, tvb, p + 1, 3, ENC_BIG_ENDIAN);
    gt = proto_item_add_subtree(gi, ett_grant);
    g = tvb_get_ntoh24(tvb, p + 1) & 0xfffff;
    proto_tree_add_uint(gt, hf_rar_hop, tvb, p + 1, 1, (g >> 19) & 1);
    proto_tree_add_uint(gt, hf_rar_riv, tvb, p + 1, 2, (g >> 9) & 0x3ff);
    proto_tree_add_uint(gt, hf_rar_mcs, tvb, p + 2, 2, (g >> 5) & 0xf);
    proto_tree_add_uint(gt, hf_rar_tpc, tvb, p + 3, 1, (g >> 2) & 7);
    proto_tree_add_uint(gt, hf_rar_delay, tvb, p + 3, 1, (g >> 1) & 1);
    proto_tree_add_uint(gt, hf_rar_csi, tvb, p + 3, 1, g & 1);
    proto_tree_add_item(r, hf_rar_tcrnti, tvb, p + 4, 2, ENC_BIG_ENDIAN);
    info_add(c, wmem_strdup_printf(wmem_packet_scope(), "RAR %d>0x%04x",
                                   rapid[k], tvb_get_ntohs(tvb, p + 4)));
    }
}

/* ------------------------------------------------------------ s1, gtp */

static void dissect_s1(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), kind, dl, ded;
  proto_item *it;
  proto_tree *t;
  tvbuff_t *d;
  if (len < 16)
    return;
  kind = tvb_get_uint8(tvb, 0);
  it = proto_tree_add_item(tree, proto_s1, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", %s", val_to_str_const(kind, s1_vals, "?"));
  t = proto_item_add_subtree(it, ett_s1);
  proto_tree_add_item(t, hf_s1_kind, tvb, 0, 1, ENC_NA);
  proto_tree_add_string(t, hf_s1_enb, tvb, 1, 1,
                        cell_station(tvb_get_uint8(tvb, 1)));
  if (s1_x2(kind))
    proto_tree_add_string(t, hf_s1_peer, tvb, 2, 1,
                          cell_station(tvb_get_uint8(tvb, 2)));
  proto_tree_add_item(t, hf_s1_ue, tvb, 3, 1, ENC_NA);
  dl = len - 16;
  d = tvb_new_subset_remaining(tvb, 16);
  switch (kind)
    {
    case s1_initial_ue:
    case s1_ul_nas:
      if (dl)
        dissect_nas(c, d, t, 1);
      break;
    case s1_dl_nas:
      if (dl)
        dissect_nas(c, d, t, 0);
      break;
    case s1_ctx_setup:
      ded = tvb_get_ntohl(tvb, 8) ? 4 : 0;
      proto_tree_add_item(t, hf_s1_nas, tvb, 7, 1, ENC_NA);
      proto_tree_add_item(t, hf_s1_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (dl >= 32)
        proto_tree_add_item(t, hf_s1_kenb, tvb, 16, 32, ENC_NA);
      if (ded && (dl >= 36))
        {
        proto_tree_add_item(t, hf_s1_qci, tvb, 11, 1, ENC_NA);
        proto_tree_add_item(t, hf_s1_teid2, tvb, 48, 4, ENC_BIG_ENDIAN);
        }
      if (dl > 32 + ded)
        dissect_nas(c, tvb_new_subset_remaining(tvb, 48 + ded), t, 0);
      break;
    case s1_ctx_setup_resp:
    case s1_path_switch:
      proto_tree_add_item(t, hf_s1_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (tvb_get_ntohl(tvb, 8))
        proto_tree_add_item(t, hf_s1_teid2, tvb, 8, 4, ENC_BIG_ENDIAN);
      break;
    case s1_erab_setup:
      proto_tree_add_item(t, hf_s1_qci, tvb, 7, 1, ENC_NA);
      proto_tree_add_item(t, hf_s1_teid2, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (dl)
        dissect_nas(c, d, t, 0);
      break;
    case s1_erab_setup_resp:
      proto_tree_add_item(t, hf_s1_teid2, tvb, 12, 4, ENC_BIG_ENDIAN);
      break;
    case s1_release_req:
      proto_tree_add_item(t, hf_s1_cause, tvb, 4, 4, ENC_BIG_ENDIAN);
      break;
    case s1_release_cmd:
      proto_tree_add_item(t, hf_s1_detach, tvb, 7, 1, ENC_NA);
      break;
    case x2_ho_req:
      if (dl >= 32)
        proto_tree_add_item(t, hf_s1_kenb, tvb, 16, 32, ENC_NA);
      if (tvb_get_ntohl(tvb, 4))
        {
        proto_tree_add_item(t, hf_s1_qci, tvb, 7, 1, ENC_NA);
        proto_tree_add_item(t, hf_s1_teid2, tvb, 8, 4, ENC_BIG_ENDIAN);
        }
      break;
    case x2_ho_ack:
      flows_reset(c, c->enb);
      proto_tree_add_item(t, hf_s1_rnti, tvb, 6, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(t, hf_s1_preamble, tvb, 11, 1, ENC_NA);
      break;
    case x2_sn_status:
      proto_tree_add_item(t, hf_s1_dl_count, tvb, 4, 4, ENC_BIG_ENDIAN);
      proto_tree_add_item(t, hf_s1_ul_count, tvb, 8, 4, ENC_BIG_ENDIAN);
      if (dl >= 8)
        {
        proto_tree_add_item(t, hf_s1_dl_count2, tvb, 16, 4, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_s1_ul_count2, tvb, 20, 4, ENC_BIG_ENDIAN);
        }
      break;
    case x2_fwd:
      proto_tree_add_boolean(t, hf_s1_ded, tvb, 4, 4,
                             tvb_get_ntohl(tvb, 4) != 0);
      if (dl)
        pdu_ip(c, d, t);
      break;
    case x2_sgnb_add:
      proto_tree_add_item(t, hf_s1_scg_count, tvb, 7, 1, ENC_NA);
      proto_tree_add_item(t, hf_s1_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (dl >= 32)
        proto_tree_add_item(t, hf_s1_skgnb, tvb, 16, 32, ENC_NA);
      break;
    case x2_sgnb_add_ack:
      proto_tree_add_item(t, hf_s1_rnti, tvb, 6, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(t, hf_s1_preamble, tvb, 11, 1, ENC_NA);
      proto_tree_add_item(t, hf_s1_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      break;
    case x2_sgnb_release_req:
      proto_tree_add_item(t, hf_s1_sn_cause, tvb, 7, 1, ENC_NA);
      break;
    case s1_erab_mod:
    case s1_erab_mod_cfm:
      proto_tree_add_string(t, hf_s1_down_at, tvb, 7, 1,
                            tvb_get_uint8(tvb, 7) ?
                            cell_station(tvb_get_uint8(tvb, 7)) :
                            "the enb itself");
      if (kind == s1_erab_mod)
        proto_tree_add_item(t, hf_s1_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      break;
    default:
      break;
    }
}

static void dissect_gtp(lte_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb);
  proto_item *it, *fi;
  proto_tree *t, *ft;
  if (len < 8)
    return;
  it = proto_tree_add_item(tree, proto_gtp, tvb, 0, 8, ENC_NA);
  t = proto_item_add_subtree(it, ett_gtp);
  fi = proto_tree_add_item(t, hf_gtp_flags, tvb, 0, 1, ENC_NA);
  ft = proto_item_add_subtree(fi, ett_gtp);
  proto_tree_add_item(ft, hf_gtp_version, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(ft, hf_gtp_pt, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_gtp_type, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(t, hf_gtp_length, tvb, 2, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_gtp_teid, tvb, 4, 4, ENC_BIG_ENDIAN);
  if (len > 8)
    pdu_ip(c, tvb_new_subset_remaining(tvb, 8), t);
}

/* ------------------------------------------------------------- record */

static const char *proto_name(int kind, int rk, int s1)
{
  switch (kind)
    {
    case sk_dl:
      return (rk == rk_ra) ? "RAR" : (rk == rk_p) ? "PCH" :
             (rk == rk_si) ? "BCCH" : "DL-SCH";
    case sk_ul:
      return "UL-SCH";
    case sk_prach:
      return "PRACH";
    case sk_pucch:
      return "PUCCH";
    case sk_s1:
      return (s1 == x2_fwd) ? "X2-U" : s1_x2(s1) ? "X2AP" : "S1AP";
    default:
      return "GTP-U";
    }
}

/* the s1 messages of the cell to the mme */
static int s1_up(int k)
{
  return (k == s1_initial_ue) || (k == s1_ul_nas) ||
         (k == s1_ctx_setup_resp) || (k == s1_release_req) ||
         (k == s1_release_complete) || (k == s1_path_switch) ||
         (k == s1_erab_setup_resp) || (k == s1_erab_mod);
}

static int dissect_lte(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                       void *data)
{
  proto_item *it;
  proto_tree *t;
  lte_ctx_t c;
  tvbuff_t *pl;
  int kind, verdict, enb, ue, rnti, rk, flags, known, s1 = 0;
  uint32_t extra;
  double sinr;
  const char *src, *dst, *what, *sum, *v;
  (void) data;
  if ((tvb_captured_length(tvb) >= LTE_HDR) &&
      (tvb_get_uint8(tvb, 0) == NR_MAGIC) && nr_handle)
    {
    /* the air of an en-gnb: an nr record, its rows NR */
    call_dissector(nr_handle, tvb, pinfo, tree);
    col_set_writable(pinfo->cinfo, COL_PROTOCOL, true);
    col_prepend_fstr(pinfo->cinfo, COL_PROTOCOL, "NR ");
    col_set_writable(pinfo->cinfo, COL_PROTOCOL, false);
    return tvb_captured_length(tvb);
    }
  if ((tvb_captured_length(tvb) < LTE_HDR) ||
      (tvb_get_uint8(tvb, 0) != LTE_MAGIC))
    return 0;
  kind = tvb_get_uint8(tvb, 2);
  verdict = tvb_get_uint8(tvb, 3);
  enb = tvb_get_uint8(tvb, 4);
  ue = tvb_get_uint8(tvb, 5);
  rnti = tvb_get_ntohs(tvb, 6);
  flags = tvb_get_uint8(tvb, 13);
  sinr = centi_db(tvb, 14, &known);
  extra = tvb_get_ntohl(tvb, 24);
  rk = (kind == sk_dl) ? ((flags >> 1) & 7) : 0;
  if ((kind == sk_s1) && (tvb_reported_length(tvb) > LTE_HDR))
    s1 = tvb_get_uint8(tvb, LTE_HDR);
  v = val_to_str_const(verdict, verdict_short, "?");
  src = cell_station(enb);
  dst = ue ? station("ue", ue) : "all";
  switch (kind)
    {
    case sk_dl:
      if ((rk == rk_c) || (rk == rk_tc))
        what = wmem_strdup_printf(wmem_packet_scope(),
                 "%s 0x%04x h%d tx%d mcs%d %dprb %ub%s %s%s",
                 val_to_str_const(rk, rk_vals, "?"), rnti,
                 tvb_get_uint8(tvb, 8), tvb_get_uint8(tvb, 9),
                 tvb_get_uint8(tvb, 10), tvb_get_uint8(tvb, 11),
                 tvb_get_ntohl(tvb, 20), (flags & 0x10) ? " rank2" : "",
                 known ? wmem_strdup_printf(wmem_packet_scope(),
                                            "sinr %.2f dB ", sinr) : "", v);
      else
        what = wmem_strdup_printf(wmem_packet_scope(), "%s mcs%d %dprb %ub",
                 val_to_str_const(rk, rk_vals, "?"), tvb_get_uint8(tvb, 10),
                 tvb_get_uint8(tvb, 11), tvb_get_ntohl(tvb, 20));
      if (extra == 1)
        what = wmem_strdup_printf(wmem_packet_scope(), "%s dup", what);
      break;
    case sk_ul:
      src = station("ue", ue);
      dst = station("enb", enb);
      what = wmem_strdup_printf(wmem_packet_scope(),
               "RNTI 0x%04x h%d tx%d mcs%d %dprb %ub %s%s", rnti,
               tvb_get_uint8(tvb, 8), tvb_get_uint8(tvb, 9),
               tvb_get_uint8(tvb, 10), tvb_get_uint8(tvb, 11),
               tvb_get_ntohl(tvb, 20),
               known ? wmem_strdup_printf(wmem_packet_scope(),
                                          "sinr %.2f dB ", sinr) : "", v);
      break;
    case sk_prach:
      src = station("ue", ue);
      dst = station("enb", enb);
      what = wmem_strdup_printf(wmem_packet_scope(), "preamble %u %s%s",
               extra, known ? wmem_strdup_printf(wmem_packet_scope(),
                                                 "snr %.2f dB ", sinr) : "",
               v);
      break;
    case sk_pucch:
      src = station("ue", ue);
      dst = station("enb", enb);
      what = wmem_strdup_printf(wmem_packet_scope(), "%s %s%s",
               (flags == 1) ? wmem_strdup_printf(wmem_packet_scope(),
                                                 "CQI %u", extra) : "SR",
               known ? wmem_strdup_printf(wmem_packet_scope(),
                                          "snr %.2f dB ", sinr) : "", v);
      break;
    case sk_s1:
      if (s1_x2(s1))
        dst = cell_station((int) extra);
      else if (s1_up(s1))
        dst = "mme";
      else
        {
        dst = src;
        src = "mme";
        }
      what = val_to_str_const(s1, s1_vals, "?");
      break;
    case sk_gtpu:
      if (flags & 1)
        {
        dst = src;
        src = "sgw";
        }
      else
        dst = "sgw";
      what = wmem_strdup_printf(wmem_packet_scope(), "teid 0x%08x", extra);
      break;
    default:
      what = "?";
      break;
    }
  col_set_str(pinfo->cinfo, COL_PROTOCOL, proto_name(kind, rk, s1));
  set_address(&pinfo->src, AT_STRINGZ, (int) strlen(src) + 1, src);
  set_address(&pinfo->dst, AT_STRINGZ, (int) strlen(dst) + 1, dst);
  sum = wmem_strdup_printf(wmem_packet_scope(), "%s %s>%s", what, src, dst);
  col_add_str(pinfo->cinfo, COL_INFO, sum);
  it = proto_tree_add_protocol_format(tree, proto_lte, tvb, 0, LTE_HDR,
                                      "Cloonix LTE, %s", sum);
  t = proto_item_add_subtree(it, ett_lte);
  proto_tree_add_item(t, hf_kind, tvb, 2, 1, ENC_NA);
  proto_tree_add_item(t, hf_verdict, tvb, 3, 1, ENC_NA);
  proto_tree_add_item(t, hf_enb, tvb, 4, 1, ENC_NA);
  if (ue)
    proto_tree_add_item(t, hf_ue, tvb, 5, 1, ENC_NA);
  if ((kind == sk_dl) || (kind == sk_ul) || (kind == sk_pucch))
    proto_tree_add_item(t, hf_rnti, tvb, 6, 2, ENC_BIG_ENDIAN);
  if (kind == sk_dl)
    {
    proto_tree_add_item(t, hf_rk, tvb, 13, 1, ENC_NA);
    if ((rk == rk_c) || (rk == rk_tc))
      {
      proto_tree_add_item(t, hf_ndi, tvb, 13, 1, ENC_NA);
      proto_tree_add_item(t, hf_rank2, tvb, 13, 1, ENC_NA);
      proto_tree_add_item(t, hf_dup, tvb, 24, 4, ENC_BIG_ENDIAN);
      }
    }
  if ((kind == sk_dl) || (kind == sk_ul))
    {
    proto_tree_add_item(t, hf_harq, tvb, 8, 1, ENC_NA);
    proto_tree_add_item(t, hf_ntx, tvb, 9, 1, ENC_NA);
    proto_tree_add_item(t, hf_mcs, tvb, 10, 1, ENC_NA);
    proto_tree_add_item(t, hf_nprb, tvb, 11, 1, ENC_NA);
    proto_tree_add_item(t, hf_prb0, tvb, 12, 1, ENC_NA);
    proto_tree_add_item(t, hf_tbs, tvb, 20, 4, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_cipher, tvb, 19, 1, ENC_NA);
    }
  if (kind == sk_pucch)
    {
    proto_tree_add_item(t, hf_pucch, tvb, 13, 1, ENC_NA);
    if (flags == 1)
      proto_tree_add_item(t, hf_cqi, tvb, 24, 4, ENC_BIG_ENDIAN);
    }
  if (kind == sk_prach)
    proto_tree_add_item(t, hf_preamble, tvb, 24, 4, ENC_BIG_ENDIAN);
  if ((kind == sk_s1) && s1_x2(s1))
    proto_tree_add_item(t, hf_peer, tvb, 24, 4, ENC_BIG_ENDIAN);
  if (kind == sk_gtpu)
    proto_tree_add_item(t, hf_down, tvb, 13, 1, ENC_NA);
  if (known)
    proto_tree_add_double(t, hf_sinr, tvb, 14, 2, sinr);
  proto_tree_add_item(t, hf_sfn, tvb, 16, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_sf, tvb, 18, 1, ENC_NA);
  proto_tree_add_item(t, hf_tti, tvb, 28, 4, ENC_BIG_ENDIAN);
  if (tvb_reported_length(tvb) <= LTE_HDR)
    return tvb_captured_length(tvb);
  pl = tvb_new_subset_remaining(tvb, LTE_HDR);
  memset(&c, 0, sizeof(c));
  c.pinfo = pinfo;
  c.top = tree;
  c.kind = kind;
  c.ul = (kind == sk_ul);
  c.enb = enb;
  c.ue = ue;
  c.decoded = (verdict == vd_ok) && !((kind == sk_dl) && (extra == 1));
  c.cipher = tvb_get_uint8(tvb, 19);
  c.tti = tvb_get_ntohl(tvb, 28);
  /* the packets inside fill the info after the summary, not the protocol */
  col_set_writable(pinfo->cinfo, COL_PROTOCOL, false);
  if ((kind == sk_dl) && (rk == rk_ra))
    dissect_rar(&c, pl, tree);
  else if ((kind == sk_dl) && (rk == rk_si))
    dissect_si(&c, pl, tree);
  else if ((kind == sk_dl) && (rk == rk_p))
    dissect_rrc(&c, pl, tree);
  else if ((kind == sk_dl) || (kind == sk_ul))
    dissect_mac(&c, pl, tree);
  else if (kind == sk_s1)
    dissect_s1(&c, pl, tree);
  else if (kind == sk_gtpu)
    dissect_gtp(&c, pl, tree);
  else
    call_dissector(data_handle, pl, pinfo, tree);
  col_set_writable(pinfo->cinfo, COL_PROTOCOL, true);
  if ((!c.inner) && c.frags)
    col_append_str(pinfo->cinfo, COL_INFO, " | pieces");
  set_address(&pinfo->src, AT_STRINGZ, (int) strlen(src) + 1, src);
  set_address(&pinfo->dst, AT_STRINGZ, (int) strlen(dst) + 1, dst);
  return tvb_captured_length(tvb);
}

void proto_register_lte(void)
{
  static hf_register_info hf[] = {
    { &hf_kind, { "Kind", "lte.kind", FT_UINT8, BASE_DEC, VALS(kind_vals),
      0x0, NULL, HFILL }},
    { &hf_verdict, { "Verdict", "lte.verdict", FT_UINT8, BASE_DEC,
      VALS(verdict_vals), 0x0, NULL, HFILL }},
    { &hf_enb, { "Cell", "lte.enb", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ue, { "UE", "lte.ue", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_rnti, { "RNTI", "lte.rnti", FT_UINT16, BASE_HEX, NULL, 0x0, NULL,
      HFILL }},
    { &hf_harq, { "HARQ process", "lte.harq", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ntx, { "Transmission", "lte.ntx", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_mcs, { "MCS", "lte.mcs", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nprb, { "PRBs", "lte.nprb", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_prb0, { "First PRB", "lte.prb0", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rk, { "RNTI kind", "lte.rnti_kind", FT_UINT8, BASE_DEC,
      VALS(rk_vals), 0x0e, NULL, HFILL }},
    { &hf_ndi, { "NDI", "lte.ndi", FT_BOOLEAN, 8, NULL, 0x01, NULL, HFILL }},
    { &hf_rank2, { "Rank 2", "lte.rank2", FT_BOOLEAN, 8, NULL, 0x10,
      NULL, HFILL }},
    { &hf_pucch, { "Control", "lte.pucch", FT_UINT8, BASE_DEC,
      VALS(pucch_vals), 0x0, NULL, HFILL }},
    { &hf_down, { "Downlink", "lte.down", FT_BOOLEAN, 8, NULL, 0x01,
      NULL, HFILL }},
    { &hf_sinr, { "SINR", "lte.sinr", FT_DOUBLE, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sfn, { "SFN", "lte.sfn", FT_UINT16, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_sf, { "Subframe", "lte.sf", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_cipher, { "Ciphered", "lte.ciphered", FT_UINT8, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_tbs, { "TBS", "lte.tbs", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_dup, { "Duplicate", "lte.dup", FT_BOOLEAN, 32, NULL, 0x1,
      NULL, HFILL }},
    { &hf_preamble, { "Preamble", "lte.preamble", FT_UINT32, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_cqi, { "CQI", "lte.cqi", FT_UINT32, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_peer, { "Peer cell", "lte.peer", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_tti, { "TTI", "lte.tti", FT_UINT32, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_sdu_len, { "IP packet length", "lte.ip_len", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_mac[] = {
    { &hf_mac_dl_lcid, { "LCID", "mac-lte.dlsch.lcid", FT_UINT8, BASE_DEC,
      VALS(dl_lcid_vals), 0x1f, NULL, HFILL }},
    { &hf_mac_ul_lcid, { "LCID", "mac-lte.ulsch.lcid", FT_UINT8, BASE_DEC,
      VALS(ul_lcid_vals), 0x1f, NULL, HFILL }},
    { &hf_mac_ext, { "Extension", "mac-lte.sch.extended", FT_UINT8,
      BASE_DEC, NULL, 0x20, NULL, HFILL }},
    { &hf_mac_format, { "Format", "mac-lte.sch.format", FT_UINT8, BASE_DEC,
      NULL, 0x80, NULL, HFILL }},
    { &hf_mac_length, { "Length", "mac-lte.sch.length", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_mac_crnti, { "C-RNTI", "mac-lte.control.crnti", FT_UINT16,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_cr, { "UE Contention Resolution Identity",
      "mac-lte.control.ue-contention-resolution.identity", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_tag, { "TAG Id", "mac-lte.control.timing-advance.group-id",
      FT_UINT8, BASE_DEC, NULL, 0xc0, NULL, HFILL }},
    { &hf_mac_ta, { "Timing Advance", "mac-lte.control.timing-advance.command",
      FT_UINT8, BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_mac_lcg, { "LCG", "mac-lte.control.bsr.lcg-id", FT_UINT8,
      BASE_DEC, NULL, 0xc0, NULL, HFILL }},
    { &hf_mac_bs, { "Buffer Size", "mac-lte.control.bsr.buffer-size",
      FT_UINT8, BASE_DEC, NULL, 0x3f, NULL,
      HFILL }},
    { &hf_mac_lbs, { "Buffer Size", "mac-lte.control.long-bsr.buffer-size",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_mac_phr, { "Power Headroom", "mac-lte.control.power-headroom.level",
      FT_UINT8, BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_mac_padding, { "Padding", "mac-lte.padding-length", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_bad, { "Subheaders that do not hold", "mac-lte.bad", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_ext, { "Extension", "mac-lte.rar.extension", FT_UINT8,
      BASE_DEC, NULL, 0x80, NULL, HFILL }},
    { &hf_rar_type, { "Type", "mac-lte.rar.type", FT_UINT8, BASE_DEC, NULL,
      0x40, NULL, HFILL }},
    { &hf_rar_rapid, { "RAPID", "mac-lte.rar.rapid", FT_UINT8, BASE_DEC,
      NULL, 0x3f, NULL, HFILL }},
    { &hf_rar_ta, { "Timing Advance", "mac-lte.rar.ta", FT_UINT16, BASE_DEC,
      NULL, 0x7ff0, NULL, HFILL }},
    { &hf_rar_grant, { "UL Grant", "mac-lte.rar.ul-grant", FT_UINT24,
      BASE_HEX, NULL, 0x0fffff, NULL, HFILL }},
    { &hf_rar_hop, { "Hopping", "mac-lte.rar.ul-grant.hopping", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_riv, { "RIV", "mac-lte.rar.ul-grant.fsrba", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_rar_mcs, { "MCS", "mac-lte.rar.ul-grant.tmcs", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rar_tpc, { "TPC", "mac-lte.rar.ul-grant.tcsp", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rar_delay, { "UL Delay", "mac-lte.rar.ul-grant.ul-delay",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_csi, { "CSI Request", "mac-lte.rar.ul-grant.cqi-request",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_tcrnti, { "Temporary C-RNTI", "mac-lte.rar.temporary-crnti",
      FT_UINT16, BASE_HEX, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_rlc[] = {
    { &hf_rlc_dc, { "Frame type", "rlc-lte.am.frame-type", FT_UINT8,
      BASE_DEC, VALS(dc_vals), 0x80, NULL, HFILL }},
    { &hf_rlc_rf, { "Re-segmentation Flag", "rlc-lte.am.rf", FT_UINT8,
      BASE_DEC, NULL, 0x40, NULL, HFILL }},
    { &hf_rlc_p, { "Polling Bit", "rlc-lte.am.p", FT_UINT8, BASE_DEC, NULL,
      0x20, NULL, HFILL }},
    { &hf_rlc_fi, { "Framing Info", "rlc-lte.am.fi", FT_UINT8, BASE_DEC,
      VALS(fi_vals), 0x18, NULL, HFILL }},
    { &hf_rlc_e, { "Extension", "rlc-lte.am.e", FT_UINT8, BASE_DEC, NULL,
      0x04, NULL, HFILL }},
    { &hf_rlc_sn, { "Sequence Number", "rlc-lte.am.fixed.sn", FT_UINT16,
      BASE_DEC, NULL, 0x03ff, NULL, HFILL }},
    { &hf_rlc_lsf, { "Last Segment Flag", "rlc-lte.am.segment.lsf",
      FT_UINT16, BASE_DEC, NULL, 0x8000, NULL, HFILL }},
    { &hf_rlc_so, { "Segment Offset", "rlc-lte.am.segment.offset",
      FT_UINT16, BASE_DEC, NULL, 0x7fff, NULL, HFILL }},
    { &hf_rlc_li_e, { "Extension", "rlc-lte.extension.e", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_li, { "Length Indicator", "rlc-lte.extension.li", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_cpt, { "Control PDU Type", "rlc-lte.am.cpt", FT_UINT8,
      BASE_DEC, NULL, 0x70, NULL, HFILL }},
    { &hf_rlc_ack, { "ACK Sequence Number", "rlc-lte.am.ack-sn", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_nack, { "NACK Sequence Number", "rlc-lte.am.nack-sn",
      FT_UINT16, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_e1, { "Extension 1", "rlc-lte.am.e1", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rlc_e2, { "Extension 2", "rlc-lte.am.e2", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rlc_so_start, { "SO start", "rlc-lte.am.so-start", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_so_end, { "SO end", "rlc-lte.am.so-end", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_data, { "Data", "rlc-lte.am.data", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_rlc_bad, { "A header that does not hold", "rlc-lte.bad", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_dup, { "Duplicate", "rlc-lte.am.duplicate", FT_BOOLEAN,
      BASE_NONE, NULL, 0x0, NULL,
      HFILL }},
  };
  static hf_register_info hf_pdcp[] = {
    { &hf_pdcp_sn, { "Sequence Number", "pdcp-lte.seq_num", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_pdcp_mac, { "MAC-I", "pdcp-lte.mac", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_pdcp_dc, { "PDU Type", "pdcp-lte.pdu-type", FT_UINT8, BASE_DEC,
      VALS(dc_vals), 0x80, NULL, HFILL }},
    { &hf_pdcp_ciphered, { "Ciphered data", "pdcp-lte.ciphered", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_rrc[] = {
    { &hf_rrc_type, { "Message", "lterrc.type", FT_UINT8, BASE_DEC,
      VALS(rrc_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_tid, { "Transaction", "lterrc.tid", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_stmsi, { "S-TMSI", "lterrc.s_tmsi", FT_BOOLEAN, 8, NULL, 0x10,
      NULL, HFILL }},
    { &hf_rrc_cause, { "Establishment cause", "lterrc.cause", FT_UINT8,
      BASE_DEC, VALS(est_vals), 0x0f, NULL, HFILL }},
    { &hf_rrc_ue_id, { "UE identity", "lterrc.ue_id", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_eea, { "Ciphering", "lterrc.eea", FT_UINT8, BASE_DEC,
      VALS(eea_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_eia, { "Integrity", "lterrc.eia", FT_UINT8, BASE_DEC,
      VALS(eia_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_cat, { "UE category", "lterrc.category", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_drb, { "DRB setup", "lterrc.reconf.drb", FT_BOOLEAN, 8, NULL,
      0x01, NULL, HFILL }},
    { &hf_rrc_meas, { "Measurement config", "lterrc.reconf.meas",
      FT_BOOLEAN, 8, NULL, 0x02, NULL, HFILL }},
    { &hf_rrc_mob, { "Mobility control", "lterrc.reconf.mobility",
      FT_BOOLEAN, 8, NULL, 0x04, NULL, HFILL }},
    { &hf_rrc_nas, { "Dedicated NAS", "lterrc.reconf.nas", FT_BOOLEAN, 8,
      NULL, 0x08, NULL, HFILL }},
    { &hf_rrc_drb2, { "Dedicated DRB setup", "lterrc.reconf.drb2",
      FT_BOOLEAN, 8, NULL, 0x10, NULL, HFILL }},
    { &hf_rrc_scg, { "nr-SecondaryCellGroupConfig", "lterrc.reconf.scg",
      FT_BOOLEAN, 8, NULL, 0x20, NULL,
      HFILL }},
    { &hf_rrc_scg_rel, { "SCG release", "lterrc.reconf.scg_release",
      FT_BOOLEAN, 8, NULL, 0x40, NULL, HFILL }},
    { &hf_rrc_b1, { "Measurement of B1, NR", "lterrc.reconf.b1",
      FT_BOOLEAN, 8, NULL, 0x80, NULL, HFILL }},
    { &hf_rrc_b1_thr, { "B1 threshold", "lterrc.b1_threshold", FT_INT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_gnb, { "gNB", "lterrc.gnb", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_scg_count, { "SCG counter", "lterrc.scg_count", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_nr_rsrp, { "NR RSRP", "lterrc.nr_rsrp", FT_DOUBLE, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_scg_cause, { "Failure type", "lterrc.scg_failure",
      FT_UINT8, BASE_DEC, VALS(scg_cause_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_qci, { "QCI of the dedicated DRB", "lterrc.qci", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_target, { "Target cell", "lterrc.target", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_rnti, { "New C-RNTI", "lterrc.new_rnti", FT_UINT16, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_preamble, { "Dedicated preamble", "lterrc.preamble",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_a3, { "A3 offset", "lterrc.a3", FT_DOUBLE, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_hyst, { "Hysteresis", "lterrc.hyst", FT_DOUBLE, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_ttt, { "Time to trigger", "lterrc.ttt", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_rel, { "Release cause", "lterrc.release_cause", FT_UINT8,
      BASE_DEC, VALS(rel_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_srsrp, { "Serving RSRP", "lterrc.serving_rsrp", FT_DOUBLE,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_ncell, { "Neighbour cell", "lterrc.neighbour", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_nrsrp, { "Neighbour RSRP", "lterrc.neighbour_rsrp", FT_DOUBLE,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_records, { "Paging records", "lterrc.paging_records",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_mtmsi, { "M-TMSI", "lterrc.m_tmsi", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_si, { "System information", "lterrc.si", FT_UINT8, BASE_DEC,
      VALS(si_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_mcc, { "MCC", "lterrc.mcc", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_mnc, { "MNC", "lterrc.mnc", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_tac, { "TAC", "lterrc.tac", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_cell, { "Cell identity", "lterrc.cell_id", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_pci, { "PCI", "lterrc.pci", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_earfcn, { "EARFCN", "lterrc.earfcn", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_tdd_sa, { "subframeAssignment", "lterrc.tdd.sa", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_tdd_ssp, { "specialSubframePatterns", "lterrc.tdd.ssp",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_nas[] = {
    { &hf_nas_sht, { "Security header type", "nas-eps.security_header_type",
      FT_UINT8, BASE_DEC, VALS(sht_vals), 0xf0, NULL, HFILL }},
    { &hf_nas_pd, { "Protocol discriminator", "nas-eps.pd", FT_UINT8,
      BASE_DEC, VALS(pd_vals), 0x0f, NULL, HFILL }},
    { &hf_nas_mac, { "Message authentication code", "nas-eps.msg_auth_code",
      FT_UINT32, BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_seq, { "Sequence number", "nas-eps.seq_no", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_emm, { "NAS EPS Mobility Management Message Type",
      "nas-eps.nas_msg_emm_type", FT_UINT8, BASE_HEX, VALS(emm_vals), 0x0,
      NULL, HFILL }},
    { &hf_nas_esm, { "NAS EPS session management messages",
      "nas-eps.nas_msg_esm_type", FT_UINT8, BASE_HEX, VALS(esm_vals), 0x0,
      NULL, HFILL }},
    { &hf_nas_ksi, { "NAS key set identifier", "nas-eps.emm.nas_key_set_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_att_type, { "EPS attach type", "nas-eps.emm.eps_att_type",
      FT_UINT8, BASE_DEC, VALS(att_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_att_res, { "Attach result", "nas-eps.emm.EPS_attach_result",
      FT_UINT8, BASE_DEC, VALS(att_res_vals), 0x07, NULL, HFILL }},
    { &hf_nas_imsi, { "IMSI", "nas-eps.emm.imsi", FT_STRING, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_mtmsi, { "M-TMSI", "nas-eps.emm.m_tmsi", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mmegi, { "MME Group ID", "nas-eps.emm.mme_grp_id", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mmec, { "MME Code", "nas-eps.emm.mme_code", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mcc, { "MCC", "nas-eps.emm.mcc", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_mnc, { "MNC", "nas-eps.emm.mnc", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_tac, { "Tracking area code", "nas-eps.emm.tai_tac", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_cause, { "EMM cause", "nas-eps.emm.cause", FT_UINT8, BASE_DEC,
      VALS(emm_cause_vals), 0x0, NULL, HFILL }},
    { &hf_nas_toc, { "Type of ciphering algorithm", "nas-eps.emm.toc",
      FT_UINT8, BASE_DEC, VALS(eea_vals), 0x70, NULL, HFILL }},
    { &hf_nas_toi, { "Type of integrity protection algorithm",
      "nas-eps.emm.toi", FT_UINT8, BASE_DEC, VALS(eia_vals), 0x07, NULL,
      HFILL }},
    { &hf_nas_rand, { "RAND", "nas-eps.emm.rand", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_autn, { "AUTN", "nas-eps.emm.autn", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_res, { "RES", "nas-eps.emm.res", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_auts, { "AUTS", "nas-eps.emm.auts", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_cap, { "UE network capability", "nas-eps.emm.ue_net_cap",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_sec_cap, { "Replayed UE security capabilities",
      "nas-eps.emm.replayed_ue_sec_cap", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_nas_t3412, { "T3412", "nas-eps.emm.t3412", FT_UINT8, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_det_type, { "Detach type", "nas-eps.emm.detach_type",
      FT_UINT8, BASE_DEC, VALS(det_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_switch_off, { "Switch off", "nas-eps.emm.switch_off",
      FT_BOOLEAN, 8, NULL, 0x08, NULL, HFILL }},
    { &hf_nas_short_mac, { "Short MAC", "nas-eps.emm.short_mac", FT_UINT16,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_short_seq, { "Sequence number (short)",
      "nas-eps.emm.seq_no_short", FT_UINT8, BASE_DEC, NULL, 0x1f, NULL,
      HFILL }},
    { &hf_nas_ebi, { "EPS bearer identity", "nas-eps.bearer_id", FT_UINT8,
      BASE_DEC, NULL, 0xf0, NULL, HFILL }},
    { &hf_nas_pti, { "Procedure transaction identity",
      "nas-eps.esm.proc_trans_id", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_pdn_type, { "PDN type", "nas-eps.esm.pdn_type", FT_UINT8,
      BASE_DEC, VALS(pdn_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_pdn_req, { "PDN type", "nas-eps.esm.pdn_type", FT_UINT8,
      BASE_DEC, VALS(pdn_type_vals), 0x70, NULL, HFILL }},
    { &hf_nas_req_type, { "Request type", "nas-eps.esm.request_type",
      FT_UINT8, BASE_DEC, VALS(req_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_apn, { "APN", "nas-eps.esm.apn", FT_STRING, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_qci, { "QCI", "nas-eps.esm.qci", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_lbi, { "Linked EPS bearer identity", "nas-eps.esm.linked_bi",
      FT_UINT8, BASE_DEC, NULL, 0x0f, NULL, HFILL }},
    { &hf_nas_mbr_ul, { "Maximum bit rate for uplink", "nas-eps.esm.mbr_ul",
      FT_UINT32, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mbr_dl, { "Maximum bit rate for downlink",
      "nas-eps.esm.mbr_dl", FT_UINT32, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_gbr_ul, { "Guaranteed bit rate for uplink",
      "nas-eps.esm.gbr_ul", FT_UINT32, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_gbr_dl, { "Guaranteed bit rate for downlink",
      "nas-eps.esm.gbr_dl", FT_UINT32, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_tft_op, { "TFT operation code", "nas-eps.tft.op_code",
      FT_UINT8, BASE_DEC, VALS(tft_op_vals), 0xe0, NULL, HFILL }},
    { &hf_nas_tft_nb, { "Number of packet filters", "nas-eps.tft.pkt_flt",
      FT_UINT8, BASE_DEC, NULL, 0x0f, NULL, HFILL }},
    { &hf_nas_tft_dir, { "Packet filter direction", "nas-eps.tft.dir",
      FT_UINT8, BASE_DEC, VALS(tft_dir_vals), 0x30, NULL, HFILL }},
    { &hf_nas_tft_id, { "Packet filter identifier", "nas-eps.tft.pkt_flt_id",
      FT_UINT8, BASE_DEC, NULL, 0x0f, NULL, HFILL }},
    { &hf_nas_tft_prec, { "Packet evaluation precedence",
      "nas-eps.tft.eval_prec", FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_tft_proto, { "Protocol identifier", "nas-eps.tft.protocol",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_tft_local, { "Local port range", "nas-eps.tft.local",
      FT_BOOLEAN, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_tft_lo, { "Low port", "nas-eps.tft.port_low", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_tft_hi, { "High port", "nas-eps.tft.port_high", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_ipv4, { "PDN IPv4", "nas-eps.esm.pdn_ipv4", FT_IPv4, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_iid, { "PDN IPv6 interface identifier",
      "nas-eps.esm.pdn_ipv6_if_id", FT_BYTES, SEP_COLON, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_dns, { "DNS server", "nas-eps.esm.dns", FT_IPv4, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_ciphered, { "Ciphered message", "nas-eps.ciphered_msg",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_esm_len, { "ESM message container length",
      "nas-eps.esm_msg_cont_len", FT_UINT16, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
  };
  static hf_register_info hf_s1[] = {
    { &hf_s1_kind, { "Message", "ltes1.kind", FT_UINT8, BASE_DEC,
      VALS(s1_vals), 0x0, NULL, HFILL }},
    { &hf_s1_enb, { "Cell", "ltes1.enb", FT_STRING, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_s1_peer, { "Peer cell", "ltes1.peer", FT_STRING, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_s1_ue, { "UE", "ltes1.ue", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_s1_teid, { "TEID", "ltes1.teid", FT_UINT32, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_s1_cause, { "Cause", "ltes1.cause", FT_UINT32, BASE_DEC,
      VALS(s1_cause_vals), 0x0, NULL, HFILL }},
    { &hf_s1_detach, { "Detach", "ltes1.detach", FT_BOOLEAN, 8, NULL, 0x01,
      NULL, HFILL }},
    { &hf_s1_nas, { "With an attach accept", "ltes1.with_nas", FT_BOOLEAN,
      8, NULL, 0x01, NULL, HFILL }},
    { &hf_s1_rnti, { "C-RNTI in the target", "ltes1.rnti", FT_UINT16,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_preamble, { "Dedicated preamble", "ltes1.preamble", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_dl_count, { "DL COUNT", "ltes1.dl_count", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_s1_ul_count, { "UL COUNT", "ltes1.ul_count", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_s1_dl_count2, { "DL COUNT of the dedicated bearer",
      "ltes1.dl_count2", FT_UINT32, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_ul_count2, { "UL COUNT of the dedicated bearer",
      "ltes1.ul_count2", FT_UINT32, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_qci, { "QCI of the dedicated bearer", "ltes1.qci", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_teid2, { "TEID of the dedicated bearer", "ltes1.teid2",
      FT_UINT32, BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_ded, { "Of the dedicated bearer", "ltes1.ded", FT_BOOLEAN,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_kenb, { "KeNB", "ltes1.kenb", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_s1_skgnb, { "S-KgNB", "ltes1.skgnb", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_s1_scg_count, { "SCG counter", "ltes1.scg_count", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_s1_sn_cause, { "Cause", "ltes1.sn_cause", FT_UINT8, BASE_DEC,
      VALS(sn_cause_vals), 0x0, NULL, HFILL }},
    { &hf_s1_down_at, { "Default bearer down at", "ltes1.down_at",
      FT_STRING, BASE_NONE, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_gtp[] = {
    { &hf_gtp_flags, { "Flags", "gtp.flags", FT_UINT8, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_gtp_version, { "Version", "gtp.flags.version", FT_UINT8, BASE_DEC,
      NULL, 0xe0, NULL, HFILL }},
    { &hf_gtp_pt, { "Protocol type", "gtp.flags.payload", FT_UINT8,
      BASE_DEC, NULL, 0x10, NULL, HFILL }},
    { &hf_gtp_type, { "Message Type", "gtp.message", FT_UINT8, BASE_HEX,
      VALS(gtp_type_vals), 0x0, NULL, HFILL }},
    { &hf_gtp_length, { "Length", "gtp.length", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_gtp_teid, { "TEID", "gtp.teid", FT_UINT32, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
  };
  static int *ett[] = {
    &ett_lte, &ett_mac, &ett_subh, &ett_ce, &ett_rar, &ett_grant, &ett_rlc,
    &ett_piece, &ett_status, &ett_pdcp, &ett_rrc, &ett_nas, &ett_nas_ie,
    &ett_s1, &ett_gtp, &ett_sdu,
  };
  proto_lte = proto_register_protocol("Cloonix LTE", "LTE", "lte");
  proto_mac = proto_register_protocol("LTE MAC", "MAC-LTE", "mac-lte");
  proto_rlc = proto_register_protocol("LTE RLC", "RLC-LTE", "rlc-lte");
  proto_pdcp = proto_register_protocol("LTE PDCP", "PDCP-LTE", "pdcp-lte");
  proto_rrc = proto_register_protocol("Cloonix LTE RRC", "LTERRC",
                                      "lterrc");
  proto_nas = proto_register_protocol("Non-Access-Stratum (NAS)PDU",
                                      "NAS-EPS", "nas-eps");
  proto_s1 = proto_register_protocol("Cloonix LTE S1 and X2", "LTES1",
                                     "ltes1");
  proto_gtp = proto_register_protocol("GPRS Tunneling Protocol", "GTP",
                                      "gtp");
  proto_register_field_array(proto_lte, hf, array_length(hf));
  proto_register_field_array(proto_mac, hf_mac, array_length(hf_mac));
  proto_register_field_array(proto_rlc, hf_rlc, array_length(hf_rlc));
  proto_register_field_array(proto_pdcp, hf_pdcp, array_length(hf_pdcp));
  proto_register_field_array(proto_rrc, hf_rrc, array_length(hf_rrc));
  proto_register_field_array(proto_nas, hf_nas, array_length(hf_nas));
  proto_register_field_array(proto_s1, hf_s1, array_length(hf_s1));
  proto_register_field_array(proto_gtp, hf_gtp, array_length(hf_gtp));
  proto_register_subtree_array(ett, array_length(ett));
  g_flows = wmem_map_new_autoreset(wmem_epan_scope(), wmem_file_scope(),
                                   g_int64_hash, g_int64_equal);
  lte_handle = register_dissector("lte", dissect_lte, proto_lte);
}

void proto_reg_handoff_lte(void)
{
  ip_handle = find_dissector_add_dependency("ip", proto_lte);
  ipv6_handle = find_dissector_add_dependency("ipv6", proto_lte);
  data_handle = find_dissector("data");
  nr_handle = find_dissector_add_dependency("nr", proto_lte);
  dissector_add_uint("wtap_encap", WTAP_ENCAP_USER1, lte_handle);
}

/* packet-nr.c
 * The air and the core of a cloonix nr, the 5G item of cloonix-lte,
 * link type 149 (USER2): one record per reception, the cloonix nr header
 * of 32 bytes then the bytes sent: a MAC PDU of TS 38.321 (DL-SCH,
 * UL-SCH, a random access response), its RLC (TS 38.322), its PDCP
 * (TS 38.323) and SDAP (TS 37.324), the rrc of the cloonix nr, the NAS of
 * TS 24.501, a preamble, the uplink control, an ng or xn message of the
 * cloonix nr, a GTP-U packet and its PDU session container (TS 38.415).
 * The SDUs of the RLC are put back whole per bearer and receiver from
 * their segments, the ip packets inside given to the ip dissector. Field
 * names follow the wireshark dissectors where they exist: mac-nr.*,
 * rlc-nr.*, pdcp-nr.*, nas-5gs.*, gtp.*; the gtp ones those of the lte.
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

void proto_register_nr(void);
void proto_reg_handoff_nr(void);

#define NR_HDR 32
#define NR_MAGIC 0x4E
#define NR_SN 4096
#define NR_STALE 4000
#define NR_SEGS 32
#define CIPH_DRB2 0x20
#define CIPH_UM 0x40
/* the drb of en-dc in the capture of an lte: no sdap, its core the epc */
#define CIPH_NOSDAP 0x80
#define KEY_DUP 0x10000

enum { sk_dl = 1, sk_ul, sk_prach, sk_pucch, sk_ng, sk_gtpu };
enum { vd_ok = 0, vd_lost, vd_coll, vd_miss };
enum { rk_c = 0, rk_ra, rk_p, rk_si, rk_tc };
enum { rr_setup = 1, rr_resume,
       rr_request = 16, rr_resume_req,
       rr_dl_info = 32, rr_smc, rr_cap_enq, rr_reconf, rr_release,
       rr_complete = 48, rr_ul_info, rr_smc_complete, rr_cap_info,
       rr_reconf_complete, rr_meas, rr_resume_complete, rr_meas_nr,
       rr_scg_fail,
       rr_paging = 64 };
enum { ng_initial_ue = 1, ng_dl_nas, ng_ul_nas, ng_ctx_setup,
       ng_ctx_setup_resp, ng_release_req, ng_release_cmd,
       ng_release_complete, ng_paging, ng_path_switch, ng_path_switch_ack,
       xn_ho_req, xn_ho_ack, xn_sn_status, xn_release, xn_fwd, ng_gtpu,
       ng_erab_setup, ng_erab_setup_resp, ng_pdu_setup, ng_pdu_setup_resp,
       xn_sgnb_add, xn_sgnb_add_ack, xn_sgnb_reconf, xn_sgnb_release,
       xn_sgnb_release_req, ng_erab_mod, ng_erab_mod_cfm };

/* the lcids of TS 38.321 tables 6.2.1-1 and -2 */
#define NR_DRB 4
#define NR_DRB2 5
#define NR_PHR 57
#define NR_CRNTI 58
#define NR_STBSR 59
#define NR_LTBSR 60
#define NR_DRX 60
#define NR_SBSR 61
#define NR_TA 61
#define NR_LBSR 62
#define NR_CR 62
#define NR_PAD 63

static int proto_nr, proto_mac, proto_rlc, proto_pdcp, proto_rrc;
static int proto_nas, proto_ng, proto_gtp;

static int hf_kind, hf_verdict, hf_mu, hf_gnb, hf_ue, hf_rnti, hf_harq;
static int hf_ntx, hf_mcs, hf_nprb, hf_prb0, hf_rk, hf_ndi, hf_pucch;
static int hf_down, hf_sinr, hf_sfn, hf_slot, hf_cipher, hf_tbs, hf_dup;
static int hf_preamble, hf_cqi, hf_peer, hf_slots, hf_sdu_len, hf_beam;

static int hf_mac_dl_lcid, hf_mac_ul_lcid, hf_mac_f, hf_mac_length;
static int hf_mac_crnti, hf_mac_cr, hf_mac_tag, hf_mac_ta, hf_mac_lcg;
static int hf_mac_bs, hf_mac_lbs, hf_mac_bitmap, hf_mac_phr, hf_mac_pcmax;
static int hf_mac_padding, hf_mac_bad, hf_rar_ext, hf_rar_type;
static int hf_rar_rapid, hf_rar_ta, hf_rar_grant, hf_rar_hop, hf_rar_riv;
static int hf_rar_time, hf_rar_mcs, hf_rar_tpc, hf_rar_csi, hf_rar_tcrnti;

static int hf_rlc_dc, hf_rlc_p, hf_rlc_si, hf_rlc_sn, hf_rlc_so;
static int hf_rlc_cpt, hf_rlc_ack, hf_rlc_nack, hf_rlc_e1, hf_rlc_e2;
static int hf_rlc_e3, hf_rlc_so_start, hf_rlc_so_end, hf_rlc_data;
static int hf_rlc_bad, hf_rlc_dup;

static int hf_pdcp_sn, hf_pdcp_mac, hf_pdcp_dc, hf_pdcp_ciphered;
static int hf_sdap_rdi, hf_sdap_rqi, hf_sdap_dc, hf_sdap_qfi;

static int hf_rrc_type, hf_rrc_tid, hf_rrc_stmsi, hf_rrc_cause;
static int hf_rrc_ue_id, hf_rrc_nea, hf_rrc_nia, hf_rrc_cat, hf_rrc_drb;
static int hf_rrc_meas, hf_rrc_mob, hf_rrc_nas, hf_rrc_drb2, hf_rrc_5qi;
static int hf_rrc_target, hf_rrc_rnti, hf_rrc_preamble, hf_rrc_a3;
static int hf_rrc_hyst, hf_rrc_ttt, hf_rrc_rel, hf_rrc_srsrp, hf_rrc_ncell;
static int hf_rrc_nrsrp, hf_rrc_records, hf_rrc_tmsi, hf_rrc_si;
static int hf_rrc_irnti, hf_rrc_rcause, hf_rrc_suspend;
static int hf_rrc_mcc, hf_rrc_mnc, hf_rrc_tac, hf_rrc_nci, hf_rrc_pci;
static int hf_rrc_arfcn, hf_rrc_tdd_slots, hf_rrc_tdd_dl, hf_rrc_tdd_s;
static int hf_rrc_tdd_ul, hf_rrc_tdd_dlsym, hf_rrc_tdd_ulsym;

static int hf_nas_epd, hf_nas_sht, hf_nas_mac, hf_nas_seq, hf_nas_mm;
static int hf_nas_sm, hf_nas_ksi, hf_nas_reg_type, hf_nas_for;
static int hf_nas_id_type, hf_nas_supi_fmt, hf_nas_mcc, hf_nas_mnc;
static int hf_nas_ri, hf_nas_scheme, hf_nas_pki, hf_nas_msin;
static int hf_nas_eph, hf_nas_suci_ct, hf_nas_suci_mac, hf_nas_region;
static int hf_nas_set, hf_nas_ptr, hf_nas_tmsi, hf_nas_tac, hf_nas_cause;
static int hf_nas_sm_cause, hf_nas_nea, hf_nas_nia, hf_nas_cap;
static int hf_nas_abba, hf_nas_rand, hf_nas_autn, hf_nas_res, hf_nas_auts;
static int hf_nas_rinmr, hf_nas_result, hf_nas_sst, hf_nas_sd;
static int hf_nas_pct, hf_nas_psi, hf_nas_pti, hf_nas_req_type;
static int hf_nas_dnn, hf_nas_sess_type, hf_nas_ssc, hf_nas_rule_id;
static int hf_nas_rule_op, hf_nas_dqr, hf_nas_nf, hf_nas_flt_dir;
static int hf_nas_flt_id, hf_nas_flt_proto, hf_nas_flt_local;
static int hf_nas_flt_lo, hf_nas_flt_hi, hf_nas_prec, hf_nas_qfi;
static int hf_nas_flt_all;
static int hf_nas_5qi, hf_nas_gfbr_ul, hf_nas_gfbr_dl, hf_nas_mfbr_ul;
static int hf_nas_mfbr_dl, hf_nas_ambr_dl, hf_nas_ambr_ul, hf_nas_ipv4;
static int hf_nas_iid, hf_nas_serv_type, hf_nas_switch_off;
static int hf_nas_dereg_acc, hf_nas_ciphered, hf_nas_len;

static int hf_ng_kind, hf_ng_gnb, hf_ng_peer, hf_ng_ue, hf_ng_teid;
static int hf_ng_cause, hf_ng_release, hf_ng_setup, hf_ng_rnti;
static int hf_ng_preamble, hf_ng_dl_count, hf_ng_ul_count;
static int hf_ng_dl_count2, hf_ng_ul_count2, hf_ng_5qi, hf_ng_teid2;
static int hf_ng_flow2, hf_ng_kgnb;

static int hf_gtp_flags, hf_gtp_version, hf_gtp_pt, hf_gtp_e, hf_gtp_type;
static int hf_gtp_length, hf_gtp_teid, hf_gtp_next, hf_gtp_ext_len;
static int hf_gtp_pdu_type, hf_gtp_qfi;

static int ett_nr, ett_mac, ett_subh, ett_ce, ett_rar, ett_grant, ett_rlc;
static int ett_piece, ett_pdcp, ett_rrc, ett_nas, ett_nas_ie, ett_ng;
static int ett_gtp, ett_sdu;

static dissector_handle_t nr_handle, ip_handle, ipv6_handle, data_handle;

/* the segments of the sdus of each bearer as its receiver got them */
static wmem_map_t *g_flows;

typedef struct nr_sdu_t {
  uint8_t *d;
  int cap;
  int len;
  int nr;
  int a[NR_SEGS];
  int b[NR_SEGS];
  uint32_t slot;
  int whole;
} nr_sdu_t;

typedef struct nr_flow_t {
  nr_sdu_t *s[NR_SN];
} nr_flow_t;

/* an sdu put back whole, kept with the record that closed it */
typedef struct nr_whole_t {
  uint8_t *d;
  int len;
} nr_whole_t;

typedef struct nr_ctx_t {
  packet_info *pinfo;
  proto_tree *top;
  int kind;
  int ul;
  int gnb;
  int ue;
  int decoded;
  int cipher;
  uint32_t slot;
  int ends;
  int rlcs;
  int inner;
  int frags;
} nr_ctx_t;

static const int g_dup_mark = 1;

static const value_string kind_vals[] = {
  { sk_dl, "Downlink transport block" }, { sk_ul, "Uplink transport block" },
  { sk_prach, "Random access preamble" }, { sk_pucch, "Uplink control" },
  { sk_ng, "NG or Xn message" }, { sk_gtpu, "GTP-U packet" }, { 0, NULL }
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

static const value_string mu_vals[] = {
  { 0, "15 kHz, slots of 1 ms" }, { 1, "30 kHz, slots of 0.5 ms" },
  { 2, "60 kHz, slots of 0.25 ms" }, { 3, "120 kHz, slots of 0.125 ms" },
  { 0, NULL }
};

static const value_string rk_vals[] = {
  { rk_c, "C-RNTI" }, { rk_ra, "RA-RNTI" }, { rk_p, "P-RNTI" },
  { rk_si, "SI-RNTI" }, { rk_tc, "TC-RNTI" }, { 0, NULL }
};

static const value_string pucch_vals[] = {
  { 1, "CQI report" }, { 2, "Scheduling request" }, { 4, "Beam report" },
  { 0, NULL }
};

static const value_string dl_lcid_vals[] = {
  { 0, "CCCH" }, { 1, "SRB1" }, { 2, "SRB2" }, { 3, "SRB3" },
  { NR_DRB, "DRB1 of the default flow" },
  { NR_DRB2, "DRB2 of the second flow" },
  { NR_DRX, "DRX Command" }, { NR_TA, "Timing Advance Command" },
  { NR_CR, "UE Contention Resolution Identity" }, { NR_PAD, "Padding" },
  { 0, NULL }
};

static const value_string ul_lcid_vals[] = {
  { 0, "CCCH" }, { 1, "SRB1" }, { 2, "SRB2" }, { 3, "SRB3" },
  { NR_DRB, "DRB1 of the default flow" },
  { NR_DRB2, "DRB2 of the second flow" },
  { NR_PHR, "Single Entry PHR" }, { NR_CRNTI, "C-RNTI" },
  { NR_STBSR, "Short Truncated BSR" }, { NR_LTBSR, "Long Truncated BSR" },
  { NR_SBSR, "Short BSR" }, { NR_LBSR, "Long BSR" }, { NR_PAD, "Padding" },
  { 0, NULL }
};

static const value_string si_vals_rlc[] = {
  { 0, "Data field contains all bytes of an RLC SDU" },
  { 1, "Data field contains the first segment of an RLC SDU" },
  { 2, "Data field contains the last segment of an RLC SDU" },
  { 3, "Data field contains neither the first nor last segment of an RLC "
    "SDU" }, { 0, NULL }
};

static const value_string dc_vals[] = {
  { 0, "Control PDU" }, { 1, "Data PDU" }, { 0, NULL }
};

static const value_string rrc_vals[] = {
  { rr_setup, "RRCSetup" }, { rr_request, "RRCSetupRequest" },
  { rr_resume, "RRCResume" }, { rr_resume_req, "RRCResumeRequest" },
  { rr_resume_complete, "RRCResumeComplete" },
  { rr_dl_info, "DLInformationTransfer" },
  { rr_smc, "SecurityModeCommand" }, { rr_cap_enq, "UECapabilityEnquiry" },
  { rr_reconf, "RRCReconfiguration" }, { rr_release, "RRCRelease" },
  { rr_complete, "RRCSetupComplete" },
  { rr_ul_info, "ULInformationTransfer" },
  { rr_smc_complete, "SecurityModeComplete" },
  { rr_cap_info, "UECapabilityInformation" },
  { rr_reconf_complete, "RRCReconfigurationComplete" },
  { rr_meas, "MeasurementReport" }, { rr_paging, "Paging" }, { 0, NULL }
};

static const value_string est_vals[] = {
  { 0, "emergency" }, { 1, "highPriorityAccess" }, { 2, "mt-Access" },
  { 3, "mo-Signalling" }, { 4, "mo-Data" }, { 0, NULL }
};

/* TS 38.331 ResumeCause, those of the cloonix nr */
static const value_string resume_vals[] = {
  { 2, "mt-Access" }, { 3, "mo-Signalling" }, { 4, "mo-Data" },
  { 8, "rna-Update" }, { 0, NULL }
};

static const value_string si_vals[] = {
  { 1, "SIB1" }, { 2, "SystemInformation" }, { 0, NULL }
};

static const value_string rel_vals[] = {
  { 0, "other" }, { 1, "the ue deregistered" }, { 0, NULL }
};

static const value_string nea_vals[] = {
  { 0, "NEA0, null ciphering" }, { 1, "128-NEA1" }, { 2, "128-NEA2" },
  { 3, "128-NEA3" }, { 0, NULL }
};

static const value_string nia_vals[] = {
  { 0, "NIA0, null integrity" }, { 1, "128-NIA1" }, { 2, "128-NIA2" },
  { 3, "128-NIA3" }, { 0, NULL }
};

static const value_string epd_vals[] = {
  { 0x2e, "5G session management messages" },
  { 0x7e, "5G mobility management messages" }, { 0, NULL }
};

static const value_string sht_vals[] = {
  { 0, "Plain NAS message, not security protected" },
  { 1, "Integrity protected" },
  { 2, "Integrity protected and ciphered" },
  { 3, "Integrity protected with new 5G NAS security context" },
  { 4, "Integrity protected and ciphered with new 5G NAS security "
    "context" }, { 0, NULL }
};

static const value_string mm_vals[] = {
  { 0x41, "Registration request" }, { 0x42, "Registration accept" },
  { 0x43, "Registration complete" }, { 0x44, "Registration reject" },
  { 0x45, "Deregistration request (UE originating)" },
  { 0x46, "Deregistration accept (UE originating)" },
  { 0x47, "Deregistration request (UE terminated)" },
  { 0x48, "Deregistration accept (UE terminated)" },
  { 0x4c, "Service request" }, { 0x4d, "Service reject" },
  { 0x4e, "Service accept" }, { 0x54, "Configuration update command" },
  { 0x56, "Authentication request" }, { 0x57, "Authentication response" },
  { 0x58, "Authentication reject" }, { 0x59, "Authentication failure" },
  { 0x5a, "Authentication result" }, { 0x5b, "Identity request" },
  { 0x5c, "Identity response" }, { 0x5d, "Security mode command" },
  { 0x5e, "Security mode complete" }, { 0x5f, "Security mode reject" },
  { 0x64, "5GMM status" }, { 0x65, "Notification" },
  { 0x67, "UL NAS transport" }, { 0x68, "DL NAS transport" }, { 0, NULL }
};

static const value_string sm_vals[] = {
  { 0xc1, "PDU session establishment request" },
  { 0xc2, "PDU session establishment accept" },
  { 0xc3, "PDU session establishment reject" },
  { 0xc9, "PDU session modification request" },
  { 0xcb, "PDU session modification command" },
  { 0xd1, "PDU session release request" },
  { 0xd3, "PDU session release command" }, { 0xd6, "5GSM status" },
  { 0, NULL }
};

static const value_string mm_cause_vals[] = {
  { 3, "Illegal UE" }, { 7, "5GS services not allowed" },
  { 9, "UE identity cannot be derived by the network" },
  { 10, "Implicitly de-registered" }, { 11, "PLMN not allowed" },
  { 20, "MAC failure" }, { 21, "Synch failure" },
  { 26, "Non-5G authentication unacceptable" },
  { 62, "No network slices available" },
  { 111, "Protocol error, unspecified" }, { 0, NULL }
};

static const value_string sm_cause_vals[] = {
  { 26, "Insufficient resources" }, { 27, "Missing or unknown DNN" },
  { 28, "Unknown PDU session type" },
  { 70, "Missing or unknown DNN in a slice" }, { 0, NULL }
};

static const value_string reg_type_vals[] = {
  { 1, "initial registration" }, { 2, "mobility registration updating" },
  { 3, "periodic registration updating" }, { 4, "emergency registration" },
  { 0, NULL }
};

static const value_string id_type_vals[] = {
  { 0, "No identity" }, { 1, "SUCI" }, { 2, "5G-GUTI" }, { 3, "IMEI" },
  { 4, "5G-S-TMSI" }, { 5, "IMEISV" }, { 0, NULL }
};

static const value_string scheme_vals[] = {
  { 0, "Null scheme" }, { 1, "ECIES scheme profile A" },
  { 2, "ECIES scheme profile B" }, { 0, NULL }
};

static const value_string serv_type_vals[] = {
  { 0, "signalling" }, { 1, "data" }, { 2, "mobile terminated services" },
  { 0, NULL }
};

static const value_string sess_type_vals[] = {
  { 1, "IPv4" }, { 2, "IPv6" }, { 3, "IPv4v6" }, { 0, NULL }
};

static const value_string req_type_vals[] = {
  { 1, "initial request" }, { 2, "existing PDU session" }, { 0, NULL }
};

static const value_string rule_op_vals[] = {
  { 1, "Create new QoS rule" }, { 2, "Delete existing QoS rule" },
  { 3, "Modify existing QoS rule and add packet filters" }, { 0, NULL }
};

static const value_string flt_dir_vals[] = {
  { 1, "downlink only" }, { 2, "uplink only" }, { 3, "bidirectional" },
  { 0, NULL }
};

static const value_string ng_vals[] = {
  { ng_initial_ue, "InitialUEMessage" },
  { ng_dl_nas, "DownlinkNASTransport" }, { ng_ul_nas, "UplinkNASTransport" },
  { ng_ctx_setup, "InitialContextSetupRequest" },
  { ng_ctx_setup_resp, "InitialContextSetupResponse" },
  { ng_release_req, "UEContextReleaseRequest" },
  { ng_release_cmd, "UEContextReleaseCommand" },
  { ng_release_complete, "UEContextReleaseComplete" },
  { ng_paging, "Paging" }, { ng_path_switch, "PathSwitchRequest" },
  { ng_path_switch_ack, "PathSwitchRequestAcknowledge" },
  { xn_ho_req, "HandoverRequest" },
  { xn_ho_ack, "HandoverRequestAcknowledge" },
  { xn_sn_status, "SNStatusTransfer" }, { xn_release, "UEContextRelease" },
  { xn_fwd, "Data forwarding" },
  { ng_pdu_setup, "PDUSessionResourceSetupRequest" },
  { ng_pdu_setup_resp, "PDUSessionResourceSetupResponse" }, { 0, NULL }
};

static const value_string ng_cause_vals[] = {
  { 0, "user inactivity" }, { 1, "radio connection with ue lost" },
  { 0, NULL }
};


static const value_string gtp_next_vals[] = {
  { 0, "No more extension headers" }, { 0x85, "PDU Session container" },
  { 0, NULL }
};

static const value_string gtp_pdu_vals[] = {
  { 0, "DL PDU SESSION INFORMATION" }, { 1, "UL PDU SESSION INFORMATION" },
  { 0, NULL }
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

/* the signalling of a record after its summary */
static void info_add(nr_ctx_t *c, const char *s)
{
  col_append_str(c->pinfo->cinfo, COL_INFO, " | ");
  col_append_str(c->pinfo->cinfo, COL_INFO, s);
  col_set_fence(c->pinfo->cinfo, COL_INFO);
}

/* an ip packet inside, given to the ip dissector */
static void pdu_ip(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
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

static void plmn_tree(tvbuff_t *tvb, proto_tree *t, int off, int hmcc,
                      int hmnc)
{
  int a = tvb_get_uint8(tvb, off), b = tvb_get_uint8(tvb, off + 1);
  int d = tvb_get_uint8(tvb, off + 2), mcc, mnc;
  mcc = (a & 0x0f) * 100 + (a >> 4) * 10 + (b & 0x0f);
  if ((b >> 4) == 0x0f)
    mnc = (d & 0x0f) * 10 + (d >> 4);
  else
    mnc = (d & 0x0f) * 100 + (d >> 4) * 10 + (b >> 4);
  proto_tree_add_uint(t, hmcc, tvb, off, 2, mcc);
  proto_tree_add_uint(t, hmnc, tvb, off + 1, 2, mnc);
}

/* ---------------------------------------------------------------- nas */

/* bcd digits, low nibble first, an f the end */
static char *bcd(tvbuff_t *tvb, int off, int len)
{
  char *s = (char *) wmem_alloc(wmem_packet_scope(), 2 * len + 1);
  int i, k = 0, b;
  for (i = 0; i < len; i++)
    {
    b = tvb_get_uint8(tvb, off + i);
    if ((b & 0x0f) > 9)
      break;
    s[k++] = (char) ('0' + (b & 0x0f));
    if ((b >> 4) > 9)
      break;
    s[k++] = (char) ('0' + (b >> 4));
    }
  s[k] = 0;
  return s;
}

/* TS 24.501 9.11.3.4: the suci, the 5g-guti, the 5g-s-tmsi */
static void mobile_id(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree, int off,
                      int len)
{
  int b, scheme, pl;
  if (len < 1)
    return;
  b = tvb_get_uint8(tvb, off);
  proto_tree_add_item(tree, hf_nas_id_type, tvb, off, 1, ENC_NA);
  if (((b & 7) == 1) && (len >= 8))
    {
    proto_tree_add_item(tree, hf_nas_supi_fmt, tvb, off, 1, ENC_NA);
    plmn_tree(tvb, tree, off + 1, hf_nas_mcc, hf_nas_mnc);
    proto_tree_add_string(tree, hf_nas_ri, tvb, off + 4, 2,
                          bcd(tvb, off + 4, 2));
    proto_tree_add_item(tree, hf_nas_scheme, tvb, off + 6, 1, ENC_NA);
    proto_tree_add_item(tree, hf_nas_pki, tvb, off + 7, 1, ENC_NA);
    scheme = tvb_get_uint8(tvb, off + 6) & 0x0f;
    pl = (scheme == 1) ? 32 : 33;
    if (scheme == 0)
      {
      proto_tree_add_string(tree, hf_nas_msin, tvb, off + 8, len - 8,
                            bcd(tvb, off + 8, len - 8));
      info_add(c, wmem_strdup_printf(wmem_packet_scope(), "SUCI null "
                                     "MSIN %s", bcd(tvb, off + 8, len - 8)));
      }
    else if (((scheme == 1) || (scheme == 2)) && (len >= 8 + pl + 1 + 8))
      {
      proto_tree_add_item(tree, hf_nas_eph, tvb, off + 8, pl, ENC_NA);
      proto_tree_add_item(tree, hf_nas_suci_ct, tvb, off + 8 + pl,
                          len - 8 - pl - 8, ENC_NA);
      proto_tree_add_item(tree, hf_nas_suci_mac, tvb, off + len - 8, 8,
                          ENC_NA);
      info_add(c, (scheme == 1) ? "SUCI profile A, MSIN concealed" :
                                  "SUCI profile B, MSIN concealed");
      }
    }
  else if (((b & 7) == 2) && (len == 11))
    {
    plmn_tree(tvb, tree, off + 1, hf_nas_mcc, hf_nas_mnc);
    proto_tree_add_item(tree, hf_nas_region, tvb, off + 4, 1, ENC_NA);
    proto_tree_add_item(tree, hf_nas_set, tvb, off + 5, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(tree, hf_nas_ptr, tvb, off + 6, 1, ENC_NA);
    proto_tree_add_item(tree, hf_nas_tmsi, tvb, off + 7, 4, ENC_BIG_ENDIAN);
    }
  else if (((b & 7) == 4) && (len == 7))
    {
    proto_tree_add_item(tree, hf_nas_set, tvb, off + 1, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(tree, hf_nas_ptr, tvb, off + 2, 1, ENC_NA);
    proto_tree_add_item(tree, hf_nas_tmsi, tvb, off + 3, 4, ENC_BIG_ENDIAN);
    }
}

static void dnn_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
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
  proto_tree_add_string(t, hf_nas_dnn, tvb, off, len, s);
}

/* an s-nssai value: sst, sd */
static void snssai_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  if (len >= 1)
    proto_tree_add_item(t, hf_nas_sst, tvb, off, 1, ENC_NA);
  if (len >= 4)
    proto_tree_add_item(t, hf_nas_sd, tvb, off + 1, 3, ENC_BIG_ENDIAN);
}

/* a nssai: its s-nssai each of a length */
static void nssai_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  int p = 0, l;
  while (p < len)
    {
    l = tvb_get_uint8(tvb, off + p);
    if (p + 1 + l > len)
      break;
    snssai_tree(tvb, t, off + p + 1, l);
    p += 1 + l;
    }
}

/* the bytes of the ie at p of TS 24.007 11.2, -1 past len */
static int ie_len(tvbuff_t *tvb, int p, int len)
{
  int iei = tvb_get_uint8(tvb, p), n;
  if (iei >= 0x80)
    n = 1;
  else if ((iei == 0x12) || (iei == 0x56) || (iei == 0x58) || (iei == 0x59))
    n = 2;
  else if (iei == 0x21)
    n = 17;
  else if ((iei & 0xf0) == 0x70)
    n = (p + 3 <= len) ? 3 + tvb_get_ntohs(tvb, p + 1) : -1;
  else
    n = (p + 2 <= len) ? 2 + tvb_get_uint8(tvb, p + 1) : -1;
  return ((n < 0) || (p + n > len)) ? -1 : n;
}

/* the packet filters of a qos rule */
static void filters_tree(tvbuff_t *tvb, proto_tree *t, int off, int len,
                         int nf)
{
  int f, p = off, cl, e, ty;
  proto_tree *ft;
  for (f = 0; (f < nf) && (p + 2 <= off + len); f++)
    {
    cl = tvb_get_uint8(tvb, p + 1);
    ft = proto_tree_add_subtree_format(t, tvb, p, 2 + cl, ett_nas_ie, NULL,
                                       "Packet filter %d",
                                       tvb_get_uint8(tvb, p) & 0x0f);
    proto_tree_add_item(ft, hf_nas_flt_dir, tvb, p, 1, ENC_NA);
    proto_tree_add_item(ft, hf_nas_flt_id, tvb, p, 1, ENC_NA);
    for (p += 2, e = p + cl; (p < e) && (e <= off + len); )
      {
      ty = tvb_get_uint8(tvb, p++);
      if ((ty == 0x30) && (p + 1 <= e))
        proto_tree_add_item(ft, hf_nas_flt_proto, tvb, p++, 1, ENC_NA);
      else if (((ty == 0x41) || (ty == 0x51)) && (p + 4 <= e))
        {
        proto_tree_add_boolean(ft, hf_nas_flt_local, tvb, p - 1, 1,
                               ty == 0x41);
        proto_tree_add_item(ft, hf_nas_flt_lo, tvb, p, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(ft, hf_nas_flt_hi, tvb, p + 2, 2,
                            ENC_BIG_ENDIAN);
        p += 4;
        }
      else if (ty == 0x01)
        proto_tree_add_boolean(ft, hf_nas_flt_all, tvb, p - 1, 1, true);
      else
        break;
      }
    p = e;
    }
}

/* 9.11.4.13: the qos rules, their filters, precedence and qfi */
static void rules_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  int q = off, cl, nf;
  proto_tree *rt;
  while (q + 4 <= off + len)
    {
    cl = tvb_get_ntohs(tvb, q + 1);
    if ((cl < 3) || (q + 3 + cl > off + len))
      break;
    rt = proto_tree_add_subtree_format(t, tvb, q, 3 + cl, ett_nas_ie, NULL,
                                       "QoS rule %d",
                                       tvb_get_uint8(tvb, q));
    proto_tree_add_item(rt, hf_nas_rule_id, tvb, q, 1, ENC_NA);
    proto_tree_add_item(rt, hf_nas_rule_op, tvb, q + 3, 1, ENC_NA);
    proto_tree_add_item(rt, hf_nas_dqr, tvb, q + 3, 1, ENC_NA);
    proto_tree_add_item(rt, hf_nas_nf, tvb, q + 3, 1, ENC_NA);
    nf = tvb_get_uint8(tvb, q + 3) & 0x0f;
    filters_tree(tvb, rt, q + 4, cl - 3, nf);
    proto_tree_add_item(rt, hf_nas_prec, tvb, q + 3 + cl - 2, 1, ENC_NA);
    proto_tree_add_item(rt, hf_nas_qfi, tvb, q + 3 + cl - 1, 1, ENC_NA);
    q += 3 + cl;
    }
}

/* 9.11.4.12: the qos flow descriptions, their 5qi and bit rates */
static void flows_tree(tvbuff_t *tvb, proto_tree *t, int off, int len)
{
  int q = off, np, e, id, l, f;
  int *hf[6] = { NULL, NULL, &hf_nas_gfbr_ul, &hf_nas_gfbr_dl,
                 &hf_nas_mfbr_ul, &hf_nas_mfbr_dl };
  proto_tree *ft;
  while (q + 3 <= off + len)
    {
    np = tvb_get_uint8(tvb, q + 2) & 0x3f;
    ft = proto_tree_add_subtree_format(t, tvb, q, 3, ett_nas_ie, NULL,
                                       "QoS flow description, QFI %d",
                                       tvb_get_uint8(tvb, q) & 0x3f);
    proto_tree_add_item(ft, hf_nas_qfi, tvb, q, 1, ENC_NA);
    for (e = 0, f = q + 3; (e < np) && (f + 2 <= off + len); e++)
      {
      id = tvb_get_uint8(tvb, f);
      l = tvb_get_uint8(tvb, f + 1);
      if (f + 2 + l > off + len)
        break;
      if ((id == 1) && (l == 1))
        proto_tree_add_item(ft, hf_nas_5qi, tvb, f + 2, 1, ENC_NA);
      else if ((id >= 2) && (id <= 5) && (l == 3))
        proto_tree_add_uint(ft, *hf[id], tvb, f + 2, 3,
                            tvb_get_ntohs(tvb, f + 3));
      f += 2 + l;
      }
    q = f;
    }
}

/* the ies after the mandatory part of a message */
static void ies_tree(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *t, int p,
                     int len, int ul)
{
  int n, iei, l;
  while (p < len)
    {
    if ((n = ie_len(tvb, p, len)) < 0)
      return;
    iei = tvb_get_uint8(tvb, p);
    l = ((iei & 0xf0) == 0x70) ? n - 3 : n - 2;
    switch (iei)
      {
      case 0x2e:
        proto_tree_add_item(t, hf_nas_cap, tvb, p + 2, l, ENC_NA);
        break;
      case 0x2f:
      case 0x15:
        nssai_tree(tvb, t, p + 2, l);
        break;
      case 0x22:
        snssai_tree(tvb, t, p + 2, l);
        break;
      case 0x25:
        dnn_tree(tvb, t, p + 2, l);
        break;
      case 0x12:
        proto_tree_add_item(t, hf_nas_psi, tvb, p + 1, 1, ENC_NA);
        break;
      case 0x21:
        proto_tree_add_item(t, hf_nas_rand, tvb, p + 1, 16, ENC_NA);
        break;
      case 0x20:
        proto_tree_add_item(t, hf_nas_autn, tvb, p + 2, l, ENC_NA);
        break;
      case 0x2d:
        proto_tree_add_item(t, hf_nas_res, tvb, p + 2, l, ENC_NA);
        break;
      case 0x30:
        proto_tree_add_item(t, hf_nas_auts, tvb, p + 2, l, ENC_NA);
        break;
      case 0x36:
        if (l >= 1)
          proto_tree_add_item(t, hf_nas_rinmr, tvb, p + 2, 1, ENC_NA);
        break;
      case 0x77:
        mobile_id(c, tvb, t, p + 3, l);
        break;
      case 0x54:
        if (l >= 7)
          {
          plmn_tree(tvb, t, p + 3, hf_nas_mcc, hf_nas_mnc);
          proto_tree_add_item(t, hf_nas_tac, tvb, p + 6, 3, ENC_BIG_ENDIAN);
          }
        break;
      case 0x29:
        if ((l == 5) && ((tvb_get_uint8(tvb, p + 2) & 7) == 1))
          proto_tree_add_item(t, hf_nas_ipv4, tvb, p + 3, 4, ENC_BIG_ENDIAN);
        else if ((l == 13) && ((tvb_get_uint8(tvb, p + 2) & 7) == 3))
          {
          proto_tree_add_item(t, hf_nas_iid, tvb, p + 3, 8, ENC_NA);
          proto_tree_add_item(t, hf_nas_ipv4, tvb, p + 11, 4,
                              ENC_BIG_ENDIAN);
          }
        break;
      case 0x79:
        flows_tree(tvb, t, p + 3, l);
        break;
      case 0x59:
        proto_tree_add_item(t, hf_nas_sm_cause, tvb, p + 1, 1, ENC_NA);
        break;
      case 0x58:
        proto_tree_add_item(t, hf_nas_cause, tvb, p + 1, 1, ENC_NA);
        break;
      default:
        if ((iei & 0xf0) == 0x80)
          proto_tree_add_item(t, hf_nas_req_type, tvb, p, 1, ENC_NA);
        else if ((iei & 0xf0) == 0x90)
          proto_tree_add_item(t, hf_nas_sess_type, tvb, p, 1, ENC_NA);
        else if ((iei & 0xf0) == 0xa0)
          proto_tree_add_item(t, hf_nas_ssc, tvb, p, 1, ENC_NA);
        break;
      }
    p += n;
    }
  (void) ul;
}

static void dissect_sm(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                       const char **name)
{
  int len = tvb_reported_length(tvb), type, p = 4, l;
  proto_tree *t;
  if (len < 4)
    return;
  type = tvb_get_uint8(tvb, 3);
  *name = val_to_str_const(type, sm_vals, "5GSM message");
  t = proto_tree_add_subtree(tree, tvb, 0, len, ett_nas_ie, NULL, *name);
  proto_tree_add_item(t, hf_nas_epd, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_psi, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_pti, tvb, 2, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_sm, tvb, 3, 1, ENC_NA);
  if (type == 0xc1)
    p = 6;
  else if ((type == 0xc2) && (len >= 7))
    {
    proto_tree_add_item(t, hf_nas_sess_type, tvb, 4, 1, ENC_NA);
    proto_tree_add_item(t, hf_nas_ssc, tvb, 4, 1, ENC_NA);
    l = tvb_get_ntohs(tvb, 5);
    if (7 + l > len)
      return;
    rules_tree(tvb, t, 7, l);
    p = 7 + l;
    if ((p < len) && (p + 1 + tvb_get_uint8(tvb, p) <= len) &&
        (tvb_get_uint8(tvb, p) == 6))
      {
      proto_tree_add_uint(t, hf_nas_ambr_dl, tvb, p + 1, 3,
                          tvb_get_ntohs(tvb, p + 2));
      proto_tree_add_uint(t, hf_nas_ambr_ul, tvb, p + 4, 3,
                          tvb_get_ntohs(tvb, p + 5));
      }
    if (p < len)
      p += 1 + tvb_get_uint8(tvb, p);
    }
  else if ((type == 0xc3) && (len >= 5))
    {
    proto_tree_add_item(t, hf_nas_sm_cause, tvb, 4, 1, ENC_NA);
    p = 5;
    }
  ies_tree(c, tvb, t, p, len, 0);
}

static void dissect_mm(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *t, int ul,
                       const char **sm);

/* the 5gsm message of a payload container */
static int payload(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *t, int p, int len,
                   const char **sm)
{
  int l;
  if (p + 3 > len)
    return len;
  proto_tree_add_item(t, hf_nas_pct, tvb, p, 1, ENC_NA);
  l = tvb_get_ntohs(tvb, p + 1);
  proto_tree_add_item(t, hf_nas_len, tvb, p + 1, 2, ENC_BIG_ENDIAN);
  if (p + 3 + l > len)
    return len;
  if ((tvb_get_uint8(tvb, p) & 0x0f) == 1)
    dissect_sm(c, tvb_new_subset_length(tvb, p + 3, l), t, sm);
  return p + 3 + l;
}

/* the mandatory part of a 5gmm message, TS 24.501 8.2, then its ies */
static void dissect_mm(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *t, int ul,
                       const char **sm)
{
  int len = tvb_reported_length(tvb), type, p = 3, l;
  proto_tree *nt;
  if (len < 3)
    return;
  type = tvb_get_uint8(tvb, 2);
  switch (type)
    {
    case 0x41:
    case 0x45:
      if (p >= len)
        return;
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p, 1,
                          (tvb_get_uint8(tvb, p) >> 4) & 7);
      if (type == 0x41)
        {
        proto_tree_add_item(t, hf_nas_for, tvb, p, 1, ENC_NA);
        proto_tree_add_item(t, hf_nas_reg_type, tvb, p, 1, ENC_NA);
        }
      else
        proto_tree_add_item(t, hf_nas_switch_off, tvb, p, 1, ENC_NA);
      p += 1;
      if (p + 2 > len)
        return;
      l = tvb_get_ntohs(tvb, p);
      if (p + 2 + l > len)
        return;
      mobile_id(c, tvb, t, p + 2, l);
      p += 2 + l;
      break;
    case 0x4c:
      if (p >= len)
        return;
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p, 1,
                          tvb_get_uint8(tvb, p) & 7);
      proto_tree_add_item(t, hf_nas_serv_type, tvb, p, 1, ENC_NA);
      p += 1;
      if (p + 2 > len)
        return;
      l = tvb_get_ntohs(tvb, p);
      if (p + 2 + l <= len)
        mobile_id(c, tvb, t, p + 2, l);
      p += 2 + l;
      break;
    case 0x42:
      if ((p + 2 > len) || (p + 1 + tvb_get_uint8(tvb, p) > len))
        return;
      proto_tree_add_item(t, hf_nas_result, tvb, p + 1, 1, ENC_NA);
      p += 1 + tvb_get_uint8(tvb, p);
      break;
    case 0x44:
    case 0x4d:
    case 0x59:
      if (p >= len)
        return;
      proto_tree_add_item(t, hf_nas_cause, tvb, p, 1, ENC_NA);
      p += 1;
      break;
    case 0x56:
      if (p + 2 > len)
        return;
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p, 1,
                          tvb_get_uint8(tvb, p) & 7);
      l = tvb_get_uint8(tvb, p + 1);
      if (p + 2 + l > len)
        return;
      proto_tree_add_item(t, hf_nas_abba, tvb, p + 2, l, ENC_NA);
      p += 2 + l;
      break;
    case 0x5d:
      if (p + 3 > len)
        return;
      proto_tree_add_item(t, hf_nas_nea, tvb, p, 1, ENC_NA);
      proto_tree_add_item(t, hf_nas_nia, tvb, p, 1, ENC_NA);
      proto_tree_add_uint(t, hf_nas_ksi, tvb, p + 1, 1,
                          tvb_get_uint8(tvb, p + 1) & 7);
      l = tvb_get_uint8(tvb, p + 2);
      if (p + 3 + l > len)
        return;
      proto_tree_add_item(t, hf_nas_cap, tvb, p + 3, l, ENC_NA);
      p += 3 + l;
      break;
    case 0x5e:
      if ((p + 3 <= len) && (tvb_get_uint8(tvb, p) == 0x71) &&
          (p + 3 + (l = tvb_get_ntohs(tvb, p + 1)) <= len))
        {
        nt = proto_tree_add_subtree(t, tvb, p + 3, l, ett_nas_ie, NULL,
                                    "NAS message container, the initial "
                                    "message whole");
        dissect_mm(c, tvb_new_subset_length(tvb, p + 3, l), nt, ul, sm);
        p += 3 + l;
        }
      break;
    case 0x67:
    case 0x68:
      p = payload(c, tvb, t, p, len, sm);
      break;
    default:
      break;
    }
  ies_tree(c, tvb, t, p, len, ul);
}

/* a plain message: 5gmm or 5gsm */
static void nas_plain(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *t, int ul)
{
  int len = tvb_reported_length(tvb), type;
  const char *sm = NULL, *name;
  proto_item *it;
  if (len < 3)
    return;
  if (tvb_get_uint8(tvb, 0) == 0x2e)
    {
    dissect_sm(c, tvb, t, &sm);
    if (sm)
      info_add(c, wmem_strdup_printf(wmem_packet_scope(), "NAS %s", sm));
    return;
    }
  if (tvb_get_uint8(tvb, 0) != 0x7e)
    return;
  type = tvb_get_uint8(tvb, 2);
  name = val_to_str_const(type, mm_vals, "5GMM message");
  proto_tree_add_item(t, hf_nas_epd, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_sht, tvb, 1, 1, ENC_NA);
  it = proto_tree_add_item(t, hf_nas_mm, tvb, 2, 1, ENC_NA);
  info_add(c, wmem_strdup_printf(wmem_packet_scope(), "NAS %s", name));
  dissect_mm(c, tvb, t, ul, &sm);
  if (sm)
    {
    proto_item_append_text(it, ", %s", sm);
    info_add(c, sm);
    }
}

static void dissect_nas(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                        int ul)
{
  int len = tvb_reported_length(tvb), sht;
  proto_item *it;
  proto_tree *t;
  if (len < 3)
    return;
  it = proto_tree_add_item(tree, proto_nas, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_nas);
  sht = tvb_get_uint8(tvb, 1) & 0x0f;
  if ((tvb_get_uint8(tvb, 0) != 0x7e) || (sht == 0))
    {
    nas_plain(c, tvb, t, ul);
    return;
    }
  proto_tree_add_item(t, hf_nas_epd, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_nas_sht, tvb, 1, 1, ENC_NA);
  if ((sht > 4) || (len < 10))
    return;
  proto_tree_add_item(t, hf_nas_mac, tvb, 2, 4, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_nas_seq, tvb, 6, 1, ENC_NA);
  if (((sht == 2) || (sht == 4)) && (c->cipher & 0x10))
    {
    proto_tree_add_item(t, hf_nas_ciphered, tvb, 7, len - 7, ENC_NA);
    info_add(c, "NAS ciphered");
    return;
    }
  nas_plain(c, tvb_new_subset_remaining(tvb, 7), t, ul);
}

/* ---------------------------------------------------------------- rrc */

static void flows_reset(nr_ctx_t *c, int gnb);

static void dissect_rrc(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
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
      proto_tree_add_item(t, (tvb_get_uint8(tvb, 2 + 5 * i) == 0x1b) ?
                          hf_rrc_irnti : hf_rrc_tmsi, tvb, 2 + 5 * i + 1, 4,
                          ENC_BIG_ENDIAN);
    return;
    }
  if ((type == rr_request) || (type == rr_setup) ||
      (type == rr_resume_req) || (type == rr_resume))
    flows_reset(c, c->gnb);
  if (type == rr_resume_req)
    {
    if (len < 6)
      return;
    proto_tree_add_item(t, hf_rrc_rcause, tvb, 1, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_irnti, tvb, 2, 4, ENC_BIG_ENDIAN);
    return;
    }
  if (len < 2)
    return;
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
      proto_tree_add_item(t, hf_rrc_nea, tvb, 2, 1, ENC_NA);
      proto_tree_add_item(t, hf_rrc_nia, tvb, 3, 1, ENC_NA);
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
        proto_tree_add_item(t, hf_rrc_5qi, tvb, k++, 1, ENC_NA);
      if ((f & 8) && (len > k))
        dissect_nas(c, tvb_new_subset_remaining(tvb, k), t, 0);
      break;
    case rr_release:
      if (len >= 3)
        proto_tree_add_item(t, hf_rrc_rel, tvb, 2, 1, ENC_NA);
      if (len >= 7)
        {
        proto_tree_add_boolean(t, hf_rrc_suspend, tvb, 2, 5, 1);
        proto_tree_add_item(t, hf_rrc_irnti, tvb, 3, 4, ENC_BIG_ENDIAN);
        proto_item_append_text(it, ", suspend to RRC_INACTIVE");
        }
      break;
    case rr_meas:
      if (len < 7)
        break;
      proto_tree_add_double(t, hf_rrc_srsrp, tvb, 2, 2, deci(tvb, 2));
      proto_tree_add_item(t, hf_rrc_ncell, tvb, 4, 1, ENC_NA);
      proto_tree_add_double(t, hf_rrc_nrsrp, tvb, 5, 2, deci(tvb, 5));
      break;
    default:
      break;
    }
}

/* the system information of the cloonix nr: plmn, tac, nci, pci, arfcn;
   the sib1 of a cell of tdd its pattern, its slots D, S and U */
static void dissect_si(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), type, i, k, n = 0;
  char pat[24];
  proto_item *it;
  proto_tree *t;
  if (len < 17)
    return;
  type = tvb_get_uint8(tvb, 0);
  it = proto_tree_add_item(tree, proto_rrc, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", %s", val_to_str_const(type, si_vals, "?"));
  t = proto_item_add_subtree(it, ett_rrc);
  proto_tree_add_item(t, hf_rrc_si, tvb, 0, 1, ENC_NA);
  plmn_tree(tvb, t, 1, hf_rrc_mcc, hf_rrc_mnc);
  proto_tree_add_item(t, hf_rrc_tac, tvb, 4, 3, ENC_BIG_ENDIAN);
  proto_tree_add_uint64(t, hf_rrc_nci, tvb, 7, 5,
                        ((uint64_t) tvb_get_uint8(tvb, 7) << 32) |
                        tvb_get_ntohl(tvb, 8));
  proto_tree_add_item(t, hf_rrc_pci, tvb, 12, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_rrc_arfcn, tvb, 14, 3, ENC_BIG_ENDIAN);
  if ((type == 1) && (len >= 23))
    {
    for (k = 0; k < 3; k++)
      for (i = 0; (i < tvb_get_uint8(tvb, 18 + k)) && (n < 23); i++)
        pat[n++] = "DSU"[k];
    pat[n] = 0;
    proto_item_append_text(it, ", TDD %s", pat);
    proto_tree_add_item(t, hf_rrc_tdd_slots, tvb, 17, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_tdd_dl, tvb, 18, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_tdd_s, tvb, 19, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_tdd_ul, tvb, 20, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_tdd_dlsym, tvb, 21, 1, ENC_NA);
    proto_tree_add_item(t, hf_rrc_tdd_ulsym, tvb, 22, 1, ENC_NA);
    }
  info_add(c, wmem_strdup_printf(wmem_packet_scope(), "RRC %s",
                                 val_to_str_const(type, si_vals, "?")));
}

/* -------------------------------------------------------- pdcp, sdap */

static void dissect_pdcp(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                         int lcid)
{
  int len = tvb_reported_length(tvb), ciph;
  proto_item *it;
  proto_tree *t;
  ciph = (lcid == NR_DRB2) ? ((c->cipher & CIPH_DRB2) != 0) :
         (lcid == NR_DRB) ? ((c->cipher >> 3) & 1) : ((c->cipher >> lcid) & 1);
  it = proto_tree_add_item(tree, proto_pdcp, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_pdcp);
  if (lcid < NR_DRB)
    {
    if (len < 6)
      return;
    proto_tree_add_uint(t, hf_pdcp_sn, tvb, 0, 2,
                        tvb_get_ntohs(tvb, 0) & 0x0fff);
    if (ciph)
      {
      proto_tree_add_item(t, hf_pdcp_ciphered, tvb, 2, len - 2, ENC_NA);
      info_add(c, "RRC ciphered");
      return;
      }
    proto_tree_add_item(t, hf_pdcp_mac, tvb, len - 4, 4, ENC_BIG_ENDIAN);
    dissect_rrc(c, tvb_new_subset_length(tvb, 2, len - 6), t);
    return;
    }
  if (len < 2)
    return;
  proto_tree_add_item(t, hf_pdcp_dc, tvb, 0, 1, ENC_NA);
  if (!(tvb_get_uint8(tvb, 0) & 0x80))
    return;
  proto_tree_add_uint(t, hf_pdcp_sn, tvb, 0, 2,
                      tvb_get_ntohs(tvb, 0) & 0x0fff);
  if ((lcid == NR_DRB) && (c->cipher & CIPH_NOSDAP))
    {
    if (len == 2)
      return;
    if (ciph)
      proto_tree_add_item(t, hf_pdcp_ciphered, tvb, 2, len - 2, ENC_NA);
    else
      pdu_ip(c, tvb_new_subset_remaining(tvb, 2), t);
    return;
    }
  if (len < 3)
    return;
  if (c->ul)
    proto_tree_add_item(t, hf_sdap_dc, tvb, 2, 1, ENC_NA);
  else
    {
    proto_tree_add_item(t, hf_sdap_rdi, tvb, 2, 1, ENC_NA);
    proto_tree_add_item(t, hf_sdap_rqi, tvb, 2, 1, ENC_NA);
    }
  proto_tree_add_item(t, hf_sdap_qfi, tvb, 2, 1, ENC_NA);
  if (len == 3)
    return;
  if (ciph)
    proto_tree_add_item(t, hf_pdcp_ciphered, tvb, 3, len - 3, ENC_NA);
  else
    pdu_ip(c, tvb_new_subset_remaining(tvb, 3), t);
}

/* an sdu of the rlc: rrc on srb0, pdcp else */
static void rlc_sdu(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree, int lcid)
{
  if (lcid == 0)
    dissect_rrc(c, tvb, tree);
  else
    dissect_pdcp(c, tvb, tree, lcid);
}

/* ---------------------------------------------------------------- rlc */

static uint64_t flow_key(int ul, int gnb, int ue, int lcid)
{
  return ((uint64_t) ul << 24) | ((uint64_t) gnb << 16) |
         ((uint64_t) ue << 8) | (uint64_t) lcid;
}

static nr_flow_t *flow_of(nr_ctx_t *c, int lcid)
{
  uint64_t key = flow_key(c->ul, c->gnb, c->ue, lcid), *k;
  nr_flow_t *f = (nr_flow_t *) wmem_map_lookup(g_flows, &key);
  if (f)
    return f;
  f = wmem_new0(wmem_file_scope(), nr_flow_t);
  k = wmem_new(wmem_file_scope(), uint64_t);
  *k = key;
  wmem_map_insert(g_flows, k, f);
  return f;
}

static void sdu_drop(nr_flow_t *f, int sn)
{
  if (!f->s[sn])
    return;
  wmem_free(wmem_file_scope(), f->s[sn]->d);
  wmem_free(wmem_file_scope(), f->s[sn]);
  f->s[sn] = NULL;
}

/* a new connection, a resume, a handover: the rlc of the ue at the cell
   anew */
static void flows_reset(nr_ctx_t *c, int gnb)
{
  uint64_t key;
  nr_flow_t *f;
  int ul, l, sn;
  if (PINFO_FD_VISITED(c->pinfo))
    return;
  for (ul = 0; ul < 2; ul++)
    for (l = 1; l <= NR_DRB2; l++)
      {
      key = flow_key(ul, gnb, c->ue, l);
      f = (nr_flow_t *) wmem_map_lookup(g_flows, &key);
      for (sn = 0; f && (sn < NR_SN); sn++)
        sdu_drop(f, sn);
      }
}

/* a segment of sn kept: 1 and the sdu whole when it covers it, -1 a part
   already there, 0 else */
static int seg_put(nr_ctx_t *c, nr_flow_t *f, int sn, tvbuff_t *tvb,
                   int off, int n, int so, int last, nr_whole_t **w)
{
  nr_sdu_t *s = f->s[sn];
  int i, cov;
  if (s && ((uint32_t) (c->slot - s->slot) > NR_STALE))
    {
    sdu_drop(f, sn);
    s = NULL;
    }
  if (!s)
    {
    s = wmem_new0(wmem_file_scope(), nr_sdu_t);
    s->len = -1;
    s->slot = c->slot;
    f->s[sn] = s;
    }
  for (i = 0; i < s->nr; i++)
    if ((s->a[i] == so) && (s->b[i] == so + n))
      return -1;
  if (s->whole || (s->nr >= NR_SEGS) || (so + n > 65535))
    return 0;
  if (so + n > s->cap)
    {
    s->d = (uint8_t *) wmem_realloc(wmem_file_scope(), s->d, so + n);
    s->cap = so + n;
    }
  tvb_memcpy(tvb, s->d + so, off, n);
  s->a[s->nr] = so;
  s->b[s->nr++] = so + n;
  if (last)
    s->len = so + n;
  if (s->len < 0)
    return 0;
  for (cov = 0;;)
    {
    for (i = 0; i < s->nr; i++)
      if ((s->a[i] <= cov) && (s->b[i] > cov))
        break;
    if (i == s->nr)
      break;
    cov = s->b[i];
    }
  if (cov < s->len)
    return 0;
  s->whole = 1;
  *w = wmem_new0(wmem_file_scope(), nr_whole_t);
  (*w)->d = (uint8_t *) wmem_alloc(wmem_file_scope(), s->len ? s->len : 1);
  memcpy((*w)->d, s->d, s->len);
  (*w)->len = s->len;
  return 1;
}

static void dissect_status(tvbuff_t *tvb, proto_tree *t, proto_item *top)
{
  int len = tvb_reported_length(tvb), p = 3, e1, e2, e3, nn = 0;
  proto_tree_add_item(t, hf_rlc_cpt, tvb, 0, 1, ENC_NA);
  if (len < 3)
    return;
  proto_tree_add_uint(t, hf_rlc_ack, tvb, 0, 2,
                      tvb_get_ntohs(tvb, 0) & 0x0fff);
  proto_item_append_text(top, ", STATUS ACK_SN %u",
                         tvb_get_ntohs(tvb, 0) & 0x0fff);
  e1 = tvb_get_uint8(tvb, 2) >> 7;
  proto_tree_add_uint(t, hf_rlc_e1, tvb, 2, 1, e1);
  while (e1 && (p + 2 <= len))
    {
    proto_tree_add_uint(t, hf_rlc_nack, tvb, p, 2,
                        tvb_get_ntohs(tvb, p) >> 4);
    e1 = (tvb_get_uint8(tvb, p + 1) >> 3) & 1;
    e2 = (tvb_get_uint8(tvb, p + 1) >> 2) & 1;
    e3 = (tvb_get_uint8(tvb, p + 1) >> 1) & 1;
    proto_tree_add_uint(t, hf_rlc_e1, tvb, p + 1, 1, e1);
    proto_tree_add_uint(t, hf_rlc_e2, tvb, p + 1, 1, e2);
    proto_tree_add_uint(t, hf_rlc_e3, tvb, p + 1, 1, e3);
    p += 2;
    nn += 1;
    if (e2)
      {
      if (p + 4 > len)
        break;
      proto_tree_add_item(t, hf_rlc_so_start, tvb, p, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(t, hf_rlc_so_end, tvb, p + 2, 2, ENC_BIG_ENDIAN);
      p += 4;
      }
    if (e3)
      p += 1;
    }
  if (nn)
    proto_item_append_text(top, ", %d NACK", nn);
}

/* an amd pdu, or an umd pdu: si, sn, so; the sdu whole in it or put back
   from its segments */
static void dissect_data(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *t,
                         proto_item *top, int lcid, int um)
{
  int len = tvb_reported_length(tvb), si, sn = -1, so = 0, hdr, dup = 0, r;
  nr_whole_t *w = NULL;
  proto_tree *pt;
  tvbuff_t *s;
  const char *what;
  si = (tvb_get_uint8(tvb, 0) >> (um ? 6 : 4)) & 3;
  if (!um)
    proto_tree_add_item(t, hf_rlc_p, tvb, 0, 1, ENC_NA);
  proto_tree_add_uint(t, hf_rlc_si, tvb, 0, 1, si);
  hdr = (um && (si == 0)) ? 1 : ((si >= 2) ? 4 : 2);
  if (hdr > len)
    goto bad;
  if (hdr > 1)
    {
    sn = tvb_get_ntohs(tvb, 0) & 0x0fff;
    proto_tree_add_uint(t, hf_rlc_sn, tvb, 0, 2, sn);
    proto_item_append_text(top, ", SN %d", sn);
    }
  if (hdr == 4)
    {
    so = tvb_get_ntohs(tvb, 2);
    proto_tree_add_item(t, hf_rlc_so, tvb, 2, 2, ENC_BIG_ENDIAN);
    proto_item_append_text(top, " SO %d", so);
    }
  what = (si == 0) ? "an sdu" : (si == 1) ? "the first segment of an sdu" :
         (si == 2) ? "the last segment of an sdu" :
         "a middle segment of an sdu";
  pt = proto_tree_add_subtree_format(t, tvb, hdr, len - hdr, ett_piece, NULL,
                                     "Data, %s, %d bytes", what, len - hdr);
  proto_tree_add_item(pt, hf_rlc_data, tvb, hdr, len - hdr, ENC_NA);
  if (!c->decoded)
    return;
  if (!PINFO_FD_VISITED(c->pinfo))
    {
    if (sn >= 0)
      {
      r = seg_put(c, flow_of(c, lcid), sn, tvb, hdr, len - hdr, so,
                  (si == 0) || (si == 2), &w);
      if (r < 0)
        {
        dup = 1;
        p_add_proto_data(wmem_file_scope(), c->pinfo, proto_nr,
                         KEY_DUP + c->rlcs, (void *) &g_dup_mark);
        }
      else if (w && (si != 0))
        p_add_proto_data(wmem_file_scope(), c->pinfo, proto_nr, c->ends, w);
      }
    }
  else
    dup = (p_get_proto_data(wmem_file_scope(), c->pinfo, proto_nr,
                            KEY_DUP + c->rlcs) != NULL);
  c->rlcs += 1;
  if (dup)
    {
    proto_tree_add_boolean(t, hf_rlc_dup, tvb, 0, 2, true);
    return;
    }
  if (si == 0)
    {
    rlc_sdu(c, tvb_new_subset_remaining(tvb, hdr), pt, lcid);
    return;
    }
  c->frags += 1;
  w = (nr_whole_t *) p_get_proto_data(wmem_file_scope(), c->pinfo, proto_nr,
                                      c->ends);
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
  return;
bad:
  proto_tree_add_item(t, hf_rlc_bad, tvb, 0, len, ENC_NA);
}

static void dissect_rlc(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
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
  if ((lcid == NR_DRB2) && (c->cipher & CIPH_UM))
    {
    proto_item_append_text(it, ", UM, %s",
                           val_to_str_const(lcid, dl_lcid_vals, "?"));
    if (len < 2)
      proto_tree_add_item(t, hf_rlc_bad, tvb, 0, len, ENC_NA);
    else
      dissect_data(c, tvb, t, it, lcid, 1);
    return;
    }
  proto_item_append_text(it, ", AM, %s", val_to_str_const(lcid, dl_lcid_vals,
                                                          "?"));
  if (len < 1)
    return;
  proto_tree_add_item(t, hf_rlc_dc, tvb, 0, 1, ENC_NA);
  if (!(tvb_get_uint8(tvb, 0) & 0x80))
    dissect_status(tvb, t, it);
  else if (len < 3)
    proto_tree_add_item(t, hf_rlc_bad, tvb, 0, len, ENC_NA);
  else
    dissect_data(c, tvb, t, it, lcid, 0);
}

/* ---------------------------------------------------------------- mac */

static int ce_len(int ul, int lcid)
{
  if (ul)
    return (lcid == NR_PHR) ? 2 : (lcid == NR_CRNTI) ? 2 :
           ((lcid == NR_SBSR) || (lcid == NR_STBSR)) ? 1 : -1;
  return (lcid == NR_CR) ? 6 : (lcid == NR_TA) ? 1 : (lcid == NR_DRX) ? 0 :
         -1;
}

static void dissect_ce(nr_ctx_t *c, tvbuff_t *tvb, int off, int l,
                       int lcid, proto_tree *tree)
{
  proto_tree *t;
  int g, k = 1, bm;
  t = proto_tree_add_subtree(tree, tvb, off, l, ett_ce, NULL,
                             val_to_str_const(lcid, c->ul ? ul_lcid_vals :
                                              dl_lcid_vals, "CE"));
  if (!c->ul)
    {
    if (lcid == NR_CR)
      proto_tree_add_item(t, hf_mac_cr, tvb, off, 6, ENC_NA);
    else if (lcid == NR_TA)
      {
      proto_tree_add_item(t, hf_mac_tag, tvb, off, 1, ENC_NA);
      proto_tree_add_item(t, hf_mac_ta, tvb, off, 1, ENC_NA);
      }
    return;
    }
  if (lcid == NR_PHR)
    {
    proto_tree_add_item(t, hf_mac_phr, tvb, off, 1, ENC_NA);
    proto_tree_add_item(t, hf_mac_pcmax, tvb, off + 1, 1, ENC_NA);
    }
  else if (lcid == NR_CRNTI)
    proto_tree_add_item(t, hf_mac_crnti, tvb, off, 2, ENC_BIG_ENDIAN);
  else if ((lcid == NR_SBSR) || (lcid == NR_STBSR))
    {
    proto_tree_add_item(t, hf_mac_lcg, tvb, off, 1, ENC_NA);
    proto_tree_add_item(t, hf_mac_bs, tvb, off, 1, ENC_NA);
    }
  else if (((lcid == NR_LBSR) || (lcid == NR_LTBSR)) && (l >= 1))
    {
    proto_tree_add_item(t, hf_mac_bitmap, tvb, off, 1, ENC_NA);
    bm = tvb_get_uint8(tvb, off);
    for (g = 0; (g < 8) && (k < l); g++)
      if (bm & (1 << g))
        {
        proto_tree_add_uint_format_value(t, hf_mac_lbs, tvb, off + k, 1,
                                         tvb_get_uint8(tvb, off + k),
                                         "%u, LCG %d",
                                         tvb_get_uint8(tvb, off + k), g);
        k += 1;
        }
    }
}

/* TS 38.321 6.1.2: subpdus of a subheader R F LCID L and its sdu or ce */
static void dissect_mac(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), p = 0, lcid, l, var, s, b;
  proto_item *it, *hi;
  proto_tree *t, *h;
  it = proto_tree_add_item(tree, proto_mac, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_mac);
  while (p < len)
    {
    b = tvb_get_uint8(tvb, p);
    lcid = b & 0x3f;
    s = p;
    if (lcid == NR_PAD)
      {
      proto_tree_add_uint(t, hf_mac_padding, tvb, p, len - p, len - p);
      return;
      }
    h = proto_tree_add_subtree_format(t, tvb, p, 1, ett_subh, &hi,
          "Subheader, %s", val_to_str_const(lcid, c->ul ? ul_lcid_vals :
                                            dl_lcid_vals, "reserved"));
    proto_tree_add_item(h, c->ul ? hf_mac_ul_lcid : hf_mac_dl_lcid, tvb, p, 1,
                        ENC_NA);
    var = (lcid <= 32) ||
          (c->ul && ((lcid == NR_LBSR) || (lcid == NR_LTBSR)));
    if (var)
      {
      proto_tree_add_item(h, hf_mac_f, tvb, p, 1, ENC_NA);
      if (b & 0x40)
        {
        if (p + 3 > len)
          goto bad;
        l = tvb_get_ntohs(tvb, p + 1);
        proto_tree_add_uint(h, hf_mac_length, tvb, p + 1, 2, l);
        p += 3;
        }
      else
        {
        if (p + 2 > len)
          goto bad;
        l = tvb_get_uint8(tvb, p + 1);
        proto_tree_add_uint(h, hf_mac_length, tvb, p + 1, 1, l);
        p += 2;
        }
      }
    else
      {
      if ((l = ce_len(c->ul, lcid)) < 0)
        goto bad;
      p += 1;
      }
    proto_item_set_len(hi, p - s);
    if (p + l > len)
      goto bad;
    if ((lcid <= 32) && l)
      dissect_rlc(c, tvb_new_subset_length(tvb, p, l), t, lcid);
    else if (lcid > 32)
      dissect_ce(c, tvb, p, l, lcid, t);
    p += l;
    }
  return;
bad:
  proto_tree_add_item(t, hf_mac_bad, tvb, 0, len, ENC_NA);
}

/* TS 38.321 6.1.5 and 6.2.3: each subpdu E T RAPID and its rar, TA of 12
   bits, the grant of 27, TC-RNTI */
static void dissect_rar(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), p = 0, b, more = 1;
  uint32_t g;
  proto_item *it, *gi;
  proto_tree *t, *r, *gt;
  it = proto_tree_add_item(tree, proto_mac, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", Random Access Response");
  t = proto_item_add_subtree(it, ett_mac);
  while (more && (p < len))
    {
    b = tvb_get_uint8(tvb, p);
    more = b & 0x80;
    if (!(b & 0x40))
      {
      proto_tree_add_item(t, hf_rar_ext, tvb, p, 1, ENC_NA);
      p += 1;
      continue;
      }
    if (p + 8 > len)
      break;
    r = proto_tree_add_subtree_format(t, tvb, p, 8, ett_rar, NULL,
          "RAR, RAPID %d, TC-RNTI 0x%04x", b & 0x3f,
          tvb_get_ntohs(tvb, p + 6));
    proto_tree_add_item(r, hf_rar_ext, tvb, p, 1, ENC_NA);
    proto_tree_add_item(r, hf_rar_type, tvb, p, 1, ENC_NA);
    proto_tree_add_item(r, hf_rar_rapid, tvb, p, 1, ENC_NA);
    proto_tree_add_uint(r, hf_rar_ta, tvb, p + 1, 2, bits(tvb, (p + 1) * 8 + 1,
                                                          12));
    g = bits(tvb, (p + 2) * 8 + 5, 27);
    gi = proto_tree_add_uint(r, hf_rar_grant, tvb, p + 2, 4, g);
    gt = proto_item_add_subtree(gi, ett_grant);
    proto_tree_add_uint(gt, hf_rar_hop, tvb, p + 2, 1, (g >> 26) & 1);
    proto_tree_add_uint(gt, hf_rar_riv, tvb, p + 2, 3, (g >> 12) & 0x3fff);
    proto_tree_add_uint(gt, hf_rar_time, tvb, p + 4, 1, (g >> 8) & 0xf);
    proto_tree_add_uint(gt, hf_rar_mcs, tvb, p + 5, 1, (g >> 4) & 0xf);
    proto_tree_add_uint(gt, hf_rar_tpc, tvb, p + 5, 1, (g >> 1) & 7);
    proto_tree_add_uint(gt, hf_rar_csi, tvb, p + 5, 1, g & 1);
    proto_tree_add_item(r, hf_rar_tcrnti, tvb, p + 6, 2, ENC_BIG_ENDIAN);
    info_add(c, wmem_strdup_printf(wmem_packet_scope(), "RAR %d>0x%04x",
                                   b & 0x3f, tvb_get_ntohs(tvb, p + 6)));
    p += 8;
    }
}

/* ------------------------------------------------------------ ng, gtp */

static void dissect_ng(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), kind, dl, two;
  proto_item *it;
  proto_tree *t;
  tvbuff_t *d;
  if (len < 16)
    return;
  kind = tvb_get_uint8(tvb, 0);
  it = proto_tree_add_item(tree, proto_ng, tvb, 0, -1, ENC_NA);
  proto_item_append_text(it, ", %s", val_to_str_const(kind, ng_vals, "?"));
  t = proto_item_add_subtree(it, ett_ng);
  proto_tree_add_item(t, hf_ng_kind, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_ng_gnb, tvb, 1, 1, ENC_NA);
  if ((kind >= xn_ho_req) && (kind <= xn_fwd))
    proto_tree_add_item(t, hf_ng_peer, tvb, 2, 1, ENC_NA);
  proto_tree_add_item(t, hf_ng_ue, tvb, 3, 1, ENC_NA);
  dl = len - 16;
  d = tvb_new_subset_remaining(tvb, 16);
  switch (kind)
    {
    case ng_initial_ue:
    case ng_ul_nas:
      if (dl)
        dissect_nas(c, d, t, 1);
      break;
    case ng_dl_nas:
      if (dl)
        dissect_nas(c, d, t, 0);
      break;
    case ng_ctx_setup:
      two = tvb_get_ntohl(tvb, 8) ? 4 : 0;
      proto_tree_add_item(t, hf_ng_setup, tvb, 7, 1, ENC_NA);
      proto_tree_add_item(t, hf_ng_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (dl >= 32)
        proto_tree_add_item(t, hf_ng_kgnb, tvb, 16, 32, ENC_NA);
      if (two && (dl >= 36))
        {
        proto_tree_add_item(t, hf_ng_5qi, tvb, 11, 1, ENC_NA);
        proto_tree_add_item(t, hf_ng_teid2, tvb, 48, 4, ENC_BIG_ENDIAN);
        }
      if (dl > 32 + two)
        dissect_nas(c, tvb_new_subset_remaining(tvb, 48 + two), t, 0);
      break;
    case ng_pdu_setup:
      proto_tree_add_item(t, hf_ng_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (tvb_get_ntohl(tvb, 4))
        {
        proto_tree_add_item(t, hf_ng_5qi, tvb, 7, 1, ENC_NA);
        proto_tree_add_item(t, hf_ng_teid2, tvb, 8, 4, ENC_BIG_ENDIAN);
        }
      if (dl)
        dissect_nas(c, d, t, 0);
      break;
    case ng_ctx_setup_resp:
    case ng_pdu_setup_resp:
    case ng_path_switch:
      proto_tree_add_item(t, hf_ng_teid, tvb, 12, 4, ENC_BIG_ENDIAN);
      if (tvb_get_ntohl(tvb, 8))
        proto_tree_add_item(t, hf_ng_teid2, tvb, 8, 4, ENC_BIG_ENDIAN);
      break;
    case ng_release_req:
      proto_tree_add_item(t, hf_ng_cause, tvb, 4, 4, ENC_BIG_ENDIAN);
      break;
    case ng_release_cmd:
      proto_tree_add_item(t, hf_ng_release, tvb, 7, 1, ENC_NA);
      break;
    case xn_ho_req:
      if (dl >= 32)
        proto_tree_add_item(t, hf_ng_kgnb, tvb, 16, 32, ENC_NA);
      if (tvb_get_ntohl(tvb, 4))
        {
        proto_tree_add_item(t, hf_ng_5qi, tvb, 7, 1, ENC_NA);
        proto_tree_add_item(t, hf_ng_teid2, tvb, 8, 4, ENC_BIG_ENDIAN);
        }
      break;
    case xn_ho_ack:
      flows_reset(c, c->gnb);
      proto_tree_add_item(t, hf_ng_rnti, tvb, 6, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(t, hf_ng_preamble, tvb, 11, 1, ENC_NA);
      break;
    case xn_sn_status:
      proto_tree_add_item(t, hf_ng_dl_count, tvb, 4, 4, ENC_BIG_ENDIAN);
      proto_tree_add_item(t, hf_ng_ul_count, tvb, 8, 4, ENC_BIG_ENDIAN);
      if (dl >= 8)
        {
        proto_tree_add_item(t, hf_ng_dl_count2, tvb, 16, 4, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_ng_ul_count2, tvb, 20, 4, ENC_BIG_ENDIAN);
        }
      break;
    case xn_fwd:
      proto_tree_add_boolean(t, hf_ng_flow2, tvb, 4, 4,
                             tvb_get_ntohl(tvb, 4) != 0);
      if (dl)
        pdu_ip(c, d, t);
      break;
    default:
      break;
    }
}

/* TS 29.281 and TS 38.415: the header, its pdu session container */
static void dissect_gtp(nr_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  int len = tvb_reported_length(tvb), hdr = 8, el;
  proto_item *it, *fi;
  proto_tree *t, *ft;
  if (len < 8)
    return;
  if ((tvb_get_uint8(tvb, 0) & 0x07) && (len >= 12))
    hdr = 12;
  if ((hdr == 12) && (tvb_get_uint8(tvb, 11) == 0x85) && (len >= 16))
    {
    el = tvb_get_uint8(tvb, 12) * 4;
    if (12 + el <= len)
      hdr = 12 + el;
    }
  it = proto_tree_add_item(tree, proto_gtp, tvb, 0, hdr, ENC_NA);
  t = proto_item_add_subtree(it, ett_gtp);
  fi = proto_tree_add_item(t, hf_gtp_flags, tvb, 0, 1, ENC_NA);
  ft = proto_item_add_subtree(fi, ett_gtp);
  proto_tree_add_item(ft, hf_gtp_version, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(ft, hf_gtp_pt, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(ft, hf_gtp_e, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_gtp_type, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(t, hf_gtp_length, tvb, 2, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_gtp_teid, tvb, 4, 4, ENC_BIG_ENDIAN);
  if (hdr > 12)
    {
    proto_tree_add_item(t, hf_gtp_next, tvb, 11, 1, ENC_NA);
    proto_tree_add_item(t, hf_gtp_ext_len, tvb, 12, 1, ENC_NA);
    proto_tree_add_item(t, hf_gtp_pdu_type, tvb, 13, 1, ENC_NA);
    proto_tree_add_item(t, hf_gtp_qfi, tvb, 14, 1, ENC_NA);
    }
  if (len > hdr)
    pdu_ip(c, tvb_new_subset_remaining(tvb, hdr), t);
}

/* ------------------------------------------------------------- record */

static const char *proto_name(int kind, int rk, int ng)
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
    case sk_ng:
      return (ng == xn_fwd) ? "Xn-U" :
             ((ng >= xn_ho_req) && (ng < xn_fwd)) ? "XnAP" : "NGAP";
    default:
      return "GTP-U";
    }
}

/* the ng messages of the cell to the amf */
static int ng_up(int k)
{
  return (k == ng_initial_ue) || (k == ng_ul_nas) ||
         (k == ng_ctx_setup_resp) || (k == ng_release_req) ||
         (k == ng_release_complete) || (k == ng_path_switch) ||
         (k == ng_pdu_setup_resp);
}

static int dissect_nr(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                      void *data)
{
  proto_item *it;
  proto_tree *t;
  nr_ctx_t c;
  tvbuff_t *pl;
  int kind, verdict, gnb, ue, rnti, rk, flags, known, ng = 0, nprb, prb0;
  int beam;
  uint32_t extra;
  double sinr;
  const char *src, *dst, *what, *sum, *v, *peer;
  (void) data;
  if ((tvb_captured_length(tvb) < NR_HDR) ||
      (tvb_get_uint8(tvb, 0) != NR_MAGIC))
    return 0;
  kind = tvb_get_uint8(tvb, 2);
  verdict = tvb_get_uint8(tvb, 3) & 0x0f;
  gnb = tvb_get_uint8(tvb, 4);
  ue = tvb_get_uint8(tvb, 5);
  rnti = tvb_get_ntohs(tvb, 6);
  flags = tvb_get_uint8(tvb, 13);
  nprb = tvb_get_uint8(tvb, 11) | (((flags >> 5) & 1) << 8);
  prb0 = tvb_get_uint8(tvb, 12) | (((flags >> 6) & 1) << 8);
  sinr = centi_db(tvb, 14, &known);
  extra = tvb_get_ntohl(tvb, 24);
  /* of a cell of ssb beams, the beam plus 1 in the high byte */
  beam = ((kind >= sk_dl) && (kind <= sk_pucch)) ? (int) (extra >> 24) : 0;
  if (beam)
    extra &= 0x00ffffff;
  rk = (kind == sk_dl) ? ((flags >> 1) & 7) : 0;
  if ((kind == sk_ng) && (tvb_reported_length(tvb) > NR_HDR))
    ng = tvb_get_uint8(tvb, NR_HDR);
  v = val_to_str_const(verdict, verdict_short, "?");
  src = station("gnb", gnb);
  dst = ue ? station("ue", ue) : "all";
  switch (kind)
    {
    case sk_dl:
      if ((rk == rk_c) || (rk == rk_tc))
        what = wmem_strdup_printf(wmem_packet_scope(),
                 "%s 0x%04x h%d tx%d mcs%d %dprb %ub %s%s",
                 val_to_str_const(rk, rk_vals, "?"), rnti,
                 tvb_get_uint8(tvb, 8), tvb_get_uint8(tvb, 9),
                 tvb_get_uint8(tvb, 10), nprb, tvb_get_ntohl(tvb, 20),
                 known ? wmem_strdup_printf(wmem_packet_scope(),
                                            "sinr %.2f dB ", sinr) : "", v);
      else
        what = wmem_strdup_printf(wmem_packet_scope(), "%s mcs%d %dprb %ub",
                 val_to_str_const(rk, rk_vals, "?"), tvb_get_uint8(tvb, 10),
                 nprb, tvb_get_ntohl(tvb, 20));
      if (extra == 1)
        what = wmem_strdup_printf(wmem_packet_scope(), "%s dup", what);
      break;
    case sk_ul:
      src = station("ue", ue);
      dst = station("gnb", gnb);
      what = wmem_strdup_printf(wmem_packet_scope(),
               "RNTI 0x%04x h%d tx%d mcs%d %dprb %ub %s%s", rnti,
               tvb_get_uint8(tvb, 8), tvb_get_uint8(tvb, 9),
               tvb_get_uint8(tvb, 10), nprb, tvb_get_ntohl(tvb, 20),
               known ? wmem_strdup_printf(wmem_packet_scope(),
                                          "sinr %.2f dB ", sinr) : "", v);
      break;
    case sk_prach:
      src = station("ue", ue);
      dst = station("gnb", gnb);
      what = wmem_strdup_printf(wmem_packet_scope(), "preamble %u %s%s",
               extra, known ? wmem_strdup_printf(wmem_packet_scope(),
                                                 "snr %.2f dB ", sinr) : "",
               v);
      break;
    case sk_pucch:
      src = station("ue", ue);
      dst = station("gnb", gnb);
      what = wmem_strdup_printf(wmem_packet_scope(), "%s %s%s",
               (flags == 1) ? wmem_strdup_printf(wmem_packet_scope(),
                                                 "CQI %u", extra) :
               (flags == 4) ? wmem_strdup_printf(wmem_packet_scope(),
                                                 "beam %u", extra) : "SR",
               known ? wmem_strdup_printf(wmem_packet_scope(),
                                          "snr %.2f dB ", sinr) : "", v);
      break;
    case sk_ng:
      if (ng >= xn_ho_req && ng <= xn_fwd)
        {
        peer = station("gnb", (int) extra);
        dst = peer;
        }
      else if (ng_up(ng))
        dst = "amf";
      else
        {
        dst = src;
        src = "amf";
        }
      what = val_to_str_const(ng, ng_vals, "?");
      break;
    case sk_gtpu:
      if (flags & 1)
        {
        dst = src;
        src = "upf";
        }
      else
        dst = "upf";
      what = wmem_strdup_printf(wmem_packet_scope(), "teid 0x%08x", extra);
      break;
    default:
      what = "?";
      break;
    }
  if (beam)
    what = wmem_strdup_printf(wmem_packet_scope(), "%s b%d", what, beam - 1);
  col_set_str(pinfo->cinfo, COL_PROTOCOL, proto_name(kind, rk, ng));
  set_address(&pinfo->src, AT_STRINGZ, (int) strlen(src) + 1, src);
  set_address(&pinfo->dst, AT_STRINGZ, (int) strlen(dst) + 1, dst);
  sum = wmem_strdup_printf(wmem_packet_scope(), "%s %s>%s", what, src, dst);
  col_add_str(pinfo->cinfo, COL_INFO, sum);
  it = proto_tree_add_protocol_format(tree, proto_nr, tvb, 0, NR_HDR,
                                      "Cloonix NR, %s", sum);
  t = proto_item_add_subtree(it, ett_nr);
  proto_tree_add_item(t, hf_kind, tvb, 2, 1, ENC_NA);
  proto_tree_add_item(t, hf_verdict, tvb, 3, 1, ENC_NA);
  proto_tree_add_item(t, hf_mu, tvb, 3, 1, ENC_NA);
  proto_tree_add_item(t, hf_gnb, tvb, 4, 1, ENC_NA);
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
      proto_tree_add_boolean(t, hf_dup, tvb, 24, 4, extra);
      }
    }
  if ((kind == sk_dl) || (kind == sk_ul))
    {
    proto_tree_add_item(t, hf_harq, tvb, 8, 1, ENC_NA);
    proto_tree_add_item(t, hf_ntx, tvb, 9, 1, ENC_NA);
    proto_tree_add_item(t, hf_mcs, tvb, 10, 1, ENC_NA);
    proto_tree_add_uint(t, hf_nprb, tvb, 11, 1, nprb);
    proto_tree_add_uint(t, hf_prb0, tvb, 12, 1, prb0);
    proto_tree_add_item(t, hf_tbs, tvb, 20, 4, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_cipher, tvb, 19, 1, ENC_NA);
    }
  if (kind == sk_pucch)
    {
    proto_tree_add_item(t, hf_pucch, tvb, 13, 1, ENC_NA);
    if (flags == 1)
      proto_tree_add_uint(t, hf_cqi, tvb, 24, 4, extra);
    }
  if (kind == sk_prach)
    proto_tree_add_uint(t, hf_preamble, tvb, 24, 4, extra);
  if (beam)
    proto_tree_add_uint(t, hf_beam, tvb, 24, 1, (uint32_t) (beam - 1));
  if ((kind == sk_ng) && (ng >= xn_ho_req) && (ng <= xn_fwd))
    proto_tree_add_item(t, hf_peer, tvb, 24, 4, ENC_BIG_ENDIAN);
  if (kind == sk_gtpu)
    proto_tree_add_item(t, hf_down, tvb, 13, 1, ENC_NA);
  if (known)
    proto_tree_add_double(t, hf_sinr, tvb, 14, 2, sinr);
  proto_tree_add_item(t, hf_sfn, tvb, 16, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_slot, tvb, 18, 1, ENC_NA);
  proto_tree_add_item(t, hf_slots, tvb, 28, 4, ENC_BIG_ENDIAN);
  if (tvb_reported_length(tvb) <= NR_HDR)
    return tvb_captured_length(tvb);
  pl = tvb_new_subset_remaining(tvb, NR_HDR);
  memset(&c, 0, sizeof(c));
  c.pinfo = pinfo;
  c.top = tree;
  c.kind = kind;
  c.ul = (kind == sk_ul);
  c.gnb = gnb;
  c.ue = ue;
  c.decoded = (verdict == vd_ok) && !((kind == sk_dl) && (extra == 1));
  c.cipher = tvb_get_uint8(tvb, 19);
  c.slot = tvb_get_ntohl(tvb, 28);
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
  else if (kind == sk_ng)
    dissect_ng(&c, pl, tree);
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

void proto_register_nr(void)
{
  static hf_register_info hf[] = {
    { &hf_kind, { "Kind", "nr.kind", FT_UINT8, BASE_DEC, VALS(kind_vals),
      0x0, NULL, HFILL }},
    { &hf_verdict, { "Verdict", "nr.verdict", FT_UINT8, BASE_DEC,
      VALS(verdict_vals), 0x0f, NULL, HFILL }},
    { &hf_mu, { "Numerology", "nr.mu", FT_UINT8, BASE_DEC, VALS(mu_vals),
      0x70, NULL, HFILL }},
    { &hf_gnb, { "Cell", "nr.gnb", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_ue, { "UE", "nr.ue", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_rnti, { "RNTI", "nr.rnti", FT_UINT16, BASE_HEX, NULL, 0x0, NULL,
      HFILL }},
    { &hf_harq, { "HARQ process", "nr.harq", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ntx, { "Transmission", "nr.ntx", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_mcs, { "MCS", "nr.mcs", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_nprb, { "PRBs", "nr.nprb", FT_UINT16, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_prb0, { "First PRB", "nr.prb0", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rk, { "RNTI kind", "nr.rnti_kind", FT_UINT8, BASE_DEC,
      VALS(rk_vals), 0x0e, NULL, HFILL }},
    { &hf_ndi, { "NDI", "nr.ndi", FT_BOOLEAN, 8, NULL, 0x01, NULL, HFILL }},
    { &hf_pucch, { "Control", "nr.pucch", FT_UINT8, BASE_DEC,
      VALS(pucch_vals), 0x0, NULL, HFILL }},
    { &hf_down, { "Downlink", "nr.down", FT_BOOLEAN, 8, NULL, 0x01,
      NULL, HFILL }},
    { &hf_sinr, { "SINR", "nr.sinr", FT_DOUBLE, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sfn, { "SFN", "nr.sfn", FT_UINT16, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_slot, { "Slot", "nr.slot", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_cipher, { "Ciphered", "nr.ciphered", FT_UINT8, BASE_HEX, NULL,
      0x0, NULL,
      HFILL }},
    { &hf_tbs, { "TBS", "nr.tbs", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_dup, { "Duplicate", "nr.dup", FT_BOOLEAN, 32, NULL, 0x1,
      NULL, HFILL }},
    { &hf_preamble, { "Preamble", "nr.preamble", FT_UINT32, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_cqi, { "CQI", "nr.cqi", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_beam, { "SSB beam", "nr.beam", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_peer, { "Peer cell", "nr.peer", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_slots, { "Slots", "nr.slots", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sdu_len, { "IP packet length", "nr.ip_len", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_mac[] = {
    { &hf_mac_dl_lcid, { "LCID", "mac-nr.dlsch.lcid", FT_UINT8, BASE_DEC,
      VALS(dl_lcid_vals), 0x3f, NULL, HFILL }},
    { &hf_mac_ul_lcid, { "LCID", "mac-nr.ulsch.lcid", FT_UINT8, BASE_DEC,
      VALS(ul_lcid_vals), 0x3f, NULL, HFILL }},
    { &hf_mac_f, { "Format", "mac-nr.subheader.f", FT_BOOLEAN, 8, NULL, 0x40,
      NULL, HFILL }},
    { &hf_mac_length, { "Length", "mac-nr.subheader.length", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_crnti, { "C-RNTI", "mac-nr.control.crnti", FT_UINT16,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_cr, { "UE Contention Resolution Identity",
      "mac-nr.control.ue-contention-resolution.identity", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_tag, { "TAG Id", "mac-nr.control.timing-advance.tag-id",
      FT_UINT8, BASE_DEC, NULL, 0xc0, NULL, HFILL }},
    { &hf_mac_ta, { "Timing Advance", "mac-nr.control.timing-advance.command",
      FT_UINT8, BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_mac_lcg, { "LCG", "mac-nr.control.bsr.short.lcg", FT_UINT8,
      BASE_DEC, NULL, 0xe0, NULL, HFILL }},
    { &hf_mac_bs, { "Buffer Size", "mac-nr.control.bsr.short.bs-lcg",
      FT_UINT8, BASE_DEC, NULL, 0x1f, NULL,
      HFILL }},
    { &hf_mac_bitmap, { "LCGs", "mac-nr.control.bsr.long.lcg-bitmap",
      FT_UINT8, BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_lbs, { "Buffer Size", "mac-nr.control.bsr.long.bs-lcg",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_mac_phr, { "Power Headroom", "mac-nr.control.se-phr.ph",
      FT_UINT8, BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_mac_pcmax, { "PCMAX,f,c", "mac-nr.control.se-phr.pcmax_f_c",
      FT_UINT8, BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_mac_padding, { "Padding", "mac-nr.padding-length", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_mac_bad, { "Subheaders that do not hold", "mac-nr.bad", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_ext, { "Extension", "mac-nr.rar.e", FT_BOOLEAN, 8, NULL, 0x80,
      NULL, HFILL }},
    { &hf_rar_type, { "Type", "mac-nr.rar.t", FT_UINT8, BASE_DEC, NULL, 0x40,
      NULL, HFILL }},
    { &hf_rar_rapid, { "RAPID", "mac-nr.rar.rapid", FT_UINT8, BASE_DEC,
      NULL, 0x3f, NULL, HFILL }},
    { &hf_rar_ta, { "Timing Advance", "mac-nr.rar.ta", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rar_grant, { "UL Grant", "mac-nr.rar.grant", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rar_hop, { "Frequency hopping", "mac-nr.rar.grant.hopping",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_riv, { "PUSCH frequency resource allocation",
      "mac-nr.rar.grant.fra", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rar_time, { "PUSCH time resource allocation",
      "mac-nr.rar.grant.tra", FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_mcs, { "MCS", "mac-nr.rar.grant.mcs", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rar_tpc, { "TPC", "mac-nr.rar.grant.tpc", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rar_csi, { "CSI request", "mac-nr.rar.grant.csi", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rar_tcrnti, { "Temporary C-RNTI", "mac-nr.rar.temp_crnti",
      FT_UINT16, BASE_HEX, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_rlc[] = {
    { &hf_rlc_dc, { "D/C", "rlc-nr.am.dc", FT_UINT8, BASE_DEC,
      VALS(dc_vals), 0x80, NULL, HFILL }},
    { &hf_rlc_p, { "Poll Bit", "rlc-nr.am.p", FT_UINT8, BASE_DEC, NULL,
      0x40, NULL, HFILL }},
    { &hf_rlc_si, { "Segmentation Info", "rlc-nr.am.si", FT_UINT8, BASE_DEC,
      VALS(si_vals_rlc), 0x0, NULL, HFILL }},
    { &hf_rlc_sn, { "SN", "rlc-nr.am.sn", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rlc_so, { "Segment Offset", "rlc-nr.am.so", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_cpt, { "CPT", "rlc-nr.am.cpt", FT_UINT8, BASE_DEC, NULL, 0x70,
      NULL, HFILL }},
    { &hf_rlc_ack, { "ACK_SN", "rlc-nr.am.ack-sn", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_nack, { "NACK_SN", "rlc-nr.am.nack-sn", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_e1, { "E1", "rlc-nr.am.e1", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rlc_e2, { "E2", "rlc-nr.am.e2", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rlc_e3, { "E3", "rlc-nr.am.e3", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rlc_so_start, { "SOstart", "rlc-nr.am.so-start", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_so_end, { "SOend", "rlc-nr.am.so-end", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_data, { "Data", "rlc-nr.data", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rlc_bad, { "A header that does not hold", "rlc-nr.bad", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rlc_dup, { "Duplicate", "rlc-nr.duplicate", FT_BOOLEAN, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_pdcp[] = {
    { &hf_pdcp_sn, { "Sequence Number", "pdcp-nr.seq-num", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_pdcp_mac, { "MAC-I", "pdcp-nr.mac", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_pdcp_dc, { "D/C", "pdcp-nr.pdu-type", FT_UINT8, BASE_DEC,
      VALS(dc_vals), 0x80, NULL, HFILL }},
    { &hf_pdcp_ciphered, { "Ciphered data", "pdcp-nr.ciphered", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_sdap_rdi, { "RDI", "pdcp-nr.sdap.rdi", FT_BOOLEAN, 8, NULL, 0x80,
      NULL, HFILL }},
    { &hf_sdap_rqi, { "RQI", "pdcp-nr.sdap.rqi", FT_BOOLEAN, 8, NULL, 0x40,
      NULL, HFILL }},
    { &hf_sdap_dc, { "D/C", "pdcp-nr.sdap.dc", FT_UINT8, BASE_DEC,
      VALS(dc_vals), 0x80, NULL, HFILL }},
    { &hf_sdap_qfi, { "QFI", "pdcp-nr.sdap.qfi", FT_UINT8, BASE_DEC, NULL,
      0x3f, NULL,
      HFILL }},
  };
  static hf_register_info hf_rrc[] = {
    { &hf_rrc_type, { "Message", "nrrrc.type", FT_UINT8, BASE_DEC,
      VALS(rrc_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_tid, { "Transaction", "nrrrc.tid", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_stmsi, { "5G-S-TMSI", "nrrrc.s_tmsi", FT_BOOLEAN, 8, NULL,
      0x10, NULL,
      HFILL }},
    { &hf_rrc_cause, { "Establishment cause", "nrrrc.cause", FT_UINT8,
      BASE_DEC, VALS(est_vals), 0x0f, NULL, HFILL }},
    { &hf_rrc_ue_id, { "UE identity", "nrrrc.ue_id", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_nea, { "Ciphering", "nrrrc.nea", FT_UINT8, BASE_DEC,
      VALS(nea_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_nia, { "Integrity", "nrrrc.nia", FT_UINT8, BASE_DEC,
      VALS(nia_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_cat, { "UE capability", "nrrrc.capability", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_drb, { "DRB1 setup", "nrrrc.reconf.drb", FT_BOOLEAN, 8, NULL,
      0x01, NULL, HFILL }},
    { &hf_rrc_meas, { "Measurement config", "nrrrc.reconf.meas",
      FT_BOOLEAN, 8, NULL, 0x02, NULL, HFILL }},
    { &hf_rrc_mob, { "Reconfiguration with sync", "nrrrc.reconf.sync",
      FT_BOOLEAN, 8, NULL, 0x04, NULL, HFILL }},
    { &hf_rrc_nas, { "Dedicated NAS", "nrrrc.reconf.nas", FT_BOOLEAN, 8,
      NULL, 0x08, NULL, HFILL }},
    { &hf_rrc_drb2, { "DRB2 setup", "nrrrc.reconf.drb2", FT_BOOLEAN, 8,
      NULL, 0x10, NULL, HFILL }},
    { &hf_rrc_5qi, { "5QI of DRB2", "nrrrc.5qi", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_target, { "Target cell", "nrrrc.target", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_rnti, { "New C-RNTI", "nrrrc.new_rnti", FT_UINT16, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_preamble, { "Dedicated preamble", "nrrrc.preamble", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_a3, { "A3 offset", "nrrrc.a3", FT_DOUBLE, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_hyst, { "Hysteresis", "nrrrc.hyst", FT_DOUBLE, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_ttt, { "Time to trigger", "nrrrc.ttt", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_rel, { "Release cause", "nrrrc.release_cause", FT_UINT8,
      BASE_DEC, VALS(rel_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_srsrp, { "Serving RSRP", "nrrrc.serving_rsrp", FT_DOUBLE,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_ncell, { "Neighbour cell", "nrrrc.neighbour", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_nrsrp, { "Neighbour RSRP", "nrrrc.neighbour_rsrp", FT_DOUBLE,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_records, { "Paging records", "nrrrc.paging_records",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_tmsi, { "5G-TMSI", "nrrrc.tmsi", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_irnti, { "I-RNTI", "nrrrc.irnti", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_rcause, { "Resume cause", "nrrrc.resume_cause", FT_UINT8,
      BASE_DEC, VALS(resume_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_suspend, { "Suspend", "nrrrc.suspend", FT_BOOLEAN, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_si, { "System information", "nrrrc.si", FT_UINT8, BASE_DEC,
      VALS(si_vals), 0x0, NULL, HFILL }},
    { &hf_rrc_mcc, { "MCC", "nrrrc.mcc", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_mnc, { "MNC", "nrrrc.mnc", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_tac, { "TAC", "nrrrc.tac", FT_UINT24, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_nci, { "NR cell identity", "nrrrc.nci", FT_UINT64, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_pci, { "PCI", "nrrrc.pci", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_arfcn, { "NR-ARFCN", "nrrrc.arfcn", FT_UINT24, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_rrc_tdd_slots, { "Slots of the TDD period", "nrrrc.tdd.slots",
      FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rrc_tdd_dl, { "nrofDownlinkSlots", "nrrrc.tdd.dl_slots", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_tdd_s, { "Special slots", "nrrrc.tdd.special", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_tdd_ul, { "nrofUplinkSlots", "nrrrc.tdd.ul_slots", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rrc_tdd_dlsym, { "nrofDownlinkSymbols", "nrrrc.tdd.dl_symbols",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_rrc_tdd_ulsym, { "nrofUplinkSymbols", "nrrrc.tdd.ul_symbols",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
  };
  static hf_register_info hf_nas[] = {
    { &hf_nas_epd, { "Extended protocol discriminator", "nas-5gs.epd",
      FT_UINT8, BASE_HEX, VALS(epd_vals), 0x0, NULL, HFILL }},
    { &hf_nas_sht, { "Security header type", "nas-5gs.security_header_type",
      FT_UINT8, BASE_DEC, VALS(sht_vals), 0x0f, NULL, HFILL }},
    { &hf_nas_mac, { "Message authentication code", "nas-5gs.msg_auth_code",
      FT_UINT32, BASE_HEX, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_seq, { "Sequence number", "nas-5gs.seq_no", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mm, { "Message type", "nas-5gs.mm.message_type", FT_UINT8,
      BASE_HEX, VALS(mm_vals), 0x0, NULL, HFILL }},
    { &hf_nas_sm, { "Message type", "nas-5gs.sm.message_type", FT_UINT8,
      BASE_HEX, VALS(sm_vals), 0x0, NULL, HFILL }},
    { &hf_nas_ksi, { "NAS key set identifier", "nas-5gs.mm.nas_key_set_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_reg_type, { "5GS registration type", "nas-5gs.mm.5gs_reg_type",
      FT_UINT8, BASE_DEC, VALS(reg_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_for, { "Follow-On Request bit", "nas-5gs.mm.for",
      FT_BOOLEAN, 8, NULL, 0x08, NULL, HFILL }},
    { &hf_nas_id_type, { "Type of identity", "nas-5gs.mm.type_id",
      FT_UINT8, BASE_DEC, VALS(id_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_supi_fmt, { "SUPI format", "nas-5gs.mm.suci.supi_fmt",
      FT_UINT8, BASE_DEC, NULL, 0x70, NULL, HFILL }},
    { &hf_nas_mcc, { "MCC", "nas-5gs.mm.mcc", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_mnc, { "MNC", "nas-5gs.mm.mnc", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_ri, { "Routing indicator", "nas-5gs.mm.suci.routing_indicator",
      FT_STRING, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_scheme, { "Protection scheme Id", "nas-5gs.mm.suci.scheme_id",
      FT_UINT8, BASE_DEC, VALS(scheme_vals), 0x0f, NULL, HFILL }},
    { &hf_nas_pki, { "Home network public key identifier",
      "nas-5gs.mm.suci.pki", FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_msin, { "MSIN", "nas-5gs.mm.suci.msin", FT_STRING, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_eph, { "ECC ephemeral public key",
      "nas-5gs.mm.suci.ecc_pub_key", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL,
      HFILL }},
    { &hf_nas_suci_ct, { "Ciphertext", "nas-5gs.mm.suci.cipher_text",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_suci_mac, { "MAC tag", "nas-5gs.mm.suci.mac_tag", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_region, { "AMF Region ID", "nas-5gs.mm.amf_region_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_set, { "AMF Set ID", "nas-5gs.mm.amf_set_id", FT_UINT16,
      BASE_DEC, NULL, 0xffc0, NULL, HFILL }},
    { &hf_nas_ptr, { "AMF Pointer", "nas-5gs.mm.amf_pointer", FT_UINT8,
      BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_nas_tmsi, { "5G-TMSI", "nas-5gs.mm.5g_tmsi", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_tac, { "TAC", "nas-5gs.mm.tac", FT_UINT24, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_cause, { "5GMM cause", "nas-5gs.mm.5gmm_cause", FT_UINT8,
      BASE_DEC, VALS(mm_cause_vals), 0x0, NULL, HFILL }},
    { &hf_nas_sm_cause, { "5GSM cause", "nas-5gs.sm.5gsm_cause", FT_UINT8,
      BASE_DEC, VALS(sm_cause_vals), 0x0, NULL, HFILL }},
    { &hf_nas_nea, { "Type of ciphering algorithm", "nas-5gs.mm.nas_sec_algo_enc",
      FT_UINT8, BASE_DEC, VALS(nea_vals), 0xf0, NULL, HFILL }},
    { &hf_nas_nia, { "Type of integrity protection algorithm",
      "nas-5gs.mm.nas_sec_algo_ip", FT_UINT8, BASE_DEC, VALS(nia_vals),
      0x0f, NULL, HFILL }},
    { &hf_nas_cap, { "UE security capability", "nas-5gs.mm.ue_sec_cap",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_abba, { "ABBA", "nas-5gs.mm.abba_contents", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_rand, { "RAND", "nas-5gs.mm.rand", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_autn, { "AUTN", "nas-5gs.mm.autn", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_res, { "RES*", "nas-5gs.mm.res_star", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nas_auts, { "AUTS", "nas-5gs.mm.auts", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_rinmr, { "RINMR", "nas-5gs.mm.rinmr", FT_BOOLEAN, 8, NULL,
      0x02, NULL, HFILL }},
    { &hf_nas_result, { "5GS registration result",
      "nas-5gs.mm.reg_res.res", FT_UINT8, BASE_DEC, NULL, 0x07,
      NULL, HFILL }},
    { &hf_nas_sst, { "SST", "nas-5gs.mm.sst", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_nas_sd, { "SD", "nas-5gs.mm.sd", FT_UINT24, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_nas_pct, { "Payload container type", "nas-5gs.mm.pld_cont_type",
      FT_UINT8, BASE_DEC, NULL, 0x0f, NULL, HFILL }},
    { &hf_nas_psi, { "PDU session identity", "nas-5gs.pdu_session_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_pti, { "Procedure transaction identity", "nas-5gs.proc_trans_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_req_type, { "Request type", "nas-5gs.mm.req_type", FT_UINT8,
      BASE_DEC, VALS(req_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_dnn, { "DNN", "nas-5gs.cmn.dnn", FT_STRING, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_sess_type, { "PDU session type", "nas-5gs.sm.pdu_session_type",
      FT_UINT8, BASE_DEC, VALS(sess_type_vals), 0x07, NULL, HFILL }},
    { &hf_nas_ssc, { "SSC mode", "nas-5gs.sm.sc_mode", FT_UINT8, BASE_DEC,
      NULL, 0x70, NULL, HFILL }},
    { &hf_nas_rule_id, { "QoS rule identifier", "nas-5gs.sm.qos_rule_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_rule_op, { "Rule operation code", "nas-5gs.sm.rop", FT_UINT8,
      BASE_DEC, VALS(rule_op_vals), 0xe0, NULL, HFILL }},
    { &hf_nas_dqr, { "DQR", "nas-5gs.sm.dqr", FT_BOOLEAN, 8, NULL, 0x10,
      NULL, HFILL }},
    { &hf_nas_nf, { "Number of packet filters", "nas-5gs.sm.nof_pkt_filters",
      FT_UINT8, BASE_DEC, NULL, 0x0f, NULL, HFILL }},
    { &hf_nas_flt_dir, { "Packet filter direction", "nas-5gs.sm.pkt_flt_dir",
      FT_UINT8, BASE_DEC, VALS(flt_dir_vals), 0x30, NULL, HFILL }},
    { &hf_nas_flt_id, { "Packet filter identifier", "nas-5gs.sm.pkt_flt_id",
      FT_UINT8, BASE_DEC, NULL, 0x0f, NULL, HFILL }},
    { &hf_nas_flt_all, { "Match-all", "nas-5gs.sm.pf_match_all", FT_BOOLEAN,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_flt_proto, { "Protocol identifier", "nas-5gs.sm.proto_id",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_flt_local, { "Local port range", "nas-5gs.sm.local_port",
      FT_BOOLEAN, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_flt_lo, { "Low port", "nas-5gs.sm.port_low", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_flt_hi, { "High port", "nas-5gs.sm.port_high", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_prec, { "QoS rule precedence", "nas-5gs.sm.qos_rule_precedence",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_qfi, { "QoS flow identifier", "nas-5gs.sm.qfi", FT_UINT8,
      BASE_DEC, NULL, 0x3f, NULL, HFILL }},
    { &hf_nas_5qi, { "5QI", "nas-5gs.sm.5qi", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nas_gfbr_ul, { "GFBR uplink", "nas-5gs.sm.gfbr_ul", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_gfbr_dl, { "GFBR downlink", "nas-5gs.sm.gfbr_dl", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mfbr_ul, { "MFBR uplink", "nas-5gs.sm.mfbr_ul", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_mfbr_dl, { "MFBR downlink", "nas-5gs.sm.mfbr_dl", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_ambr_dl, { "Session-AMBR downlink", "nas-5gs.sm.ambr_dl",
      FT_UINT32, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_ambr_ul, { "Session-AMBR uplink", "nas-5gs.sm.ambr_ul",
      FT_UINT32, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_ipv4, { "PDU address information", "nas-5gs.sm.pdu_addr_inf_ipv4",
      FT_IPv4, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_iid, { "PDU address IPv6 interface identifier",
      "nas-5gs.sm.pdu_addr_inf_ipv6", FT_BYTES, SEP_COLON, NULL, 0x0, NULL,
      HFILL }},
    { &hf_nas_serv_type, { "Service type", "nas-5gs.mm.serv_type", FT_UINT8,
      BASE_DEC, VALS(serv_type_vals), 0x70, NULL, HFILL }},
    { &hf_nas_switch_off, { "Switch off", "nas-5gs.mm.switch_off",
      FT_BOOLEAN, 8, NULL, 0x08, NULL, HFILL }},
    { &hf_nas_dereg_acc, { "Access type", "nas-5gs.mm.acc_type", FT_UINT8,
      BASE_DEC, NULL, 0x03, NULL, HFILL }},
    { &hf_nas_ciphered, { "Ciphered message", "nas-5gs.ciphered_msg",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nas_len, { "Payload container length", "nas-5gs.mm.pld_cont_len",
      FT_UINT16, BASE_DEC, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_ng[] = {
    { &hf_ng_kind, { "Message", "nrng.kind", FT_UINT8, BASE_DEC,
      VALS(ng_vals), 0x0, NULL, HFILL }},
    { &hf_ng_gnb, { "Cell", "nrng.gnb", FT_UINT8, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ng_peer, { "Peer cell", "nrng.peer", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_ng_ue, { "UE", "nrng.ue", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_ng_teid, { "TEID", "nrng.teid", FT_UINT32, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ng_cause, { "Cause", "nrng.cause", FT_UINT32, BASE_DEC,
      VALS(ng_cause_vals), 0x0, NULL, HFILL }},
    { &hf_ng_release, { "Deregistration", "nrng.deregistration", FT_BOOLEAN,
      8, NULL, 0x01, NULL, HFILL }},
    { &hf_ng_setup, { "With a capability enquiry", "nrng.first", FT_BOOLEAN,
      8, NULL, 0x01, NULL, HFILL }},
    { &hf_ng_rnti, { "C-RNTI in the target", "nrng.rnti", FT_UINT16,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_preamble, { "Dedicated preamble", "nrng.preamble", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_dl_count, { "DL COUNT", "nrng.dl_count", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_ng_ul_count, { "UL COUNT", "nrng.ul_count", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_ng_dl_count2, { "DL COUNT of DRB2", "nrng.dl_count2", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_ul_count2, { "UL COUNT of DRB2", "nrng.ul_count2", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_5qi, { "5QI of the second flow", "nrng.5qi", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_teid2, { "TEID of the second flow", "nrng.teid2", FT_UINT32,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_flow2, { "Of the second flow", "nrng.flow2", FT_BOOLEAN,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_ng_kgnb, { "KgNB", "nrng.kgnb", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
  };
  static hf_register_info hf_gtp[] = {
    { &hf_gtp_e, { "Extension header flag", "gtp.flags.e", FT_BOOLEAN, 8,
      NULL, 0x04, NULL, HFILL }},
    { &hf_gtp_next, { "Next extension header type", "gtp.next", FT_UINT8,
      BASE_HEX, VALS(gtp_next_vals), 0x0, NULL, HFILL }},
    { &hf_gtp_ext_len, { "Extension Header Length", "gtp.ext_hdr.length",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_gtp_pdu_type, { "PDU Type", "gtp.ext_hdr.pdu_ses_cont.pdu_type",
      FT_UINT8, BASE_DEC, VALS(gtp_pdu_vals), 0xf0, NULL, HFILL }},
    { &hf_gtp_qfi, { "QoS Flow Identifier (QFI)",
      "gtp.ext_hdr.pdu_ses_cont.qos_flow_id", FT_UINT8, BASE_DEC, NULL,
      0x3f, NULL, HFILL }},
  };
  static int *ett[] = {
    &ett_nr, &ett_mac, &ett_subh, &ett_ce, &ett_rar, &ett_grant, &ett_rlc,
    &ett_piece, &ett_pdcp, &ett_rrc, &ett_nas, &ett_nas_ie, &ett_ng,
    &ett_gtp, &ett_sdu,
  };
  proto_nr = proto_register_protocol("Cloonix NR", "NR", "nr");
  proto_mac = proto_register_protocol("NR MAC", "MAC-NR", "mac-nr");
  proto_rlc = proto_register_protocol("NR RLC", "RLC-NR", "rlc-nr");
  proto_pdcp = proto_register_protocol("NR PDCP", "PDCP-NR", "pdcp-nr");
  proto_rrc = proto_register_protocol("Cloonix NR RRC", "NRRRC", "nrrrc");
  proto_nas = proto_register_protocol("Non-Access-Stratum 5GS (NAS)PDU",
                                      "NAS-5GS", "nas-5gs");
  proto_ng = proto_register_protocol("Cloonix NR NG and Xn", "NRNG",
                                     "nrng");
  proto_register_field_array(proto_nr, hf, array_length(hf));
  proto_register_field_array(proto_mac, hf_mac, array_length(hf_mac));
  proto_register_field_array(proto_rlc, hf_rlc, array_length(hf_rlc));
  proto_register_field_array(proto_pdcp, hf_pdcp, array_length(hf_pdcp));
  proto_register_field_array(proto_rrc, hf_rrc, array_length(hf_rrc));
  proto_register_field_array(proto_nas, hf_nas, array_length(hf_nas));
  proto_register_field_array(proto_ng, hf_ng, array_length(hf_ng));
  proto_register_field_array(proto_nr, hf_gtp, array_length(hf_gtp));
  proto_register_subtree_array(ett, array_length(ett));
  g_flows = wmem_map_new_autoreset(wmem_epan_scope(), wmem_file_scope(),
                                   g_int64_hash, g_int64_equal);
  nr_handle = register_dissector("nr", dissect_nr, proto_nr);
}

/* gtp and its fields those the lte registered */
void proto_reg_handoff_nr(void)
{
  ip_handle = find_dissector_add_dependency("ip", proto_nr);
  ipv6_handle = find_dissector_add_dependency("ipv6", proto_nr);
  data_handle = find_dissector("data");
  proto_gtp = proto_get_id_by_filter_name("gtp");
  hf_gtp_flags = proto_registrar_get_id_byname("gtp.flags");
  hf_gtp_version = proto_registrar_get_id_byname("gtp.flags.version");
  hf_gtp_pt = proto_registrar_get_id_byname("gtp.flags.payload");
  hf_gtp_type = proto_registrar_get_id_byname("gtp.message");
  hf_gtp_length = proto_registrar_get_id_byname("gtp.length");
  hf_gtp_teid = proto_registrar_get_id_byname("gtp.teid");
  dissector_add_uint("wtap_encap", WTAP_ENCAP_USER2, nr_handle);
}

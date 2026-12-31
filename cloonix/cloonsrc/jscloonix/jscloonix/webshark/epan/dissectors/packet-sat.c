/* packet-sat.c
 * The sky of a cloonix sat (cloonix-sat), link type 147 (USER0): one
 * record per reception, the cloonix sat header of 32 bytes then the bytes
 * of the transmission: a BBFrame of GSE packets (EN 302 307-1, TS 102 606-1),
 * a DVB-RCS2 burst of RLE ppdus (TS 103 179), a Slotted Aloha replica, a
 * control message. The frames inside are put back whole, fragment after
 * fragment, per receiver, and given to the ethernet dissector. Field names
 * follow the wireshark dissectors where they exist: dvb-s2_bb.*, dvb-s2_gse.*.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <stdio.h>
#include <epan/packet.h>
#include <epan/proto_data.h>
#include <epan/address.h>
#include <epan/column-utils.h>
#include <wsutil/array.h>
#include <wsutil/wmem/wmem_map.h>
#include <wiretap/wtap.h>

void proto_register_sat(void);
void proto_reg_handoff_sat(void);

#define SAT_HDR 32
#define SAT_MAGIC 0xC5
#define ST_GW 0
#define ST_ALL 31
#define ST_SAT 32

enum { sk_bbf = 1, sk_burst, sk_sa, sk_scpc, sk_ctl };
enum { lk_fwd = 1, lk_rtn, lk_mesh, lk_obp, lk_feeder, lk_up };
enum { vd_ok = 0, vd_lost, vd_uplink, vd_coll };
enum { ctl_logon_req = 1, ctl_logon_resp, ctl_ttp, ctl_sac, ctl_sa_ack,
       ctl_cni, ctl_logoff };

static int proto_sat, proto_bb, proto_gse, proto_rle, proto_sig;

static int hf_kind, hf_link, hf_verdict, hf_spot, hf_src, hf_dst, hf_rx;
static int hf_modcod, hf_waveform, hf_cn, hf_thr, hf_margin, hf_sf, hf_seq;
static int hf_delay, hf_dmask, hf_slot, hf_replicas, hf_vcm, hf_obp;
static int hf_label_src, hf_label_dst, hf_label_qos;
static int hf_sa_id, hf_sa_rep, hf_sa_slots;
static int hf_pdu_len, hf_pdu_frame;

static int hf_bb_matype1, hf_bb_tsgs, hf_bb_sismis, hf_bb_ccmacm;
static int hf_bb_issyi, hf_bb_npd, hf_bb_ro, hf_bb_matype2, hf_bb_upl;
static int hf_bb_dfl, hf_bb_sync, hf_bb_syncd, hf_bb_crc, hf_bb_padding;

static int hf_gse_hdr, hf_gse_start, hf_gse_stop, hf_gse_lt, hf_gse_len;
static int hf_gse_fragid, hf_gse_totlen, hf_gse_proto, hf_gse_label;
static int hf_gse_crc, hf_gse_data, hf_gse_padding;

static int hf_rle_hdr, hf_rle_start, hf_rle_end, hf_rle_len, hf_rle_fragid;
static int hf_rle_lt, hf_rle_pts, hf_rle_total, hf_rle_crc_used;
static int hf_rle_slt, hf_rle_spts;
static int hf_rle_ptype, hf_rle_data, hf_rle_trailer;

static int hf_sig_type, hf_sig_term, hf_sig_cra, hf_sig_rbdc_max;
static int hf_sig_vbdc_max, hf_sig_group, hf_sig_slots, hf_sig_wf;
static int hf_sig_sf, hf_sig_rbdc, hf_sig_vbdc, hf_sig_cn, hf_sig_id;

static int ett_sat, ett_bb, ett_matype, ett_gse, ett_gse_hdr, ett_rle;
static int ett_rle_hdr, ett_sig, ett_label, ett_sa, ett_pdu;

static dissector_handle_t sat_handle, eth_handle, data_handle;

/* the receptions of fragments not yet whole, per receiver and sender, and
   the frames put back whole, per record */
static wmem_map_t *g_frag;

typedef struct sat_frag_t {
  uint8_t *d;
  int len;
  int total;
  int crc;
  int skip;
} sat_frag_t;

/* the frame an end fragment closed, kept with its record for the passes
   after the first */
typedef struct sat_whole_t {
  uint8_t *d;
  int len;
  int crc;
} sat_whole_t;

typedef struct sat_ctx_t {
  packet_info *pinfo;
  proto_tree *top;
  int kind;
  int link;
  int spot;
  int src;
  int rx;
  int decoded;
  int reasm;
  int ends;
  int complete;
  int frags;
} sat_ctx_t;

static const value_string kind_vals[] = {
  { sk_bbf, "BBFrame" }, { sk_burst, "DVB-RCS2 burst" },
  { sk_sa, "Slotted Aloha replica" }, { sk_scpc, "SCPC BBFrame" },
  { sk_ctl, "Signalling" }, { 0, NULL }
};

static const value_string kind_short[] = {
  { sk_bbf, "DVB-S2" }, { sk_burst, "DVB-RCS2" }, { sk_sa, "SA" },
  { sk_scpc, "SCPC" }, { sk_ctl, "SIG" }, { 0, NULL }
};

static const value_string link_vals[] = {
  { lk_fwd, "forward, gateway to terminals" },
  { lk_rtn, "return, terminal to gateway" },
  { lk_mesh, "mesh, terminal to terminal" },
  { lk_obp, "on board, satellite to terminals" },
  { lk_feeder, "feeder, satellite to gateway" },
  { lk_up, "uplink, received by the satellite" }, { 0, NULL }
};

static const value_string verdict_vals[] = {
  { vd_ok, "decoded" }, { vd_lost, "lost, c/n under the threshold" },
  { vd_uplink, "lost on the uplink, at the satellite" },
  { vd_coll, "collided" }, { 0, NULL }
};

static const value_string verdict_short[] = {
  { vd_ok, "ok" }, { vd_lost, "LOST" }, { vd_uplink, "LOST UP" },
  { vd_coll, "COLLIDED" }, { 0, NULL }
};

static const value_string ctl_vals[] = {
  { ctl_logon_req, "Logon request" }, { ctl_logon_resp, "Logon response" },
  { ctl_ttp, "TTP" }, { ctl_sac, "SAC" }, { ctl_sa_ack, "SA ack" },
  { ctl_cni, "CNI" }, { ctl_logoff, "Logoff" }, { 0, NULL }
};

static const value_string qos_vals[] = {
  { 0, "NM" }, { 1, "EF" }, { 2, "SIG" }, { 3, "AF" }, { 4, "BE" },
  { 0, NULL }
};

static const value_string lt_vals[] = {
  { 0, "6 byte label" }, { 1, "3 byte label" }, { 2, "no label" },
  { 3, "label of the previous packet" }, { 0, NULL }
};

static const value_string rle_lt_vals[] = {
  { 2, "no label, the label is that of the burst" }, { 0, NULL }
};

static const value_string ro_vals[] = {
  { 0, "0.35" }, { 1, "0.25" }, { 2, "0.20" }, { 3, "reserved" },
  { 0, NULL }
};

static const value_string ptype_vals[] = {
  { 0x6558, "Ethernet" }, { 0x0800, "IPv4" }, { 0x86dd, "IPv6" },
  { 0, NULL }
};

/* EN 302 307-1 table 13 and EN 302 307-2 table 20a, the ids of the sat */
static const value_string modcod_vals[] = {
  { 1, "QPSK-1/4" }, { 2, "QPSK-1/3" }, { 3, "QPSK-2/5" }, { 4, "QPSK-1/2" },
  { 5, "QPSK-3/5" }, { 6, "QPSK-2/3" }, { 7, "QPSK-3/4" }, { 8, "QPSK-4/5" },
  { 9, "QPSK-5/6" }, { 10, "QPSK-8/9" }, { 11, "QPSK-9/10" },
  { 12, "8PSK-3/5" }, { 13, "8PSK-2/3" }, { 14, "8PSK-3/4" },
  { 15, "8PSK-5/6" }, { 16, "8PSK-8/9" }, { 17, "8PSK-9/10" },
  { 18, "16APSK-2/3" }, { 19, "16APSK-3/4" }, { 20, "16APSK-4/5" },
  { 21, "16APSK-5/6" }, { 22, "16APSK-8/9" }, { 23, "16APSK-9/10" },
  { 24, "32APSK-3/4" }, { 25, "32APSK-4/5" }, { 26, "32APSK-5/6" },
  { 27, "32APSK-8/9" }, { 28, "32APSK-9/10" }, { 29, "QPSK-13/45" },
  { 30, "QPSK-9/20" }, { 31, "QPSK-11/20" }, { 32, "8APSK-5/9-L" },
  { 33, "8APSK-26/45-L" }, { 34, "8PSK-23/36" }, { 35, "8PSK-25/36" },
  { 36, "8PSK-13/18" }, { 37, "16APSK-1/2-L" }, { 38, "16APSK-8/15-L" },
  { 39, "16APSK-5/9-L" }, { 40, "16APSK-26/45" }, { 41, "16APSK-3/5" },
  { 42, "16APSK-3/5-L" }, { 43, "16APSK-28/45" }, { 44, "16APSK-23/36" },
  { 45, "16APSK-2/3-L" }, { 46, "16APSK-25/36" }, { 47, "16APSK-13/18" },
  { 48, "16APSK-7/9" }, { 49, "16APSK-77/90" }, { 50, "32APSK-2/3-L" },
  { 51, "32APSK-32/45" }, { 52, "32APSK-11/15" }, { 53, "32APSK-7/9" },
  { 54, "64APSK-32/45-L" }, { 55, "64APSK-11/15" }, { 56, "64APSK-7/9" },
  { 57, "64APSK-4/5" }, { 58, "64APSK-5/6" }, { 59, "128APSK-3/4" },
  { 60, "128APSK-7/9" }, { 61, "256APSK-29/45-L" }, { 62, "256APSK-2/3-L" },
  { 63, "256APSK-31/45-L" }, { 64, "256APSK-32/45" },
  { 65, "256APSK-11/15-L" }, { 66, "256APSK-3/4" }, { 0, NULL }
};

/* DVB-RCS2 reference waveforms 3-12 of 536 symbols, 13-22 of 1616 */
static const value_string waveform_vals[] = {
  { 3, "QPSK-1/3, 536" }, { 4, "QPSK-1/2, 536" }, { 5, "QPSK-2/3, 536" },
  { 6, "QPSK-3/4, 536" }, { 7, "QPSK-5/6, 536" }, { 8, "8PSK-2/3, 536" },
  { 9, "8PSK-3/4, 536" }, { 10, "8PSK-5/6, 536" }, { 11, "16QAM-3/4, 536" },
  { 12, "16QAM-5/6, 536" }, { 13, "QPSK-1/3, 1616" },
  { 14, "QPSK-1/2, 1616" }, { 15, "QPSK-2/3, 1616" },
  { 16, "QPSK-3/4, 1616" }, { 17, "QPSK-5/6, 1616" },
  { 18, "8PSK-2/3, 1616" }, { 19, "8PSK-3/4, 1616" },
  { 20, "8PSK-5/6, 1616" }, { 21, "16QAM-3/4, 1616" },
  { 22, "16QAM-5/6, 1616" }, { 0, NULL }
};

/* a station: gw<spot> for the gateway, st<k>, all, sat */
static const char *station(int st, int spot)
{
  if (st == ST_GW)
    return wmem_strdup_printf(wmem_packet_scope(), "gw%d", spot);
  if (st == ST_ALL)
    return "all";
  if (st == ST_SAT)
    return "sat";
  return wmem_strdup_printf(wmem_packet_scope(), "st%d", st);
}

static void station_fmt(char *s, uint32_t v)
{
  if (v == ST_GW)
    snprintf(s, ITEM_LABEL_LENGTH, "the gateway (0)");
  else if (v == ST_ALL)
    snprintf(s, ITEM_LABEL_LENGTH, "all (31)");
  else if (v == ST_SAT)
    snprintf(s, ITEM_LABEL_LENGTH, "the satellite (32)");
  else
    snprintf(s, ITEM_LABEL_LENGTH, "st%u (%u)", v, v);
}

static void delay_fmt(char *s, uint32_t v)
{
  snprintf(s, ITEM_LABEL_LENGTH, "%.3f ms (%u us)", v / 1000.0, v);
}

static double centi_db(tvbuff_t *tvb, int off, int *known)
{
  int v = tvb_get_ntohs(tvb, off);
  *known = (v != 0x8000);
  if (v & 0x8000)
    v -= 0x10000;
  return v / 100.0;
}

/* the key of a sender of fragments as one receiver hears it */
static uint64_t frag_key(sat_ctx_t *c, int proto, int fragid)
{
  return ((uint64_t) proto << 56) | ((uint64_t) (c->rx & 0xff) << 48) |
         ((uint64_t) (c->spot & 0xff) << 40) |
         ((uint64_t) (c->src & 0xff) << 32) |
         ((uint64_t) (c->link & 0xff) << 24) | (uint64_t) (fragid & 0xff);
}

static sat_frag_t *frag_get(uint64_t key)
{
  return (sat_frag_t *) wmem_map_lookup(g_frag, &key);
}

static void frag_drop(uint64_t key)
{
  sat_frag_t *f = frag_get(key);
  if (f)
    {
    wmem_free(wmem_file_scope(), f->d);
    wmem_map_remove(g_frag, &key);
    wmem_free(wmem_file_scope(), f);
    }
}

static void frag_start(uint64_t key, tvbuff_t *tvb, int off, int len,
                       int total, int crc, int skip)
{
  sat_frag_t *f;
  uint64_t *k;
  frag_drop(key);
  if ((total <= 0) || (len > total))
    return;
  f = wmem_new0(wmem_file_scope(), sat_frag_t);
  f->d = (uint8_t *) wmem_alloc(wmem_file_scope(), total);
  f->total = total;
  f->crc = crc;
  f->skip = skip;
  tvb_memcpy(tvb, f->d, off, len);
  f->len = len;
  k = wmem_new(wmem_file_scope(), uint64_t);
  *k = key;
  wmem_map_insert(g_frag, k, f);
}

/* the bytes of a fragment added; at the end, the frame kept with the
   record whole or not */
static void frag_add(sat_ctx_t *c, uint64_t key, tvbuff_t *tvb, int off,
                     int len, int end, int tail)
{
  sat_frag_t *f = frag_get(key);
  sat_whole_t *w;
  if (!f)
    return;
  if (f->len + len > f->total)
    {
    frag_drop(key);
    return;
    }
  tvb_memcpy(tvb, f->d + f->len, off, len);
  f->len += len;
  if (!end)
    return;
  w = wmem_new0(wmem_file_scope(), sat_whole_t);
  w->crc = f->crc;
  if ((f->len == f->total) && (f->total > f->skip + tail))
    {
    w->len = f->total - f->skip - tail;
    w->d = (uint8_t *) wmem_memdup(wmem_file_scope(), f->d + f->skip,
                                   w->len);
    }
  p_add_proto_data(wmem_file_scope(), c->pinfo, proto_sat, c->ends, w);
  frag_drop(key);
}

/* a frame inside, given to the ethernet dissector */
static void pdu_frame(sat_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                      const char *how)
{
  proto_tree *t;
  proto_item *it;
  int len = tvb_reported_length(tvb);
  t = proto_tree_add_subtree_format(tree, tvb, 0, -1, ett_pdu, &it,
                                    "Frame inside, %s, %d bytes", how, len);
  proto_tree_add_uint(t, hf_pdu_len, tvb, 0, 0, len);
  /* the info of the frames inside after the summary of the reception */
  if (!c->complete)
    {
    col_append_str(c->pinfo->cinfo, COL_INFO, " |");
    col_set_fence(c->pinfo->cinfo, COL_INFO);
    }
  c->complete += 1;
  if (len >= 14)
    call_dissector(eth_handle, tvb, c->pinfo, c->top);
}

/* the bytes of a fragment: first pass, added; at an end, the frame there
   was, put back whole; its trailer kind back */
static int frag_bytes(sat_ctx_t *c, tvbuff_t *tvb, proto_tree *tree,
                      uint64_t key, int off, int len, int end, int tail)
{
  sat_whole_t *w;
  tvbuff_t *t;
  c->frags += 1;
  if ((!c->decoded) || (!c->reasm))
    return -1;
  if (!PINFO_FD_VISITED(c->pinfo))
    frag_add(c, key, tvb, off, len, end, tail);
  if (!end)
    return -1;
  w = (sat_whole_t *) p_get_proto_data(wmem_file_scope(), c->pinfo,
                                       proto_sat, c->ends);
  c->ends += 1;
  if (w && w->d)
    {
    t = tvb_new_child_real_data(tvb, w->d, w->len, w->len);
    add_new_data_source(c->pinfo, t, "Frame put back whole");
    pdu_frame(c, t, tree, "put back whole from its fragments");
    }
  return w ? w->crc : -1;
}

/* GSE packets of a data field */
static void dissect_gse(sat_ctx_t *c, tvbuff_t *tvb, int off, int end,
                        proto_tree *tree)
{
  proto_tree *t, *h;
  proto_item *it;
  int s, e, lt, glen, start, pl, fragid, proto, total;
  uint64_t key;
  tvbuff_t *pdu;
  while (off + 2 <= end)
    {
    s = tvb_get_uint8(tvb, off) >> 7;
    e = (tvb_get_uint8(tvb, off) >> 6) & 1;
    lt = (tvb_get_uint8(tvb, off) >> 4) & 3;
    glen = tvb_get_ntohs(tvb, off) & 0x0FFF;
    if ((!s) && (!e) && (!lt))
      {
      proto_tree_add_item(tree, hf_gse_padding, tvb, off, end - off,
                          ENC_NA);
      return;
      }
    if (off + 2 + glen > end)
      glen = end - off - 2;
    t = proto_tree_add_subtree_format(tree, tvb, off, 2 + glen, ett_gse, &it,
          "GSE packet, %s, %d bytes",
          (s && e) ? "complete" : s ? "first fragment" :
          e ? "last fragment" : "fragment", 2 + glen);
    it = proto_tree_add_item(t, hf_gse_hdr, tvb, off, 2, ENC_BIG_ENDIAN);
    h = proto_item_add_subtree(it, ett_gse_hdr);
    proto_tree_add_item(h, hf_gse_start, tvb, off, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(h, hf_gse_stop, tvb, off, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(h, hf_gse_lt, tvb, off, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(h, hf_gse_len, tvb, off, 2, ENC_BIG_ENDIAN);
    start = off + 2;
    fragid = 0;
    total = 0;
    proto = 0;
    if (!(s && e) && (glen >= 1))
      {
      fragid = tvb_get_uint8(tvb, start);
      proto_tree_add_item(t, hf_gse_fragid, tvb, start, 1, ENC_NA);
      start += 1;
      }
    if (s && (!e) && (start + 2 <= off + 2 + glen))
      {
      total = tvb_get_ntohs(tvb, start);
      proto_tree_add_item(t, hf_gse_totlen, tvb, start, 2, ENC_BIG_ENDIAN);
      start += 2;
      }
    if (s && (start + 2 <= off + 2 + glen))
      {
      proto = tvb_get_ntohs(tvb, start);
      proto_tree_add_item(t, hf_gse_proto, tvb, start, 2, ENC_BIG_ENDIAN);
      start += 2;
      if ((lt == 0) && (start + 6 <= off + 2 + glen))
        {
        it = proto_tree_add_item(t, hf_gse_label, tvb, start, 6, ENC_NA);
        h = proto_item_add_subtree(it, ett_label);
        proto_tree_add_item(h, hf_label_src, tvb, start, 1, ENC_NA);
        proto_tree_add_item(h, hf_label_dst, tvb, start + 1, 1, ENC_NA);
        proto_tree_add_item(h, hf_label_qos, tvb, start + 2, 1, ENC_NA);
        start += 6;
        }
      else if ((lt == 1) && (start + 3 <= off + 2 + glen))
        start += 3;
      }
    pl = off + 2 + glen - start - ((!s && e) ? 4 : 0);
    if (pl > 0)
      proto_tree_add_item(t, hf_gse_data, tvb, start, pl, ENC_NA);
    if ((!s) && e && (pl >= 0))
      proto_tree_add_item(t, hf_gse_crc, tvb, start + pl, 4, ENC_BIG_ENDIAN);
    key = frag_key(c, 1, fragid);
    if (s && e && c->decoded && (proto == 0x6558) && (pl > 0))
      {
      pdu = tvb_new_subset_length(tvb, start, pl);
      pdu_frame(c, pdu, t, "complete");
      }
    else if (s && (!e) && (pl > 0))
      {
      /* the crc covers total length, type, label: they start the frame
         buffer, cut once whole */
      if (c->decoded && c->reasm && (!PINFO_FD_VISITED(c->pinfo)))
        frag_start(key, tvb, off + 3, start - (off + 3) + pl, total + 2, 0,
                   start - (off + 3));
      c->frags += 1;
      }
    else if ((!s) && (pl > 0))
      frag_bytes(c, tvb, t, key, start, pl, e, 0);
    off += 2 + glen;
    }
}

/* a BBFrame: its BBHEADER then GSE packets */
static void dissect_bbframe(sat_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  proto_tree *t, *m;
  proto_item *it;
  int len = tvb_reported_length(tvb), dfl;
  if (len < 10)
    return;
  it = proto_tree_add_protocol_format(tree, proto_bb, tvb, 0, len,
                                      "DVB-S2 Baseband Frame, %d bytes", len);
  t = proto_item_add_subtree(it, ett_bb);
  it = proto_tree_add_item(t, hf_bb_matype1, tvb, 0, 1, ENC_NA);
  m = proto_item_add_subtree(it, ett_matype);
  proto_tree_add_item(m, hf_bb_tsgs, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(m, hf_bb_sismis, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(m, hf_bb_ccmacm, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(m, hf_bb_issyi, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(m, hf_bb_npd, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(m, hf_bb_ro, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_bb_matype2, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(t, hf_bb_upl, tvb, 2, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_bb_dfl, tvb, 4, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_bb_sync, tvb, 6, 1, ENC_NA);
  proto_tree_add_item(t, hf_bb_syncd, tvb, 7, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_bb_crc, tvb, 9, 1, ENC_NA);
  dfl = tvb_get_ntohs(tvb, 4) / 8;
  if (10 + dfl > len)
    dfl = len - 10;
  it = proto_tree_add_protocol_format(t, proto_gse, tvb, 10, dfl,
                                      "Generic Stream Encapsulation, %d bytes",
                                      dfl);
  dissect_gse(c, tvb, 10, 10 + dfl, proto_item_add_subtree(it, ett_gse));
  if (10 + dfl < len)
    proto_tree_add_item(t, hf_bb_padding, tvb, 10 + dfl, len - 10 - dfl,
                        ENC_NA);
}

/* RLE ppdus from off */
static void dissect_rle(sat_ctx_t *c, tvbuff_t *tvb, int off, proto_tree *tree)
{
  proto_tree *t, *h;
  proto_item *it;
  int len = tvb_reported_length(tvb), s, e, plen, low, hl, total, crc;
  uint16_t v;
  uint64_t key;
  sat_frag_t *f;
  tvbuff_t *pdu;
  it = proto_tree_add_protocol_format(tree, proto_rle, tvb, off, len - off,
                                      "Return Link Encapsulation, %d bytes",
                                      len - off);
  tree = proto_item_add_subtree(it, ett_rle);
  while (off + 2 <= len)
    {
    v = tvb_get_ntohs(tvb, off);
    s = v >> 15;
    e = (v >> 14) & 1;
    plen = (v >> 3) & 0x7FF;
    low = v & 7;
    if (plen == 0)
      {
      proto_tree_add_item(tree, hf_gse_padding, tvb, off, len - off, ENC_NA);
      return;
      }
    hl = (s && (!e)) ? 4 : 2;
    if (off + hl + plen > len)
      plen = len - off - hl;
    if (plen < 0)
      return;
    t = proto_tree_add_subtree_format(tree, tvb, off, hl + plen, ett_rle, &it,
          "PPDU, %s, %d bytes", (s && e) ? "complete" : s ? "start" :
          e ? "end" : "continuation", hl + plen);
    it = proto_tree_add_item(t, hf_rle_hdr, tvb, off, 2, ENC_BIG_ENDIAN);
    h = proto_item_add_subtree(it, ett_rle_hdr);
    proto_tree_add_item(h, hf_rle_start, tvb, off, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(h, hf_rle_end, tvb, off, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(h, hf_rle_len, tvb, off, 2, ENC_BIG_ENDIAN);
    key = frag_key(c, 2, low);
    if (s && e)
      {
      proto_tree_add_item(h, hf_rle_lt, tvb, off, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(h, hf_rle_pts, tvb, off, 2, ENC_BIG_ENDIAN);
      if (plen >= 2)
        proto_tree_add_item(t, hf_rle_ptype, tvb, off + 2, 2, ENC_BIG_ENDIAN);
      if (plen > 2)
        {
        proto_tree_add_item(t, hf_rle_data, tvb, off + 4, plen - 2, ENC_NA);
        if (c->decoded && (tvb_get_ntohs(tvb, off + 2) == 0x6558))
          {
          pdu = tvb_new_subset_length(tvb, off + 4, plen - 2);
          pdu_frame(c, pdu, t, "complete");
          }
        }
      }
    else
      {
      proto_tree_add_item(h, hf_rle_fragid, tvb, off, 2, ENC_BIG_ENDIAN);
      if (s)
        {
        total = tvb_get_ntohs(tvb, off + 2) >> 4;
        crc = tvb_get_uint8(tvb, off + 3) & 1;
        proto_tree_add_item(t, hf_rle_total, tvb, off + 2, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_rle_slt, tvb, off + 2, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_rle_spts, tvb, off + 2, 2, ENC_BIG_ENDIAN);
        proto_tree_add_item(t, hf_rle_crc_used, tvb, off + 2, 2,
                            ENC_BIG_ENDIAN);
        if (plen >= 2)
          proto_tree_add_item(t, hf_rle_ptype, tvb, off + 4, 2,
                              ENC_BIG_ENDIAN);
        if (plen > 2)
          proto_tree_add_item(t, hf_rle_data, tvb, off + 6, plen - 2, ENC_NA);
        if (c->decoded && c->reasm && (!PINFO_FD_VISITED(c->pinfo)))
          frag_start(key, tvb, off + 4, plen, total, crc, 2);
        c->frags += 1;
        }
      else
        {
        f = (!PINFO_FD_VISITED(c->pinfo)) ? frag_get(key) : NULL;
        proto_tree_add_item(t, hf_rle_data, tvb, off + 2, plen, ENC_NA);
        crc = frag_bytes(c, tvb, t, key, off + 2, plen, e,
                         (f && f->crc) ? 4 : 1);
        if (e && (crc >= 0) && (plen >= (crc ? 4 : 1)))
          proto_tree_add_item(t, hf_rle_trailer, tvb,
                              off + 2 + plen - (crc ? 4 : 1), crc ? 4 : 1,
                              ENC_NA);
        }
      }
    off += hl + plen;
    }
}

static void label_tree(tvbuff_t *tvb, proto_tree *tree)
{
  proto_item *it = proto_tree_add_item(tree, hf_gse_label, tvb, 0, 6, ENC_NA);
  proto_tree *t = proto_item_add_subtree(it, ett_label);
  proto_tree_add_item(t, hf_label_src, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_label_dst, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(t, hf_label_qos, tvb, 2, 1, ENC_NA);
}

/* a burst: its label then RLE */
static void dissect_burst(sat_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  if (tvb_reported_length(tvb) < 6)
    return;
  label_tree(tvb, tree);
  dissect_rle(c, tvb, 6, tree);
}

/* a Slotted Aloha packet: label, packet id, replicas and their slots */
static void dissect_sa(sat_ctx_t *c, tvbuff_t *tvb, proto_tree *tree)
{
  proto_tree *t;
  proto_item *it;
  int r, i;
  if (tvb_reported_length(tvb) < 15)
    return;
  t = proto_tree_add_subtree(tree, tvb, 0, 15, ett_sa, &it,
                             "Slotted Aloha header");
  label_tree(tvb, t);
  proto_tree_add_item(t, hf_sa_id, tvb, 6, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_sa_rep, tvb, 8, 1, ENC_NA);
  r = tvb_get_uint8(tvb, 8);
  for (i = 0; (i < r) && (i < 3); i++)
    proto_tree_add_item(t, hf_sa_slots, tvb, 9 + 2 * i, 2, ENC_BIG_ENDIAN);
  /* the replicas of a packet are put back whole once, at the gateway, in
     the order of their ids: a replica shows its ppdus, puts back nothing */
  c->reasm = 0;
  dissect_rle(c, tvb, 15, tree);
}

static const char *sig_info(tvbuff_t *tvb)
{
  int type = tvb_get_uint8(tvb, 0), known;
  double cn;
  switch (type)
    {
    case ctl_logon_req:
      if (tvb_reported_length(tvb) >= 14)
        return wmem_strdup_printf(wmem_packet_scope(), "Logon request, cra "
                                  "%u kb/s, rbdc max %u, vbdc max %u",
                                  tvb_get_ntohl(tvb, 2), tvb_get_ntohl(tvb, 6),
                                  tvb_get_ntohl(tvb, 10));
      break;
    case ctl_logon_resp:
      if (tvb_reported_length(tvb) >= 3)
        return wmem_strdup_printf(wmem_packet_scope(), "Logon response, "
                                  "group %u", tvb_get_uint8(tvb, 2));
      break;
    case ctl_ttp:
      if (tvb_reported_length(tvb) >= 7)
        return wmem_strdup_printf(wmem_packet_scope(), "TTP, %u slots of "
                                  "waveform %u, superframe %u",
                                  tvb_get_ntohs(tvb, 2), tvb_get_uint8(tvb, 4),
                                  tvb_get_ntohs(tvb, 5));
      break;
    case ctl_sac:
      if (tvb_reported_length(tvb) >= 12)
        {
        cn = centi_db(tvb, 10, &known);
        return known ? wmem_strdup_printf(wmem_packet_scope(), "SAC, rbdc "
                       "%u kb/s, vbdc %u kb, c/n %.2f dB", tvb_get_ntohl(tvb, 2),
                       tvb_get_ntohl(tvb, 6), cn) :
                       wmem_strdup_printf(wmem_packet_scope(), "SAC, rbdc "
                       "%u kb/s, vbdc %u kb", tvb_get_ntohl(tvb, 2),
                       tvb_get_ntohl(tvb, 6));
        }
      break;
    case ctl_sa_ack:
      if (tvb_reported_length(tvb) >= 4)
        return wmem_strdup_printf(wmem_packet_scope(), "SA ack, packet %u",
                                  tvb_get_ntohs(tvb, 2));
      break;
    case ctl_cni:
      if (tvb_reported_length(tvb) >= 4)
        {
        cn = centi_db(tvb, 2, &known);
        return known ? wmem_strdup_printf(wmem_packet_scope(), "CNI, c/n "
                                          "%.2f dB", cn) : "CNI";
        }
      break;
    case ctl_logoff:
      return "Logoff";
    default:
      break;
    }
  return val_to_str_const(type, ctl_vals, "Signalling");
}

static void dissect_sig(tvbuff_t *tvb, proto_tree *tree)
{
  proto_item *it;
  proto_tree *t;
  int type, len = tvb_reported_length(tvb);
  if (len < 2)
    return;
  type = tvb_get_uint8(tvb, 0);
  it = proto_tree_add_protocol_format(tree, proto_sig, tvb, 0, len,
                                      "Satellite signalling, %s",
                                      sig_info(tvb));
  t = proto_item_add_subtree(it, ett_sig);
  proto_tree_add_item(t, hf_sig_type, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(t, hf_sig_term, tvb, 1, 1, ENC_NA);
  if ((type == ctl_logon_req) && (len >= 14))
    {
    proto_tree_add_item(t, hf_sig_cra, tvb, 2, 4, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_sig_rbdc_max, tvb, 6, 4, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_sig_vbdc_max, tvb, 10, 4, ENC_BIG_ENDIAN);
    }
  else if ((type == ctl_logon_resp) && (len >= 3))
    proto_tree_add_item(t, hf_sig_group, tvb, 2, 1, ENC_NA);
  else if ((type == ctl_ttp) && (len >= 7))
    {
    proto_tree_add_item(t, hf_sig_slots, tvb, 2, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_sig_wf, tvb, 4, 1, ENC_NA);
    proto_tree_add_item(t, hf_sig_sf, tvb, 5, 2, ENC_BIG_ENDIAN);
    }
  else if ((type == ctl_sac) && (len >= 12))
    {
    proto_tree_add_item(t, hf_sig_rbdc, tvb, 2, 4, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_sig_vbdc, tvb, 6, 4, ENC_BIG_ENDIAN);
    if (tvb_get_ntohs(tvb, 10) != 0x8000)
      proto_tree_add_double(t, hf_sig_cn, tvb, 10, 2,
                            (int16_t) tvb_get_ntohs(tvb, 10) / 100.0);
    }
  else if ((type == ctl_sa_ack) && (len >= 4))
    proto_tree_add_item(t, hf_sig_id, tvb, 2, 2, ENC_BIG_ENDIAN);
  else if ((type == ctl_cni) && (len >= 4) &&
           (tvb_get_ntohs(tvb, 2) != 0x8000))
    proto_tree_add_double(t, hf_sig_cn, tvb, 2, 2,
                          (int16_t) tvb_get_ntohs(tvb, 2) / 100.0);
}

static int dissect_sat(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                       void *data)
{
  proto_item *it;
  proto_tree *t;
  sat_ctx_t c;
  tvbuff_t *pl;
  int kind, link, verdict, spot, src, dst, rx, mc, known, tknown;
  double cn, thr;
  uint32_t delay;
  const char *what, *s_src, *s_rx;
  char *sum;
  (void) data;
  if ((tvb_captured_length(tvb) < SAT_HDR) ||
      (tvb_get_uint8(tvb, 0) != SAT_MAGIC))
    return 0;
  kind = tvb_get_uint8(tvb, 2);
  link = tvb_get_uint8(tvb, 3);
  verdict = tvb_get_uint8(tvb, 4);
  spot = tvb_get_uint8(tvb, 5);
  src = tvb_get_uint8(tvb, 6);
  dst = tvb_get_uint8(tvb, 7);
  mc = tvb_get_uint8(tvb, 8);
  rx = tvb_get_uint8(tvb, 9);
  cn = centi_db(tvb, 10, &known);
  thr = centi_db(tvb, 12, &tknown);
  delay = tvb_get_ntohl(tvb, 20);
  s_src = station(src, spot);
  s_rx = station(rx, spot);
  col_set_str(pinfo->cinfo, COL_PROTOCOL,
              val_to_str_const(kind, kind_short, "SAT"));
  set_address(&pinfo->src, AT_STRINGZ, (int) strlen(s_src) + 1, s_src);
  set_address(&pinfo->dst, AT_STRINGZ, (int) strlen(s_rx) + 1, s_rx);
  if (kind == sk_ctl)
    what = (tvb_reported_length(tvb) > SAT_HDR + 1) ?
           sig_info(tvb_new_subset_remaining(tvb, SAT_HDR)) :
           val_to_str_const(mc, ctl_vals, "Signalling");
  else if ((kind == sk_burst) || (kind == sk_sa))
    what = wmem_strdup_printf(wmem_packet_scope(), "%s wf%d %s",
                              (kind == sk_sa) ? "SA replica" : "Burst", mc,
                              val_to_str_const(mc, waveform_vals, "?"));
  else
    what = wmem_strdup_printf(wmem_packet_scope(), "%s%s %s",
                              (kind == sk_scpc) ? "SCPC BBFrame" : "BBFrame",
                              (tvb_get_uint8(tvb, 31) & 1) ? " VCM" : "",
                              val_to_str_const(mc, modcod_vals, "?"));
  sum = wmem_strdup_printf(wmem_packet_scope(), "%s %s>%s%s %s%s %.1f ms",
                           what, s_src, station(dst, spot),
                           (rx != dst) ? wmem_strdup_printf(
                             wmem_packet_scope(), " at %s", s_rx) : "",
                           known ? wmem_strdup_printf(wmem_packet_scope(),
                             "c/n %.2f dB ", cn) : "",
                           val_to_str_const(verdict, verdict_short, "?"),
                           delay / 1000.0);
  col_add_str(pinfo->cinfo, COL_INFO, sum);
  it = proto_tree_add_protocol_format(tree, proto_sat, tvb, 0, SAT_HDR,
                                      "Cloonix satellite, %s", sum);
  t = proto_item_add_subtree(it, ett_sat);
  proto_tree_add_item(t, hf_kind, tvb, 2, 1, ENC_NA);
  proto_tree_add_item(t, hf_link, tvb, 3, 1, ENC_NA);
  proto_tree_add_item(t, hf_verdict, tvb, 4, 1, ENC_NA);
  proto_tree_add_item(t, hf_spot, tvb, 5, 1, ENC_NA);
  proto_tree_add_item(t, hf_src, tvb, 6, 1, ENC_NA);
  proto_tree_add_item(t, hf_dst, tvb, 7, 1, ENC_NA);
  proto_tree_add_item(t, hf_rx, tvb, 9, 1, ENC_NA);
  if ((kind == sk_burst) || (kind == sk_sa))
    proto_tree_add_item(t, hf_waveform, tvb, 8, 1, ENC_NA);
  else if (kind != sk_ctl)
    proto_tree_add_item(t, hf_modcod, tvb, 8, 1, ENC_NA);
  if (known)
    proto_tree_add_double(t, hf_cn, tvb, 10, 2, cn);
  if (tknown)
    proto_tree_add_double(t, hf_thr, tvb, 12, 2, thr);
  if (known && tknown)
    proto_tree_add_double(t, hf_margin, tvb, 10, 4, cn - thr);
  proto_tree_add_item(t, hf_sf, tvb, 14, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_seq, tvb, 16, 4, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_delay, tvb, 20, 4, ENC_BIG_ENDIAN);
  if ((kind == sk_bbf) || (kind == sk_scpc))
    proto_tree_add_item(t, hf_dmask, tvb, 24, 4, ENC_BIG_ENDIAN);
  if ((kind == sk_burst) || (kind == sk_sa))
    proto_tree_add_item(t, hf_slot, tvb, 28, 2, ENC_BIG_ENDIAN);
  if (kind == sk_sa)
    proto_tree_add_item(t, hf_replicas, tvb, 30, 1, ENC_NA);
  if (tvb_get_uint8(tvb, 31) & 1)
    proto_tree_add_item(t, hf_vcm, tvb, 31, 1, ENC_NA);
  if (tvb_get_uint8(tvb, 31) & 2)
    proto_tree_add_item(t, hf_obp, tvb, 31, 1, ENC_NA);
  if (tvb_reported_length(tvb) <= SAT_HDR)
    return tvb_captured_length(tvb);
  pl = tvb_new_subset_remaining(tvb, SAT_HDR);
  memset(&c, 0, sizeof(c));
  c.pinfo = pinfo;
  c.top = tree;
  c.kind = kind;
  c.link = link;
  c.spot = spot;
  c.src = src;
  c.rx = rx;
  c.decoded = (verdict == vd_ok);
  c.reasm = 1;
  /* the frames inside fill the info after the summary, not the protocol of
     the sky */
  col_set_writable(pinfo->cinfo, COL_PROTOCOL, false);
  switch (kind)
    {
    case sk_bbf:
    case sk_scpc:
      dissect_bbframe(&c, pl, tree);
      break;
    case sk_burst:
      dissect_burst(&c, pl, tree);
      break;
    case sk_sa:
      dissect_sa(&c, pl, tree);
      break;
    case sk_ctl:
      dissect_sig(pl, tree);
      break;
    default:
      call_dissector(data_handle, pl, pinfo, tree);
      break;
    }
  col_set_writable(pinfo->cinfo, COL_PROTOCOL, true);
  if ((!c.complete) && c.frags)
    col_append_str(pinfo->cinfo, COL_INFO, " | fragments");
  set_address(&pinfo->src, AT_STRINGZ, (int) strlen(s_src) + 1, s_src);
  set_address(&pinfo->dst, AT_STRINGZ, (int) strlen(s_rx) + 1, s_rx);
  return tvb_captured_length(tvb);
}

void proto_register_sat(void)
{
  static hf_register_info hf[] = {
    { &hf_kind, { "Kind", "sat.kind", FT_UINT8, BASE_DEC, VALS(kind_vals),
      0x0, NULL,
      HFILL }},
    { &hf_link, { "Link", "sat.link", FT_UINT8, BASE_DEC, VALS(link_vals),
      0x0, NULL, HFILL }},
    { &hf_verdict, { "Verdict", "sat.verdict", FT_UINT8, BASE_DEC,
      VALS(verdict_vals), 0x0, NULL, HFILL }},
    { &hf_spot, { "Spot", "sat.spot", FT_UINT8, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_src, { "Sender", "sat.src", FT_UINT8, BASE_CUSTOM,
      CF_FUNC(station_fmt), 0x0, NULL, HFILL }},
    { &hf_dst, { "Destination", "sat.dst", FT_UINT8, BASE_CUSTOM,
      CF_FUNC(station_fmt), 0x0, NULL, HFILL }},
    { &hf_rx, { "Receiver", "sat.rx", FT_UINT8, BASE_CUSTOM,
      CF_FUNC(station_fmt), 0x0, NULL, HFILL }},
    { &hf_modcod, { "Modcod", "sat.modcod", FT_UINT8, BASE_DEC,
      VALS(modcod_vals), 0x0, NULL, HFILL }},
    { &hf_waveform, { "Waveform", "sat.waveform", FT_UINT8, BASE_DEC,
      VALS(waveform_vals), 0x0, NULL, HFILL }},
    { &hf_cn, { "C/N at the receiver", "sat.cn", FT_DOUBLE, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_thr, { "Threshold", "sat.threshold", FT_DOUBLE, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_margin, { "Margin", "sat.margin", FT_DOUBLE, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sf, { "Superframe", "sat.sf", FT_UINT16, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_seq, { "Transmission", "sat.seq", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_delay, { "Delay", "sat.delay", FT_UINT32, BASE_CUSTOM,
      CF_FUNC(delay_fmt), 0x0, NULL,
      HFILL }},
    { &hf_dmask, { "Destinations", "sat.dmask", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_slot, { "Slot", "sat.slot", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL,
      HFILL }},
    { &hf_replicas, { "Replicas", "sat.replicas", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_vcm, { "VCM", "sat.vcm", FT_BOOLEAN, 8, NULL, 0x01,
      NULL, HFILL }},
    { &hf_obp, { "On board", "sat.obp", FT_BOOLEAN, 8, NULL, 0x02,
      NULL, HFILL }},
    { &hf_label_src, { "Source", "sat.label.src", FT_UINT8, BASE_CUSTOM,
      CF_FUNC(station_fmt), 0x0, NULL, HFILL }},
    { &hf_label_dst, { "Destination", "sat.label.dst", FT_UINT8,
      BASE_CUSTOM, CF_FUNC(station_fmt), 0x0, NULL, HFILL }},
    { &hf_label_qos, { "QoS", "sat.label.qos", FT_UINT8, BASE_DEC,
      VALS(qos_vals), 0x0, NULL, HFILL }},
    { &hf_sa_id, { "Packet", "sat.sa.id", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sa_rep, { "Replicas", "sat.sa.replicas", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_sa_slots, { "Slot of a replica", "sat.sa.slots", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_pdu_len, { "Length", "sat.pdu.len", FT_UINT32, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_pdu_frame, { "Frame", "sat.pdu", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
  };
  static hf_register_info hf_bb[] = {
    { &hf_bb_matype1, { "MATYPE-1", "dvb-s2_bb.matype1", FT_UINT8, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_bb_tsgs, { "TS/GS", "dvb-s2_bb.matype1.tsgs", FT_UINT8, BASE_DEC,
      NULL, 0xC0, NULL, HFILL }},
    { &hf_bb_sismis, { "SIS/MIS", "dvb-s2_bb.matype1.sismis", FT_UINT8,
      BASE_DEC, NULL, 0x20, NULL, HFILL }},
    { &hf_bb_ccmacm, { "CCM/ACM", "dvb-s2_bb.matype1.ccmacm", FT_UINT8,
      BASE_DEC, NULL, 0x10, NULL, HFILL }},
    { &hf_bb_issyi, { "ISSYI", "dvb-s2_bb.matype1.issyi", FT_UINT8,
      BASE_DEC, NULL, 0x08, NULL, HFILL }},
    { &hf_bb_npd, { "NPD", "dvb-s2_bb.matype1.npd", FT_UINT8, BASE_DEC,
      NULL, 0x04, NULL, HFILL }},
    { &hf_bb_ro, { "Roll-off", "dvb-s2_bb.matype1.ro", FT_UINT8, BASE_DEC,
      VALS(ro_vals), 0x03, NULL, HFILL }},
    { &hf_bb_matype2, { "MATYPE-2", "dvb-s2_bb.matype2", FT_UINT8, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_bb_upl, { "UPL", "dvb-s2_bb.upl", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_bb_dfl, { "DFL", "dvb-s2_bb.dfl", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_bb_sync, { "SYNC", "dvb-s2_bb.sync", FT_UINT8, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_bb_syncd, { "SYNCD", "dvb-s2_bb.syncd", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_bb_crc, { "CRC-8", "dvb-s2_bb.crc", FT_UINT8, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_bb_padding, { "Padding", "dvb-s2_bb.padding", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_gse[] = {
    { &hf_gse_hdr, { "GSE header", "dvb-s2_gse.hdr", FT_UINT16, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_gse_start, { "Start", "dvb-s2_gse.hdr.start", FT_BOOLEAN, 16,
      NULL, 0x8000, NULL, HFILL }},
    { &hf_gse_stop, { "End", "dvb-s2_gse.hdr.stop", FT_BOOLEAN, 16, NULL,
      0x4000, NULL, HFILL }},
    { &hf_gse_lt, { "Label type", "dvb-s2_gse.hdr.labeltype", FT_UINT16,
      BASE_DEC, VALS(lt_vals), 0x3000, NULL, HFILL }},
    { &hf_gse_len, { "GSE length", "dvb-s2_gse.hdr.length", FT_UINT16,
      BASE_DEC, NULL, 0x0FFF, NULL, HFILL }},
    { &hf_gse_fragid, { "Frag ID", "dvb-s2_gse.fragid", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_gse_totlen, { "Total length", "dvb-s2_gse.totlength", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_gse_proto, { "Protocol type", "dvb-s2_gse.proto", FT_UINT16,
      BASE_HEX, VALS(ptype_vals), 0x0, NULL, HFILL }},
    { &hf_gse_label, { "Label", "dvb-s2_gse.label6", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_gse_crc, { "CRC-32", "dvb-s2_gse.crc", FT_UINT32, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_gse_data, { "Data", "dvb-s2_gse.data", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_gse_padding, { "Padding", "dvb-s2_gse.padding", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_rle[] = {
    { &hf_rle_hdr, { "PPDU header", "rle.ppdu", FT_UINT16, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_rle_start, { "Start", "rle.ppdu.start", FT_BOOLEAN, 16, NULL,
      0x8000, NULL, HFILL }},
    { &hf_rle_end, { "End", "rle.ppdu.end", FT_BOOLEAN, 16, NULL, 0x4000,
      NULL, HFILL }},
    { &hf_rle_len, { "PPDU length", "rle.ppdu.length", FT_UINT16, BASE_DEC,
      NULL, 0x3FF8, NULL, HFILL }},
    { &hf_rle_fragid, { "Fragment ID", "rle.ppdu.fragid", FT_UINT16,
      BASE_DEC, VALS(qos_vals), 0x0007, NULL, HFILL }},
    { &hf_rle_lt, { "Label type", "rle.lt", FT_UINT16, BASE_DEC,
      VALS(rle_lt_vals), 0x0006, NULL, HFILL }},
    { &hf_rle_pts, { "Protocol type suppressed", "rle.pts", FT_BOOLEAN, 16,
      NULL, 0x0001, NULL, HFILL }},
    { &hf_rle_slt, { "Label type", "rle.lt", FT_UINT16, BASE_DEC,
      VALS(rle_lt_vals), 0x000C, NULL, HFILL }},
    { &hf_rle_spts, { "Protocol type suppressed", "rle.pts", FT_BOOLEAN, 16,
      NULL, 0x0002, NULL, HFILL }},
    { &hf_rle_total, { "Total length", "rle.alpdu.total", FT_UINT16,
      BASE_DEC, NULL, 0xFFF0, NULL, HFILL }},
    { &hf_rle_crc_used, { "ALPDU CRC", "rle.alpdu.crc_used", FT_BOOLEAN, 16,
      NULL, 0x0001, NULL,
      HFILL }},
    { &hf_rle_ptype, { "Protocol type", "rle.alpdu.ptype", FT_UINT16,
      BASE_HEX, VALS(ptype_vals), 0x0, NULL, HFILL }},
    { &hf_rle_data, { "Data", "rle.data", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rle_trailer, { "ALPDU trailer", "rle.alpdu.trailer", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_sig[] = {
    { &hf_sig_type, { "Type", "satsig.type", FT_UINT8, BASE_DEC,
      VALS(ctl_vals), 0x0, NULL, HFILL }},
    { &hf_sig_term, { "Terminal", "satsig.terminal", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_sig_cra, { "CRA", "satsig.cra", FT_UINT32, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sig_rbdc_max, { "RBDC max", "satsig.rbdc_max", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_sig_vbdc_max, { "VBDC max", "satsig.vbdc_max", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_sig_group, { "Group", "satsig.group", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_sig_slots, { "Slots", "satsig.slots", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_sig_wf, { "Waveform", "satsig.waveform", FT_UINT8, BASE_DEC,
      VALS(waveform_vals), 0x0, NULL, HFILL }},
    { &hf_sig_sf, { "Superframe", "satsig.sf", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_sig_rbdc, { "RBDC request", "satsig.rbdc", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_sig_vbdc, { "VBDC request", "satsig.vbdc", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_sig_cn, { "C/N", "satsig.cn", FT_DOUBLE, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_sig_id, { "Packet", "satsig.id", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
  };
  static int *ett[] = {
    &ett_sat, &ett_bb, &ett_matype, &ett_gse, &ett_gse_hdr, &ett_rle,
    &ett_rle_hdr, &ett_sig, &ett_label, &ett_sa, &ett_pdu,
  };
  proto_sat = proto_register_protocol("Cloonix satellite", "SAT", "sat");
  proto_bb = proto_register_protocol("DVB-S2 Baseband Frame", "DVB-S2 BB",
                                     "dvb-s2_bb");
  proto_gse = proto_register_protocol("DVB-S2 GSE", "DVB-S2 GSE",
                                      "dvb-s2_gse");
  proto_rle = proto_register_protocol("Return Link Encapsulation", "RLE",
                                      "rle");
  proto_sig = proto_register_protocol("Satellite signalling", "SATSIG",
                                      "satsig");
  proto_register_field_array(proto_sat, hf, array_length(hf));
  proto_register_field_array(proto_bb, hf_bb, array_length(hf_bb));
  proto_register_field_array(proto_gse, hf_gse, array_length(hf_gse));
  proto_register_field_array(proto_rle, hf_rle, array_length(hf_rle));
  proto_register_field_array(proto_sig, hf_sig, array_length(hf_sig));
  proto_register_subtree_array(ett, array_length(ett));
  g_frag = wmem_map_new_autoreset(wmem_epan_scope(), wmem_file_scope(),
                                  g_int64_hash, g_int64_equal);
  sat_handle = register_dissector("sat", dissect_sat, proto_sat);
}

void proto_reg_handoff_sat(void)
{
  eth_handle = find_dissector_add_dependency("eth_withoutfcs", proto_sat);
  data_handle = find_dissector("data");
  dissector_add_uint("wtap_encap", WTAP_ENCAP_USER0, sat_handle);
}

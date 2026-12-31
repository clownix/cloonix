/* packet-geonw.c
 * GeoNetworking of ETSI ITS-G5, EN 302 636-4-1, ethertype 0x8947, its
 * basic, common and extended headers, the long position vector of the
 * sender; BTP-A and BTP-B of EN 302 636-5-1; the ITS PDU header of the
 * message they carry, a CAM on port 2001, a DENM on 2002. The cars of the
 * wifi demos send them with socktap of Vanetza, on an air in OCB mode.
 * Field names follow the wireshark dissector: geonw.*, btpa.*, btpb.*.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <epan/packet.h>
#include <wsutil/array.h>

void proto_register_geonw(void);
void proto_reg_handoff_geonw(void);

#define ETHERTYPE_GEONW 0x8947
#define GN_BH 4
#define GN_CH 8
#define GN_LPV 24

enum { ht_any = 0, ht_beacon, ht_guc, ht_gac, ht_gbc, ht_tsb, ht_ls };

static int proto_geonw, proto_btpa, proto_btpb, proto_its;
static int hf_bh_version, hf_bh_nh, hf_bh_lt_mult, hf_bh_lt_base, hf_bh_rhl;
static int hf_ch_nh, hf_ch_ht, hf_ch_hst, hf_ch_tc, hf_ch_mobile, hf_ch_pl;
static int hf_ch_mhl, hf_sn, hf_pv_manual, hf_pv_st, hf_pv_mid, hf_pv_tst;
static int hf_pv_lat, hf_pv_long, hf_pv_pai, hf_pv_speed, hf_pv_hdg;
static int hf_de_mid, hf_de_lat, hf_de_long, hf_req_mid;
static int hf_area_lat, hf_area_long, hf_area_a, hf_area_b, hf_area_angle;
static int hf_secured, hf_btpa_dst, hf_btpa_src, hf_btpb_dst, hf_btpb_info;
static int hf_its_version, hf_its_msg, hf_its_station, hf_its_data;
static int ett_geonw, ett_bh, ett_ch, ett_pv, ett_area, ett_btp, ett_its;
static dissector_handle_t geonw_handle, data_handle;

static const value_string nh_bh_vals[] = {
  { 0, "Any" }, { 1, "Common header" }, { 2, "Secured packet" }, { 0, NULL }
};
static const value_string nh_ch_vals[] = {
  { 0, "Any" }, { 1, "BTP-A" }, { 2, "BTP-B" }, { 3, "IPv6" }, { 0, NULL }
};
static const value_string ht_vals[] = {
  { ht_any, "Any" }, { ht_beacon, "Beacon" }, { ht_guc, "GeoUnicast" },
  { ht_gac, "GeoAnycast" }, { ht_gbc, "GeoBroadcast" },
  { ht_tsb, "Topologically-scoped broadcast" }, { ht_ls, "Location service" },
  { 0, NULL }
};
static const value_string lt_base_vals[] = {
  { 0, "50 ms" }, { 1, "1 s" }, { 2, "10 s" }, { 3, "100 s" }, { 0, NULL }
};
static const value_string st_vals[] = {
  { 0, "Unknown" }, { 1, "Pedestrian" }, { 2, "Cyclist" }, { 3, "Moped" },
  { 4, "Motorcycle" }, { 5, "Passenger car" }, { 6, "Bus" },
  { 7, "Light truck" }, { 8, "Heavy truck" }, { 9, "Trailer" },
  { 10, "Special vehicle" }, { 11, "Tram" }, { 15, "Road side unit" },
  { 0, NULL }
};
static const value_string port_vals[] = {
  { 2001, "CAM" }, { 2002, "DENM" }, { 2003, "MAPEM" }, { 2004, "SPATEM" },
  { 2006, "IVIM" }, { 0, NULL }
};
static const value_string msg_vals[] = {
  { 1, "DENM" }, { 2, "CAM" }, { 3, "POI" }, { 4, "SPATEM" }, { 5, "MAPEM" },
  { 6, "IVIM" }, { 0, NULL }
};

/* the short name of a header type and subtype, for the info column */
static const char *ht_name(unsigned ht, unsigned hst)
{
  static const char *area[] = { "circle", "rectangle", "ellipse" };
  switch (ht)
    {
    case ht_beacon: return "Beacon";
    case ht_guc: return "GUC";
    case ht_gac: return (hst < 3) ? wmem_strdup_printf(
                   wmem_packet_scope(), "GAC %s", area[hst]) : "GAC";
    case ht_gbc: return (hst < 3) ? wmem_strdup_printf(
                   wmem_packet_scope(), "GBC %s", area[hst]) : "GBC";
    case ht_tsb: return hst ? "TSB" : "SHB";
    case ht_ls: return hst ? "LS reply" : "LS request";
    default: return "GeoNetworking";
    }
}

/* a position vector, long (24 bytes) or short (20 bytes) */
static int dissect_pv(tvbuff_t *tvb, proto_tree *tree, int off, bool lng,
                      const char *what)
{
  proto_tree *t;
  int32_t lat = tvb_get_ntohil(tvb, off + 12);
  int32_t lon = tvb_get_ntohil(tvb, off + 16);
  t = proto_tree_add_subtree_format(tree, tvb, off, lng ? GN_LPV : 20,
        ett_pv, NULL, "%s: lat %.7f lon %.7f", what, lat / 1e7, lon / 1e7);
  proto_tree_add_item(t, hf_pv_manual, tvb, off, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_pv_st, tvb, off, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, lng ? hf_pv_mid : hf_de_mid, tvb, off + 2, 6,
                      ENC_NA);
  proto_tree_add_item(t, hf_pv_tst, tvb, off + 8, 4, ENC_BIG_ENDIAN);
  proto_tree_add_int_format_value(t, lng ? hf_pv_lat : hf_de_lat, tvb,
                                  off + 12, 4, lat, "%.7f", lat / 1e7);
  proto_tree_add_int_format_value(t, lng ? hf_pv_long : hf_de_long, tvb,
                                  off + 16, 4, lon, "%.7f", lon / 1e7);
  if (lng)
    {
    int16_t s = (int16_t) (tvb_get_ntohs(tvb, off + 20) << 1) >> 1;
    uint16_t h = tvb_get_ntohs(tvb, off + 22);
    proto_tree_add_item(t, hf_pv_pai, tvb, off + 20, 2, ENC_BIG_ENDIAN);
    proto_tree_add_int_format_value(t, hf_pv_speed, tvb, off + 20, 2, s,
                                    "%.2f m/s", s / 100.0);
    proto_tree_add_uint_format_value(t, hf_pv_hdg, tvb, off + 22, 2, h,
                                     "%.1f degrees", h / 10.0);
    }
  return off + (lng ? GN_LPV : 20);
}

/* the ITS PDU header of a CAM or a DENM: its version, its message, its
   station, the first 48 bits of the unaligned PER */
static void dissect_its(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                        int off)
{
  proto_item *ti;
  proto_tree *t;
  uint8_t msg;
  uint32_t station;
  if (tvb_reported_length_remaining(tvb, off) < 6)
    return;
  msg = tvb_get_uint8(tvb, off + 1);
  station = tvb_get_ntohl(tvb, off + 2);
  ti = proto_tree_add_item(tree, proto_its, tvb, off, -1, ENC_NA);
  proto_item_append_text(ti, ", %s of station %u",
                         val_to_str_const(msg, msg_vals, "message"), station);
  t = proto_item_add_subtree(ti, ett_its);
  proto_tree_add_item(t, hf_its_version, tvb, off, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_its_msg, tvb, off + 1, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_its_station, tvb, off + 2, 4, ENC_BIG_ENDIAN);
  if (tvb_reported_length_remaining(tvb, off + 6) > 0)
    proto_tree_add_item(t, hf_its_data, tvb, off + 6, -1, ENC_NA);
  col_set_str(pinfo->cinfo, COL_PROTOCOL,
              val_to_str_const(msg, msg_vals, "ITS"));
  col_append_fstr(pinfo->cinfo, COL_INFO, ", %s of station %u",
                  val_to_str_const(msg, msg_vals, "message"), station);
}

static int dissect_geonw(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                         void *data)
{
  proto_item *ti;
  proto_tree *t, *st;
  unsigned nh, cnh, ht, hst, port;
  int off = GN_BH, len = tvb_reported_length(tvb);
  if (len < GN_BH)
    return 0;
  col_set_str(pinfo->cinfo, COL_PROTOCOL, "GEONW");
  col_clear(pinfo->cinfo, COL_INFO);
  ti = proto_tree_add_item(tree, proto_geonw, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(ti, ett_geonw);
  st = proto_tree_add_subtree(t, tvb, 0, GN_BH, ett_bh, NULL,
                              "Basic header");
  proto_tree_add_item(st, hf_bh_version, tvb, 0, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_bh_nh, tvb, 0, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_bh_lt_mult, tvb, 2, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_bh_lt_base, tvb, 2, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_bh_rhl, tvb, 3, 1, ENC_BIG_ENDIAN);
  nh = tvb_get_uint8(tvb, 0) & 0x0f;
  if (nh == 2)
    {
    col_set_str(pinfo->cinfo, COL_INFO, "Secured packet, TS 103 097");
    proto_tree_add_item(t, hf_secured, tvb, off, -1, ENC_NA);
    return len;
    }
  if ((nh != 1) || (len < GN_BH + GN_CH))
    {
    col_set_str(pinfo->cinfo, COL_INFO, "GeoNetworking, no common header");
    return len;
    }
  cnh = tvb_get_uint8(tvb, off) >> 4;
  ht = tvb_get_uint8(tvb, off + 1) >> 4;
  hst = tvb_get_uint8(tvb, off + 1) & 0x0f;
  st = proto_tree_add_subtree(t, tvb, off, GN_CH, ett_ch, NULL,
                              "Common header");
  proto_tree_add_item(st, hf_ch_nh, tvb, off, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_ch_ht, tvb, off + 1, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_ch_hst, tvb, off + 1, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_ch_tc, tvb, off + 2, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_ch_mobile, tvb, off + 3, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_ch_pl, tvb, off + 4, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(st, hf_ch_mhl, tvb, off + 6, 1, ENC_BIG_ENDIAN);
  off += GN_CH;
  col_add_str(pinfo->cinfo, COL_INFO, ht_name(ht, hst));
  proto_item_append_text(ti, ", %s", ht_name(ht, hst));
  switch (ht)
    {
    case ht_beacon:
      if (len < off + GN_LPV)
        return len;
      off = dissect_pv(tvb, t, off, true, "Source position vector");
      break;
    case ht_tsb:
      if (hst)
        {
        if (len < off + 4 + GN_LPV)
          return len;
        proto_tree_add_item(t, hf_sn, tvb, off, 2, ENC_BIG_ENDIAN);
        off += 4;
        }
      else if (len < off + GN_LPV + 4)
        return len;
      off = dissect_pv(tvb, t, off, true, "Source position vector");
      if (!hst)
        off += 4;
      break;
    case ht_gac:
    case ht_gbc:
      if (len < off + 44)
        return len;
      proto_tree_add_item(t, hf_sn, tvb, off, 2, ENC_BIG_ENDIAN);
      off = dissect_pv(tvb, t, off + 4, true, "Source position vector");
      st = proto_tree_add_subtree_format(t, tvb, off, 16, ett_area, NULL,
             "Area: lat %.7f lon %.7f, a %u m, b %u m, angle %u",
             (int32_t) tvb_get_ntohl(tvb, off) / 1e7,
             (int32_t) tvb_get_ntohl(tvb, off + 4) / 1e7,
             tvb_get_ntohs(tvb, off + 8), tvb_get_ntohs(tvb, off + 10),
             tvb_get_ntohs(tvb, off + 12));
      proto_tree_add_item(st, hf_area_lat, tvb, off, 4, ENC_BIG_ENDIAN);
      proto_tree_add_item(st, hf_area_long, tvb, off + 4, 4, ENC_BIG_ENDIAN);
      proto_tree_add_item(st, hf_area_a, tvb, off + 8, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(st, hf_area_b, tvb, off + 10, 2, ENC_BIG_ENDIAN);
      proto_tree_add_item(st, hf_area_angle, tvb, off + 12, 2,
                          ENC_BIG_ENDIAN);
      off += 16;
      break;
    case ht_guc:
    case ht_ls:
      if (len < off + 4 + GN_LPV + ((ht == ht_ls && !hst) ? 8 : 20))
        return len;
      proto_tree_add_item(t, hf_sn, tvb, off, 2, ENC_BIG_ENDIAN);
      off = dissect_pv(tvb, t, off + 4, true, "Source position vector");
      if ((ht == ht_ls) && (!hst))
        {
        proto_tree_add_item(t, hf_req_mid, tvb, off + 2, 6, ENC_NA);
        off += 8;
        }
      else
        off = dissect_pv(tvb, t, off, false,
                         "Destination position vector");
      break;
    default:
      return len;
    }
  if ((cnh == 1 || cnh == 2) && (len >= off + 4))
    {
    port = tvb_get_ntohs(tvb, off);
    ti = proto_tree_add_item(tree, cnh == 1 ? proto_btpa : proto_btpb, tvb,
                             off, 4, ENC_NA);
    st = proto_item_add_subtree(ti, ett_btp);
    proto_tree_add_item(st, cnh == 1 ? hf_btpa_dst : hf_btpb_dst, tvb, off,
                        2, ENC_BIG_ENDIAN);
    proto_tree_add_item(st, cnh == 1 ? hf_btpa_src : hf_btpb_info, tvb,
                        off + 2, 2, ENC_BIG_ENDIAN);
    proto_item_append_text(ti, ", port %u", port);
    col_append_fstr(pinfo->cinfo, COL_INFO, ", %s %u",
                    cnh == 1 ? "BTP-A" : "BTP-B", port);
    off += 4;
    if (try_val_to_str(port, port_vals))
      dissect_its(tvb, pinfo, tree, off);
    else if (len > off)
      call_dissector(data_handle, tvb_new_subset_remaining(tvb, off), pinfo,
                     tree);
    }
  return len;
}

void proto_register_geonw(void)
{
  static hf_register_info hf[] = {
    { &hf_bh_version, { "Version", "geonw.bh.version", FT_UINT8, BASE_DEC,
      NULL, 0xF0, NULL, HFILL }},
    { &hf_bh_nh, { "Next header", "geonw.bh.nh", FT_UINT8, BASE_DEC,
      VALS(nh_bh_vals), 0x0F, NULL, HFILL }},
    { &hf_bh_lt_mult, { "Lifetime multiplier", "geonw.bh.lt.mult",
      FT_UINT8, BASE_DEC, NULL, 0xFC, NULL, HFILL }},
    { &hf_bh_lt_base, { "Lifetime base", "geonw.bh.lt.base", FT_UINT8,
      BASE_DEC, VALS(lt_base_vals), 0x03, NULL, HFILL }},
    { &hf_bh_rhl, { "Remaining hop limit", "geonw.bh.rhl", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ch_nh, { "Next header", "geonw.ch.nh", FT_UINT8, BASE_DEC,
      VALS(nh_ch_vals), 0xF0, NULL, HFILL }},
    { &hf_ch_ht, { "Header type", "geonw.ch.htype", FT_UINT8, BASE_DEC,
      VALS(ht_vals), 0xF0, NULL, HFILL }},
    { &hf_ch_hst, { "Header subtype", "geonw.ch.hstype", FT_UINT8,
      BASE_DEC, NULL, 0x0F, NULL, HFILL }},
    { &hf_ch_tc, { "Traffic class", "geonw.ch.tclass", FT_UINT8, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_ch_mobile, { "Mobile", "geonw.ch.flags.mob", FT_BOOLEAN, 8, NULL,
      0x80, NULL, HFILL }},
    { &hf_ch_pl, { "Payload length", "geonw.ch.plength", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ch_mhl, { "Maximum hop limit", "geonw.ch.mhl", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_sn, { "Sequence number", "geonw.seq_num", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pv_manual, { "Manual", "geonw.src_pos.addr.manual", FT_BOOLEAN,
      16, NULL, 0x8000, NULL, HFILL }},
    { &hf_pv_st, { "Station type", "geonw.src_pos.addr.type", FT_UINT16,
      BASE_DEC, VALS(st_vals), 0x7C00, NULL, HFILL }},
    { &hf_pv_mid, { "MID", "geonw.src_pos.addr.mid", FT_ETHER, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pv_tst, { "Timestamp", "geonw.src_pos.tst", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pv_lat, { "Latitude", "geonw.src_pos.lat", FT_INT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pv_long, { "Longitude", "geonw.src_pos.long", FT_INT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pv_pai, { "Position accuracy", "geonw.src_pos.pai", FT_BOOLEAN,
      16, NULL, 0x8000, NULL, HFILL }},
    { &hf_pv_speed, { "Speed", "geonw.src_pos.speed", FT_INT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pv_hdg, { "Heading", "geonw.src_pos.hdg", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_de_mid, { "MID", "geonw.dst_pos.addr.mid", FT_ETHER, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_de_lat, { "Latitude", "geonw.dst_pos.lat", FT_INT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_de_long, { "Longitude", "geonw.dst_pos.long", FT_INT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_req_mid, { "Requested MID", "geonw.ls.mid", FT_ETHER, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_area_lat, { "Latitude", "geonw.gxc.latitude", FT_INT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_area_long, { "Longitude", "geonw.gxc.longitude", FT_INT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_area_a, { "Distance a", "geonw.gxc.distanceA", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_area_b, { "Distance b", "geonw.gxc.distanceB", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_area_angle, { "Angle", "geonw.gxc.angle", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_secured, { "Secured packet", "geonw.sec", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_btpa[] = {
    { &hf_btpa_dst, { "Destination port", "btpa.dstport", FT_UINT16,
      BASE_DEC, VALS(port_vals), 0x0, NULL, HFILL }},
    { &hf_btpa_src, { "Source port", "btpa.srcport", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_btpb[] = {
    { &hf_btpb_dst, { "Destination port", "btpb.dstport", FT_UINT16,
      BASE_DEC, VALS(port_vals), 0x0, NULL, HFILL }},
    { &hf_btpb_info, { "Destination port info", "btpb.dstportinf",
      FT_UINT16, BASE_DEC, NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_its[] = {
    { &hf_its_version, { "Protocol version", "its.protocolVersion",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_its_msg, { "Message", "its.messageID", FT_UINT8, BASE_DEC,
      VALS(msg_vals), 0x0, NULL, HFILL }},
    { &hf_its_station, { "Station", "its.stationID", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_its_data, { "Message body", "its.data", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
  };
  static int *ett[] = {
    &ett_geonw, &ett_bh, &ett_ch, &ett_pv, &ett_area, &ett_btp, &ett_its,
  };
  proto_geonw = proto_register_protocol("GeoNetworking", "GEONW", "geonw");
  proto_btpa = proto_register_protocol("Basic Transport Protocol A",
                                       "BTP-A", "btpa");
  proto_btpb = proto_register_protocol("Basic Transport Protocol B",
                                       "BTP-B", "btpb");
  proto_its = proto_register_protocol("ITS PDU header", "ITS", "its");
  proto_register_field_array(proto_geonw, hf, array_length(hf));
  proto_register_field_array(proto_btpa, hf_btpa, array_length(hf_btpa));
  proto_register_field_array(proto_btpb, hf_btpb, array_length(hf_btpb));
  proto_register_field_array(proto_its, hf_its, array_length(hf_its));
  proto_register_subtree_array(ett, array_length(ett));
  geonw_handle = register_dissector("geonw", dissect_geonw, proto_geonw);
}

void proto_reg_handoff_geonw(void)
{
  data_handle = find_dissector("data");
  dissector_add_uint("ethertype", ETHERTYPE_GEONW, geonw_handle);
}

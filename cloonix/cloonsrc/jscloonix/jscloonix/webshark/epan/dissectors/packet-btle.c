/* packet-btle.c
 * The air of a cloonix bt (cloonix-bt-air), link type 256
 * (LINKTYPE_BLUETOOTH_LE_LL_WITH_PHDR): the pseudo header of 10 bytes, its
 * channel, rssi and flags, then the access address, the pdu and its CRC
 * (Core vol 6 part B 2.1). An advertising pdu, its addresses, its AD
 * structures and the parameters of a CONNECT_IND; a data pdu, its header,
 * the opcode of a control pdu, the L2CAP of a start and the ATT, SMP or LE
 * signalling it carries. The air sends its pdus in clear, those of an
 * encrypted link with the flag decrypted. Field names follow the btle,
 * btl2cap, btatt and btsmp dissectors of wireshark.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <epan/packet.h>
#include <epan/address.h>
#include <epan/column-utils.h>
#include <wsutil/array.h>
#include <wiretap/wtap.h>

void proto_register_btle(void);
void proto_reg_handoff_btle(void);

#define PHDR_LEN 10
#define ADV_AA 0x8E89BED6

static int proto_btle;
static int hf_rf, hf_signal, hf_noise, hf_flags, hf_dec, hf_dir, hf_aa;
static int hf_adv_type, hf_chsel, hf_txadd, hf_rxadd, hf_adv_len;
static int hf_adva, hf_targeta, hf_scana, hf_inita;
static int hf_ad_len, hf_ad_type, hf_ad_name, hf_ad_flags, hf_ad_data;
static int hf_conn_aa, hf_crc_init, hf_win_size, hf_win_off, hf_interval;
static int hf_latency, hf_timeout, hf_chm, hf_hop, hf_sca;
static int hf_llid, hf_nesn, hf_sn, hf_md, hf_len;
static int hf_ctrl_op, hf_ctrl_data, hf_l2cap_len, hf_l2cap_cid;
static int hf_att_op, hf_att_handle, hf_att_value, hf_smp_op, hf_sig_code;
static int hf_payload, hf_crc;
static int ett_btle, ett_phdr, ett_hdr, ett_ad, ett_conn, ett_l2cap;

static dissector_handle_t btle_handle;

static const value_string adv_vals[] = {
  { 0, "ADV_IND" }, { 1, "ADV_DIRECT_IND" }, { 2, "ADV_NONCONN_IND" },
  { 3, "SCAN_REQ" }, { 4, "SCAN_RSP" }, { 5, "CONNECT_IND" },
  { 6, "ADV_SCAN_IND" }, { 7, "ADV_EXT_IND" }, { 0, NULL }
};

static const value_string dir_vals[] = {
  { 0, "Advertising" }, { 1, "Extended advertising" },
  { 2, "Central to peripheral" }, { 3, "Peripheral to central" },
  { 0, NULL }
};

static const value_string llid_vals[] = {
  { 1, "Continuation of an L2CAP message, or an Empty PDU" },
  { 2, "Start of an L2CAP message" }, { 3, "Control PDU" }, { 0, NULL }
};

static const value_string ctrl_vals[] = {
  { 0x00, "LL_CONNECTION_UPDATE_IND" }, { 0x01, "LL_CHANNEL_MAP_IND" },
  { 0x02, "LL_TERMINATE_IND" }, { 0x03, "LL_ENC_REQ" },
  { 0x04, "LL_ENC_RSP" }, { 0x05, "LL_START_ENC_REQ" },
  { 0x06, "LL_START_ENC_RSP" }, { 0x07, "LL_UNKNOWN_RSP" },
  { 0x08, "LL_FEATURE_REQ" }, { 0x09, "LL_FEATURE_RSP" },
  { 0x0A, "LL_PAUSE_ENC_REQ" }, { 0x0B, "LL_PAUSE_ENC_RSP" },
  { 0x0C, "LL_VERSION_IND" }, { 0x0D, "LL_REJECT_IND" },
  { 0x0E, "LL_PERIPHERAL_FEATURE_REQ" }, { 0x0F, "LL_CONNECTION_PARAM_REQ" },
  { 0x10, "LL_CONNECTION_PARAM_RSP" }, { 0x11, "LL_REJECT_EXT_IND" },
  { 0x12, "LL_PING_REQ" }, { 0x13, "LL_PING_RSP" },
  { 0x14, "LL_LENGTH_REQ" }, { 0x15, "LL_LENGTH_RSP" },
  { 0x16, "LL_PHY_REQ" }, { 0x17, "LL_PHY_RSP" },
  { 0x18, "LL_PHY_UPDATE_IND" }, { 0x19, "LL_MIN_USED_CHANNELS_IND" },
  { 0, NULL }
};

static const value_string ad_vals[] = {
  { 0x01, "Flags" }, { 0x02, "16-bit Service Class UUIDs (incomplete)" },
  { 0x03, "16-bit Service Class UUIDs" },
  { 0x04, "32-bit Service Class UUIDs (incomplete)" },
  { 0x05, "32-bit Service Class UUIDs" },
  { 0x06, "128-bit Service Class UUIDs (incomplete)" },
  { 0x07, "128-bit Service Class UUIDs" }, { 0x08, "Device Name (shortened)" },
  { 0x09, "Device Name" }, { 0x0A, "Tx Power Level" },
  { 0x16, "Service Data - 16 bit UUID" }, { 0x19, "Appearance" },
  { 0xFF, "Manufacturer Specific" }, { 0, NULL }
};

static const value_string cid_vals[] = {
  { 0x0004, "Attribute Protocol" }, { 0x0005, "LE L2CAP Signaling Channel" },
  { 0x0006, "Security Manager Protocol" }, { 0, NULL }
};

static const value_string att_vals[] = {
  { 0x01, "Error Response" }, { 0x02, "Exchange MTU Request" },
  { 0x03, "Exchange MTU Response" }, { 0x04, "Find Information Request" },
  { 0x05, "Find Information Response" },
  { 0x06, "Find By Type Value Request" },
  { 0x07, "Find By Type Value Response" }, { 0x08, "Read By Type Request" },
  { 0x09, "Read By Type Response" }, { 0x0A, "Read Request" },
  { 0x0B, "Read Response" }, { 0x0C, "Read Blob Request" },
  { 0x0D, "Read Blob Response" }, { 0x10, "Read By Group Type Request" },
  { 0x11, "Read By Group Type Response" }, { 0x12, "Write Request" },
  { 0x13, "Write Response" }, { 0x1B, "Handle Value Notification" },
  { 0x1D, "Handle Value Indication" }, { 0x1E, "Handle Value Confirmation" },
  { 0x52, "Write Command" }, { 0, NULL }
};

static const value_string smp_vals[] = {
  { 0x01, "Pairing Request" }, { 0x02, "Pairing Response" },
  { 0x03, "Pairing Confirm" }, { 0x04, "Pairing Random" },
  { 0x05, "Pairing Failed" }, { 0x06, "Encryption Information" },
  { 0x07, "Central Identification" }, { 0x08, "Identity Information" },
  { 0x09, "Identity Address Information" }, { 0x0A, "Signing Information" },
  { 0x0B, "Security Request" }, { 0x0C, "Pairing Public Key" },
  { 0x0D, "Pairing DHKey Check" }, { 0, NULL }
};

static const value_string sig_vals[] = {
  { 0x01, "Command Reject" }, { 0x12, "Connection Parameter Update Request" },
  { 0x13, "Connection Parameter Update Response" },
  { 0x14, "LE Credit Based Connection Request" },
  { 0x15, "LE Credit Based Connection Response" },
  { 0x16, "Flow Control Credit" }, { 0, NULL }
};

/* an address of the air, sent least significant byte first */
static const uint8_t *addr_at(tvbuff_t *tvb, int off)
{
  uint8_t *a = (uint8_t *) wmem_alloc(wmem_packet_scope(), 6);
  int i;
  for (i = 0; i < 6; i++)
    a[i] = tvb_get_uint8(tvb, off + 5 - i);
  return a;
}

static void add_addr(proto_tree *t, int hf, tvbuff_t *tvb, int off,
                     address *to)
{
  const uint8_t *a = addr_at(tvb, off);
  proto_tree_add_ether(t, hf, tvb, off, 6, a);
  if (to)
    set_address(to, AT_ETHER, 6, a);
}

/* the AD structures of an advertising or scan response pdu */
static void ad_data(tvbuff_t *tvb, packet_info *pinfo, proto_tree *t,
                    int off, int end)
{
  proto_tree *st;
  int n, type;
  while (off < end)
    {
    n = tvb_get_uint8(tvb, off);
    if (!n)
      break;
    type = (off + 1 < end) ? tvb_get_uint8(tvb, off + 1) : 0;
    st = proto_tree_add_subtree(t, tvb, off, MIN(n + 1, end - off), ett_ad,
           NULL, val_to_str_const(type, ad_vals, "AD structure"));
    proto_tree_add_item(st, hf_ad_len, tvb, off, 1, ENC_NA);
    if ((n < 1) || (off + 1 + n > end))
      break;
    proto_tree_add_item(st, hf_ad_type, tvb, off + 1, 1, ENC_NA);
    if (type == 0x01)
      proto_tree_add_item(st, hf_ad_flags, tvb, off + 2, n - 1, ENC_NA);
    else if ((type == 0x08) || (type == 0x09))
      {
      proto_tree_add_item(st, hf_ad_name, tvb, off + 2, n - 1, ENC_UTF_8);
      col_append_fstr(pinfo->cinfo, COL_INFO, " \"%s\"",
                      tvb_get_string_enc(wmem_packet_scope(), tvb, off + 2,
                                         n - 1, ENC_UTF_8));
      }
    else if (n > 1)
      proto_tree_add_item(st, hf_ad_data, tvb, off + 2, n - 1, ENC_NA);
    off += 1 + n;
    }
}

static void adv_pdu(tvbuff_t *tvb, packet_info *pinfo, proto_tree *t,
                    int off, int len)
{
  proto_tree *st;
  int type = tvb_get_uint8(tvb, off) & 0x0F, p = off + 2, end = p + len;
  st = proto_tree_add_subtree(t, tvb, off, 2, ett_hdr, NULL,
                              "Advertising header");
  proto_tree_add_item(st, hf_adv_type, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_chsel, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_txadd, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_rxadd, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_adv_len, tvb, off + 1, 1, ENC_NA);
  col_add_str(pinfo->cinfo, COL_INFO, val_to_str_const(type, adv_vals,
                                                       "Advertising"));
  if ((type == 3) || (type == 5))
    {
    if (len < 12)
      return;
    add_addr(t, (type == 3) ? hf_scana : hf_inita, tvb, p, &pinfo->src);
    add_addr(t, hf_adva, tvb, p + 6, &pinfo->dst);
    if ((type == 5) && (len >= 34))
      {
      st = proto_tree_add_subtree(t, tvb, p + 12, 22, ett_conn, NULL,
                                  "Link Layer Data");
      proto_tree_add_item(st, hf_conn_aa, tvb, p + 12, 4, ENC_LITTLE_ENDIAN);
      proto_tree_add_item(st, hf_crc_init, tvb, p + 16, 3, ENC_LITTLE_ENDIAN);
      proto_tree_add_item(st, hf_win_size, tvb, p + 19, 1, ENC_NA);
      proto_tree_add_item(st, hf_win_off, tvb, p + 20, 2, ENC_LITTLE_ENDIAN);
      proto_tree_add_item(st, hf_interval, tvb, p + 22, 2, ENC_LITTLE_ENDIAN);
      proto_tree_add_item(st, hf_latency, tvb, p + 24, 2, ENC_LITTLE_ENDIAN);
      proto_tree_add_item(st, hf_timeout, tvb, p + 26, 2, ENC_LITTLE_ENDIAN);
      proto_tree_add_item(st, hf_chm, tvb, p + 28, 5, ENC_NA);
      proto_tree_add_item(st, hf_hop, tvb, p + 33, 1, ENC_NA);
      proto_tree_add_item(st, hf_sca, tvb, p + 33, 1, ENC_NA);
      col_append_fstr(pinfo->cinfo, COL_INFO, " aa 0x%08x, interval %u",
                      tvb_get_letohl(tvb, p + 12),
                      tvb_get_letohs(tvb, p + 22));
      }
    return;
    }
  if (len < 6)
    return;
  add_addr(t, hf_adva, tvb, p, &pinfo->src);
  if (type == 1)
    {
    if (len >= 12)
      add_addr(t, hf_targeta, tvb, p + 6, &pinfo->dst);
    return;
    }
  set_address(&pinfo->dst, AT_STRINGZ, 10, "Broadcast");
  ad_data(tvb, pinfo, t, p + 6, end);
}

/* the requests, commands and server pdus that begin with a handle */
static int att_handle_first(int op)
{
  switch (op)
    {
    case 0x04: case 0x06: case 0x08: case 0x0A: case 0x0C: case 0x10:
    case 0x12: case 0x1B: case 0x1D: case 0x52:
      return 1;
    default:
      return 0;
    }
}

/* the L2CAP of the start of a message, and what its channel carries */
static void l2cap(tvbuff_t *tvb, packet_info *pinfo, proto_tree *t, int off,
                  int len)
{
  proto_tree *st;
  int l2len, cid, op, end = off + len;
  if (len < 4)
    return;
  l2len = tvb_get_letohs(tvb, off);
  cid = tvb_get_letohs(tvb, off + 2);
  st = proto_tree_add_subtree(t, tvb, off, len, ett_l2cap, NULL,
         val_to_str_const(cid, cid_vals, "L2CAP"));
  proto_tree_add_item(st, hf_l2cap_len, tvb, off, 2, ENC_LITTLE_ENDIAN);
  proto_tree_add_item(st, hf_l2cap_cid, tvb, off + 2, 2, ENC_LITTLE_ENDIAN);
  if (len < 5)
    return;
  op = tvb_get_uint8(tvb, off + 4);
  if (cid == 0x0004)
    {
    col_set_str(pinfo->cinfo, COL_PROTOCOL, "ATT");
    col_add_str(pinfo->cinfo, COL_INFO, val_to_str_const(op, att_vals,
                                                         "ATT"));
    proto_tree_add_item(st, hf_att_op, tvb, off + 4, 1, ENC_NA);
    if ((len >= 7) && att_handle_first(op))
      {
      proto_tree_add_item(st, hf_att_handle, tvb, off + 5, 2,
                          ENC_LITTLE_ENDIAN);
      col_append_fstr(pinfo->cinfo, COL_INFO, ", handle 0x%04x",
                      tvb_get_letohs(tvb, off + 5));
      if (end > off + 7)
        proto_tree_add_item(st, hf_att_value, tvb, off + 7, end - off - 7,
                            ENC_NA);
      }
    else if (end > off + 5)
      proto_tree_add_item(st, hf_att_value, tvb, off + 5, end - off - 5,
                          ENC_NA);
    }
  else if (cid == 0x0006)
    {
    col_set_str(pinfo->cinfo, COL_PROTOCOL, "SMP");
    col_add_str(pinfo->cinfo, COL_INFO, val_to_str_const(op, smp_vals,
                                                         "SMP"));
    proto_tree_add_item(st, hf_smp_op, tvb, off + 4, 1, ENC_NA);
    }
  else if (cid == 0x0005)
    {
    col_set_str(pinfo->cinfo, COL_PROTOCOL, "L2CAP");
    col_add_str(pinfo->cinfo, COL_INFO, val_to_str_const(op, sig_vals,
                                                         "Signaling"));
    proto_tree_add_item(st, hf_sig_code, tvb, off + 4, 1, ENC_NA);
    }
  if ((cid != 0x0004) && (end > off + 5))
    proto_tree_add_item(st, hf_payload, tvb, off + 5, end - off - 5, ENC_NA);
  if (l2len + 4 > len)
    col_append_str(pinfo->cinfo, COL_INFO, " [first fragment]");
}

static void data_pdu(tvbuff_t *tvb, packet_info *pinfo, proto_tree *t,
                     int off, int len, int dir)
{
  proto_tree *st;
  int llid = tvb_get_uint8(tvb, off) & 3, op;
  const char *who = (dir == 3) ? "Peripheral" : "Central";
  st = proto_tree_add_subtree(t, tvb, off, 2, ett_hdr, NULL, "Data header");
  proto_tree_add_item(st, hf_llid, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_nesn, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_sn, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_md, tvb, off, 1, ENC_NA);
  proto_tree_add_item(st, hf_len, tvb, off + 1, 1, ENC_NA);
  set_address(&pinfo->src, AT_STRINGZ, (int) strlen(who) + 1, who);
  who = (dir == 3) ? "Central" : "Peripheral";
  set_address(&pinfo->dst, AT_STRINGZ, (int) strlen(who) + 1, who);
  if (llid == 3 && len >= 1)
    {
    op = tvb_get_uint8(tvb, off + 2);
    col_add_str(pinfo->cinfo, COL_INFO, val_to_str_const(op, ctrl_vals,
                                                         "Control PDU"));
    proto_tree_add_item(t, hf_ctrl_op, tvb, off + 2, 1, ENC_NA);
    if (len > 1)
      proto_tree_add_item(t, hf_ctrl_data, tvb, off + 3, len - 1, ENC_NA);
    }
  else if (llid == 2)
    l2cap(tvb, pinfo, t, off + 2, len);
  else if (len == 0)
    col_add_str(pinfo->cinfo, COL_INFO, "Empty PDU");
  else
    {
    col_add_str(pinfo->cinfo, COL_INFO, "L2CAP Fragment");
    proto_tree_add_item(t, hf_payload, tvb, off + 2, len, ENC_NA);
    }
}

static int dissect_btle(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                        void *data)
{
  proto_item *it;
  proto_tree *t, *ph;
  int total = (int) tvb_captured_length(tvb), len, dir, off = PHDR_LEN + 4;
  uint32_t aa;
  (void) data;
  if (total < PHDR_LEN + 4 + 2 + 3)
    return 0;
  aa = tvb_get_letohl(tvb, PHDR_LEN);
  dir = (tvb_get_letohs(tvb, 8) >> 7) & 7;
  len = tvb_get_uint8(tvb, off + 1);
  if (off + 2 + len + 3 > total)
    len = total - off - 2 - 3;
  col_set_str(pinfo->cinfo, COL_PROTOCOL, "LE LL");
  col_clear(pinfo->cinfo, COL_INFO);
  it = proto_tree_add_item(tree, proto_btle, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(it, ett_btle);
  ph = proto_tree_add_subtree(t, tvb, 0, PHDR_LEN, ett_phdr, NULL,
                              "Bluetooth LE RF info");
  proto_tree_add_item(ph, hf_rf, tvb, 0, 1, ENC_NA);
  proto_tree_add_item(ph, hf_signal, tvb, 1, 1, ENC_NA);
  proto_tree_add_item(ph, hf_noise, tvb, 2, 1, ENC_NA);
  proto_tree_add_item(ph, hf_flags, tvb, 8, 2, ENC_LITTLE_ENDIAN);
  proto_tree_add_item(ph, hf_dec, tvb, 8, 2, ENC_LITTLE_ENDIAN);
  proto_tree_add_item(ph, hf_dir, tvb, 8, 2, ENC_LITTLE_ENDIAN);
  proto_tree_add_item(t, hf_aa, tvb, PHDR_LEN, 4, ENC_LITTLE_ENDIAN);
  if (aa == ADV_AA)
    adv_pdu(tvb, pinfo, t, off, len);
  else
    data_pdu(tvb, pinfo, t, off, len, dir);
  proto_tree_add_item(t, hf_crc, tvb, off + 2 + len, 3, ENC_LITTLE_ENDIAN);
  return total;
}

void proto_register_btle(void)
{
  static hf_register_info hf[] = {
    { &hf_rf, { "RF Channel", "btle_rf.channel", FT_UINT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_signal, { "Signal dBm", "btle_rf.signal_dbm", FT_INT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_noise, { "Noise dBm", "btle_rf.noise_dbm", FT_INT8, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_flags, { "Flags", "btle_rf.flags", FT_UINT16, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_dec, { "Decrypted", "btle_rf.flags.decrypted", FT_BOOLEAN, 16,
      NULL, 0x0008, NULL,
      HFILL }},
    { &hf_dir, { "PDU type", "btle_rf.flags.pdu_type", FT_UINT16, BASE_DEC,
      VALS(dir_vals), 0x0380, NULL, HFILL }},
    { &hf_aa, { "Access Address", "btle.access_address", FT_UINT32,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_adv_type, { "PDU Type", "btle.advertising_header.pdu_type",
      FT_UINT8, BASE_HEX, VALS(adv_vals), 0x0F, NULL, HFILL }},
    { &hf_chsel, { "ChSel", "btle.advertising_header.ch_sel", FT_BOOLEAN, 8,
      NULL, 0x20, NULL, HFILL }},
    { &hf_txadd, { "Tx Address", "btle.advertising_header.randomized_tx",
      FT_BOOLEAN, 8, NULL, 0x40, NULL, HFILL }},
    { &hf_rxadd, { "Rx Address", "btle.advertising_header.randomized_rx",
      FT_BOOLEAN, 8, NULL, 0x80, NULL, HFILL }},
    { &hf_adv_len, { "Length", "btle.advertising_header.length", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_adva, { "Advertising Address", "btle.advertising_address",
      FT_ETHER, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_targeta, { "Target Address", "btle.target_address", FT_ETHER,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_scana, { "Scanning Address", "btle.scanning_address", FT_ETHER,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_inita, { "Initiator Address", "btle.initiator_address", FT_ETHER,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_ad_len, { "Length", "btcommon.eir_ad.entry.length", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ad_type, { "Type", "btcommon.eir_ad.entry.type", FT_UINT8,
      BASE_HEX, VALS(ad_vals), 0x0, NULL, HFILL }},
    { &hf_ad_name, { "Device Name", "btcommon.eir_ad.entry.device_name",
      FT_STRING, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_ad_flags, { "Flags", "btcommon.eir_ad.entry.flags", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_ad_data, { "Data", "btcommon.eir_ad.entry.data", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_conn_aa, { "Access Address", "btle.link_layer_data.access_address",
      FT_UINT32, BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_crc_init, { "CRC Init", "btle.link_layer_data.crc_init",
      FT_UINT24, BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_win_size, { "Window Size", "btle.link_layer_data.window_size",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_win_off, { "Window Offset", "btle.link_layer_data.window_offset",
      FT_UINT16, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_interval, { "Interval", "btle.link_layer_data.interval",
      FT_UINT16, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_latency, { "Latency", "btle.link_layer_data.latency", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_timeout, { "Timeout", "btle.link_layer_data.timeout", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_chm, { "Channel Map", "btle.link_layer_data.channel_map",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_hop, { "Hop", "btle.link_layer_data.hop", FT_UINT8, BASE_DEC,
      NULL, 0x1F, NULL, HFILL }},
    { &hf_sca, { "Sleep Clock Accuracy",
      "btle.link_layer_data.sleep_clock_accuracy", FT_UINT8, BASE_DEC, NULL,
      0xE0, NULL, HFILL }},
    { &hf_llid, { "LLID", "btle.data_header.llid", FT_UINT8, BASE_HEX,
      VALS(llid_vals), 0x03, NULL, HFILL }},
    { &hf_nesn, { "Next Expected Sequence Number",
      "btle.data_header.next_expected_sequence_number", FT_UINT8, BASE_DEC,
      NULL, 0x04, NULL, HFILL }},
    { &hf_sn, { "Sequence Number", "btle.data_header.sequence_number",
      FT_UINT8, BASE_DEC, NULL, 0x08, NULL, HFILL }},
    { &hf_md, { "More Data", "btle.data_header.more_data", FT_BOOLEAN, 8,
      NULL, 0x10, NULL, HFILL }},
    { &hf_len, { "Length", "btle.data_header.length", FT_UINT8, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_ctrl_op, { "Control Opcode", "btle.control_opcode", FT_UINT8,
      BASE_HEX, VALS(ctrl_vals), 0x0, NULL, HFILL }},
    { &hf_ctrl_data, { "Control Data", "btle.control_data", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_l2cap_len, { "Length", "btl2cap.length", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_l2cap_cid, { "CID", "btl2cap.cid", FT_UINT16, BASE_HEX,
      VALS(cid_vals), 0x0, NULL, HFILL }},
    { &hf_att_op, { "Opcode", "btatt.opcode", FT_UINT8, BASE_HEX,
      VALS(att_vals), 0x0, NULL, HFILL }},
    { &hf_att_handle, { "Handle", "btatt.handle", FT_UINT16, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_att_value, { "Value", "btatt.value", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_smp_op, { "Opcode", "btsmp.opcode", FT_UINT8, BASE_HEX,
      VALS(smp_vals), 0x0, NULL, HFILL }},
    { &hf_sig_code, { "Command Code", "btl2cap.cmd_code", FT_UINT8,
      BASE_HEX, VALS(sig_vals), 0x0, NULL, HFILL }},
    { &hf_payload, { "Payload", "btle.payload", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_crc, { "CRC", "btle.crc", FT_UINT24, BASE_HEX, NULL, 0x0, NULL,
      HFILL }},
  };
  static int *ett[] = {
    &ett_btle, &ett_phdr, &ett_hdr, &ett_ad, &ett_conn, &ett_l2cap,
  };
  proto_btle = proto_register_protocol("Bluetooth Low Energy Link Layer",
                                       "BT LE LL", "btle");
  proto_register_field_array(proto_btle, hf, array_length(hf));
  proto_register_subtree_array(ett, array_length(ett));
  btle_handle = register_dissector("btle", dissect_btle, proto_btle);
}

void proto_reg_handoff_btle(void)
{
  dissector_add_uint("wtap_encap", WTAP_ENCAP_BLUETOOTH_LE_LL_WITH_PHDR,
                     btle_handle);
}

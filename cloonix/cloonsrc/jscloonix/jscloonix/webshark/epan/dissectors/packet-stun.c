/* packet-stun.c
 * STUN of RFC 8489, the binding of ICE of RFC 8445 and TURN of RFC 8656
 * over udp, and what rides beside them on one port, RFC 7983: a STUN
 * message is told by its magic cookie; TURN by udp 3478, its ChannelData
 * too; a 5-tuple where STUN passed is demultiplexed by its first byte,
 * 0 to 3 STUN, 20 to 63 DTLS, 64 to 79 ChannelData, 128 to 191 RTP or
 * RTCP. The attributes of ICE and TURN, the addresses put back from their
 * XOR; the records of DTLS, their handshake messages; RTP and RTCP given
 * to their dissectors. Field names follow the wireshark dissector:
 * stun.*, dtls.*.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <stdio.h>
#include <string.h>
#include <epan/packet.h>
#include <epan/conversation.h>
#include <epan/address.h>
#include <wsutil/array.h>

void proto_register_stun(void);
void proto_reg_handoff_stun(void);

#define COOKIE 0x2112A442
#define TURN_PORT 3478

static int proto_stun, proto_dtls;
static int hf_type, hf_class, hf_method, hf_length, hf_cookie, hf_id;
static int hf_att, hf_att_type, hf_att_len, hf_ipv4, hf_ipv6, hf_port;
static int hf_family, hf_user, hf_prio, hf_tie, hf_life, hf_realm, hf_nonce;
static int hf_err, hf_err_reason, hf_transp, hf_chnum, hf_soft, hf_crc;
static int hf_hmac, hf_value, hf_channel, hf_ch_len;
static int hf_d_rec, hf_d_type, hf_d_ver, hf_d_epoch, hf_d_seq, hf_d_len;
static int hf_d_hs;
static int ett_stun, ett_att, ett_dtls, ett_rec;
static dissector_handle_t stun_handle, rtp_handle, rtcp_handle;

static const value_string class_vals[] = {
  { 0, "Request" }, { 1, "Indication" }, { 2, "Success Response" },
  { 3, "Error Response" }, { 0, NULL }
};

static const value_string method_vals[] = {
  { 0x001, "Binding" }, { 0x003, "Allocate" }, { 0x004, "Refresh" },
  { 0x006, "Send" }, { 0x007, "Data" }, { 0x008, "CreatePermission" },
  { 0x009, "ChannelBind" }, { 0, NULL }
};

enum { a_mapped = 0x0001, a_user = 0x0006, a_mi = 0x0008, a_err = 0x0009,
       a_chnum = 0x000c, a_life = 0x000d, a_peer = 0x0012, a_data = 0x0013,
       a_realm = 0x0014, a_nonce = 0x0015, a_relayed = 0x0016,
       a_transp = 0x0019, a_xmapped = 0x0020, a_prio = 0x0024,
       a_usecand = 0x0025, a_soft = 0x8022, a_fp = 0x8028,
       a_controlled = 0x8029, a_controlling = 0x802a };

static const value_string att_vals[] = {
  { a_mapped, "MAPPED-ADDRESS" }, { a_user, "USERNAME" },
  { a_mi, "MESSAGE-INTEGRITY" }, { a_err, "ERROR-CODE" },
  { a_chnum, "CHANNEL-NUMBER" }, { a_life, "LIFETIME" },
  { a_peer, "XOR-PEER-ADDRESS" }, { a_data, "DATA" },
  { a_realm, "REALM" }, { a_nonce, "NONCE" },
  { a_relayed, "XOR-RELAYED-ADDRESS" },
  { a_transp, "REQUESTED-TRANSPORT" },
  { a_xmapped, "XOR-MAPPED-ADDRESS" }, { a_prio, "PRIORITY" },
  { a_usecand, "USE-CANDIDATE" }, { a_soft, "SOFTWARE" },
  { a_fp, "FINGERPRINT" }, { a_controlled, "ICE-CONTROLLED" },
  { a_controlling, "ICE-CONTROLLING" }, { 0, NULL }
};

static const value_string transp_vals[] = {
  { 17, "UDP" }, { 6, "TCP" }, { 0, NULL }
};

static const value_string dtls_type_vals[] = {
  { 20, "Change Cipher Spec" }, { 21, "Alert" }, { 22, "Handshake" },
  { 23, "Application Data" }, { 0, NULL }
};

static const value_string dtls_ver_vals[] = {
  { 0xfeff, "DTLS 1.0" }, { 0xfefd, "DTLS 1.2" }, { 0, NULL }
};

static const value_string hs_vals[] = {
  { 1, "Client Hello" }, { 2, "Server Hello" },
  { 3, "Hello Verify Request" }, { 11, "Certificate" },
  { 12, "Server Key Exchange" }, { 13, "Certificate Request" },
  { 14, "Server Hello Done" }, { 15, "Certificate Verify" },
  { 16, "Client Key Exchange" }, { 20, "Finished" }, { 0, NULL }
};

static int demux(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree);

/* a STUN message whole in tvb: the two zero bits, the cookie, the length */
static bool is_stun(tvbuff_t *tvb)
{
  int len = tvb_captured_length(tvb);
  if (len < 20)
    return false;
  if (tvb_get_uint8(tvb, 0) & 0xc0)
    return false;
  if (tvb_get_ntohl(tvb, 4) != COOKIE)
    return false;
  return (tvb_get_ntohs(tvb, 2) + 20 == len) &&
         ((tvb_get_ntohs(tvb, 2) & 3) == 0);
}

/* the address of an attribute, put back from its XOR with the cookie
   and the transaction id, or in clear for MAPPED-ADDRESS */
static void address_att(tvbuff_t *tvb, proto_tree *t, proto_item *it,
                        int off, int len, bool xor)
{
  uint8_t fam;
  uint16_t port;
  uint32_t v4;
  ws_in6_addr v6;
  int i;
  char txt[64];
  if (len < 8)
    return;
  fam = tvb_get_uint8(tvb, off + 1);
  port = tvb_get_ntohs(tvb, off + 2) ^ (xor ? (COOKIE >> 16) : 0);
  proto_tree_add_item(t, hf_family, tvb, off + 1, 1, ENC_NA);
  proto_tree_add_uint(t, hf_port, tvb, off + 2, 2, port);
  if ((fam == 1) && (len >= 8))
    {
    v4 = tvb_get_ipv4(tvb, off + 4);
    if (xor)
      v4 ^= g_htonl(COOKIE);
    proto_tree_add_ipv4(t, hf_ipv4, tvb, off + 4, 4, v4);
    snprintf(txt, sizeof(txt), "%u.%u.%u.%u:%u", ((uint8_t *) &v4)[0],
             ((uint8_t *) &v4)[1], ((uint8_t *) &v4)[2],
             ((uint8_t *) &v4)[3], port);
    proto_item_append_text(it, ": %s", txt);
    }
  else if ((fam == 2) && (len >= 20))
    {
    tvb_get_ipv6(tvb, off + 4, &v6);
    if (xor)
      for (i = 0; i < 16; i++)
        v6.bytes[i] ^= tvb_get_uint8(tvb, 4 + i);
    proto_tree_add_ipv6(t, hf_ipv6, tvb, off + 4, 16, &v6);
    }
}

static const char *addr_text(tvbuff_t *tvb, int off, int len)
{
  uint32_t v4;
  uint16_t port;
  if ((len < 8) || (tvb_get_uint8(tvb, off + 1) != 1))
    return "";
  port = tvb_get_ntohs(tvb, off + 2) ^ (COOKIE >> 16);
  v4 = tvb_get_ipv4(tvb, off + 4) ^ g_htonl(COOKIE);
  return wmem_strdup_printf(wmem_packet_scope(), " %u.%u.%u.%u:%u",
                            ((uint8_t *) &v4)[0], ((uint8_t *) &v4)[1],
                            ((uint8_t *) &v4)[2], ((uint8_t *) &v4)[3],
                            port);
}

static int dissect_stun_msg(tvbuff_t *tvb, packet_info *pinfo,
                            proto_tree *tree)
{
  proto_item *ti, *ai;
  proto_tree *t, *at;
  uint16_t type = tvb_get_ntohs(tvb, 0), atype, alen;
  int cls = ((type >> 7) & 2) | ((type >> 4) & 1);
  int method = (type & 0x000f) | ((type >> 1) & 0x0070) |
               ((type >> 2) & 0x0f80);
  int off = 20, end = 20 + tvb_get_ntohs(tvb, 2);
  const char *info, *extra = "";
  tvbuff_t *sub;
  col_set_str(pinfo->cinfo, COL_PROTOCOL, "STUN");
  info = wmem_strdup_printf(wmem_packet_scope(), "%s %s",
                            val_to_str_const(method, method_vals, "Method"),
                            val_to_str_const(cls, class_vals, "?"));
  ti = proto_tree_add_item(tree, proto_stun, tvb, 0, end, ENC_NA);
  t = proto_item_add_subtree(ti, ett_stun);
  proto_tree_add_uint(t, hf_type, tvb, 0, 2, type);
  proto_tree_add_uint(t, hf_class, tvb, 0, 2, (uint32_t) cls);
  proto_tree_add_uint(t, hf_method, tvb, 0, 2, (uint32_t) method);
  proto_tree_add_item(t, hf_length, tvb, 2, 2, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_cookie, tvb, 4, 4, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_id, tvb, 8, 12, ENC_NA);
  while (off + 4 <= end)
    {
    atype = tvb_get_ntohs(tvb, off);
    alen = tvb_get_ntohs(tvb, off + 2);
    if (off + 4 + alen > end)
      break;
    ai = proto_tree_add_none_format(t, hf_att, tvb, off, 4 + alen, "%s",
                                    val_to_str(atype, att_vals,
                                               "Attribute 0x%04x"));
    at = proto_item_add_subtree(ai, ett_att);
    proto_tree_add_item(at, hf_att_type, tvb, off, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(at, hf_att_len, tvb, off + 2, 2, ENC_BIG_ENDIAN);
    off += 4;
    switch (atype)
      {
      case a_mapped:
        address_att(tvb, at, ai, off, alen, false);
        break;
      case a_xmapped:
      case a_peer:
      case a_relayed:
        address_att(tvb, at, ai, off, alen, true);
        if ((atype != a_peer) || (!*extra))
          extra = wmem_strdup_printf(wmem_packet_scope(), "%s %s%s", extra,
                                     (atype == a_xmapped) ? "mapped" :
                                     (atype == a_relayed) ? "relayed" :
                                     "peer", addr_text(tvb, off, alen));
        break;
      case a_user:
        proto_tree_add_item(at, hf_user, tvb, off, alen, ENC_UTF_8);
        proto_item_append_text(ai, ": %s",
                               tvb_format_text(pinfo->pool, tvb, off, alen));
        break;
      case a_realm:
        proto_tree_add_item(at, hf_realm, tvb, off, alen, ENC_UTF_8);
        break;
      case a_nonce:
        proto_tree_add_item(at, hf_nonce, tvb, off, alen, ENC_UTF_8);
        break;
      case a_soft:
        proto_tree_add_item(at, hf_soft, tvb, off, alen, ENC_UTF_8);
        break;
      case a_err:
        if (alen >= 4)
          {
          proto_tree_add_uint(at, hf_err, tvb, off + 2, 2,
                              (tvb_get_uint8(tvb, off + 2) & 7) * 100 +
                              tvb_get_uint8(tvb, off + 3));
          proto_tree_add_item(at, hf_err_reason, tvb, off + 4, alen - 4,
                              ENC_UTF_8);
          extra = wmem_strdup_printf(wmem_packet_scope(), "%s error %u",
                                     extra,
                                     (tvb_get_uint8(tvb, off + 2) & 7) *
                                     100 + tvb_get_uint8(tvb, off + 3));
          }
        break;
      case a_life:
        if (alen >= 4)
          proto_tree_add_item(at, hf_life, tvb, off, 4, ENC_BIG_ENDIAN);
        break;
      case a_transp:
        if (alen >= 1)
          proto_tree_add_item(at, hf_transp, tvb, off, 1, ENC_NA);
        break;
      case a_chnum:
        if (alen >= 2)
          {
          proto_tree_add_item(at, hf_chnum, tvb, off, 2, ENC_BIG_ENDIAN);
          extra = wmem_strdup_printf(wmem_packet_scope(), "%s channel "
                                     "0x%04x", extra,
                                     tvb_get_ntohs(tvb, off));
          }
        break;
      case a_prio:
        if (alen >= 4)
          proto_tree_add_item(at, hf_prio, tvb, off, 4, ENC_BIG_ENDIAN);
        break;
      case a_controlled:
      case a_controlling:
        if (alen >= 8)
          proto_tree_add_item(at, hf_tie, tvb, off, 8, ENC_BIG_ENDIAN);
        break;
      case a_usecand:
        extra = wmem_strdup_printf(wmem_packet_scope(), "%s use-candidate",
                                   extra);
        break;
      case a_mi:
        proto_tree_add_item(at, hf_hmac, tvb, off, alen, ENC_NA);
        break;
      case a_fp:
        if (alen >= 4)
          proto_tree_add_item(at, hf_crc, tvb, off, 4, ENC_BIG_ENDIAN);
        break;
      case a_data:
        proto_tree_add_item(at, hf_value, tvb, off, alen, ENC_NA);
        if (alen)
          {
          sub = tvb_new_subset_length(tvb, off, alen);
          demux(sub, pinfo, tree);
          col_set_str(pinfo->cinfo, COL_PROTOCOL, "STUN");
          }
        break;
      default:
        if (alen)
          proto_tree_add_item(at, hf_value, tvb, off, alen, ENC_NA);
        break;
      }
    off += (alen + 3) & ~3;
    }
  col_add_fstr(pinfo->cinfo, COL_INFO, "%s%s", info, extra);
  proto_item_append_text(ti, ", %s%s", info, extra);
  return end;
}

static int dissect_dtls(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree)
{
  int off = 0, len = tvb_captured_length(tvb), rlen, n = 0;
  uint8_t ctype;
  uint16_t ver;
  proto_item *ti, *ri;
  proto_tree *t, *rt;
  wmem_strbuf_t *info = wmem_strbuf_new(pinfo->pool, "");
  ti = proto_tree_add_item(tree, proto_dtls, tvb, 0, -1, ENC_NA);
  t = proto_item_add_subtree(ti, ett_dtls);
  ver = (len >= 3) ? tvb_get_ntohs(tvb, 1) : 0;
  col_set_str(pinfo->cinfo, COL_PROTOCOL,
              (ver == 0xfeff) ? "DTLSv1.0" : "DTLSv1.2");
  while (off + 13 <= len)
    {
    ctype = tvb_get_uint8(tvb, off);
    rlen = tvb_get_ntohs(tvb, off + 11);
    if (off + 13 + rlen > len)
      rlen = len - off - 13;
    ri = proto_tree_add_none_format(t, hf_d_rec, tvb, off, 13 + rlen,
                                    "Record: %s",
                                    val_to_str(ctype, dtls_type_vals,
                                               "type %u"));
    rt = proto_item_add_subtree(ri, ett_rec);
    proto_tree_add_item(rt, hf_d_type, tvb, off, 1, ENC_NA);
    proto_tree_add_item(rt, hf_d_ver, tvb, off + 1, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(rt, hf_d_epoch, tvb, off + 3, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(rt, hf_d_seq, tvb, off + 5, 6, ENC_BIG_ENDIAN);
    proto_tree_add_item(rt, hf_d_len, tvb, off + 11, 2, ENC_BIG_ENDIAN);
    if ((ctype == 22) && (tvb_get_ntohs(tvb, off + 3) == 0) && (rlen >= 1))
      {
      proto_tree_add_item(rt, hf_d_hs, tvb, off + 13, 1, ENC_NA);
      wmem_strbuf_append_printf(info, "%s%s", n ? ", " : "",
                                val_to_str(tvb_get_uint8(tvb, off + 13),
                                           hs_vals, "Handshake %u"));
      }
    else
      wmem_strbuf_append_printf(info, "%s%s", n ? ", " : "",
                                (ctype == 22) ? "Encrypted Handshake Message"
                                : val_to_str(ctype, dtls_type_vals,
                                             "type %u"));
    n += 1;
    off += 13 + rlen;
    }
  col_add_str(pinfo->cinfo, COL_INFO, wmem_strbuf_get_str(info));
  return len;
}

/* RFC 7983: what shares a port with STUN, by its first byte */
static int demux(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree)
{
  int len = tvb_captured_length(tvb), clen;
  uint8_t b0, pt;
  proto_item *ti;
  proto_tree *t;
  tvbuff_t *sub;
  if (len < 1)
    return 0;
  b0 = tvb_get_uint8(tvb, 0);
  if ((b0 <= 3) && is_stun(tvb))
    return dissect_stun_msg(tvb, pinfo, tree);
  if ((b0 >= 20) && (b0 <= 63) && (len >= 13))
    return dissect_dtls(tvb, pinfo, tree);
  if ((b0 >= 64) && (b0 <= 79) && (len >= 4))
    {
    clen = tvb_get_ntohs(tvb, 2);
    col_set_str(pinfo->cinfo, COL_PROTOCOL, "STUN");
    col_add_fstr(pinfo->cinfo, COL_INFO, "ChannelData 0x%04x, %d bytes",
                 tvb_get_ntohs(tvb, 0), clen);
    ti = proto_tree_add_item(tree, proto_stun, tvb, 0, 4, ENC_NA);
    proto_item_append_text(ti, ", ChannelData");
    t = proto_item_add_subtree(ti, ett_stun);
    proto_tree_add_item(t, hf_channel, tvb, 0, 2, ENC_BIG_ENDIAN);
    proto_tree_add_item(t, hf_ch_len, tvb, 2, 2, ENC_BIG_ENDIAN);
    if ((clen > 0) && (4 + clen <= len))
      {
      sub = tvb_new_subset_length(tvb, 4, clen);
      if (tvb_get_uint8(sub, 0) < 64 || tvb_get_uint8(sub, 0) >= 128)
        demux(sub, pinfo, tree);
      }
    return len;
    }
  if ((b0 >= 128) && (b0 <= 191) && (len >= 12))
    {
    pt = tvb_get_uint8(tvb, 1);
    if ((pt >= 192) && (pt <= 223) && rtcp_handle)
      return call_dissector(rtcp_handle, tvb, pinfo, tree);
    if (rtp_handle)
      return call_dissector(rtp_handle, tvb, pinfo, tree);
    }
  return 0;
}

static int dissect_stun(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                        void *data)
{
  (void) data;
  return demux(tvb, pinfo, tree);
}

/* a STUN message anywhere on udp: its 5-tuple demultiplexed from then on */
static bool dissect_stun_heur(tvbuff_t *tvb, packet_info *pinfo,
                              proto_tree *tree, void *data)
{
  (void) data;
  if (!is_stun(tvb))
    return false;
  conversation_set_dissector(find_or_create_conversation(pinfo), stun_handle);
  dissect_stun_msg(tvb, pinfo, tree);
  return true;
}

void proto_register_stun(void)
{
  static hf_register_info hf[] = {
    { &hf_type, { "Message Type", "stun.type", FT_UINT16, BASE_HEX, NULL,
      0x0, NULL, HFILL }},
    { &hf_class, { "Message Class", "stun.type.class", FT_UINT16, BASE_HEX,
      VALS(class_vals), 0x0, NULL, HFILL }},
    { &hf_method, { "Message Method", "stun.type.method", FT_UINT16,
      BASE_HEX, VALS(method_vals), 0x0, NULL, HFILL }},
    { &hf_length, { "Message Length", "stun.length", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_cookie, { "Message Cookie", "stun.cookie", FT_UINT32, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_id, { "Message Transaction ID", "stun.id", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_att, { "Attribute", "stun.attribute", FT_NONE, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_att_type, { "Attribute Type", "stun.att.type", FT_UINT16,
      BASE_HEX, VALS(att_vals), 0x0, NULL, HFILL }},
    { &hf_att_len, { "Attribute Length", "stun.att.length", FT_UINT16,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_family, { "Protocol Family", "stun.att.family", FT_UINT8,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_port, { "Port", "stun.att.port", FT_UINT16, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ipv4, { "IP", "stun.att.ipv4", FT_IPv4, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ipv6, { "IP", "stun.att.ipv6", FT_IPv6, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_user, { "Username", "stun.att.username", FT_STRING, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_prio, { "Priority", "stun.att.priority", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_tie, { "Tie breaker", "stun.att.tie-breaker", FT_UINT64,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_life, { "Lifetime", "stun.att.lifetime", FT_UINT32, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_realm, { "Realm", "stun.att.realm", FT_STRING, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_nonce, { "Nonce", "stun.att.nonce", FT_STRING, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_err, { "Error Code", "stun.att.error", FT_UINT16, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_err_reason, { "Error Reason Phrase", "stun.att.error.reason",
      FT_STRING, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_transp, { "Transport", "stun.att.transp", FT_UINT8, BASE_DEC,
      VALS(transp_vals), 0x0, NULL, HFILL }},
    { &hf_chnum, { "Channel Number", "stun.att.channelnum", FT_UINT16,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_soft, { "Software", "stun.att.software", FT_STRING, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_crc, { "CRC-32", "stun.att.crc32", FT_UINT32, BASE_HEX, NULL, 0x0,
      NULL, HFILL }},
    { &hf_hmac, { "HMAC-SHA1", "stun.att.hmac", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_value, { "Value", "stun.value", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_channel, { "Channel Number", "stun.channel", FT_UINT16, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_ch_len, { "Length", "stun.channel.length", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_dtls[] = {
    { &hf_d_rec, { "Record", "dtls.record", FT_NONE, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_d_type, { "Content Type", "dtls.record.content_type", FT_UINT8,
      BASE_DEC, VALS(dtls_type_vals), 0x0, NULL, HFILL }},
    { &hf_d_ver, { "Version", "dtls.record.version", FT_UINT16, BASE_HEX,
      VALS(dtls_ver_vals), 0x0, NULL, HFILL }},
    { &hf_d_epoch, { "Epoch", "dtls.record.epoch", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_d_seq, { "Sequence Number", "dtls.record.sequence_number",
      FT_UINT48, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_d_len, { "Length", "dtls.record.length", FT_UINT16, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_d_hs, { "Handshake Type", "dtls.handshake.type", FT_UINT8,
      BASE_DEC, VALS(hs_vals), 0x0, NULL, HFILL }},
  };
  static int *ett[] = { &ett_stun, &ett_att, &ett_dtls, &ett_rec };
  proto_stun = proto_register_protocol("Session Traversal Utilities for NAT",
                                       "STUN", "stun");
  proto_dtls = proto_register_protocol("Datagram Transport Layer Security",
                                       "DTLS", "dtls");
  proto_register_field_array(proto_stun, hf, array_length(hf));
  proto_register_field_array(proto_dtls, hf_dtls, array_length(hf_dtls));
  proto_register_subtree_array(ett, array_length(ett));
  stun_handle = register_dissector("stun", dissect_stun, proto_stun);
}

void proto_reg_handoff_stun(void)
{
  rtp_handle = find_dissector("rtp");
  rtcp_handle = find_dissector("rtcp");
  dissector_add_uint("udp.port", TURN_PORT, stun_handle);
  heur_dissector_add("udp", dissect_stun_heur, "STUN over UDP", "stun",
                     proto_stun, HEURISTIC_ENABLE);
}

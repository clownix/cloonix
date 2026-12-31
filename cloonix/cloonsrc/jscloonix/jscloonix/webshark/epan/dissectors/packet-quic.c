/* packet-quic.c
 * QUIC version 1 (RFC 9000) and version 2 (RFC 9369) over udp: the long
 * and short headers, the packets coalesced in a datagram, the protection
 * of RFC 9001 removed by libcrypto. An Initial is opened by the keys its
 * first Destination Connection ID gives; the TLS ClientHello, ServerHello
 * and EncryptedExtensions of the CRYPTO frames are put back whole: server
 * name, ALPN, cipher suite, transport parameters. Handshake, 0-RTT and
 * 1-RTT packets are opened by the secrets of a keylog datagram: a first
 * byte 0, which every QUIC stack discards, "cloonix keylog", then lines
 * of the NSS key log format, sent by the QUIC programs of the transport
 * toy on their own 5-tuple as each secret comes. Key updates are followed,
 * a client on a new address is found by its connection ID. The frames of
 * RFC 9000 and the DATAGRAM of RFC 9221. Field names follow the wireshark
 * dissector: quic.*, tls.handshake.*.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include <stdio.h>
#include <string.h>
#include <epan/packet.h>
#include <epan/proto_data.h>
#include <epan/conversation.h>
#include <epan/address.h>
#include <epan/exceptions.h>
#include <wsutil/array.h>
#include <wsutil/wmem/wmem_map.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

void proto_register_quic(void);
void proto_reg_handoff_quic(void);

#define QV1 0x00000001
#define QV2 0x6b3343cf
#define CID_MAX 20
#define COALESCED 8
#define CRYPTO_MAX 8192
#define MSG_MAX 8
#define CONN_MAX 1024
#define KEYLOG_MAX 1024
#define KEYLOG_MLEN 16
#define INFO_FRAMES 8

enum { sp_init = 0, sp_hs, sp_app, sp_n };
enum { pk_initial = 0, pk_0rtt, pk_hs, pk_retry, pk_vn, pk_short };
enum { sl_early = 0, sl_chs, sl_shs, sl_cts, sl_sts, sl_n };

static const uint8_t keylog_magic[KEYLOG_MLEN] = "\0cloonix keylog\n";
static const char *sl_names[sl_n] = {
  "CLIENT_EARLY_TRAFFIC_SECRET", "CLIENT_HANDSHAKE_TRAFFIC_SECRET",
  "SERVER_HANDSHAKE_TRAFFIC_SECRET", "CLIENT_TRAFFIC_SECRET_0",
  "SERVER_TRAFFIC_SECRET_0"
};
static const char *pk_names[] = {
  "Initial", "0-RTT", "Handshake", "Retry", "Version Negotiation", "1-RTT"
};
static const uint8_t salt_v1[20] = {
  0x38, 0x76, 0x2c, 0xf7, 0xf5, 0x59, 0x34, 0xb3, 0x4d, 0x17,
  0x9a, 0xe6, 0xa4, 0xc8, 0x0c, 0xad, 0xcc, 0xbb, 0x7f, 0x0a
};
static const uint8_t salt_v2[20] = {
  0x0d, 0xed, 0xe3, 0xde, 0xf7, 0x00, 0xa6, 0xdb, 0x81, 0x93,
  0x81, 0xbe, 0x6e, 0x26, 0x9d, 0xcb, 0xf9, 0xbd, 0x2e, 0xd9
};

typedef struct { uint8_t len; uint8_t b[CID_MAX]; } qcid_t;

/* the keys of one direction at one level */
typedef struct {
  uint16_t suite;
  uint8_t key[32], iv[12], hp[32];
} qkeys_t;

/* a CRYPTO stream put back from offset 0 */
typedef struct {
  uint8_t *b, *seen;
  uint32_t have, used;
} qcrypto_t;

typedef struct {
  uint8_t s[sl_n][48];
  uint8_t len[sl_n];
} qsecrets_t;

/* a connection; [2]: 0 client to server, 1 server to client */
typedef struct {
  uint32_t version;
  qcid_t odcid;               /* the dcid the Initial keys come from */
  address saddr;              /* the server, which does not move */
  uint32_t sport;
  uint32_t lens;              /* bit n: a cid of n bytes known */
  uint8_t zero;               /* bit owner: a cid of 0 bytes */
  bool retried;
  bool have_random;
  uint8_t random[32];         /* of the ClientHello, the key of the keylog */
  uint16_t suite;             /* of the ServerHello */
  qkeys_t init[2];
  int64_t largest[2][sp_n];
  qcrypto_t crypto[2][2];     /* [dir][Initial, Handshake] */
  uint32_t gen[2];            /* the 1-RTT key generation */
} qconn_t;

/* owner 0: a cid the client chose, 1: the server */
typedef struct { qconn_t *c; int owner; } qref_t;

/* one packet of a datagram, as the first pass left it */
typedef struct {
  qconn_t *c;
  int dir;
  int64_t base;               /* the largest pn of its space before it */
  bool opened;
  uint8_t first;              /* the first byte unprotected */
  int pnlen;
  uint64_t trunc, pn;         /* the pn as sent, as decoded */
  uint32_t gen;
  uint8_t *pt;
  int ptlen;
  int nmsg;
  uint8_t *msg[MSG_MAX];
  int msglen[MSG_MAX];
} qpkt_t;

static int proto_quic, proto_tls;
static int hf_form, hf_fixed, hf_ltype, hf_lres, hf_pnlen, hf_spin, hf_sres;
static int hf_kp, hf_version, hf_dcil, hf_dcid, hf_scil, hf_scid;
static int hf_token_len, hf_token, hf_length, hf_pn, hf_protected;
static int hf_payload, hf_retry_token, hf_retry_tag, hf_vn_version;
static int hf_ftype, hf_pad_len, hf_ack_largest, hf_ack_delay, hf_ack_count;
static int hf_ack_first, hf_ack_gap, hf_ack_range, hf_ack_ect0, hf_ack_ect1;
static int hf_ack_ce, hf_rsts_id, hf_rsts_err, hf_rsts_size, hf_ss_id;
static int hf_ss_err, hf_crypto_off, hf_crypto_len, hf_crypto_data;
static int hf_nt_len, hf_nt_token, hf_stream_id, hf_stream_off;
static int hf_stream_len, hf_stream_fin, hf_stream_data, hf_md, hf_msd_id;
static int hf_msd, hf_ms, hf_db, hf_sdb_id, hf_sdb, hf_sb, hf_nci_seq;
static int hf_nci_rpt, hf_nci_len, hf_nci_cid, hf_nci_srt, hf_rci_seq;
static int hf_pc_data, hf_pr_data, hf_cc_err, hf_cc_ftype, hf_cc_rlen;
static int hf_cc_reason, hf_dg_len, hf_dg_data, hf_tp_type, hf_tp_len;
static int hf_tp_value, hf_tp_bytes, hf_kl_label, hf_kl_random, hf_kl_secret;
static int hf_tls_type, hf_tls_len, hf_tls_random, hf_tls_suite;
static int hf_tls_ext, hf_tls_sni, hf_tls_alpn;
static int ett_quic, ett_pkt, ett_frame, ett_keylog, ett_tls, ett_ext;
static int ett_tp;
static dissector_handle_t quic_handle;
static wmem_map_t *g_cids, *g_keylog;
static uint32_t g_cidlens;
static unsigned g_nconn, g_nkeys;

static const value_string ltype_v1_vals[] = {
  { 0, "Initial" }, { 1, "0-RTT" }, { 2, "Handshake" }, { 3, "Retry" },
  { 0, NULL }
};
static const value_string version_vals[] = {
  { QV1, "1" }, { QV2, "2" }, { 0, "Version Negotiation" }, { 0, NULL }
};
static const value_string suite_vals[] = {
  { 0x1301, "TLS_AES_128_GCM_SHA256" }, { 0x1302, "TLS_AES_256_GCM_SHA384" },
  { 0x1303, "TLS_CHACHA20_POLY1305_SHA256" }, { 0, NULL }
};
static const value_string hs_vals[] = {
  { 1, "Client Hello" }, { 2, "Server Hello" }, { 4, "New Session Ticket" },
  { 8, "Encrypted Extensions" }, { 11, "Certificate" },
  { 13, "Certificate Request" }, { 15, "Certificate Verify" },
  { 20, "Finished" }, { 0, NULL }
};
static const value_string ext_vals[] = {
  { 0, "server_name" }, { 10, "supported_groups" },
  { 13, "signature_algorithms" },
  { 16, "application_layer_protocol_negotiation" },
  { 41, "pre_shared_key" }, { 42, "early_data" },
  { 43, "supported_versions" }, { 45, "psk_key_exchange_modes" },
  { 51, "key_share" }, { 57, "quic_transport_parameters" }, { 0, NULL }
};
static const value_string tp_vals[] = {
  { 0x00, "original_destination_connection_id" },
  { 0x01, "max_idle_timeout" }, { 0x02, "stateless_reset_token" },
  { 0x03, "max_udp_payload_size" }, { 0x04, "initial_max_data" },
  { 0x05, "initial_max_stream_data_bidi_local" },
  { 0x06, "initial_max_stream_data_bidi_remote" },
  { 0x07, "initial_max_stream_data_uni" },
  { 0x08, "initial_max_streams_bidi" }, { 0x09, "initial_max_streams_uni" },
  { 0x0a, "ack_delay_exponent" }, { 0x0b, "max_ack_delay" },
  { 0x0c, "disable_active_migration" }, { 0x0d, "preferred_address" },
  { 0x0e, "active_connection_id_limit" },
  { 0x0f, "initial_source_connection_id" },
  { 0x10, "retry_source_connection_id" }, { 0x11, "version_information" },
  { 0x20, "max_datagram_frame_size" }, { 0, NULL }
};
static const value_string ftype_vals[] = {
  { 0x00, "PADDING" }, { 0x01, "PING" }, { 0x02, "ACK" }, { 0x03, "ACK" },
  { 0x04, "RESET_STREAM" }, { 0x05, "STOP_SENDING" }, { 0x06, "CRYPTO" },
  { 0x07, "NEW_TOKEN" }, { 0x10, "MAX_DATA" }, { 0x11, "MAX_STREAM_DATA" },
  { 0x12, "MAX_STREAMS" }, { 0x13, "MAX_STREAMS" }, { 0x14, "DATA_BLOCKED" },
  { 0x15, "STREAM_DATA_BLOCKED" }, { 0x16, "STREAMS_BLOCKED" },
  { 0x17, "STREAMS_BLOCKED" }, { 0x18, "NEW_CONNECTION_ID" },
  { 0x19, "RETIRE_CONNECTION_ID" }, { 0x1a, "PATH_CHALLENGE" },
  { 0x1b, "PATH_RESPONSE" }, { 0x1c, "CONNECTION_CLOSE" },
  { 0x1d, "CONNECTION_CLOSE" }, { 0x1e, "HANDSHAKE_DONE" },
  { 0x30, "DATAGRAM" }, { 0x31, "DATAGRAM" }, { 0, NULL }
};
static const char *stream_kinds[] = {
  "client, bidirectional", "server, bidirectional",
  "client, unidirectional", "server, unidirectional"
};

static unsigned cid_hash(const void *k)
{
  const qcid_t *c = k;
  unsigned h = c->len;
  int i;
  for (i = 0; i < c->len; i++)
    h = h * 31 + c->b[i];
  return h;
}

static gboolean cid_equal(const void *a, const void *b)
{
  const qcid_t *x = a, *y = b;
  return (x->len == y->len) && (!memcmp(x->b, y->b, x->len));
}

static unsigned rnd_hash(const void *k)
{
  uint32_t h;
  memcpy(&h, k, sizeof(h));
  return h;
}

static gboolean rnd_equal(const void *a, const void *b)
{
  return !memcmp(a, b, 32);
}

static const char *hex(const uint8_t *b, int n)
{
  char *s = wmem_alloc(wmem_packet_scope(), 2 * n + 1);
  int i;
  for (i = 0; i < n; i++)
    snprintf(s + 2 * i, 3, "%02x", b[i]);
  s[2 * n] = 0;
  return s;
}

static void quic_init(void)
{
  g_cidlens = 0;
  g_nconn = 0;
  g_nkeys = 0;
}

/* ------------------------------------------------------------------ */
/* the protection of RFC 9001 */

static const EVP_MD *suite_md(uint16_t s)
{
  return (s == 0x1302) ? EVP_sha384() : EVP_sha256();
}

static int suite_klen(uint16_t s)
{
  return (s == 0x1301) ? 16 : 32;
}

/* HKDF-Expand-Label of RFC 8446, an empty context */
static bool expand_label(const EVP_MD *md, const uint8_t *sec, int slen,
                         const char *label, uint8_t *out, int olen)
{
  uint8_t info[64], t[EVP_MAX_MD_SIZE], in[EVP_MAX_MD_SIZE + 66];
  unsigned tl = 0;
  int ll = 6 + strlen(label), il = 4 + ll, done = 0, n;
  uint8_t i = 1;
  info[0] = olen >> 8;
  info[1] = olen & 0xff;
  info[2] = ll;
  memcpy(info + 3, "tls13 ", 6);
  memcpy(info + 9, label, ll - 6);
  info[3 + ll] = 0;
  while (done < olen)
    {
    memcpy(in, t, tl);
    memcpy(in + tl, info, il);
    in[tl + il] = i++;
    if (!HMAC(md, sec, slen, in, tl + il + 1, t, &tl))
      {
      KERR("ERROR HMAC of %s", label);
      return false;
      }
    n = MIN((int) tl, olen - done);
    memcpy(out + done, t, n);
    done += n;
    }
  return true;
}

static bool derive(uint32_t v, uint16_t suite, const uint8_t *sec, int slen,
                   qkeys_t *k)
{
  const EVP_MD *md = suite_md(suite);
  int kl = suite_klen(suite);
  bool v2 = (v == QV2);
  k->suite = 0;
  if ((!expand_label(md, sec, slen, v2 ? "quicv2 key" : "quic key",
                     k->key, kl)) ||
      (!expand_label(md, sec, slen, v2 ? "quicv2 iv" : "quic iv", k->iv,
                     12)) ||
      (!expand_label(md, sec, slen, v2 ? "quicv2 hp" : "quic hp", k->hp,
                     kl)))
    return false;
  k->suite = suite;
  return true;
}

static void initial_keys(qconn_t *c)
{
  uint8_t prk[EVP_MAX_MD_SIZE], sec[32];
  unsigned l;
  const uint8_t *salt = (c->version == QV2) ? salt_v2 : salt_v1;
  if (!HMAC(EVP_sha256(), salt, 20, c->odcid.b, c->odcid.len, prk, &l))
    {
    KERR("ERROR HMAC of the initial secret");
    return;
    }
  if (expand_label(EVP_sha256(), prk, 32, "client in", sec, 32))
    derive(c->version, 0x1301, sec, 32, &c->init[0]);
  if (expand_label(EVP_sha256(), prk, 32, "server in", sec, 32))
    derive(c->version, 0x1301, sec, 32, &c->init[1]);
}

/* the five bytes that mask the header, from a sample of the payload */
static bool hp_mask(const qkeys_t *k, const uint8_t *sample, uint8_t *mask)
{
  static const uint8_t zero[5];
  uint8_t out[32];
  int n;
  bool ok;
  EVP_CIPHER_CTX *x = EVP_CIPHER_CTX_new();
  if (!x)
    {
    KERR("ERROR EVP_CIPHER_CTX_new");
    return false;
    }
  if (k->suite == 0x1303)
    ok = EVP_EncryptInit_ex(x, EVP_chacha20(), NULL, k->hp, sample) &&
         EVP_EncryptUpdate(x, out, &n, zero, 5);
  else
    ok = EVP_EncryptInit_ex(x, (k->suite == 0x1301) ? EVP_aes_128_ecb() :
                            EVP_aes_256_ecb(), NULL, k->hp, NULL) &&
         EVP_CIPHER_CTX_set_padding(x, 0) &&
         EVP_EncryptUpdate(x, out, &n, sample, 16);
  EVP_CIPHER_CTX_free(x);
  memcpy(mask, out, 5);
  return ok;
}

static bool aead_open(const qkeys_t *k, uint64_t pn, const uint8_t *ad,
                      int adlen, const uint8_t *ct, int ctlen, uint8_t *pt)
{
  uint8_t nonce[12];
  int i, n;
  bool ok;
  const EVP_CIPHER *ci = (k->suite == 0x1303) ? EVP_chacha20_poly1305() :
                         (k->suite == 0x1301) ? EVP_aes_128_gcm() :
                         EVP_aes_256_gcm();
  EVP_CIPHER_CTX *x;
  memcpy(nonce, k->iv, 12);
  for (i = 0; i < 8; i++)
    nonce[11 - i] ^= (pn >> (8 * i)) & 0xff;
  x = EVP_CIPHER_CTX_new();
  if (!x)
    {
    KERR("ERROR EVP_CIPHER_CTX_new");
    return false;
    }
  ok = EVP_DecryptInit_ex(x, ci, NULL, NULL, NULL) &&
       EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_AEAD_SET_IVLEN, 12, NULL) &&
       EVP_DecryptInit_ex(x, NULL, NULL, k->key, nonce) &&
       EVP_DecryptUpdate(x, NULL, &n, ad, adlen) &&
       EVP_DecryptUpdate(x, pt, &n, ct, ctlen - 16) &&
       EVP_CIPHER_CTX_ctrl(x, EVP_CTRL_AEAD_SET_TAG, 16,
                           (void *) (ct + ctlen - 16)) &&
       (EVP_DecryptFinal_ex(x, pt + n, &n) > 0);
  EVP_CIPHER_CTX_free(x);
  return ok;
}

/* RFC 9000 A.3 */
static uint64_t pn_decode(int64_t largest, uint64_t trunc, int nbits)
{
  uint64_t expected = largest + 1, win = UINT64_C(1) << nbits;
  uint64_t hwin = win / 2, cand = (expected & ~(win - 1)) | trunc;
  if ((cand + hwin <= expected) && (cand < (UINT64_C(1) << 62) - win))
    return cand + win;
  if ((cand > expected + hwin) && (cand >= win))
    return cand - win;
  return cand;
}

static bool hp_remove(tvbuff_t *tvb, int off, int pno, int end, bool lng,
                      const qkeys_t *hk, qpkt_t *p)
{
  uint8_t mask[5];
  int i;
  if ((!hk->suite) || (end - pno < 20) ||
      (!hp_mask(hk, tvb_get_ptr(tvb, pno + 4, 16), mask)))
    return false;
  p->first = tvb_get_uint8(tvb, off) ^ (mask[0] & (lng ? 0x0f : 0x1f));
  p->pnlen = (p->first & 3) + 1;
  p->trunc = 0;
  for (i = 0; i < p->pnlen; i++)
    p->trunc = (p->trunc << 8) | (tvb_get_uint8(tvb, pno + i) ^ mask[1 + i]);
  p->pn = pn_decode(p->base, p->trunc, 8 * p->pnlen);
  return true;
}

static bool payload_open(tvbuff_t *tvb, packet_info *pinfo, int off, int pno,
                         int end, const qkeys_t *k, qpkt_t *p)
{
  int hl = pno + p->pnlen - off, cl = end - pno - p->pnlen, i;
  uint8_t *ad, *pt;
  if (cl <= 16)
    return false;
  ad = wmem_alloc(pinfo->pool, hl);
  tvb_memcpy(tvb, ad, off, hl);
  ad[0] = p->first;
  for (i = 0; i < p->pnlen; i++)
    ad[hl - p->pnlen + i] = (p->trunc >> (8 * (p->pnlen - 1 - i))) & 0xff;
  pt = wmem_alloc(pinfo->pool, cl);
  if (!aead_open(k, p->pn, ad, hl, tvb_get_ptr(tvb, pno + p->pnlen, cl),
                 cl, pt))
    return false;
  p->ptlen = cl - 16;
  p->pt = wmem_memdup(wmem_file_scope(), pt, p->ptlen);
  p->opened = true;
  return true;
}

/* ------------------------------------------------------------------ */
/* connections, connection ids, secrets */

static void cid_add(qconn_t *c, const qcid_t *id, int owner)
{
  qref_t *r;
  if (!id->len)
    c->zero |= 1 << owner;
  if ((!id->len) || wmem_map_lookup(g_cids, id))
    return;
  r = wmem_new(wmem_file_scope(), qref_t);
  r->c = c;
  r->owner = owner;
  wmem_map_insert(g_cids, wmem_memdup(wmem_file_scope(), id, sizeof(*id)),
                  r);
  g_cidlens |= 1u << id->len;
  c->lens |= 1u << id->len;
}

static qconn_t *conn_new(packet_info *pinfo, uint32_t v, const qcid_t *dcid,
                         const qcid_t *scid)
{
  qconn_t *c;
  int i, j;
  if (g_nconn >= CONN_MAX)
    {
    KERR("WARNING %d QUIC connections in this capture, the most opened: "
         "a new one shown unopened", CONN_MAX);
    return NULL;
    }
  g_nconn += 1;
  c = wmem_new0(wmem_file_scope(), qconn_t);
  c->version = v;
  c->odcid = *dcid;
  copy_address_wmem(wmem_file_scope(), &c->saddr, &pinfo->dst);
  c->sport = pinfo->destport;
  for (i = 0; i < 2; i++)
    for (j = 0; j < sp_n; j++)
      c->largest[i][j] = -1;
  initial_keys(c);
  cid_add(c, dcid, 1);
  cid_add(c, scid, 0);
  return c;
}

static int dir_of(qconn_t *c, packet_info *pinfo)
{
  return ((pinfo->destport == c->sport) &&
          addresses_equal(&pinfo->dst, &c->saddr)) ? 0 : 1;
}

/* the connection of a short header packet, by its destination cid */
static qconn_t *conn_by_cid(tvbuff_t *tvb, int off, uint32_t lens, int *dir,
                            qcid_t *dcid)
{
  qref_t *r;
  int l, n = tvb_captured_length_remaining(tvb, off + 1);
  for (l = 1; l <= CID_MAX; l++)
    {
    if ((!(lens & (1u << l))) || (n < l))
      continue;
    dcid->len = l;
    tvb_memcpy(tvb, dcid->b, off + 1, l);
    r = wmem_map_lookup(g_cids, dcid);
    if (r)
      {
      *dir = 1 - r->owner;
      return r->c;
      }
    }
  dcid->len = 0;
  return NULL;
}

/* a cid not seen in clear: the length its owner uses */
static void cid_guess(tvbuff_t *tvb, int off, qconn_t *c, int dir,
                      qcid_t *dcid)
{
  int l, n = tvb_captured_length_remaining(tvb, off + 1);
  if (c->zero & (1 << (1 - dir)))
    return;
  for (l = 1; l <= CID_MAX; l++)
    if ((c->lens & (1u << l)) && (n >= l))
      {
      dcid->len = l;
      tvb_memcpy(tvb, dcid->b, off + 1, l);
      return;
      }
}

static const uint8_t *secret_of(qconn_t *c, int lbl, int *slen)
{
  qsecrets_t *s;
  if (!c->have_random)
    return NULL;
  s = wmem_map_lookup(g_keylog, c->random);
  if ((!s) || (!s->len[lbl]))
    return NULL;
  *slen = s->len[lbl];
  return s->s[lbl];
}

/* the suites a secret may be for, the one of the ServerHello first */
static int suites_of(qconn_t *c, int slen, uint16_t *cand)
{
  if (c->suite)
    {
    cand[0] = c->suite;
    return 1;
    }
  if (slen == 48)
    {
    cand[0] = 0x1302;
    return 1;
    }
  cand[0] = 0x1301;
  cand[1] = 0x1303;
  return 2;
}

/* the 1-RTT keys of a generation, a key update of RFC 9001 6 each */
static bool app_keys(qconn_t *c, uint16_t suite, const uint8_t *sec, int slen,
                     uint32_t gen, qkeys_t *k)
{
  uint8_t s[48], t[48];
  uint32_t g;
  memcpy(s, sec, slen);
  for (g = 0; g < gen; g++)
    {
    if (!expand_label(suite_md(suite), s, slen,
                      (c->version == QV2) ? "quicv2 ku" : "quic ku", t, slen))
      return false;
    memcpy(s, t, slen);
    }
  return derive(c->version, suite, s, slen, k);
}

static void open_long(tvbuff_t *tvb, packet_info *pinfo, int off, int pno,
                      int end, int kind, qpkt_t *p)
{
  qconn_t *c = p->c;
  const uint8_t *sec;
  uint16_t cand[2];
  int slen, n, i;
  qkeys_t k;
  if ((!c) || p->opened)
    return;
  if (kind == pk_initial)
    {
    if (hp_remove(tvb, off, pno, end, true, &c->init[p->dir], p))
      payload_open(tvb, pinfo, off, pno, end, &c->init[p->dir], p);
    return;
    }
  sec = secret_of(c, (kind == pk_0rtt) ? sl_early :
                  p->dir ? sl_shs : sl_chs, &slen);
  if (!sec)
    return;
  n = suites_of(c, slen, cand);
  for (i = 0; (i < n) && (!p->opened); i++)
    if (derive(c->version, cand[i], sec, slen, &k) &&
        hp_remove(tvb, off, pno, end, true, &k, p))
      payload_open(tvb, pinfo, off, pno, end, &k, p);
}

static void open_short(tvbuff_t *tvb, packet_info *pinfo, int off, int pno,
                       int end, qpkt_t *p)
{
  qconn_t *c = p->c;
  const uint8_t *sec;
  uint16_t cand[2];
  int slen, n, i, j;
  uint32_t cur, gens[3];
  qkeys_t hk, k;
  if ((!c) || p->opened)
    return;
  sec = secret_of(c, p->dir ? sl_sts : sl_cts, &slen);
  if (!sec)
    return;
  n = suites_of(c, slen, cand);
  for (i = 0; (i < n) && (!p->opened); i++)
    {
    if ((!derive(c->version, cand[i], sec, slen, &hk)) ||
        (!hp_remove(tvb, off, pno, end, false, &hk, p)))
      continue;
    cur = c->gen[p->dir];
    gens[0] = cur;
    gens[1] = cur + 1;
    gens[2] = cur ? cur - 1 : cur;
    for (j = 0; (j < 3) && (!p->opened); j++)
      {
      if (((gens[j] & 1) != 0) != ((p->first & 0x04) != 0))
        continue;
      if (app_keys(c, cand[i], sec, slen, gens[j], &k) &&
          payload_open(tvb, pinfo, off, pno, end, &k, p))
        p->gen = gens[j];
      }
    }
  if (p->opened && (!PINFO_FD_VISITED(pinfo)) && (p->gen > c->gen[p->dir]))
    c->gen[p->dir] = p->gen;
}

static void keylog_put(const uint8_t *rnd, int lbl, const uint8_t *s,
                       int slen)
{
  qsecrets_t *e = wmem_map_lookup(g_keylog, rnd);
  if (!e)
    {
    if (g_nkeys >= KEYLOG_MAX)
      {
      KERR("WARNING %d client randoms of keylog in this capture, the most "
           "kept: a new one dropped", KEYLOG_MAX);
      return;
      }
    g_nkeys += 1;
    e = wmem_new0(wmem_file_scope(), qsecrets_t);
    wmem_map_insert(g_keylog, wmem_memdup(wmem_file_scope(), rnd, 32), e);
    }
  memcpy(e->s[lbl], s, slen);
  e->len[lbl] = slen;
}

/* ------------------------------------------------------------------ */
/* TLS of the CRYPTO frames */

static void dissect_tp(tvbuff_t *m, proto_tree *t, int o, int end)
{
  proto_tree *pt;
  proto_item *pi;
  uint64_t id, len, v;
  int n, l;
  while (o < end)
    {
    pt = proto_tree_add_subtree(t, m, o, -1, ett_tp, &pi, "Parameter");
    n = tvb_get_varint(m, o, 8, &id, ENC_VARINT_QUIC);
    proto_tree_add_uint64_format_value(pt, hf_tp_type, m, o, n, id,
                                       "0x%02" PRIx64, id);
    o += n;
    proto_tree_add_item_ret_varint(pt, hf_tp_len, m, o, -1, ENC_VARINT_QUIC,
                                   &len, &n);
    o += n;
    proto_item_set_text(pi, "Parameter: %s",
                        val_to_str_const((id < 0x100) ? (uint32_t) id : 0xff,
                                         tp_vals, "unknown"));
    if ((id == 0x01) || ((id >= 0x03) && (id <= 0x0b)) || (id == 0x0e) ||
        (id == 0x20))
      {
      if (len)
        {
        proto_tree_add_item_ret_varint(pt, hf_tp_value, m, o, (int) len,
                                       ENC_VARINT_QUIC, &v, &l);
        proto_item_append_text(pi, " %" PRIu64, v);
        }
      }
    else if (len)
      proto_tree_add_item(pt, hf_tp_bytes, m, o, (int) len, ENC_NA);
    o += (int) len;
    proto_item_set_end(pi, m, o);
    }
}

/* one handshake message whole: learnt on the first pass, shown after */
static const char *tls_msg(tvbuff_t *m, packet_info *pinfo, proto_tree *tree,
                           qconn_t *c, bool learn)
{
  proto_tree *t, *et;
  proto_item *ti;
  int type = tvb_get_uint8(m, 0), o = 4, end, e, et_end, l;
  uint16_t et_type, et_len, suite;
  const char *sni = NULL, *alpn = NULL, *s;
  char *info = (char *) val_to_str_const(type, hs_vals, "Handshake");
  ti = proto_tree_add_item(tree, proto_tls, m, 0, -1, ENC_NA);
  proto_item_append_text(ti, ", %s", info);
  t = proto_item_add_subtree(ti, ett_tls);
  proto_tree_add_item(t, hf_tls_type, m, 0, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_tls_len, m, 1, 3, ENC_BIG_ENDIAN);
  if ((type != 1) && (type != 2) && (type != 8))
    return info;
  if (type != 8)
    {
    proto_tree_add_item(t, hf_tls_random, m, 6, 32, ENC_NA);
    if (learn && (type == 1))
      {
      tvb_memcpy(m, c->random, 6, 32);
      c->have_random = true;
      }
    o = 38;
    o += 1 + tvb_get_uint8(m, o);
    if (type == 1)
      o += 2 + tvb_get_ntohs(m, o);
    else
      {
      suite = tvb_get_ntohs(m, o);
      proto_tree_add_item(t, hf_tls_suite, m, o, 2, ENC_BIG_ENDIAN);
      if (learn)
        c->suite = suite;
      info = wmem_strdup_printf(pinfo->pool, "%s %s", info,
                                val_to_str_const(suite, suite_vals, "?"));
      o += 2;
      }
    o += (type == 1) ? 1 + tvb_get_uint8(m, o) : 1;
    }
  end = o + 2 + tvb_get_ntohs(m, o);
  o += 2;
  while (o + 4 <= end)
    {
    et_type = tvb_get_ntohs(m, o);
    et_len = tvb_get_ntohs(m, o + 2);
    et = proto_tree_add_subtree_format(t, m, o, 4 + et_len, ett_ext, NULL,
           "Extension: %s (len=%u)",
           val_to_str_const(et_type, ext_vals, "unknown"), et_len);
    proto_tree_add_item(et, hf_tls_ext, m, o, 2, ENC_BIG_ENDIAN);
    e = o + 4;
    et_end = e + et_len;
    if ((et_type == 0) && (et_len > 5))
      {
      l = tvb_get_ntohs(m, e + 3);
      proto_tree_add_item_ret_string(et, hf_tls_sni, m, e + 5, l, ENC_ASCII,
                                     pinfo->pool, (const uint8_t **) &sni);
      }
    else if ((et_type == 16) && (et_len > 2))
      {
      for (e += 2; e < et_end; e += 1 + l)
        {
        l = tvb_get_uint8(m, e);
        proto_tree_add_item_ret_string(et, hf_tls_alpn, m, e + 1, l,
                                       ENC_ASCII, pinfo->pool,
                                       (const uint8_t **) &s);
        alpn = alpn ? wmem_strdup_printf(pinfo->pool, "%s,%s", alpn, s) : s;
        }
      }
    else if (et_type == 57)
      dissect_tp(m, et, e, et_end);
    o = et_end;
    }
  if (sni)
    info = wmem_strdup_printf(pinfo->pool, "%s SNI=%s", info, sni);
  if (alpn)
    info = wmem_strdup_printf(pinfo->pool, "%s ALPN=%s", info, alpn);
  return info;
}

/* a CRYPTO frame into its stream: the messages it makes whole kept */
static void crypto_put(qconn_t *c, qpkt_t *p, int lvl, uint64_t off,
                       tvbuff_t *tvb, int o, int len, packet_info *pinfo)
{
  qcrypto_t *s = &c->crypto[p->dir][lvl];
  uint32_t i, mlen;
  uint8_t *m;
  if (len <= 0)
    return;
  if (off + len > CRYPTO_MAX)
    {
    KERR("WARNING a CRYPTO stream past %d bytes, the rest not read",
         CRYPTO_MAX);
    if (off >= CRYPTO_MAX)
      return;
    len = CRYPTO_MAX - off;
    }
  if (!s->b)
    {
    s->b = wmem_alloc0(wmem_file_scope(), CRYPTO_MAX);
    s->seen = wmem_alloc0(wmem_file_scope(), CRYPTO_MAX / 8);
    }
  tvb_memcpy(tvb, s->b + off, o, len);
  for (i = off; i < off + len; i++)
    s->seen[i / 8] |= 1 << (i % 8);
  while ((s->have < CRYPTO_MAX) &&
         (s->seen[s->have / 8] & (1 << (s->have % 8))))
    s->have += 1;
  while (s->have - s->used >= 4)
    {
    mlen = 4 + ((s->b[s->used + 1] << 16) | (s->b[s->used + 2] << 8) |
                s->b[s->used + 3]);
    if (s->used + mlen > s->have)
      break;
    m = wmem_memdup(wmem_file_scope(), s->b + s->used, mlen);
    TRY
      {
      tls_msg(tvb_new_child_real_data(tvb, m, mlen, mlen), pinfo, NULL, c,
              true);
      }
    CATCH_ALL
      {
      /* malformed: the display of the packet says so */
      }
    ENDTRY;
    if (p->nmsg == MSG_MAX)
      KERR("WARNING %d TLS messages made whole by one packet, the rest not "
           "shown", MSG_MAX);
    else
      {
      p->msg[p->nmsg] = m;
      p->msglen[p->nmsg] = mlen;
      p->nmsg += 1;
      }
    s->used += mlen;
    }
}

/* ------------------------------------------------------------------ */
/* frames */

static void frame_info(packet_info *pinfo, int *nf, const char *name)
{
  if (*nf < INFO_FRAMES)
    col_append_fstr(pinfo->cinfo, COL_INFO, ", %s", name);
  else if (*nf == INFO_FRAMES)
    col_append_str(pinfo->cinfo, COL_INFO, ", ...");
  *nf += 1;
}

static void dissect_frames(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                           qpkt_t *p, int lvl, bool learn)
{
  int o = 0, len = tvb_reported_length(tvb), n, st, nf = 0;
  uint64_t ft, v, a, b, cnt, i;
  proto_tree *t;
  proto_item *fi;
  const char *name;
  qcid_t id;
  while (o < len)
    {
    st = o;
    ft = tvb_get_uint8(tvb, o);
    if (ft == 0)
      {
      while ((o < len) && (!tvb_get_uint8(tvb, o)))
        o += 1;
      t = proto_tree_add_subtree(tree, tvb, st, o - st, ett_frame, NULL,
                                 "PADDING");
      proto_tree_add_uint(t, hf_pad_len, tvb, st, o - st, o - st);
      frame_info(pinfo, &nf, "PADDING");
      continue;
      }
    tvb_get_varint(tvb, o, 8, &ft, ENC_VARINT_QUIC);
    name = (ft <= 0x31) ? try_val_to_str((uint32_t) ft, ftype_vals) : NULL;
    if ((!name) && (ft >= 0x08) && (ft <= 0x0f))
      name = "STREAM";
    if (!name)
      {
      proto_tree_add_uint64_format(tree, hf_ftype, tvb, o, 1, ft,
        "Frame type 0x%" PRIx64 " unknown: the rest not dissected", ft);
      frame_info(pinfo, &nf, "?");
      return;
      }
    t = proto_tree_add_subtree(tree, tvb, o, -1, ett_frame, &fi, name);
    n = tvb_get_varint(tvb, o, 8, &ft, ENC_VARINT_QUIC);
    proto_tree_add_uint64_format_value(t, hf_ftype, tvb, o, n, ft,
                                       "%s (0x%02" PRIx64 ")", name, ft);
    o += n;
    switch (ft)
      {
      case 0x01:
      case 0x1e:
        frame_info(pinfo, &nf, name);
        break;
      case 0x02:
      case 0x03:
        proto_tree_add_item_ret_varint(t, hf_ack_largest, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        proto_item_append_text(fi, " largest %" PRIu64, v);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_ack_delay, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_ack_count, tvb, o, -1,
                                       ENC_VARINT_QUIC, &cnt, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_ack_first, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        for (i = 0; i < cnt; i++)
          {
          proto_tree_add_item_ret_varint(t, hf_ack_gap, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          proto_tree_add_item_ret_varint(t, hf_ack_range, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          }
        if (ft == 0x03)
          {
          proto_tree_add_item_ret_varint(t, hf_ack_ect0, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          proto_tree_add_item_ret_varint(t, hf_ack_ect1, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          proto_tree_add_item_ret_varint(t, hf_ack_ce, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          }
        frame_info(pinfo, &nf, "ACK");
        break;
      case 0x04:
        proto_tree_add_item_ret_varint(t, hf_rsts_id, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_rsts_err, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_rsts_size, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        frame_info(pinfo, &nf, wmem_strdup_printf(pinfo->pool,
                   "RESET_STREAM(%" PRIu64 ")", v));
        break;
      case 0x05:
        proto_tree_add_item_ret_varint(t, hf_ss_id, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_ss_err, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        frame_info(pinfo, &nf, wmem_strdup_printf(pinfo->pool,
                   "STOP_SENDING(%" PRIu64 ")", v));
        break;
      case 0x06:
        proto_tree_add_item_ret_varint(t, hf_crypto_off, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_crypto_len, tvb, o, -1,
                                       ENC_VARINT_QUIC, &b, &n);
        o += n;
        proto_tree_add_item(t, hf_crypto_data, tvb, o, (int) b, ENC_NA);
        proto_item_append_text(fi, " offset %" PRIu64 " length %" PRIu64,
                               a, b);
        if (learn && p->c && (lvl < sp_app))
          crypto_put(p->c, p, lvl, a, tvb, o, (int) b, pinfo);
        o += (int) b;
        frame_info(pinfo, &nf, "CRYPTO");
        break;
      case 0x07:
        proto_tree_add_item_ret_varint(t, hf_nt_len, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        proto_tree_add_item(t, hf_nt_token, tvb, o, (int) a, ENC_NA);
        o += (int) a;
        frame_info(pinfo, &nf, name);
        break;
      case 0x10:
        proto_tree_add_item_ret_varint(t, hf_md, tvb, o, -1, ENC_VARINT_QUIC,
                                       &a, &n);
        o += n;
        frame_info(pinfo, &nf, name);
        break;
      case 0x11:
      case 0x15:
        proto_tree_add_item_ret_varint(t, (ft == 0x11) ? hf_msd_id : hf_sdb_id,
                                       tvb, o, -1, ENC_VARINT_QUIC, &v, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, (ft == 0x11) ? hf_msd : hf_sdb, tvb,
                                       o, -1, ENC_VARINT_QUIC, &a, &n);
        o += n;
        frame_info(pinfo, &nf, wmem_strdup_printf(pinfo->pool,
                   "%s(%" PRIu64 ")", name, v));
        break;
      case 0x12:
      case 0x13:
      case 0x14:
      case 0x16:
      case 0x17:
        proto_tree_add_item_ret_varint(t, (ft == 0x14) ? hf_db :
                                       (ft < 0x14) ? hf_ms : hf_sb, tvb, o,
                                       -1, ENC_VARINT_QUIC, &a, &n);
        o += n;
        if (ft != 0x14)
          proto_item_append_text(fi, (ft & 1) ? " unidirectional" :
                                 " bidirectional");
        frame_info(pinfo, &nf, name);
        break;
      case 0x18:
        proto_tree_add_item_ret_varint(t, hf_nci_seq, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        o += n;
        proto_tree_add_item_ret_varint(t, hf_nci_rpt, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        id.len = tvb_get_uint8(tvb, o);
        proto_tree_add_item(t, hf_nci_len, tvb, o, 1, ENC_BIG_ENDIAN);
        o += 1;
        if (id.len > CID_MAX)
          id.len = CID_MAX;
        proto_tree_add_item(t, hf_nci_cid, tvb, o, id.len, ENC_NA);
        tvb_memcpy(tvb, id.b, o, id.len);
        o += id.len;
        proto_tree_add_item(t, hf_nci_srt, tvb, o, 16, ENC_NA);
        o += 16;
        proto_item_append_text(fi, " %s", hex(id.b, id.len));
        if (p->c)
          cid_add(p->c, &id, p->dir);
        frame_info(pinfo, &nf, wmem_strdup_printf(pinfo->pool,
                   "NEW_CONNECTION_ID(%" PRIu64 ")", v));
        break;
      case 0x19:
        proto_tree_add_item_ret_varint(t, hf_rci_seq, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        o += n;
        frame_info(pinfo, &nf, wmem_strdup_printf(pinfo->pool,
                   "RETIRE_CONNECTION_ID(%" PRIu64 ")", v));
        break;
      case 0x1a:
      case 0x1b:
        proto_tree_add_item(t, (ft == 0x1a) ? hf_pc_data : hf_pr_data, tvb, o,
                            8, ENC_NA);
        proto_item_append_text(fi, " %s", hex(tvb_get_ptr(tvb, o, 8), 8));
        o += 8;
        frame_info(pinfo, &nf, name);
        break;
      case 0x1c:
      case 0x1d:
        proto_tree_add_item_ret_varint(t, hf_cc_err, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        o += n;
        if (ft == 0x1c)
          {
          proto_tree_add_item_ret_varint(t, hf_cc_ftype, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          }
        proto_tree_add_item_ret_varint(t, hf_cc_rlen, tvb, o, -1,
                                       ENC_VARINT_QUIC, &a, &n);
        o += n;
        proto_tree_add_item(t, hf_cc_reason, tvb, o, (int) a, ENC_ASCII);
        o += (int) a;
        proto_item_append_text(fi, " error 0x%" PRIx64, v);
        frame_info(pinfo, &nf, name);
        break;
      case 0x30:
      case 0x31:
        a = len - o;
        if (ft == 0x31)
          {
          proto_tree_add_item_ret_varint(t, hf_dg_len, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          }
        proto_tree_add_item(t, hf_dg_data, tvb, o, (int) a, ENC_NA);
        o += (int) a;
        frame_info(pinfo, &nf, name);
        break;
      default:
        proto_tree_add_item_ret_varint(t, hf_stream_id, tvb, o, -1,
                                       ENC_VARINT_QUIC, &v, &n);
        o += n;
        a = 0;
        if (ft & 0x04)
          {
          proto_tree_add_item_ret_varint(t, hf_stream_off, tvb, o, -1,
                                         ENC_VARINT_QUIC, &a, &n);
          o += n;
          }
        b = len - o;
        if (ft & 0x02)
          {
          proto_tree_add_item_ret_varint(t, hf_stream_len, tvb, o, -1,
                                         ENC_VARINT_QUIC, &b, &n);
          o += n;
          }
        proto_tree_add_boolean(t, hf_stream_fin, tvb, st, 1, ft & 0x01);
        proto_tree_add_item(t, hf_stream_data, tvb, o, (int) b, ENC_NA);
        o += (int) b;
        proto_item_append_text(fi, " id=%" PRIu64 " (%s) offset %" PRIu64
                               " length %" PRIu64 "%s", v, stream_kinds[v & 3],
                               a, b, (ft & 0x01) ? " fin" : "");
        frame_info(pinfo, &nf, wmem_strdup_printf(pinfo->pool,
                   "STREAM(%" PRIu64 ")", v));
        break;
      }
    proto_item_set_len(fi, o - st);
    }
}

/* ------------------------------------------------------------------ */
/* packets */

static qpkt_t *pkt_of(packet_info *pinfo, int idx, qconn_t *c, int dir,
                      int sp)
{
  qpkt_t *p = p_get_proto_data(wmem_file_scope(), pinfo, proto_quic, idx);
  if (p)
    return p;
  p = wmem_new0(wmem_file_scope(), qpkt_t);
  p->c = c;
  p->dir = dir;
  p->base = c ? c->largest[dir][sp] : -1;
  p_add_proto_data(wmem_file_scope(), pinfo, proto_quic, idx, p);
  return p;
}

/* the packet opened: its frames, the messages its CRYPTO made whole */
static void show_payload(tvbuff_t *tvb, packet_info *pinfo, proto_tree *t,
                         int pno, int end, int sp, qpkt_t *p)
{
  tvbuff_t *pt, *m;
  bool first = !PINFO_FD_VISITED(pinfo);
  const char *s;
  int i;
  if (!p->opened)
    {
    proto_tree_add_item(t, hf_protected, tvb, pno, end - pno, ENC_NA);
    col_append_str(pinfo->cinfo, COL_INFO, ", Protected Payload");
    return;
    }
  if (first && p->c && ((int64_t) p->pn > p->c->largest[p->dir][sp]))
    p->c->largest[p->dir][sp] = p->pn;
  proto_tree_add_uint64(t, hf_pn, tvb, pno, p->pnlen, p->pn);
  col_append_fstr(pinfo->cinfo, COL_INFO, ", PKN: %" PRIu64, p->pn);
  pt = tvb_new_child_real_data(tvb, p->pt, p->ptlen, p->ptlen);
  add_new_data_source(pinfo, pt, "Decrypted QUIC");
  proto_tree_add_item(t, hf_payload, tvb, pno + p->pnlen,
                      end - pno - p->pnlen, ENC_NA);
  dissect_frames(pt, pinfo, t, p, sp, first);
  for (i = 0; i < p->nmsg; i++)
    {
    m = tvb_new_child_real_data(tvb, p->msg[i], p->msglen[i], p->msglen[i]);
    add_new_data_source(pinfo, m, "CRYPTO put back whole");
    s = tls_msg(m, pinfo, t, p->c, false);
    col_append_fstr(pinfo->cinfo, COL_INFO, "; %s", s);
    }
}

static int read_cid(tvbuff_t *tvb, int o, qcid_t *id)
{
  id->len = tvb_get_uint8(tvb, o);
  if ((id->len > CID_MAX) ||
      (tvb_captured_length_remaining(tvb, o + 1) < id->len))
    return -1;
  tvb_memcpy(tvb, id->b, o + 1, id->len);
  return o + 1 + id->len;
}

static int long_kind(uint32_t v, uint8_t b0)
{
  static const int v2[4] = { pk_retry, pk_initial, pk_0rtt, pk_hs };
  int t = (b0 >> 4) & 3;
  if (v == 0)
    return pk_vn;
  return (v == QV2) ? v2[t] : t;
}

/* the connection of a long header packet, on the first pass; a client
   takes the first Retry only, RFC 9000 17.2.5.2 */
static qconn_t *conn_long(packet_info *pinfo, conversation_t *conv, int kind,
                          uint32_t v, const qcid_t *dcid, const qcid_t *scid,
                          int *dir)
{
  qref_t *r = dcid->len ? wmem_map_lookup(g_cids, dcid) : NULL;
  qconn_t *c = r ? r->c : conversation_get_proto_data(conv, proto_quic);
  if (r)
    *dir = 1 - r->owner;
  else if (c)
    *dir = dir_of(c, pinfo);
  if ((!r) && ((kind == pk_initial) || (kind == pk_0rtt)) &&
      ((!c) || (*dir == 0)))
    {
    c = conn_new(pinfo, v, dcid, scid);
    *dir = 0;
    }
  if (!c)
    return NULL;
  cid_add(c, scid, *dir);
  conversation_add_proto_data(conv, proto_quic, c);
  return c;
}

static int dissect_long(tvbuff_t *tvb, packet_info *pinfo, proto_tree *qt,
                        conversation_t *conv, int off, int idx)
{
  int rest = tvb_reported_length_remaining(tvb, off), o, n, kind, sp, dir = 0;
  int pno, end;
  uint8_t b0 = tvb_get_uint8(tvb, off);
  uint32_t v;
  uint64_t a;
  qcid_t dcid, scid;
  proto_tree *t;
  proto_item *pi;
  qconn_t *c = NULL;
  qpkt_t *p;
  if (rest < 7)
    return -1;
  v = tvb_get_ntohl(tvb, off + 1);
  o = read_cid(tvb, off + 5, &dcid);
  if ((o < 0) || (tvb_captured_length_remaining(tvb, o) < 1) ||
      ((o = read_cid(tvb, o, &scid)) < 0))
    return -1;
  kind = long_kind(v, b0);
  t = proto_tree_add_subtree_format(qt, tvb, off, -1, ett_pkt, &pi,
                                    "QUIC %s", pk_names[kind]);
  proto_tree_add_item(t, hf_form, tvb, off, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_fixed, tvb, off, 1, ENC_BIG_ENDIAN);
  if (kind != pk_vn)
    proto_tree_add_uint_format_value(t, hf_ltype, tvb, off, 1,
                                     (b0 >> 4) & 3, "%s (%u)", pk_names[kind],
                                     (b0 >> 4) & 3);
  proto_tree_add_item(t, hf_version, tvb, off + 1, 4, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_dcil, tvb, off + 5, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_dcid, tvb, off + 6, dcid.len, ENC_NA);
  proto_tree_add_item(t, hf_scil, tvb, off + 6 + dcid.len, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_scid, tvb, off + 7 + dcid.len, scid.len, ENC_NA);
  col_append_sep_fstr(pinfo->cinfo, COL_INFO, idx ? "; " : NULL,
                      "%s, DCID=%s, SCID=%s", pk_names[kind],
                      hex(dcid.b, dcid.len), hex(scid.b, scid.len));
  proto_item_append_text(qt, idx ? ", %s" : ": %s", pk_names[kind]);
  if (kind == pk_vn)
    {
    for (; o + 4 <= off + rest; o += 4)
      proto_tree_add_item(t, hf_vn_version, tvb, o, 4, ENC_BIG_ENDIAN);
    return rest;
    }
  if ((v != QV1) && (v != QV2))
    {
    col_append_str(pinfo->cinfo, COL_INFO, ", unknown version");
    return rest;
    }
  if (kind == pk_retry)
    {
    if (off + rest - o < 16)
      return -1;
    proto_tree_add_item(t, hf_retry_token, tvb, o, off + rest - 16 - o,
                        ENC_NA);
    proto_tree_add_item(t, hf_retry_tag, tvb, off + rest - 16, 16, ENC_NA);
    if ((!PINFO_FD_VISITED(pinfo)) && dcid.len &&
        (c = conn_long(pinfo, conv, kind, v, &dcid, &scid, &dir)) && dir &&
        (!c->retried))
      {
      c->retried = true;
      c->odcid = scid;
      cid_add(c, &scid, 1);
      initial_keys(c);
      }
    return rest;
    }
  if (kind == pk_initial)
    {
    proto_tree_add_item_ret_varint(t, hf_token_len, tvb, o, -1,
                                   ENC_VARINT_QUIC, &a, &n);
    o += n;
    if (a)
      proto_tree_add_item(t, hf_token, tvb, o, (int) a, ENC_NA);
    o += (int) a;
    }
  proto_tree_add_item_ret_varint(t, hf_length, tvb, o, -1, ENC_VARINT_QUIC,
                                 &a, &n);
  pno = o + n;
  end = ((int64_t) a > off + rest - pno) ? off + rest : pno + (int) a;
  sp = (kind == pk_initial) ? sp_init : (kind == pk_hs) ? sp_hs : sp_app;
  if (!PINFO_FD_VISITED(pinfo))
    c = conn_long(pinfo, conv, kind, v, &dcid, &scid, &dir);
  p = pkt_of(pinfo, idx, c, dir, sp);
  open_long(tvb, pinfo, off, pno, end, kind, p);
  if (p->opened)
    {
    proto_tree_add_uint(t, hf_lres, tvb, off, 1, p->first);
    proto_tree_add_uint(t, hf_pnlen, tvb, off, 1, p->first);
    }
  show_payload(tvb, pinfo, t, pno, end, sp, p);
  proto_item_set_len(pi, end - off);
  return end - off;
}

static int dissect_short(tvbuff_t *tvb, packet_info *pinfo, proto_tree *qt,
                         conversation_t *conv, int off, int idx)
{
  int len = tvb_reported_length(tvb), dir = 0, pno;
  uint8_t b0 = tvb_get_uint8(tvb, off);
  qconn_t *c = NULL, *k;
  qcid_t dcid;
  proto_tree *t;
  qpkt_t *p = p_get_proto_data(wmem_file_scope(), pinfo, proto_quic, idx);
  dcid.len = 0;
  if (!p)
    {
    c = conversation_get_proto_data(conv, proto_quic);
    if ((k = conn_by_cid(tvb, off, c ? c->lens : g_cidlens, &dir, &dcid)))
      {
      c = k;
      conversation_add_proto_data(conv, proto_quic, c);
      }
    else if (c)
      dir = dir_of(c, pinfo);
    p = pkt_of(pinfo, idx, c, dir, sp_app);
    }
  else if (p->c)
    conn_by_cid(tvb, off, p->c->lens, &dir, &dcid);
  if (p->c && (!dcid.len))
    cid_guess(tvb, off, p->c, p->dir, &dcid);
  pno = off + 1 + dcid.len;
  t = proto_tree_add_subtree(qt, tvb, off, -1, ett_pkt, NULL, "QUIC 1-RTT");
  proto_tree_add_item(t, hf_form, tvb, off, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_fixed, tvb, off, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_spin, tvb, off, 1, ENC_BIG_ENDIAN);
  proto_tree_add_item(t, hf_dcid, tvb, off + 1, dcid.len, ENC_NA);
  col_append_sep_fstr(pinfo->cinfo, COL_INFO, idx ? "; " : NULL,
                      "1-RTT, DCID=%s, spin %d", hex(dcid.b, dcid.len),
                      (b0 >> 5) & 1);
  proto_item_append_text(qt, idx ? ", 1-RTT" : ": 1-RTT");
  if (pno < len)
    open_short(tvb, pinfo, off, pno, len, p);
  if (p->opened)
    {
    proto_tree_add_uint(t, hf_sres, tvb, off, 1, p->first);
    proto_tree_add_boolean(t, hf_kp, tvb, off, 1, p->first);
    proto_tree_add_uint(t, hf_pnlen, tvb, off, 1, p->first);
    }
  if (pno < len)
    show_payload(tvb, pinfo, t, pno, len, sp_app, p);
  return len - off;
}

/* ------------------------------------------------------------------ */
/* the keylog datagram */

static bool is_keylog(tvbuff_t *tvb)
{
  return (tvb_captured_length(tvb) > KEYLOG_MLEN) &&
         (!tvb_memeql(tvb, 0, keylog_magic, KEYLOG_MLEN));
}

static bool unhex(const char *s, uint8_t *b, int n)
{
  int i;
  unsigned x;
  for (i = 0; i < n; i++)
    {
    if (sscanf(s + 2 * i, "%2x", &x) != 1)
      return false;
    b[i] = x;
    }
  return true;
}

static void dissect_keylog(tvbuff_t *tvb, packet_info *pinfo, proto_tree *qt)
{
  int len = tvb_reported_length(tvb), o = KEYLOG_MLEN, e, i, n;
  char lab[40], rnd[80], sec[112];
  uint8_t r[32], s[48];
  const char *line;
  proto_tree *t, *lt;
  col_set_str(pinfo->cinfo, COL_INFO, "Keylog of a demo program");
  proto_item_append_text(qt, ": keylog of a demo program");
  t = proto_tree_add_subtree(qt, tvb, 0, len, ett_keylog, NULL,
        "Keylog: the TLS secrets of a connection, sent by a demo program "
        "so that its packets can be opened");
  while (o < len)
    {
    e = tvb_find_uint8(tvb, o, len - o, '\n');
    if (e < 0)
      e = len;
    line = (const char *) tvb_get_string_enc(pinfo->pool, tvb, o, e - o,
                                             ENC_ASCII);
    if ((sscanf(line, "%39s %79s %111s", lab, rnd, sec) == 3) &&
        (strlen(rnd) == 64) && ((strlen(sec) == 64) || (strlen(sec) == 96)))
      {
      for (i = 0; (i < sl_n) && strcmp(lab, sl_names[i]); i++)
        ;
      n = strlen(sec) / 2;
      lt = proto_tree_add_subtree(t, tvb, o, e - o, ett_keylog, NULL, lab);
      proto_tree_add_string(lt, hf_kl_label, tvb, o, strlen(lab), lab);
      proto_tree_add_string(lt, hf_kl_random, tvb, o + strlen(lab) + 1, 64,
                            rnd);
      proto_tree_add_string(lt, hf_kl_secret, tvb, e - 2 * n, 2 * n, sec);
      col_append_fstr(pinfo->cinfo, COL_INFO, ", %s", lab);
      if ((i < sl_n) && (!PINFO_FD_VISITED(pinfo)) && unhex(rnd, r, 32) &&
          unhex(sec, s, n))
        keylog_put(r, i, s, n);
      }
    o = e + 1;
    }
}

/* ------------------------------------------------------------------ */

static int dissect_quic(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree,
                        void *data)
{
  int len = tvb_reported_length(tvb), off = 0, n, idx = 0;
  conversation_t *conv = find_or_create_conversation(pinfo);
  proto_item *ti;
  proto_tree *qt;
  uint8_t b0;
  (void) data;
  col_set_str(pinfo->cinfo, COL_PROTOCOL, "QUIC");
  col_clear(pinfo->cinfo, COL_INFO);
  ti = proto_tree_add_item(tree, proto_quic, tvb, 0, -1, ENC_NA);
  qt = proto_item_add_subtree(ti, ett_quic);
  if (is_keylog(tvb))
    {
    dissect_keylog(tvb, pinfo, qt);
    return len;
    }
  while ((off < len) && (idx < COALESCED))
    {
    b0 = tvb_get_uint8(tvb, off);
    if (!(b0 & 0x40))
      {
      for (n = off; (n < len) && (!tvb_get_uint8(tvb, n)); n++)
        ;
      proto_tree_add_subtree_format(qt, tvb, off, -1, ett_pkt, NULL,
                                    "%d %sbytes after the packets", len - off,
                                    (n == len) ? "zero " : "");
      break;
      }
    n = (b0 & 0x80) ? dissect_long(tvb, pinfo, qt, conv, off, idx) :
                      dissect_short(tvb, pinfo, qt, conv, off, idx);
    if (n <= 0)
      break;
    off += n;
    idx += 1;
    }
  if ((idx == COALESCED) && (off < len))
    {
    KERR("WARNING %d packets in one datagram, the rest not read", COALESCED);
    proto_tree_add_subtree_format(qt, tvb, off, -1, ett_pkt, NULL,
                                  "%d bytes after %d packets, not read",
                                  len - off, COALESCED);
    }
  return len;
}

static bool dissect_quic_heur(tvbuff_t *tvb, packet_info *pinfo,
                              proto_tree *tree, void *data)
{
  int len = tvb_captured_length(tvb), dir;
  uint8_t b0;
  uint32_t v;
  qcid_t dcid;
  if (len < 1)
    return false;
  b0 = tvb_get_uint8(tvb, 0);
  if (is_keylog(tvb))
    ;
  else if (b0 & 0x80)
    {
    if (len < 7)
      return false;
    v = tvb_get_ntohl(tvb, 1);
    if (((v != QV1) && (v != QV2)) || (!(b0 & 0x40)))
      return false;
    if (tvb_get_uint8(tvb, 5) > CID_MAX)
      return false;
    }
  else if ((!(b0 & 0x40)) || (!conn_by_cid(tvb, 0, g_cidlens, &dir, &dcid)))
    return false;
  conversation_set_dissector(find_or_create_conversation(pinfo), quic_handle);
  dissect_quic(tvb, pinfo, tree, data);
  return true;
}

void proto_register_quic(void)
{
  static hf_register_info hf[] = {
    { &hf_form, { "Header Form", "quic.header_form", FT_UINT8, BASE_DEC,
      NULL, 0x80, NULL, HFILL }},
    { &hf_fixed, { "Fixed Bit", "quic.fixed_bit", FT_BOOLEAN, 8, NULL, 0x40,
      NULL, HFILL }},
    { &hf_ltype, { "Packet Type", "quic.long.packet_type", FT_UINT8,
      BASE_DEC, VALS(ltype_v1_vals), 0x0, NULL, HFILL }},
    { &hf_lres, { "Reserved", "quic.long.reserved", FT_UINT8, BASE_DEC,
      NULL, 0x0c, NULL, HFILL }},
    { &hf_pnlen, { "Packet Number Length", "quic.packet_number_length",
      FT_UINT8, BASE_DEC, NULL, 0x03, NULL, HFILL }},
    { &hf_spin, { "Spin Bit", "quic.spin_bit", FT_BOOLEAN, 8, NULL, 0x20,
      NULL, HFILL }},
    { &hf_sres, { "Reserved", "quic.short.reserved", FT_UINT8, BASE_DEC,
      NULL, 0x18, NULL, HFILL }},
    { &hf_kp, { "Key Phase Bit", "quic.key_phase", FT_BOOLEAN, 8, NULL,
      0x04, NULL, HFILL }},
    { &hf_version, { "Version", "quic.version", FT_UINT32, BASE_HEX,
      VALS(version_vals), 0x0, NULL, HFILL }},
    { &hf_dcil, { "Destination Connection ID Length", "quic.dcil", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_dcid, { "Destination Connection ID", "quic.dcid", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_scil, { "Source Connection ID Length", "quic.scil", FT_UINT8,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_scid, { "Source Connection ID", "quic.scid", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_token_len, { "Token Length", "quic.token_length", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_token, { "Token", "quic.token", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_length, { "Length", "quic.length", FT_UINT64, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_pn, { "Packet Number", "quic.packet_number", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_protected, { "Protected Payload", "quic.protected_payload",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL,
      HFILL }},
    { &hf_payload, { "Payload", "quic.payload", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_retry_token, { "Retry Token", "quic.retry_token", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_retry_tag, { "Retry Integrity Tag", "quic.retry_integrity_tag",
      FT_BYTES, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_vn_version, { "Supported Version", "quic.supported_version",
      FT_UINT32, BASE_HEX, VALS(version_vals), 0x0, NULL, HFILL }},
    { &hf_ftype, { "Frame Type", "quic.frame_type", FT_UINT64, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pad_len, { "Padding Length", "quic.padding_length", FT_UINT32,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_largest, { "Largest Acknowledged",
      "quic.ack.largest_acknowledged", FT_UINT64, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_ack_delay, { "ACK Delay", "quic.ack.ack_delay", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_count, { "ACK Range Count", "quic.ack.ack_range_count",
      FT_UINT64, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_first, { "First ACK Range", "quic.ack.first_ack_range",
      FT_UINT64, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_gap, { "Gap", "quic.ack.gap", FT_UINT64, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_ack_range, { "ACK Range", "quic.ack.ack_range", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_ect0, { "ECT(0) Count", "quic.ack.ect0_count", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_ect1, { "ECT(1) Count", "quic.ack.ect1_count", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ack_ce, { "ECN-CE Count", "quic.ack.ecn_ce_count", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rsts_id, { "Stream ID", "quic.rsts.stream_id", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_rsts_err, { "Application Error Code",
      "quic.rsts.application_error_code", FT_UINT64, BASE_DEC, NULL, 0x0,
      NULL, HFILL }},
    { &hf_rsts_size, { "Final Size", "quic.rsts.final_size", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ss_id, { "Stream ID", "quic.ss.stream_id", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_ss_err, { "Application Error Code",
      "quic.ss.application_error_code", FT_UINT64, BASE_DEC, NULL, 0x0, NULL,
      HFILL }},
    { &hf_crypto_off, { "Offset", "quic.crypto.offset", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_crypto_len, { "Length", "quic.crypto.length", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_crypto_data, { "Crypto Data", "quic.crypto.crypto_data", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nt_len, { "Length", "quic.nt.length", FT_UINT64, BASE_DEC, NULL,
      0x0, NULL, HFILL }},
    { &hf_nt_token, { "Token", "quic.nt.token", FT_BYTES, BASE_NONE, NULL,
      0x0, NULL, HFILL }},
    { &hf_stream_id, { "Stream ID", "quic.stream.stream_id", FT_UINT64,
      BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_stream_off, { "Offset", "quic.stream.offset", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_stream_len, { "Length", "quic.stream.length", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_stream_fin, { "Fin", "quic.stream.fin", FT_BOOLEAN, 8, NULL, 0x01,
      NULL, HFILL }},
    { &hf_stream_data, { "Stream Data", "quic.stream_data", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_md, { "Maximum Data", "quic.md.maximum_data", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_msd_id, { "Stream ID", "quic.msd.stream_id", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_msd, { "Maximum Stream Data", "quic.msd.maximum_stream_data",
      FT_UINT64, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_ms, { "Max Streams", "quic.ms.max_streams", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_db, { "Maximum Data", "quic.db.maximum_data", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_sdb_id, { "Stream ID", "quic.sdb.stream_id", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_sdb, { "Maximum Stream Data", "quic.sdb.maximum_stream_data",
      FT_UINT64, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_sb, { "Max Streams", "quic.sb.max_streams", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nci_seq, { "Sequence", "quic.nci.sequence", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_nci_rpt, { "Retire Prior To", "quic.nci.retire_prior_to",
      FT_UINT64, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nci_len, { "Connection ID Length", "quic.nci.connection_id.length",
      FT_UINT8, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_nci_cid, { "Connection ID", "quic.nci.connection_id", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_nci_srt, { "Stateless Reset Token",
      "quic.nci.stateless_reset_token", FT_BYTES, BASE_NONE, NULL, 0x0, NULL,
      HFILL }},
    { &hf_rci_seq, { "Sequence", "quic.rci.sequence", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_pc_data, { "Data", "quic.path_challenge.data", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_pr_data, { "Data", "quic.path_response.data", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_cc_err, { "Error code", "quic.cc.error_code", FT_UINT64, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_cc_ftype, { "Frame Type", "quic.cc.frame_type", FT_UINT64,
      BASE_HEX, NULL, 0x0, NULL, HFILL }},
    { &hf_cc_rlen, { "Reason phrase Length", "quic.cc.reason_phrase.length",
      FT_UINT64, BASE_DEC, NULL, 0x0, NULL, HFILL }},
    { &hf_cc_reason, { "Reason phrase", "quic.cc.reason_phrase", FT_STRING,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_dg_len, { "Datagram Length", "quic.dg.length", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_dg_data, { "Datagram", "quic.dg", FT_BYTES, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
    { &hf_tp_type, { "Type", "quic.parameter.type", FT_UINT64, BASE_HEX,
      NULL, 0x0, NULL, HFILL }},
    { &hf_tp_len, { "Length", "quic.parameter.length", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_tp_value, { "Value", "quic.parameter.value", FT_UINT64, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_tp_bytes, { "Value", "quic.parameter.bytes", FT_BYTES, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_kl_label, { "Label", "quic.keylog.label", FT_STRING, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
    { &hf_kl_random, { "Client Random", "quic.keylog.client_random",
      FT_STRING, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_kl_secret, { "Secret", "quic.keylog.secret", FT_STRING, BASE_NONE,
      NULL, 0x0, NULL, HFILL }},
  };
  static hf_register_info hf_tls[] = {
    { &hf_tls_type, { "Handshake Type", "tls.handshake.type", FT_UINT8,
      BASE_DEC, VALS(hs_vals), 0x0, NULL, HFILL }},
    { &hf_tls_len, { "Length", "tls.handshake.length", FT_UINT24, BASE_DEC,
      NULL, 0x0, NULL, HFILL }},
    { &hf_tls_random, { "Random", "tls.handshake.random", FT_BYTES,
      BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_tls_suite, { "Cipher Suite", "tls.handshake.ciphersuite",
      FT_UINT16, BASE_HEX, VALS(suite_vals), 0x0, NULL, HFILL }},
    { &hf_tls_ext, { "Type", "tls.handshake.extension.type", FT_UINT16,
      BASE_DEC, VALS(ext_vals), 0x0, NULL, HFILL }},
    { &hf_tls_sni, { "Server Name", "tls.handshake.extensions_server_name",
      FT_STRING, BASE_NONE, NULL, 0x0, NULL, HFILL }},
    { &hf_tls_alpn, { "ALPN Next Protocol",
      "tls.handshake.extensions_alpn_str", FT_STRING, BASE_NONE, NULL, 0x0,
      NULL, HFILL }},
  };
  static int *ett[] = {
    &ett_quic, &ett_pkt, &ett_frame, &ett_keylog, &ett_tls, &ett_ext, &ett_tp,
  };
  proto_quic = proto_register_protocol("QUIC IETF", "QUIC", "quic");
  proto_tls = proto_register_protocol("Transport Layer Security", "TLS",
                                      "tls");
  proto_register_field_array(proto_quic, hf, array_length(hf));
  proto_register_field_array(proto_tls, hf_tls, array_length(hf_tls));
  proto_register_subtree_array(ett, array_length(ett));
  quic_handle = register_dissector("quic", dissect_quic, proto_quic);
  g_cids = wmem_map_new_autoreset(wmem_epan_scope(), wmem_file_scope(),
                                  cid_hash, cid_equal);
  g_keylog = wmem_map_new_autoreset(wmem_epan_scope(), wmem_file_scope(),
                                    rnd_hash, rnd_equal);
  register_init_routine(quic_init);
}

void proto_reg_handoff_quic(void)
{
  heur_dissector_add("udp", dissect_quic_heur, "QUIC over UDP", "quic",
                     proto_quic, HEURISTIC_ENABLE);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The security of TS 33.401: milenage of TS 35.206, the key derivations
   of annex A, 128-EEA2 and 128-EIA2 of annex B. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/core_names.h>
#include "own_crypto.h"

#include "io_clownix.h"
#include "lte.h"

static EVP_CIPHER_CTX *g_ecb;
static EVP_CIPHER_CTX *g_ctr;
static EVP_MAC *g_cmac;

/* a cipher looked up once: its context, then keyed alone */
static EVP_CIPHER_CTX *ctx_of(EVP_CIPHER_CTX **c, const EVP_CIPHER *type)
{
  if (!*c)
    {
    *c = EVP_CIPHER_CTX_new();
    if ((!*c) || (!EVP_EncryptInit_ex(*c, type, NULL, NULL, NULL)) ||
        (!EVP_CIPHER_CTX_set_padding(*c, 0)))
      KOUT("ERROR %s %s: no cipher context of openssl", get_item_kind(),
           get_item_name());
    }
  return *c;
}

/* eea and eia of a pdu, bounded by their keystream */
static void sec_len(const char *what, int len)
{
  if ((len < 0) || (len > 8192))
    KOUT("ERROR %s %s: %s asked on a pdu of %d bytes, 8192 at most",
         get_item_kind(), get_item_name(), what, len);
}

static void aes128(uint8_t *key, uint8_t *in, uint8_t *out)
{
  EVP_CIPHER_CTX *c = ctx_of(&g_ecb, EVP_aes_128_ecb());
  int n = 0;
  if ((!EVP_EncryptInit_ex(c, NULL, NULL, key, NULL)) ||
      (!EVP_EncryptUpdate(c, out, &n, in, 16)) || (n != 16))
    KOUT("ERROR %s %s: the aes-128 of openssl failed", get_item_kind(),
         get_item_name());
}

static void xor16(uint8_t *a, uint8_t *b, uint8_t *out)
{
  int i;
  for (i = 0; i < 16; i++)
    out[i] = a[i] ^ b[i];
}

/* rotation left by r bits, r a multiple of 8 */
static void rot(uint8_t *in, int r, uint8_t *out)
{
  int i;
  for (i = 0; i < 16; i++)
    out[i] = in[(i + r / 8) % 16];
}

/* OUTk = E_K(rot(TEMP xor OPc, rk) xor ck) xor OPc */
static void out_k(uint8_t *k, uint8_t *opc, uint8_t *temp, int r, int c,
                  uint8_t *out)
{
  uint8_t t[16], u[16];
  xor16(temp, opc, t);
  rot(t, r, u);
  u[15] ^= (uint8_t) c;
  aes128(k, u, t);
  xor16(t, opc, out);
}

/* f1 f1* f2 f3 f4 f5 f5*, any output NULL is not computed */
void milenage(uint8_t *k, uint8_t *opc, uint8_t *rand, uint8_t *sqn,
              uint8_t *amf, uint8_t *mac_a, uint8_t *mac_s, uint8_t *res,
              uint8_t *ck, uint8_t *ik, uint8_t *ak, uint8_t *akstar)
{
  uint8_t temp[16], in1[16], t[16], u[16], out[16];
  xor16(rand, opc, t);
  aes128(k, t, temp);
  if (mac_a || mac_s)
    {
    memcpy(in1, sqn, 6);
    memcpy(in1 + 6, amf, 2);
    memcpy(in1 + 8, sqn, 6);
    memcpy(in1 + 14, amf, 2);
    xor16(in1, opc, t);
    rot(t, 64, u);
    xor16(u, temp, t);
    aes128(k, t, u);
    xor16(u, opc, out);
    if (mac_a)
      memcpy(mac_a, out, 8);
    if (mac_s)
      memcpy(mac_s, out + 8, 8);
    }
  if (res || ak)
    {
    out_k(k, opc, temp, 0, 1, out);
    if (res)
      memcpy(res, out + 8, 8);
    if (ak)
      memcpy(ak, out, 6);
    }
  if (ck)
    out_k(k, opc, temp, 32, 2, ck);
  if (ik)
    out_k(k, opc, temp, 64, 4, ik);
  if (akstar)
    {
    out_k(k, opc, temp, 96, 8, out);
    memcpy(akstar, out, 6);
    }
}

/* The aka of TS 33.102, the same for an lte and an nr: the 48 bits of its
   sequence number, the amf of a vector and that of a resynchronisation. */
#define SQN_DELTA 0x10000000ULL
static uint8_t g_amf[2] = { 0x80, 0x00 };
static uint8_t g_amf_resync[2] = { 0x00, 0x00 };
static uint8_t g_sqn_0[6];

static void sqn6(uint64_t sqn, uint8_t *d)
{
  int i;
  for (i = 5; i >= 0; i--, sqn >>= 8)
    d[i] = (uint8_t) sqn;
}

static uint64_t sqn_of(uint8_t *d)
{
  uint64_t v = 0;
  int i;
  for (i = 0; i < 6; i++)
    v = (v << 8) | d[i];
  return v;
}

/* the network: the next vector of the subscriber */
void aka_vector(t_ue *ue, t_emm *m, uint8_t *ck, uint8_t *ik)
{
  uint8_t sqn[6], ak[6];
  int i;
  for (i = 0; i < 16; i++)
    m->rand[i] = (uint8_t) rnd();
  m->sqn += 1;
  sqn6(m->sqn, sqn);
  milenage(ue->k, ue->opc, m->rand, sqn, g_amf, m->autn + 8, NULL, m->xres,
           ck, ik, ak, NULL);
  for (i = 0; i < 6; i++)
    m->autn[i] = sqn[i] ^ ak[i];
  memcpy(m->autn + 6, g_amf, 2);
}

/* the network: after a synchronisation failure the sqn of the usim, if its
   mac-s holds */
int aka_resync(t_ue *ue, t_emm *m, uint8_t *auts)
{
  uint8_t akstar[6], sqn[6], mac_s[8];
  int i;
  milenage(ue->k, ue->opc, m->rand, g_sqn_0, g_amf_resync, NULL, NULL, NULL,
           NULL, NULL, NULL, akstar);
  for (i = 0; i < 6; i++)
    sqn[i] = auts[i] ^ akstar[i];
  milenage(ue->k, ue->opc, m->rand, sqn, g_amf_resync, NULL, mac_s, NULL,
           NULL, NULL, NULL, NULL);
  if (memcmp(mac_s, auts + 6, 8))
    return -1;
  m->sqn = sqn_of(sqn);
  return 0;
}

/* the usim: 0 and its res, ck and ik when the autn is of its network, else
   the bytes of its failure, the cause and the auts, put in fail */
int aka_usim(int u, uint8_t *rand, uint8_t *autn, uint8_t *res, uint8_t *ck,
             uint8_t *ik, uint8_t *fail)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t *k = ue->usim_k_set ? ue->usim_k : ue->k;
  uint8_t sqn[6], xmac[8], ak[6], akstar[6];
  uint64_t s;
  int i;
  milenage(k, ue->opc, rand, g_sqn_0, g_amf, NULL, NULL, res, ck, ik, ak,
           akstar);
  for (i = 0; i < 6; i++)
    sqn[i] = autn[i] ^ ak[i];
  milenage(k, ue->opc, rand, sqn, autn + 6, xmac, NULL, NULL, NULL, NULL,
           NULL, NULL);
  if (memcmp(xmac, autn + 8, 8))
    {
    KERR("WARNING %s %s ue%d: authentication failed, the mac of the network "
         "is not that of its usim", get_item_kind(), get_item_name(), u);
    ev_add(ev_auth_fail, u, ue->cell, CAUSE_MAC_FAIL);
    fail[0] = CAUSE_MAC_FAIL;
    return 1;
    }
  s = sqn_of(sqn);
  if ((s <= ue->sqn) || (s > ue->sqn + SQN_DELTA))
    {
    ev_add(ev_auth_fail, u, ue->cell, CAUSE_SYNCH_FAIL);
    sqn6(ue->sqn, sqn);
    fail[0] = CAUSE_SYNCH_FAIL;
    fail[1] = 0x30;
    fail[2] = 14;
    for (i = 0; i < 6; i++)
      fail[3 + i] = sqn[i] ^ akstar[i];
    milenage(k, ue->opc, rand, sqn, g_amf_resync, NULL, fail + 9, NULL, NULL,
             NULL, NULL, NULL);
    return 17;
    }
  ue->sqn = s;
  return 0;
}

/* TS 33.220 B.2: HMAC-SHA-256 under 32 bytes of FC, then of each parameter
   and its length on 2 bytes: the bytes and how many, NULL after the last */
void kdf(const uint8_t *key, uint8_t *out, int fc, ...)
{
  uint8_t s[300];
  const uint8_t *p;
  unsigned int n = 1, m = 32;
  va_list ap;
  int l;
  s[0] = (uint8_t) fc;
  va_start(ap, fc);
  while ((p = va_arg(ap, const uint8_t *)) != NULL)
    {
    l = va_arg(ap, int);
    if (n + l + 2 > sizeof(s))
      KOUT("ERROR %s %s: a kdf of parameters too long", get_item_kind(),
           get_item_name());
    memcpy(s + n, p, l);
    put16(s + n + l, l);
    n += l + 2;
    }
  va_end(ap);
  if ((!HMAC(EVP_sha256(), key, 32, s, n, out, &m)) || (m != 32))
    KOUT("ERROR %s %s: its hmac-sha-256 failed", get_item_kind(),
         get_item_name());
}

/* TS 24.008 10.5.1.3: mcc digits 1 2, mcc 3 and none, the 2 digits of mnc */
void plmn_bytes(int mcc, int mnc, uint8_t *d)
{
  d[0] = (uint8_t) ((((mcc / 10) % 10) << 4) | (mcc / 100));
  d[1] = (uint8_t) (0xf0 | (mcc % 10));
  d[2] = (uint8_t) (((mnc % 10) << 4) | (mnc / 10));
}

/* A.2: KASME of CK || IK, the serving network and SQN xor AK */
void kasme_of(uint8_t *ck, uint8_t *ik, uint8_t *sqn_ak, int mcc, int mnc,
              uint8_t *out)
{
  uint8_t key[32], sn[3];
  memcpy(key, ck, 16);
  memcpy(key + 16, ik, 16);
  plmn_bytes(mcc, mnc, sn);
  kdf(key, out, 0x10, sn, 3, sqn_ak, 6, NULL);
}

/* type 1 nas-enc, 2 nas-int, 3 rrc-enc, 4 rrc-int, 5 up-enc; the 128 bits
   of least weight */
static void alg_key(uint8_t *k, int fc, int type, int alg, uint8_t *out)
{
  uint8_t t = (uint8_t) type, a = (uint8_t) alg, full[32];
  kdf(k, full, fc, &t, 1, &a, 1, NULL);
  memcpy(out, full + 16, 16);
}

/* A.7, A.8 of TS 33.501 */
void key_alg(uint8_t *k, int type, int alg, uint8_t *out)
{
  alg_key(k, 0x15, type, alg, out);
}

void nr_key_alg(uint8_t *k, int type, int alg, uint8_t *out)
{
  alg_key(k, 0x69, type, alg, out);
}

/* A.3: KeNB of the uplink nas count */
void kenb_of(uint8_t *kasme, uint32_t ul_count, uint8_t *out)
{
  uint8_t c[4];
  put32(c, ul_count);
  kdf(kasme, out, 0x11, c, 4, NULL);
}

/* A.5: KeNB* of the target cell, horizontal */
void kenb_star(uint8_t *kenb, int pci, int earfcn, uint8_t *out)
{
  uint8_t pc[2], ar[2];
  put16(pc, pci);
  put16(ar, earfcn);
  kdf(kenb, out, 0x13, pc, 2, ar, 2, NULL);
}

/* TS 33.401 E.2.4: S-KgNB of EN-DC, of KeNB and the SCG counter */
void skgnb_of(uint8_t *kenb, int count, uint8_t *out)
{
  uint8_t c[2];
  put16(c, count);
  kdf(kenb, out, 0x1C, c, 2, NULL);
}

/* RFC 4493 */
void cmac(uint8_t *key, uint8_t *d, int len, uint8_t *mac)
{
  OSSL_PARAM p[2];
  EVP_MAC_CTX *c;
  size_t n = 0;
  if (!g_cmac)
    g_cmac = EVP_MAC_fetch(NULL, "CMAC", NULL);
  if (!g_cmac)
    KOUT("ERROR %s %s: no cmac in openssl", get_item_kind(), get_item_name());
  c = EVP_MAC_CTX_new(g_cmac);
  p[0] = OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_CIPHER,
                                          "AES-128-CBC", 0);
  p[1] = OSSL_PARAM_construct_end();
  if ((!c) || (!EVP_MAC_init(c, key, 16, p)) ||
      (!EVP_MAC_update(c, d, len)) || (!EVP_MAC_final(c, mac, &n, 16)) ||
      (n != 16))
    KOUT("ERROR %s %s: its aes-cmac failed", get_item_kind(),
         get_item_name());
  EVP_MAC_CTX_free(c);
}

/* B.2.3: the 32 bits of the cmac of COUNT BEARER DIRECTION 0^26 M */
void eia2(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len, uint8_t *mac)
{
  uint8_t m[8 + 8192], full[16];
  sec_len("eia2", len);
  put32(m, count);
  m[4] = (uint8_t) (((bearer & 0x1f) << 3) | ((dir & 1) << 2));
  m[5] = m[6] = m[7] = 0;
  memcpy(m + 8, d, len);
  cmac(key, m, len + 8, full);
  memcpy(mac, full, 4);
}

/* B.1.3: aes-ctr from COUNT BEARER DIRECTION 0^26 0^64, in place */
void eea2(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len)
{
  EVP_CIPHER_CTX *c = ctx_of(&g_ctr, EVP_aes_128_ctr());
  uint8_t iv[16], out[8192 + 16];
  int n = 0, m = 0;
  sec_len("eea2", len);
  if (!len)
    return;
  memset(iv, 0, 16);
  put32(iv, count);
  iv[4] = (uint8_t) (((bearer & 0x1f) << 3) | ((dir & 1) << 2));
  if ((!EVP_EncryptInit_ex(c, NULL, NULL, key, iv)) ||
      (!EVP_EncryptUpdate(c, out, &n, d, len)) ||
      (!EVP_EncryptFinal_ex(c, out + n, &m)) || (n + m != len))
    KOUT("ERROR %s %s: the aes-128-ctr of eea2 failed", get_item_kind(),
         get_item_name());
  memcpy(d, out, len);
}

/* SNOW 3G, TS 35.216: its S1 and S2 of a byte of most weight, its MULalpha
   and DIValpha, built once */
static uint32_t g_s1[256], g_s2[256], g_mula[256], g_diva[256];

/* the product in GF(2^8) of a polynomial p, its top bit 0x100 */
static uint8_t gmul(uint8_t a, uint8_t b, int p)
{
  int r = 0, x = a;
  while (b)
    {
    if (b & 1)
      r ^= x;
    x <<= 1;
    if (x & 0x100)
      x ^= p;
    b >>= 1;
    }
  return (uint8_t) r;
}

static uint8_t gpow(uint8_t a, int e, int p)
{
  uint8_t r = 1;
  while (e--)
    r = gmul(r, a, p);
  return r;
}

static uint32_t bytes4(int a, int b, int c, int d)
{
  return ((uint32_t) a << 24) | ((uint32_t) b << 16) | ((uint32_t) c << 8) |
         (uint32_t) d;
}

/* x times the powers of 2 */
static uint32_t snow_alpha(uint8_t x, int a, int b, int c, int d)
{
  return bytes4(gmul(x, gpow(2, a, 0x1a9), 0x1a9),
                gmul(x, gpow(2, b, 0x1a9), 0x1a9),
                gmul(x, gpow(2, c, 0x1a9), 0x1a9),
                gmul(x, gpow(2, d, 0x1a9), 0x1a9));
}

static void snow_tables(void)
{
  static const int g49[9] = { 1, 9, 13, 15, 33, 41, 45, 47, 49 };
  int x, i, inv, r, q, m;
  if (g_s1[0])
    return;
  for (x = 0; x < 256; x++)
    {
    inv = x ? gpow((uint8_t) x, 254, 0x11b) : 0;
    r = inv ^ 0x63;
    for (i = 1; i < 5; i++)
      r ^= ((inv << i) | (inv >> (8 - i))) & 0xff;
    for (i = 0, q = 0x25; i < 9; i++)
      q ^= gpow((uint8_t) x, g49[i], 0x169);
    m = gmul((uint8_t) r, 2, 0x11b);
    g_s1[x] = bytes4(m, m ^ r, r, r);
    m = gmul((uint8_t) q, 2, 0x169);
    g_s2[x] = bytes4(m, m ^ q, q, q);
    g_mula[x] = snow_alpha((uint8_t) x, 23, 245, 48, 239);
    g_diva[x] = snow_alpha((uint8_t) x, 16, 39, 6, 64);
    }
}

static uint32_t rot32(uint32_t a, int k)
{
  return (a << k) | (a >> (32 - k));
}

static uint32_t snow_s(uint32_t w, const uint32_t *t)
{
  return t[w >> 24] ^ rot32(t[(w >> 16) & 0xff], 24) ^
         rot32(t[(w >> 8) & 0xff], 16) ^ rot32(t[w & 0xff], 8);
}

/* the 16 cells of an lfsr, the first at at */
#define CELL(z, i) ((z)->s[((z)->at + (i)) & 15])

typedef struct t_snow
{
  uint32_t s[16];
  int at;
  uint32_t r1, r2, r3;
} t_snow;

static uint32_t snow_fsm(t_snow *z)
{
  uint32_t f = (CELL(z, 15) + z->r1) ^ z->r2;
  uint32_t r = z->r2 + (z->r3 ^ CELL(z, 5));
  z->r3 = snow_s(z->r2, g_s2);
  z->r2 = snow_s(z->r1, g_s1);
  z->r1 = r;
  return f;
}

static void snow_lfsr(t_snow *z, uint32_t f)
{
  uint32_t s0 = CELL(z, 0), s11 = CELL(z, 11);
  CELL(z, 0) = (s0 << 8) ^ g_mula[s0 >> 24] ^ CELL(z, 2) ^ (s11 >> 8) ^
               g_diva[s11 & 0xff] ^ f;
  z->at++;
}

/* the keystream of key and iv, iv[0] the word of most weight */
static void snow_keystream(uint8_t *key, uint32_t *iv, uint32_t *out, int n)
{
  t_snow z;
  uint32_t k;
  int i;
  snow_tables();
  memset(&z, 0, sizeof(z));
  for (i = 0; i < 4; i++)
    {
    k = get32(key + 12 - 4 * i);
    z.s[i] = z.s[i + 8] = ~k;
    z.s[i + 4] = z.s[i + 12] = k;
    }
  z.s[15] ^= iv[0];
  z.s[12] ^= iv[1];
  z.s[10] ^= iv[2];
  z.s[9] ^= iv[3];
  for (i = 0; i < 32; i++)
    snow_lfsr(&z, snow_fsm(&z));
  snow_fsm(&z);
  snow_lfsr(&z, 0);
  for (i = 0; i < n; i++)
    {
    out[i] = snow_fsm(&z) ^ CELL(&z, 0);
    snow_lfsr(&z, 0);
    }
}

/* the product in GF(2^64), x^64 + x^4 + x^3 + x + 1 */
static uint64_t gmul64(uint64_t v, uint64_t f)
{
  uint64_t r = 0;
  int i;
  for (i = 0; i < 64; i++)
    {
    if (f & 1)
      r ^= v;
    v = (v << 1) ^ ((v >> 63) ? 0x1b : 0);
    f >>= 1;
    }
  return r;
}

/* ZUC, TS 35.222 */
static const uint8_t g_zs0[256] = {
  0x3e, 0x72, 0x5b, 0x47, 0xca, 0xe0, 0x00, 0x33, 0x04, 0xd1, 0x54, 0x98, 0x09, 0xb9, 0x6d, 0xcb,
  0x7b, 0x1b, 0xf9, 0x32, 0xaf, 0x9d, 0x6a, 0xa5, 0xb8, 0x2d, 0xfc, 0x1d, 0x08, 0x53, 0x03, 0x90,
  0x4d, 0x4e, 0x84, 0x99, 0xe4, 0xce, 0xd9, 0x91, 0xdd, 0xb6, 0x85, 0x48, 0x8b, 0x29, 0x6e, 0xac,
  0xcd, 0xc1, 0xf8, 0x1e, 0x73, 0x43, 0x69, 0xc6, 0xb5, 0xbd, 0xfd, 0x39, 0x63, 0x20, 0xd4, 0x38,
  0x76, 0x7d, 0xb2, 0xa7, 0xcf, 0xed, 0x57, 0xc5, 0xf3, 0x2c, 0xbb, 0x14, 0x21, 0x06, 0x55, 0x9b,
  0xe3, 0xef, 0x5e, 0x31, 0x4f, 0x7f, 0x5a, 0xa4, 0x0d, 0x82, 0x51, 0x49, 0x5f, 0xba, 0x58, 0x1c,
  0x4a, 0x16, 0xd5, 0x17, 0xa8, 0x92, 0x24, 0x1f, 0x8c, 0xff, 0xd8, 0xae, 0x2e, 0x01, 0xd3, 0xad,
  0x3b, 0x4b, 0xda, 0x46, 0xeb, 0xc9, 0xde, 0x9a, 0x8f, 0x87, 0xd7, 0x3a, 0x80, 0x6f, 0x2f, 0xc8,
  0xb1, 0xb4, 0x37, 0xf7, 0x0a, 0x22, 0x13, 0x28, 0x7c, 0xcc, 0x3c, 0x89, 0xc7, 0xc3, 0x96, 0x56,
  0x07, 0xbf, 0x7e, 0xf0, 0x0b, 0x2b, 0x97, 0x52, 0x35, 0x41, 0x79, 0x61, 0xa6, 0x4c, 0x10, 0xfe,
  0xbc, 0x26, 0x95, 0x88, 0x8a, 0xb0, 0xa3, 0xfb, 0xc0, 0x18, 0x94, 0xf2, 0xe1, 0xe5, 0xe9, 0x5d,
  0xd0, 0xdc, 0x11, 0x66, 0x64, 0x5c, 0xec, 0x59, 0x42, 0x75, 0x12, 0xf5, 0x74, 0x9c, 0xaa, 0x23,
  0x0e, 0x86, 0xab, 0xbe, 0x2a, 0x02, 0xe7, 0x67, 0xe6, 0x44, 0xa2, 0x6c, 0xc2, 0x93, 0x9f, 0xf1,
  0xf6, 0xfa, 0x36, 0xd2, 0x50, 0x68, 0x9e, 0x62, 0x71, 0x15, 0x3d, 0xd6, 0x40, 0xc4, 0xe2, 0x0f,
  0x8e, 0x83, 0x77, 0x6b, 0x25, 0x05, 0x3f, 0x0c, 0x30, 0xea, 0x70, 0xb7, 0xa1, 0xe8, 0xa9, 0x65,
  0x8d, 0x27, 0x1a, 0xdb, 0x81, 0xb3, 0xa0, 0xf4, 0x45, 0x7a, 0x19, 0xdf, 0xee, 0x78, 0x34, 0x60,
};

static const uint8_t g_zs1[256] = {
  0x55, 0xc2, 0x63, 0x71, 0x3b, 0xc8, 0x47, 0x86, 0x9f, 0x3c, 0xda, 0x5b, 0x29, 0xaa, 0xfd, 0x77,
  0x8c, 0xc5, 0x94, 0x0c, 0xa6, 0x1a, 0x13, 0x00, 0xe3, 0xa8, 0x16, 0x72, 0x40, 0xf9, 0xf8, 0x42,
  0x44, 0x26, 0x68, 0x96, 0x81, 0xd9, 0x45, 0x3e, 0x10, 0x76, 0xc6, 0xa7, 0x8b, 0x39, 0x43, 0xe1,
  0x3a, 0xb5, 0x56, 0x2a, 0xc0, 0x6d, 0xb3, 0x05, 0x22, 0x66, 0xbf, 0xdc, 0x0b, 0xfa, 0x62, 0x48,
  0xdd, 0x20, 0x11, 0x06, 0x36, 0xc9, 0xc1, 0xcf, 0xf6, 0x27, 0x52, 0xbb, 0x69, 0xf5, 0xd4, 0x87,
  0x7f, 0x84, 0x4c, 0xd2, 0x9c, 0x57, 0xa4, 0xbc, 0x4f, 0x9a, 0xdf, 0xfe, 0xd6, 0x8d, 0x7a, 0xeb,
  0x2b, 0x53, 0xd8, 0x5c, 0xa1, 0x14, 0x17, 0xfb, 0x23, 0xd5, 0x7d, 0x30, 0x67, 0x73, 0x08, 0x09,
  0xee, 0xb7, 0x70, 0x3f, 0x61, 0xb2, 0x19, 0x8e, 0x4e, 0xe5, 0x4b, 0x93, 0x8f, 0x5d, 0xdb, 0xa9,
  0xad, 0xf1, 0xae, 0x2e, 0xcb, 0x0d, 0xfc, 0xf4, 0x2d, 0x46, 0x6e, 0x1d, 0x97, 0xe8, 0xd1, 0xe9,
  0x4d, 0x37, 0xa5, 0x75, 0x5e, 0x83, 0x9e, 0xab, 0x82, 0x9d, 0xb9, 0x1c, 0xe0, 0xcd, 0x49, 0x89,
  0x01, 0xb6, 0xbd, 0x58, 0x24, 0xa2, 0x5f, 0x38, 0x78, 0x99, 0x15, 0x90, 0x50, 0xb8, 0x95, 0xe4,
  0xd0, 0x91, 0xc7, 0xce, 0xed, 0x0f, 0xb4, 0x6f, 0xa0, 0xcc, 0xf0, 0x02, 0x4a, 0x79, 0xc3, 0xde,
  0xa3, 0xef, 0xea, 0x51, 0xe6, 0x6b, 0x18, 0xec, 0x1b, 0x2c, 0x80, 0xf7, 0x74, 0xe7, 0xff, 0x21,
  0x5a, 0x6a, 0x54, 0x1e, 0x41, 0x31, 0x92, 0x35, 0xc4, 0x33, 0x07, 0x0a, 0xba, 0x7e, 0x0e, 0x34,
  0x88, 0xb1, 0x98, 0x7c, 0xf3, 0x3d, 0x60, 0x6c, 0x7b, 0xca, 0xd3, 0x1f, 0x32, 0x65, 0x04, 0x28,
  0x64, 0xbe, 0x85, 0x9b, 0x2f, 0x59, 0x8a, 0xd7, 0xb0, 0x25, 0xac, 0xaf, 0x12, 0x03, 0xe2, 0xf2,
};

static const uint16_t g_zd[16] = { 0x44d7, 0x26bc, 0x626b, 0x135e, 0x5789, 0x35e2, 0x7135, 0x09af, 0x4d78, 0x2f13, 0x6bc4, 0x1af1, 0x5e26, 0x3c4d, 0x789a, 0x47ac };

typedef struct t_zuc
{
  uint32_t s[16];
  int at;
  uint32_t r1, r2, x[4];
} t_zuc;

static uint32_t zuc_sbox(uint32_t x)
{
  return ((uint32_t) g_zs0[x >> 24] << 24) |
         ((uint32_t) g_zs1[(x >> 16) & 0xff] << 16) |
         ((uint32_t) g_zs0[(x >> 8) & 0xff] << 8) | g_zs1[x & 0xff];
}

static void zuc_bits(t_zuc *z)
{
  z->x[0] = ((CELL(z, 15) & 0x7fff8000) << 1) | (CELL(z, 14) & 0xffff);
  z->x[1] = ((CELL(z, 11) & 0xffff) << 16) | (CELL(z, 9) >> 15);
  z->x[2] = ((CELL(z, 7) & 0xffff) << 16) | (CELL(z, 5) >> 15);
  z->x[3] = ((CELL(z, 2) & 0xffff) << 16) | (CELL(z, 0) >> 15);
}

static uint32_t zuc_f(t_zuc *z)
{
  uint32_t w = (z->x[0] ^ z->r1) + z->r2, w1 = z->r1 + z->x[1];
  uint32_t w2 = z->r2 ^ z->x[2], u = (w1 << 16) | (w2 >> 16);
  uint32_t v = (w2 << 16) | (w1 >> 16);
  z->r1 = zuc_sbox(u ^ rot32(u, 2) ^ rot32(u, 10) ^ rot32(u, 18) ^
                   rot32(u, 24));
  z->r2 = zuc_sbox(v ^ rot32(v, 8) ^ rot32(v, 14) ^ rot32(v, 22) ^
                   rot32(v, 30));
  return w;
}

/* the sum mod 2^31 - 1 in 64 bits, reduced once */
static void zuc_lfsr(t_zuc *z, uint32_t u)
{
  uint64_t v = CELL(z, 0) * 257ULL + ((uint64_t) CELL(z, 4) << 20) +
               ((uint64_t) CELL(z, 10) << 21) +
               ((uint64_t) CELL(z, 13) << 17) +
               ((uint64_t) CELL(z, 15) << 15) + u;
  v = (v & 0x7fffffff) + (v >> 31);
  v = (v & 0x7fffffff) + (v >> 31);
  CELL(z, 0) = v ? (uint32_t) v : 0x7fffffff;
  z->at++;
}

static void zuc_keystream(uint8_t *key, uint8_t *iv, uint32_t *out, int n)
{
  t_zuc z;
  int i;
  for (i = 0; i < 16; i++)
    z.s[i] = ((uint32_t) key[i] << 23) | ((uint32_t) g_zd[i] << 8) | iv[i];
  z.at = z.r1 = z.r2 = 0;
  for (i = 0; i < 32; i++)
    {
    zuc_bits(&z);
    zuc_lfsr(&z, zuc_f(&z) >> 1);
    }
  zuc_bits(&z);
  zuc_f(&z);
  zuc_lfsr(&z, 0);
  for (i = 0; i < n; i++)
    {
    zuc_bits(&z);
    out[i] = zuc_f(&z) ^ z.x[3];
    zuc_lfsr(&z, 0);
    }
}

/* the 32 bits of the keystream from bit i */
static uint32_t zword(uint32_t *k, int i)
{
  int w = i / 32, b = i % 32;
  return b ? (k[w] << b) | (k[w + 1] >> (32 - b)) : k[w];
}

/* the keystream words xored with d, in place */
static void xor_ks(uint32_t *ks, uint8_t *d, int len)
{
  int i;
  for (i = 0; i + 4 <= len; i += 4)
    put32(d + i, get32(d + i) ^ ks[i / 4]);
  for (; i < len; i++)
    d[i] ^= (uint8_t) (ks[i / 4] >> (24 - 8 * (i % 4)));
}

/* 128-EEA1, TS 33.401 B.1.2: UEA2 of TS 35.215, in place */
void eea1(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len)
{
  uint32_t iv[4], ks[2048 + 1];
  sec_len("eea1", len);
  iv[0] = (uint32_t) (((bearer & 0x1f) << 27) | ((dir & 1) << 26));
  iv[1] = count;
  iv[2] = iv[0];
  iv[3] = count;
  snow_keystream(key, iv, ks, (len + 3) / 4);
  xor_ks(ks, d, len);
}

/* 128-EIA1, TS 33.401 B.2.2: UIA2 of TS 35.215, FRESH the bearer */
void eia1(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len, uint8_t *mac)
{
  uint32_t iv[4], z[5], fresh = (uint32_t) (bearer & 0x1f) << 27;
  uint64_t p, q, e = 0, b;
  int i, j;
  iv[0] = fresh ^ ((uint32_t) (dir & 1) << 15);
  iv[1] = count ^ ((uint32_t) (dir & 1) << 31);
  iv[2] = fresh;
  iv[3] = count;
  snow_keystream(key, iv, z, 5);
  p = ((uint64_t) z[0] << 32) | z[1];
  q = ((uint64_t) z[2] << 32) | z[3];
  for (i = 0; i < len; i += 8)
    {
    for (j = 0, b = 0; j < 8; j++)
      b = (b << 8) | ((i + j < len) ? d[i + j] : 0);
    e = gmul64(e ^ b, p);
    }
  e = gmul64(e ^ ((uint64_t) len * 8), q);
  put32(mac, (uint32_t) (e >> 32) ^ z[4]);
}

/* 128-EEA3, TS 35.221, in place */
void eea3(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len)
{
  uint8_t iv[16];
  uint32_t ks[2048 + 1];
  sec_len("eea3", len);
  memset(iv, 0, 16);
  put32(iv, count);
  iv[4] = (uint8_t) (((bearer & 0x1f) << 3) | ((dir & 1) << 2));
  memcpy(iv + 8, iv, 8);
  zuc_keystream(key, iv, ks, (len + 3) / 4);
  xor_ks(ks, d, len);
}

/* 128-EIA3, TS 35.221 */
void eia3(uint8_t *key, uint32_t count, int bearer, int dir, uint8_t *d,
          int len, uint8_t *mac)
{
  uint8_t iv[16];
  uint32_t ks[2048 + 3], t = 0;
  int i, nb = len * 8, l = (nb + 31) / 32 + 2;
  sec_len("eia3", len);
  memset(iv, 0, 16);
  put32(iv, count);
  iv[4] = (uint8_t) ((bearer & 0x1f) << 3);
  memcpy(iv + 8, iv, 8);
  iv[8] ^= (uint8_t) ((dir & 1) << 7);
  iv[14] ^= (uint8_t) ((dir & 1) << 7);
  zuc_keystream(key, iv, ks, l);
  for (i = 0; i < nb; i++)
    if (d[i / 8] & (0x80 >> (i % 8)))
      t ^= zword(ks, i);
  t ^= zword(ks, nb);
  put32(mac, t ^ ks[l - 1]);
}

/* the integrity of a cipher: its family, eia2 under eea0 */
int eia_of(int eea)
{
  return eea ? eea : 2;
}

/* the cipher eea 1, 2 or 3 in place, 0 none */
void eea(int alg, uint8_t *key, uint32_t count, int bearer, int dir,
         uint8_t *d, int len)
{
  if (alg == 1)
    eea1(key, count, bearer, dir, d, len);
  else if (alg == 2)
    eea2(key, count, bearer, dir, d, len);
  else if (alg == 3)
    eea3(key, count, bearer, dir, d, len);
}

/* the mac of the integrity eia 1, 2 or 3 */
void eia(int alg, uint8_t *key, uint32_t count, int bearer, int dir,
         uint8_t *d, int len, uint8_t *mac)
{
  if (alg == 1)
    eia1(key, count, bearer, dir, d, len, mac);
  else if (alg == 3)
    eia3(key, count, bearer, dir, d, len, mac);
  else
    eia2(key, count, bearer, dir, d, len, mac);
}

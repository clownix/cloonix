/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The keys of TS 33.501 annex A from the CK and IK of Milenage: KAUSF,
   RES*, HXRES*, KSEAF, KAMF, the keys of the algorithms, KgNB, KgNB*;
   the SUCI of annex C, the MSIN concealed by ECIES, profile A on X25519,
   profile B on secp256r1, the keys of the home network those of the test
   data of C.4. NEA2 and NIA2 are the EEA2 and EIA2 of the lte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <openssl/ec.h>
#include <openssl/bn.h>
#include <openssl/obj_mac.h>

#include "io_clownix.h"
#include "lte.h"

/* TS 33.501 C.4.3 and C.4.4 */
static const uint8_t g_hn_priv_a[32] = {
  0xc5, 0x3c, 0x22, 0x20, 0x8b, 0x61, 0x86, 0x0b, 0x06, 0xc6, 0x2e, 0x54,
  0x06, 0xa7, 0xb3, 0x30, 0xc2, 0xb5, 0x77, 0xaa, 0x55, 0x58, 0x98, 0x15,
  0x10, 0xd1, 0x28, 0x24, 0x7d, 0x38, 0xbd, 0x1d };
static const uint8_t g_hn_pub_a[32] = {
  0x5a, 0x8d, 0x38, 0x86, 0x48, 0x20, 0x19, 0x7c, 0x33, 0x94, 0xb9, 0x26,
  0x13, 0xb2, 0x0b, 0x91, 0x63, 0x3c, 0xbd, 0x89, 0x71, 0x19, 0x27, 0x3b,
  0xf8, 0xe4, 0xa6, 0xf4, 0xee, 0xc0, 0xa6, 0x50 };
static const uint8_t g_hn_priv_b[32] = {
  0xf1, 0xab, 0x10, 0x74, 0x47, 0x7e, 0xbc, 0xc7, 0xf5, 0x54, 0xea, 0x1c,
  0x5f, 0xc3, 0x68, 0xb1, 0x61, 0x67, 0x30, 0x15, 0x5e, 0x00, 0x41, 0xac,
  0x44, 0x7d, 0x63, 0x01, 0x97, 0x5f, 0xec, 0xda };
static const uint8_t g_hn_pub_b[33] = {
  0x02, 0x72, 0xda, 0x71, 0x97, 0x62, 0x34, 0xce, 0x83, 0x3a, 0x69, 0x07,
  0x42, 0x58, 0x67, 0xb8, 0x2e, 0x07, 0x4d, 0x44, 0xef, 0x90, 0x7d, 0xfb,
  0x4b, 0x3e, 0x21, 0xc1, 0xc2, 0x25, 0x6e, 0xbc, 0xd1 };

static void bad(const char *what)
{
  KOUT("ERROR %s %s: %s of openssl failed", get_item_kind(), get_item_name(),
       what);
}

static void nr_sn_name(char *s, int len)
{
  snprintf(s, len, "5G:mnc%03d.mcc%03d.3gppnetwork.org", g_lte.mnc,
           g_lte.mcc);
}

/* A.2: KAUSF of CK || IK, the serving network name, SQN xor AK */
void nr_kausf(uint8_t *ck, uint8_t *ik, uint8_t *sqn_ak, uint8_t *out)
{
  uint8_t sn[64], k[32];
  nr_sn_name((char *) sn, sizeof(sn));
  memcpy(k, ck, 16);
  memcpy(k + 16, ik, 16);
  kdf(k, out, 0x6a, sn, (int) strlen((char *) sn), sqn_ak, 6, NULL);
}

/* A.4: RES* or XRES*, the last 16 bytes */
void nr_res_star(uint8_t *ck, uint8_t *ik, uint8_t *rand, uint8_t *res,
                 uint8_t *out)
{
  uint8_t sn[64], k[32], full[32];
  nr_sn_name((char *) sn, sizeof(sn));
  memcpy(k, ck, 16);
  memcpy(k + 16, ik, 16);
  kdf(k, full, 0x6b, sn, (int) strlen((char *) sn), rand, 16, res, 8, NULL);
  memcpy(out, full + 16, 16);
}

/* A.5: HRES* or HXRES*, the last 16 bytes of SHA-256 of RAND || RES* */
void nr_hres_star(uint8_t *rand, uint8_t *res_star, uint8_t *out)
{
  uint8_t m[32], h[32];
  memcpy(m, rand, 16);
  memcpy(m + 16, res_star, 16);
  SHA256(m, 32, h);
  memcpy(out, h + 16, 16);
}

/* A.6 */
void nr_kseaf(uint8_t *kausf, uint8_t *out)
{
  uint8_t sn[64];
  nr_sn_name((char *) sn, sizeof(sn));
  kdf(kausf, out, 0x6c, sn, (int) strlen((char *) sn), NULL);
}

/* A.7: the digits of the supi, an ABBA of 0x0000 */
void nr_kamf(uint8_t *kseaf, char *supi, uint8_t *out)
{
  static const uint8_t abba[2] = { 0, 0 };
  kdf(kseaf, out, 0x6d, supi, (int) strlen(supi), abba, 2, NULL);
}

/* A.9: KgNB of the uplink nas count, the 3gpp access */
void nr_kgnb_of(uint8_t *kamf, uint32_t ul_count, uint8_t *out)
{
  uint8_t c[4], a = 1;
  put32(c, ul_count);
  kdf(kamf, out, 0x6e, c, 4, &a, 1, NULL);
}

/* A.11: KgNB* of the pci and the nr-arfcn of the target */
void nr_kgnb_star(uint8_t *kgnb, int pci, int arfcn, uint8_t *out)
{
  uint8_t pc[2], ar[3];
  put16(pc, pci);
  ar[0] = (uint8_t) (arfcn >> 16);
  put16(ar + 1, arfcn);
  kdf(kgnb, out, 0x70, pc, 2, ar, 3, NULL);
}

/* X25519 of priv and the public key of the peer; its own public key */
static void x25519(const uint8_t *priv, const uint8_t *peer, uint8_t *z,
                   uint8_t *pub)
{
  EVP_PKEY *k, *p;
  EVP_PKEY_CTX *c;
  size_t n = 32;
  k = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, priv, 32);
  p = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, peer, 32);
  if ((!k) || (!p) || (!(c = EVP_PKEY_CTX_new(k, NULL))))
    bad("an x25519 key");
  if (pub && (EVP_PKEY_get_raw_public_key(k, pub, &n) != 1))
    bad("an x25519 public key");
  n = 32;
  if ((EVP_PKEY_derive_init(c) != 1) || (EVP_PKEY_derive_set_peer(c, p) != 1)
      || (EVP_PKEY_derive(c, z, &n) != 1) || (n != 32))
    bad("an x25519 derivation");
  EVP_PKEY_CTX_free(c);
  EVP_PKEY_free(p);
  EVP_PKEY_free(k);
}

/* ECDH of secp256r1: the x of priv times the point of the peer, its own
   public key compressed; -1 a point not of the curve */
static int p256(const uint8_t *priv, const uint8_t *peer, uint8_t *z,
                uint8_t *pub)
{
  EC_GROUP *g = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
  EC_POINT *q = g ? EC_POINT_new(g) : NULL, *r = g ? EC_POINT_new(g) : NULL;
  BIGNUM *d = BN_bin2bn(priv, 32, NULL), *x = BN_new();
  BN_CTX *bc = BN_CTX_new();
  int ok = -1;
  if ((!g) || (!q) || (!r) || (!d) || (!x) || (!bc))
    bad("a secp256r1 context");
  if (EC_POINT_oct2point(g, q, peer, 33, bc) == 1)
    {
    if ((EC_POINT_mul(g, r, NULL, q, d, bc) != 1) ||
        (EC_POINT_get_affine_coordinates(g, r, x, NULL, bc) != 1) ||
        (BN_bn2binpad(x, z, 32) != 32))
      bad("a secp256r1 derivation");
    if (pub && ((EC_POINT_mul(g, r, d, NULL, NULL, bc) != 1) ||
                (EC_POINT_point2oct(g, r, POINT_CONVERSION_COMPRESSED, pub,
                                    33, bc) != 33)))
      bad("a secp256r1 public key");
    ok = 0;
    }
  BN_CTX_free(bc);
  BN_free(x);
  BN_free(d);
  EC_POINT_free(r);
  EC_POINT_free(q);
  EC_GROUP_free(g);
  return ok;
}

/* ANSI X9.63 of SHA-256, the shared info the public key of the ue: the
   encryption key, the initial counter block, the mac key */
static void x963(uint8_t *z, uint8_t *info, int ilen, uint8_t *ek,
                 uint8_t *icb, uint8_t *mk)
{
  uint8_t in[32 + 4 + 33], out[64];
  int i;
  for (i = 0; i < 2; i++)
    {
    memcpy(in, z, 32);
    put32(in + 32, (uint32_t) (i + 1));
    memcpy(in + 36, info, ilen);
    SHA256(in, 36 + ilen, out + 32 * i);
    }
  memcpy(ek, out, 16);
  memcpy(icb, out + 16, 16);
  memcpy(mk, out + 32, 32);
}

static void ctr(uint8_t *ek, uint8_t *icb, uint8_t *in, int len, uint8_t *out)
{
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  int n = 0;
  if ((!c) || (EVP_EncryptInit_ex(c, EVP_aes_128_ctr(), NULL, ek, icb) != 1)
      || (EVP_EncryptUpdate(c, out, &n, in, len) != 1) || (n != len))
    bad("the aes-128-ctr of the suci");
  EVP_CIPHER_CTX_free(c);
}

static void tag8(uint8_t *mk, uint8_t *ct, int len, uint8_t *tag)
{
  uint8_t full[32];
  unsigned int n = 32;
  if ((!HMAC(EVP_sha256(), mk, 32, ct, len, full, &n)) || (n != 32))
    bad("the hmac of the suci");
  memcpy(tag, full, 8);
}

/* the output of scheme 1 or 2 for the msin bcd of mlen bytes, with the
   ephemeral private key eph: its public key, the msin ciphered, the tag;
   its length */
int nr_suci_conceal(int scheme, uint8_t *eph, uint8_t *msin, int mlen,
                    uint8_t *out)
{
  uint8_t z[32], ek[16], icb[16], mk[32];
  int pl = (scheme == 1) ? 32 : 33;
  if (scheme == 1)
    x25519(eph, g_hn_pub_a, z, out);
  else if (p256(eph, g_hn_pub_b, z, out))
    bad("the home network key of profile b");
  x963(z, out, pl, ek, icb, mk);
  ctr(ek, icb, msin, mlen, out + pl);
  tag8(mk, out + pl, mlen, out + pl + mlen);
  return pl + mlen + 8;
}

/* the udm: the msin bcd of a scheme output, its length; -1 a tag that
   fails or an output too short */
int nr_suci_reveal(int scheme, uint8_t *in, int len, uint8_t *msin)
{
  uint8_t z[32], ek[16], icb[16], mk[32], tag[8];
  int pl = (scheme == 1) ? 32 : 33, mlen = len - pl - 8;
  if ((mlen < 1) || (mlen > 16))
    return -1;
  if (scheme == 1)
    x25519(g_hn_priv_a, in, z, NULL);
  else if (p256(g_hn_priv_b, in, z, NULL))
    return -1;
  x963(z, in, pl, ek, icb, mk);
  tag8(mk, in + pl, mlen, tag);
  if (memcmp(tag, in + pl + mlen, 8))
    return -1;
  ctr(ek, icb, in + pl, mlen, msin);
  return mlen;
}

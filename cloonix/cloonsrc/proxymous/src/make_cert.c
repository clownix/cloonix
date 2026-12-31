/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The certificate of a machine, signed by itself: for make_cloonix_cert, no
   openssl program is asked of the host. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/x509v3.h>

#include "glob_common.h"
#include "make_cert.h"

/* no longer than what a browser takes */
#define CERT_DAYS 398

static int add_ext(X509 *x, int nid, const char *val)
{
  X509V3_CTX ctx;
  X509_EXTENSION *e;
  int ok;
  X509V3_set_ctx(&ctx, x, x, NULL, NULL, 0);
  e = X509V3_EXT_conf_nid(NULL, &ctx, nid, val);
  ok = e && X509_add_ext(x, e, -1);
  X509_EXTENSION_free(e);
  return ok;
}

static int pem_write(const char *path, int mode, X509 *x, EVP_PKEY *k)
{
  FILE *f = fopen(path, "w");
  int ok;
  if (!f)
    return 0;
  ok = (!fchmod(fileno(f), mode)) &&
       (x ? PEM_write_X509(f, x) :
            PEM_write_PrivateKey(f, k, NULL, NULL, 0, NULL, NULL));
  return (!fclose(f)) && ok;
}

/* 0 when cert and key are written; san as "IP:127.0.0.1,DNS:localhost" */
int make_cert(const char *cert, const char *key, const char *cn,
              const char *san)
{
  EVP_PKEY *k = EVP_RSA_gen(2048);
  X509 *x = X509_new();
  X509_NAME *name = x ? X509_get_subject_name(x) : NULL;
  long serial = 0;
  int ok = k && x && (RAND_bytes((unsigned char *) &serial, 4) == 1) &&
    X509_set_version(x, 2) &&
    ASN1_INTEGER_set(X509_get_serialNumber(x), serial) &&
    X509_gmtime_adj(X509_getm_notBefore(x), -3600) &&
    X509_time_adj_ex(X509_getm_notAfter(x), CERT_DAYS, 0, NULL) &&
    X509_set_pubkey(x, k) &&
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_UTF8,
                               (const unsigned char *) cn, -1, -1, 0) &&
    X509_set_issuer_name(x, name) &&
    add_ext(x, NID_subject_alt_name, san) &&
    add_ext(x, NID_basic_constraints, "critical,CA:FALSE") &&
    add_ext(x, NID_key_usage, "critical,digitalSignature,keyEncipherment") &&
    add_ext(x, NID_ext_key_usage, "serverAuth") &&
    X509_sign(x, k, EVP_sha256()) &&
    pem_write(key, 0600, NULL, k) && pem_write(cert, 0644, x, NULL);
  if (!ok)
    KERR("ERROR no certificate %s for %s, %s", cert, cn, san);
  X509_free(x);
  EVP_PKEY_free(k);
  return ok ? 0 : 1;
}

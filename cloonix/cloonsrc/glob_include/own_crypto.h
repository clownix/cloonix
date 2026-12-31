/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* In one file of each program that uses openssl: before any use of it, not
   the openssl.cnf of the host. */
#include <openssl/crypto.h>
__attribute__((constructor)) static void crypto_of_its_own(void)
{
  OPENSSL_init_crypto(OPENSSL_INIT_NO_LOAD_CONFIG, NULL);
}

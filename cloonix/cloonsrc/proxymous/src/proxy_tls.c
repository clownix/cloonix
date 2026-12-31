/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* TLS termination for the https web port and the doors port. OpenSSL */
/* never touches a descriptor: a pair of memory BIOs. */
/* peer -> [rbio] -> SSL_read  -> plaintext -> unix socket -> box */
/* peer <- [wbio] <- SSL_write <- plaintext <- unix socket <- box */
/* After every operation wbio is emptied towards the peer. Plaintext from */
/* the box before the handshake ends is held. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <openssl/ssl.h>
#include <openssl/err.h>
#include "own_crypto.h"

#include "io_clownix.h"
#include "make_cert.h"
#include "proxy_tls.h"

char *get_net_name(void);

#define TLS_CHUNK       16384
#define TLS_MAX_PENDING (4 * 1024 * 1024)

typedef struct t_tls_conn
{
  SSL  *ssl;
  BIO  *rbio;
  BIO  *wbio;
  char *pending;        /* plaintext waiting for the handshake to finish */
  int   pending_len;
  int   broken;
  char  peer[INET6_ADDRSTRLEN + 32];  /* the client, ip:port to local port */
} t_tls_conn;

static SSL_CTX *g_ctx;
static char g_cert_path[MAX_PATH_LEN];

/* Where the pair is looked for, then made: CLOONIX_TLS_DIR, the config of a
   toy beside its bin, the one of the machine, the one of the net. Empty for
   one that is not. */
static int cert_dir(int i, char *dir)
{
  const char *env = getenv("CLOONIX_TLS_DIR");
  char self[MAX_PATH_LEN], *slash;
  int len;
  dir[0] = 0;
  if (i == 0)
    snprintf(dir, MAX_PATH_LEN, "%s", env ? env : "");
  else if (i == 1)
    {
    len = (int) readlink("/proc/self/exe", self, MAX_PATH_LEN-1);
    self[(len > 0) ? len : 0] = 0;
    slash = strrchr(self, '/');
    if (slash)
      {
      *slash = 0;
      snprintf(dir, MAX_PATH_LEN, "%s/../config", self);
      if (access(dir, F_OK))
        dir[0] = 0;
      }
    }
  else if (i == 2)
    snprintf(dir, MAX_PATH_LEN, "/usr/share/cloonix/cert");
  else if (i == 3)
    snprintf(dir, MAX_PATH_LEN, "/var/lib/cloonix/%s/cert", get_net_name());
  else
    return -1;
  return 0;
}

static int pair_in(const char *dir, char *cert, char *key)
{
  if ((!dir[0]) ||
      (snprintf(cert, MAX_PATH_LEN, "%s/cloonix_cert.pem", dir) >= MAX_PATH_LEN) ||
      (snprintf(key, MAX_PATH_LEN, "%s/cloonix_key.pem", dir) >= MAX_PATH_LEN))
    return -1;
  return 0;
}

static int find_pair(char *cert, char *key)
{
  char dir[MAX_PATH_LEN];
  int i;
  for (i = 0; !cert_dir(i, dir); i++)
    {
    if ((!pair_in(dir, cert, key)) && (!access(cert, R_OK)) &&
        (!access(key, R_OK)))
      return 0;
    }
  return -1;
}

static int make_pair(char *cert, char *key)
{
  char dir[MAX_PATH_LEN];
  int i;
  for (i = 0; !cert_dir(i, dir); i++)
    {
    if (pair_in(dir, cert, key) || (mkdir(dir, 0755) && (errno != EEXIST)) ||
        access(dir, W_OK))
      continue;
    if (!make_cert(cert, key, "cloonix", "IP:127.0.0.1,DNS:localhost"))
      return 0;
    }
  return -1;
}

void peer_of_fd(int fd, char *out, int len)
{
  struct sockaddr_storage rem, loc;
  socklen_t rl = sizeof(rem), ll = sizeof(loc);
  char ip[INET6_ADDRSTRLEN];
  int rport = 0, lport = 0;
  snprintf(out, len, "an unknown client");
  if ((fd < 0) || getpeername(fd, (struct sockaddr *) &rem, &rl) ||
      getsockname(fd, (struct sockaddr *) &loc, &ll))
    return;
  if (rem.ss_family == AF_INET)
    {
    inet_ntop(AF_INET, &((struct sockaddr_in *) &rem)->sin_addr, ip,
              sizeof(ip));
    rport = ntohs(((struct sockaddr_in *) &rem)->sin_port);
    }
  else if (rem.ss_family == AF_INET6)
    {
    inet_ntop(AF_INET6, &((struct sockaddr_in6 *) &rem)->sin6_addr, ip,
              sizeof(ip));
    rport = ntohs(((struct sockaddr_in6 *) &rem)->sin6_port);
    }
  else
    return;
  if (loc.ss_family == AF_INET)
    lport = ntohs(((struct sockaddr_in *) &loc)->sin_port);
  else if (loc.ss_family == AF_INET6)
    lport = ntohs(((struct sockaddr_in6 *) &loc)->sin6_port);
  snprintf(out, len, "%s:%d to port %d", ip, rport, lport);
}

/* The alerts of a client that does not take the certificate. */
static const struct { int reason; const char *name; } g_cert_alerts[] = {
  { SSL_R_SSLV3_ALERT_BAD_CERTIFICATE,         "bad certificate" },
  { SSL_R_TLSV1_ALERT_UNKNOWN_CA,              "unknown ca" },
  { SSL_R_SSLV3_ALERT_CERTIFICATE_UNKNOWN,     "certificate unknown" },
  { SSL_R_SSLV3_ALERT_CERTIFICATE_EXPIRED,     "certificate expired" },
  { SSL_R_SSLV3_ALERT_CERTIFICATE_REVOKED,     "certificate revoked" },
  { SSL_R_SSLV3_ALERT_UNSUPPORTED_CERTIFICATE, "unsupported certificate" },
};

static const char *cert_alert(unsigned long e)
{
  size_t i;
  if (ERR_GET_LIB(e) == ERR_LIB_SSL)
    for (i = 0; i < sizeof(g_cert_alerts) / sizeof(g_cert_alerts[0]); i++)
      if (ERR_GET_REASON(e) == g_cert_alerts[i].reason)
        return g_cert_alerts[i].name;
  return NULL;
}

/* The end date of the certificate served when it is past, else 0. */
static int cert_expired(char *out, int len)
{
  X509 *x = g_ctx ? SSL_CTX_get0_certificate(g_ctx) : NULL;
  const ASN1_TIME *end = x ? X509_get0_notAfter(x) : NULL;
  BIO *b;
  int n;
  if ((!end) || (X509_cmp_current_time(end) > 0))
    return 0;
  snprintf(out, len, "a past date");
  b = BIO_new(BIO_s_mem());
  if (b && ASN1_TIME_print(b, end))
    {
    n = BIO_read(b, out, len - 1);
    if (n > 0)
      out[n] = 0;
    }
  if (b)
    BIO_free(b);
  return 1;
}

/* One line a kind, with the count: an open tab asks every 3 s. */
static int said_lately(time_t *last, int secs)
{
  if (time(NULL) - *last < secs)
    return 1;
  *last = time(NULL);
  return 0;
}

static void log_ssl_err(const char *who, const char *peer)
{
  unsigned long e;
  char buf[256], end[64];
  const char *alert;
  int said_cert = 0;
  static time_t last_cert, last_http, last_other;
  static unsigned long nb_cert, nb_http, nb_other;
  while ((e = ERR_get_error()) != 0)
    {
    ERR_error_string_n(e, buf, sizeof(buf));
    alert = cert_alert(e);
    if (alert)
      {
      if (said_cert)
        continue;
      said_cert = 1;
      nb_cert += 1;
      if (said_lately(&last_cert, 600))
        continue;
      if (cert_expired(end, sizeof(end)))
        KERR("WARNING TLS %s: the browser refused the certificate %s, alert "
             "%s: it expired on %s. Remove cloonix_cert.pem and "
             "cloonix_key.pem there, make a new pair there with "
             "make_cloonix_cert, its key readable by the nets, start the net "
             "again (%lu refusal(s) so far, this one from %s)", who,
             g_cert_path, alert, end, nb_cert, peer);
      else
        KERR("WARNING TLS %s: the browser refused the certificate %s, alert "
             "%s, not accepted yet for this address: a first visit, or "
             "another certificate served before on this port. Reload the "
             "page and accept the warning of the browser once; if it offers "
             "no way to, in firefox: Settings, Privacy, Certificates, View "
             "Certificates, Servers, remove the entry for this address (%lu "
             "refusal(s) so far, this one from %s)", who,
             g_cert_path[0] ? g_cert_path : "(unknown)", alert, nb_cert,
             peer);
      }
    else if ((ERR_GET_LIB(e) == ERR_LIB_SSL) &&
             (ERR_GET_REASON(e) == SSL_R_HTTP_REQUEST))
      {
      nb_http += 1;
      if (!said_lately(&last_http, 600))
        KERR("WARNING TLS %s: a plain http request from %s reached this "
             "https port, the address in the browser must start with "
             "https:// (%lu so far)", who, peer, nb_http);
      }
    else
      {
      nb_other += 1;
      if (!said_lately(&last_other, 60))
        KERR("ERROR TLS %s from %s: openssl said: %s (%lu so far)", who,
             peer, buf, nb_other);
      }
    }
}

/* Browsers refuse a certificate out of its dates: said at the start. */
static void cert_dates_check(const char *cert)
{
  X509 *x = SSL_CTX_get0_certificate(g_ctx);
  int day = 0, sec = 0;
  if (!x)
    {
    KERR("ERROR TLS no certificate in the context after loading %s", cert);
    return;
    }
  if (X509_cmp_current_time(X509_get0_notBefore(x)) > 0)
    KERR("WARNING TLS %s is not valid yet: the clock of this host is behind "
         "its start, browsers refuse it", cert);
  else if (!ASN1_TIME_diff(&day, &sec, NULL, X509_get0_notAfter(x)))
    KERR("ERROR TLS the end date of %s cannot be read", cert);
  else if ((day < 0) || (sec < 0))
    KERR("WARNING TLS %s expired %d day(s) ago, browsers refuse it: remove "
         "cloonix_cert.pem and cloonix_key.pem there, make a new pair there "
         "with make_cloonix_cert, its key readable by the nets, start the "
         "net again", cert, -day);
  else if (day < 30)
    KERR("WARNING TLS %s expires in %d day(s), browsers refuse it then: "
         "remove cloonix_cert.pem and cloonix_key.pem there, make a new "
         "pair there with make_cloonix_cert, its key readable by the nets, "
         "start the net again", cert, day);
}

const char *proxy_tls_get_path(void)
{
  return g_cert_path;
}

const char *proxy_tls_peer(void *handle)
{
  t_tls_conn *cur = (t_tls_conn *) handle;
  return cur ? cur->peer : "?";
}

int proxy_tls_init(void)
{
  char cert[MAX_PATH_LEN], key[MAX_PATH_LEN];

  if (g_ctx)
    return 0;
  memset(g_cert_path, 0, MAX_PATH_LEN);
  if (find_pair(cert, key))
    {
    if (make_pair(cert, key))
      {
      KERR("ERROR TLS no cloonix_cert.pem and cloonix_key.pem found and "
           "none could be written, no tls on the web and doors ports");
      return -1;
      }
    KERR("WARNING TLS no certificate was found, one was made: %s", cert);
    }
  OPENSSL_init_ssl(0, NULL);
  SSL_load_error_strings();
  g_ctx = SSL_CTX_new(TLS_server_method());
  if (!g_ctx)
    {
    log_ssl_err("SSL_CTX_new", "no client yet");
    return -1;
    }
  SSL_CTX_set_min_proto_version(g_ctx, TLS1_2_VERSION);
  SSL_CTX_set_options(g_ctx, SSL_OP_NO_COMPRESSION);
  SSL_CTX_set_mode(g_ctx, SSL_MODE_ENABLE_PARTIAL_WRITE |
                          SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
  if (SSL_CTX_use_certificate_chain_file(g_ctx, cert) != 1)
    {
    log_ssl_err("use_certificate_chain_file", "no client yet");
    SSL_CTX_free(g_ctx);
    g_ctx = NULL;
    return -1;
    }
  if (SSL_CTX_use_PrivateKey_file(g_ctx, key, SSL_FILETYPE_PEM) != 1)
    {
    log_ssl_err("use_PrivateKey_file", "no client yet");
    SSL_CTX_free(g_ctx);
    g_ctx = NULL;
    return -1;
    }
  if (SSL_CTX_check_private_key(g_ctx) != 1)
    {
    KERR("ERROR TLS %s does not go with %s", key, cert);
    SSL_CTX_free(g_ctx);
    g_ctx = NULL;
    return -1;
    }
  snprintf(g_cert_path, MAX_PATH_LEN, "%s", cert);
  cert_dates_check(cert);
  return 0;
}

void *proxy_tls_alloc(int fd)
{
  t_tls_conn *cur;
  if (!g_ctx)
    return NULL;
  cur = (t_tls_conn *) malloc(sizeof(t_tls_conn));
  if (!cur)
    {
    KERR("ERROR no memory for a tls connection");
    return NULL;
    }
  memset(cur, 0, sizeof(t_tls_conn));
  peer_of_fd(fd, cur->peer, sizeof(cur->peer));
  cur->ssl = SSL_new(g_ctx);
  if (!cur->ssl)
    {
    log_ssl_err("SSL_new", "no client yet");
    free(cur);
    return NULL;
    }
  cur->rbio = BIO_new(BIO_s_mem());
  cur->wbio = BIO_new(BIO_s_mem());
  if ((!cur->rbio) || (!cur->wbio))
    {
    if (cur->rbio)
      BIO_free(cur->rbio);
    if (cur->wbio)
      BIO_free(cur->wbio);
    SSL_free(cur->ssl);
    free(cur);
    return NULL;
    }
  /* SSL_free takes the two BIOs with it, they must not be freed twice */
  SSL_set_bio(cur->ssl, cur->rbio, cur->wbio);
  SSL_set_accept_state(cur->ssl);
  return (void *) cur;
}

void proxy_tls_free(void *handle)
{
  t_tls_conn *cur = (t_tls_conn *) handle;
  if (!cur)
    return;
  if (cur->pending)
    free(cur->pending);
  if (cur->ssl)
    SSL_free(cur->ssl);
  free(cur);
}

int proxy_tls_done(void *handle)
{
  t_tls_conn *cur = (t_tls_conn *) handle;
  return ((cur) && (cur->ssl) && (SSL_is_init_finished(cur->ssl)));
}

static void flush_wbio(t_tls_conn *cur, t_proxy_tls_out cipher_cb, void *user)
{
  char buf[TLS_CHUNK];
  int n;
  for (;;)
    {
    n = BIO_read(cur->wbio, buf, sizeof(buf));
    if (n <= 0)
      break;
    cipher_cb(user, n, buf);
    }
}

/* An error that is not WANT_READ or WANT_WRITE ends the connection. */
static int fatal_err(t_tls_conn *cur, int ret, const char *who)
{
  int err = SSL_get_error(cur->ssl, ret);
  if ((err == SSL_ERROR_WANT_READ) || (err == SSL_ERROR_WANT_WRITE))
    return 0;
  if ((err == SSL_ERROR_ZERO_RETURN) || (err == SSL_ERROR_SYSCALL))
    {
    cur->broken = 1;
    return -1;
    }
  log_ssl_err(who, cur->peer);
  cur->broken = 1;
  return -1;
}

static int drain_pending(t_tls_conn *cur, t_proxy_tls_out cipher_cb, void *user)
{
  int n, done = 0;
  if ((!cur->pending) || (!SSL_is_init_finished(cur->ssl)))
    return 0;
  while (done < cur->pending_len)
    {
    n = SSL_write(cur->ssl, cur->pending + done, cur->pending_len - done);
    if (n <= 0)
      {
      if (fatal_err(cur, n, "SSL_write pending"))
        return -1;
      break;
      }
    done += n;
    }
  flush_wbio(cur, cipher_cb, user);
  if (done >= cur->pending_len)
    {
    free(cur->pending);
    cur->pending = NULL;
    cur->pending_len = 0;
    }
  else if (done > 0)
    {
    memmove(cur->pending, cur->pending + done, cur->pending_len - done);
    cur->pending_len -= done;
    }
  return 0;
}

int proxy_tls_rx_cipher(void *handle, int len, char *buf,
                        t_proxy_tls_out plain_cb,
                        t_proxy_tls_out cipher_cb, void *user)
{
  t_tls_conn *cur = (t_tls_conn *) handle;
  char plain[TLS_CHUNK];
  int n, done = 0;

  if ((!cur) || (cur->broken))
    return -1;
  while (done < len)
    {
    n = BIO_write(cur->rbio, buf + done, len - done);
    if (n <= 0)
      {
      KERR("ERROR TLS BIO_write refused %d bytes", len - done);
      cur->broken = 1;
      return -1;
      }
    done += n;
    }

  if (!SSL_is_init_finished(cur->ssl))
    {
    n = SSL_accept(cur->ssl);
    flush_wbio(cur, cipher_cb, user);
    if (n != 1)
      {
      if (fatal_err(cur, n, "SSL_accept"))
        return -1;
      return 0;
      }
    if (drain_pending(cur, cipher_cb, user))
      return -1;
    }

  /* Drain SSL_read: one BIO_write may hold several records. */
  for (;;)
    {
    n = SSL_read(cur->ssl, plain, sizeof(plain));
    if (n > 0)
      {
      plain_cb(user, n, plain);
      continue;
      }
    if (fatal_err(cur, n, "SSL_read"))
      return -1;
    break;
    }
  flush_wbio(cur, cipher_cb, user);
  return 0;
}

int proxy_tls_tx_plain(void *handle, int len, char *buf,
                       t_proxy_tls_out cipher_cb, void *user)
{
  t_tls_conn *cur = (t_tls_conn *) handle;
  int n, done = 0;
  char *bigger;

  if ((!cur) || (cur->broken))
    return -1;

  if ((!SSL_is_init_finished(cur->ssl)) || (cur->pending))
    {
    if (cur->pending_len + len > TLS_MAX_PENDING)
      {
      KERR("ERROR TLS too much held before handshake, closing");
      cur->broken = 1;
      return -1;
      }
    bigger = (char *) realloc(cur->pending, cur->pending_len + len);
    if (!bigger)
      {
      KERR("ERROR no memory for the pending bytes of a tls connection");
      cur->broken = 1;
      return -1;
      }
    cur->pending = bigger;
    memcpy(cur->pending + cur->pending_len, buf, len);
    cur->pending_len += len;
    if (SSL_is_init_finished(cur->ssl))
      {
      if (drain_pending(cur, cipher_cb, user))
        return -1;
      }
    return 0;
    }

  while (done < len)
    {
    n = SSL_write(cur->ssl, buf + done, len - done);
    if (n <= 0)
      {
      if (fatal_err(cur, n, "SSL_write"))
        return -1;
      KERR("ERROR TLS %s: %d of %d bytes not taken, lost", cur->peer,
           len - done, len);
      break;
      }
    done += n;
    }
  flush_wbio(cur, cipher_cb, user);
  return 0;
}

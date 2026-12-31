/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "radio_item.h"
#include "radio_check.h"

int g_fail;
int g_checks;
void (*g_item_tx_hook)(int side, uint8_t *d, int len);

void __real_item_tx(int side, uint8_t *d, int len);
void __wrap_item_tx(int side, uint8_t *d, int len)
{
  if (g_item_tx_hook)
    g_item_tx_hook(side, d, len);
  else
    __real_item_tx(side, d, len);
}

/* the capture into a file, as pcap_fan.c gives it to a receiver */
static FILE *g_sky_file;
static uint64_t g_sky_t0;

int __real_sky_is_on(void);
int __wrap_sky_is_on(void)
{
  return g_sky_file || __real_sky_is_on();
}

int __real_sky_takes(void);
int __wrap_sky_takes(void)
{
  return g_sky_file || __real_sky_takes();
}

void __real_sky_off(void);
void __wrap_sky_off(void)
{
  if (!g_sky_file)
    __real_sky_off();
  else if (fclose(g_sky_file))
    CHECK(0, "the file of the capture: %s", strerror(errno));
  g_sky_file = NULL;
}

void sky_file(const char *path)
{
  uint32_t h[6] = { 0xa1b2c3d4, 2 | (4 << 16), 0, 0, 65535, 0 };
  struct timeval tv;
  sky_off();
  g_sky_file = fopen(path, "w");
  CHECK(g_sky_file, "%s: %s", path, strerror(errno));
  if (!g_sky_file)
    return;
  gettimeofday(&tv, NULL);
  g_sky_t0 = (uint64_t) tv.tv_sec * 1000000 - g_radio_item.now();
  h[5] = g_radio_item.linktype();
  fwrite(h, sizeof(h), 1, g_sky_file);
}

void __real_sky_put(uint8_t *h, int hlen, uint8_t *d, int dlen);
void __wrap_sky_put(uint8_t *h, int hlen, uint8_t *d, int dlen)
{
  uint64_t us = g_sky_t0 + g_radio_item.now();
  uint32_t w[4] = { us / 1000000, us % 1000000, hlen + dlen, hlen + dlen };
  if (!g_sky_file)
    {
    __real_sky_put(h, hlen, d, dlen);
    return;
    }
  fwrite(w, sizeof(w), 1, g_sky_file);
  fwrite(h, 1, hlen, g_sky_file);
  if (dlen)
    fwrite(d, 1, dlen, g_sky_file);
}

#define WARN_LOG 64
static const char *g_wlog_what[WARN_LOG];
static int g_wlog_who[WARN_LOG];
static int g_wlog_nb[WARN_LOG];
static int g_nb_wlog;

void __wrap_warn_bound(const char *what, int who)
{
  int i;
  for (i = 0; i < g_nb_wlog; i++)
    if ((g_wlog_what[i] == what) && (g_wlog_who[i] == who))
      break;
  if (i == WARN_LOG)
    i = WARN_LOG - 1;
  else if (i == g_nb_wlog)
    g_nb_wlog += 1;
  g_wlog_what[i] = what;
  g_wlog_who[i] = who;
  g_wlog_nb[i] += 1;
}

int warn_taken(const char *part)
{
  int i, n = 0, k = 0;
  for (i = 0; i < g_nb_wlog; i++)
    if (strstr(g_wlog_what[i], part))
      n += g_wlog_nb[i];
    else
      {
      g_wlog_what[k] = g_wlog_what[i];
      g_wlog_who[k] = g_wlog_who[i];
      g_wlog_nb[k++] = g_wlog_nb[i];
      }
  g_nb_wlog = k;
  memset(g_wlog_nb + k, 0, (WARN_LOG - k) * sizeof(int));
  return n;
}

int warn_left(const char *test)
{
  char w[MAX_NAME_LEN + 1];
  int i, n = g_nb_wlog;
  for (i = 0; i < g_nb_wlog; i++)
    {
    who_word(g_wlog_who[i], w, sizeof(w));
    printf("%s: a warning no check took, %d times:%s %s\n", test,
           g_wlog_nb[i], w, g_wlog_what[i]);
    }
  g_nb_wlog = 0;
  memset(g_wlog_nb, 0, sizeof(g_wlog_nb));
  return n;
}

#define KERR_LOG 64
static int g_log = -1;
static char g_log_path[100];
static char g_kerr[KERR_LOG][300];
static int g_nb_kerr;

void selftest_start(void)
{
  struct sockaddr_un a;
  snprintf(get_item_name(), MAX_NAME_LEN, "selftest");
  snprintf(g_log_path, sizeof(g_log_path), "/tmp/%s_selftest_log_%d",
           get_item_kind(), (int) getpid());
  unlink(g_log_path);
  memset(&a, 0, sizeof(a));
  a.sun_family = AF_UNIX;
  snprintf(a.sun_path, sizeof(a.sun_path), "%s", g_log_path);
  g_log = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
  if ((g_log < 0) || bind(g_log, (struct sockaddr *) &a, sizeof(a)))
    {
    printf("FAILED the log socket of the selftest: %s\n", strerror(errno));
    g_fail += 1;
    return;
    }
  setenv("CLOONIX_LOG_SOCKET", g_log_path, 1);
}

void kerr_read(void)
{
  char b[2048], *k, *nl;
  int n;
  while ((g_log >= 0) && ((n = (int) recv(g_log, b, sizeof(b) - 1, 0)) > 0))
    {
    b[n] = 0;
    if ((nl = strchr(b, '\n')) != NULL)
      *nl = 0;
    if (strstr(b, " TRACE "))
      continue;
    k = strstr(b, "KERR");
    if (g_nb_kerr < KERR_LOG)
      snprintf(g_kerr[g_nb_kerr++], sizeof(g_kerr[0]), "%s", k ? k : b);
    }
}

int kerr_taken(const char *part)
{
  int i, n = 0, k = 0;
  kerr_read();
  for (i = 0; i < g_nb_kerr; i++)
    if (strstr(g_kerr[i], part))
      n += 1;
    else
      memmove(g_kerr[k++], g_kerr[i], sizeof(g_kerr[0]));
  g_nb_kerr = k;
  return n;
}

int kerr_left(const char *test)
{
  int i, n;
  kerr_read();
  for (i = 0; i < g_nb_kerr; i++)
    printf("%s: a KERR no check took: %s\n", test, g_kerr[i]);
  n = g_nb_kerr;
  g_nb_kerr = 0;
  return n;
}

int selftest_end(void)
{
  if (g_log >= 0)
    {
    close(g_log);
    unlink(g_log_path);
    }
  if (g_fail)
    {
    printf("selftest %d failed\n", g_fail);
    return 1;
    }
  printf("%d checks\nselftest ok\n", g_checks);
  return 0;
}

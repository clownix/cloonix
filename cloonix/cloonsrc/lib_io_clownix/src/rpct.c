/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <stdarg.h>
#include <sys/syscall.h>
#include <time.h>

#include "glob_common.h"
#include "io_clownix.h"
#include "json_min.h"
#include "points.h"

/* 4-byte magic prefix — must match rx_process.c */
#define JSON_MAGIC_LEN 8

static int g_pid;

static char       g_bound_list[bnd_rpct_max][MAX_CLOWNIX_BOUND_LEN];
static t_rpct_tx  g_string_tx;
static char      *g_buf_tx;

static int get_bnd_evt(char *bound)
{
  int i;
  for (i = bnd_rpct_min; i < bnd_rpct_max; i++)
    if (!strcmp(bound, g_bound_list[i]))
      return i;
  return 0;
}

uint64_t cloonix_get_msec(void)
{
  struct timespec ts;
  uint64_t result;
  if (clock_gettime(CLOCK_MONOTONIC, &ts))
    KOUT("ERROR clock_gettime: %s", strerror(errno));
  result = (uint64_t)(ts.tv_sec) * 1000;
  result += (uint64_t)ts.tv_nsec / 1000000;
  return result;
}

int say_due(t_say *s)
{
  uint64_t now = cloonix_get_msec();
  int due = 0;
  if (now - s->seen >= SAY_GAP_MAX_MS)
    s->gap = 0;
  s->seen = now;
  if ((s->gap == 0) || (now - s->last >= s->gap))
    {
    s->gap = (s->gap == 0) ? SAY_GAP_MS : 2 * s->gap;
    if (s->gap > SAY_GAP_MAX_MS)
      s->gap = SAY_GAP_MAX_MS;
    s->last = now;
    due = 1;
    }
  return due;
}

uint64_t cloonix_get_usec(void)
{
  struct timespec ts;
  uint64_t result;
  if (clock_gettime(CLOCK_MONOTONIC, &ts))
    KOUT("ERROR clock_gettime: %s", strerror(errno));
  result = (uint64_t)(ts.tv_sec) * 1000000;
  result += ts.tv_nsec / 1000;
  return result;
}

void cloonix_set_pid(int pid) { g_pid = pid; }
int  cloonix_get_pid(void)    { return g_pid; }

char *json_tx_buf(void)
{
  char *buf = (char *) malloc(JSON_MAGIC_LEN + MAX_SIZE_BIGGEST_MSG + 1);
  if (!buf)
    KOUT("ERROR no memory for the messages to send");
  memcpy(buf, "\xCA\xFE\xDE\xCA\xCA\xFE\xDE\xCA", JSON_MAGIC_LEN);
  return buf + JSON_MAGIC_LEN;
}

void json_tx(t_llid_tx tx, int llid, int len, char *buf)
{
  tx(llid, len + JSON_MAGIC_LEN, buf - JSON_MAGIC_LEN);
}

void rpct_send_pid_req(int llid, int tid, char *name, int num)
{
  char *buf = g_buf_tx;
  int len;
  if (!name || !strlen(name)) KOUT("ERROR a pid_req with no name");
  len = sprintf(buf, "{\"fctident\":\"hop_pid_req\",\"tid\":%d,"
                "\"name\":\"%s\",\"num\":%d}", tid, name, num);
  json_tx(g_string_tx, llid, len, buf);
}

void rpct_send_kil_req(int llid, int tid)
{
  char *buf = g_buf_tx;
  int len = sprintf(buf, "{\"fctident\":\"hop_kil_req\",\"tid\":%d}", tid);
  json_tx(g_string_tx, llid, len, buf);
}

void rpct_send_pid_resp(int llid, int tid, char *name, int num,
                        int toppid, int pid)
{
  char *buf = g_buf_tx;
  int len;
  if (!name || !strlen(name)) KOUT("ERROR a pid_resp with no name");
  len = sprintf(buf, "{\"fctident\":\"hop_pid_resp\",\"tid\":%d,"
                "\"name\":\"%s\",\"num\":%d,\"toppid\":%d,\"pid\":%d}",
                tid, name, num, toppid, pid);
  json_tx(g_string_tx, llid, len, buf);
}

static void rpct_send_diag_line(int llid, int tid, char *fctident, char *line)
{
  char *buf = g_buf_tx;
  int len;
  if (!line || strlen(line) < 1) KOUT("ERROR a %s with no line", fctident);
  if (strlen(line) >= MAX_RPC_MSG_LEN) line[MAX_RPC_MSG_LEN-1] = 0;
  len = sprintf(buf, "{\"fctident\":\"%s\",\"tid\":%d,\"line\":\"",
                fctident, tid);
  len += json_escape(buf + len, line, 90000 - len);
  len += sprintf(buf + len, "\"}");
  json_tx(g_string_tx, llid, len, buf);
}

void rpct_send_sigdiag_msg(int llid, int tid, char *line)
{
  rpct_send_diag_line(llid, tid, "sigdiag_msg", line);
}

void rpct_send_poldiag_msg(int llid, int tid, char *line)
{
  rpct_send_diag_line(llid, tid, "poldiag_msg", line);
}

/* what a line asks: its first word, two behind OK or KO */
static void word_of(char *line, char *word, int len)
{
  int i;
  for (i = 0; line[i] && (i < len - 1) && ((line[i] != ' ') || (i == 2)); i++)
    word[i] = line[i];
  word[i] = 0;
}

static void dispatcher(int llid, int bnd_evt, char *msg)
{
  int toppid = 0, pid = 0, tid = 0, num = 0;
  uint64_t t0 = point_now();
  char what[MAX_CLOWNIX_BOUND_LEN];
  char name[MAX_NAME_LEN];
  char line[MAX_RPC_MSG_LEN];

  json_get_int(msg, "tid", &tid);
  strcpy(what, g_bound_list[bnd_evt]);

  switch (bnd_evt) {

  case bnd_rpct_pid_req:
    json_get_str(msg, "name", name, MAX_NAME_LEN);
    json_get_int(msg, "num", &num);
    rpct_recv_pid_req(llid, tid, name, num);
    break;

  case bnd_rpct_kil_req:
    rpct_recv_kil_req(llid, tid);
    break;

  case bnd_rpct_pid_resp:
    json_get_str(msg, "name", name, MAX_NAME_LEN);
    json_get_int(msg, "num",    &num);
    json_get_int(msg, "toppid", &toppid);
    json_get_int(msg, "pid",    &pid);
    rpct_recv_pid_resp(llid, tid, name, num, toppid, pid);
    break;

  case bnd_rpct_sigdiag_msg:
    json_get_str(msg, "line", line, MAX_RPC_MSG_LEN);
    word_of(line, what, sizeof(what));
    rpct_recv_sigdiag_msg(llid, tid, line);
    break;

  case bnd_rpct_poldiag_msg:
    json_get_str(msg, "line", line, MAX_RPC_MSG_LEN);
    word_of(line, what, sizeof(what));
    rpct_recv_poldiag_msg(llid, tid, line);
    break;

  default:
    KOUT("ERROR a message of kind %d unknown", bnd_evt);
  }
  channel_cb_label(what, point_now() - t0);
}

int rpct_decoder(int llid, int len, char *str_rx)
{
  int  result = -1;
  int  bnd_evt;
  char bound[MAX_CLOWNIX_BOUND_LEN];
  if ((len < 2) || (str_rx[0] != '{') || json_fctident(str_rx, bound))
    return -1;
  bnd_evt = get_bnd_evt(bound);
  if (bnd_evt) {
    dispatcher(llid, bnd_evt, str_rx);
    result = 0;
  }
  return result;
}

void rpct_redirect_string_tx(t_rpct_tx rpc_tx) { g_string_tx = rpc_tx; }
t_rpct_tx rpct_get_string_tx(void) { return g_string_tx; }

void rpct_init(t_rpct_tx rpc_tx)
{
  g_string_tx = rpc_tx;
  g_buf_tx    = json_tx_buf();
  memset(g_bound_list, 0, sizeof(g_bound_list));
  strncpy(g_bound_list[bnd_rpct_sigdiag_msg],    "sigdiag_msg",   MAX_CLOWNIX_BOUND_LEN-1);
  strncpy(g_bound_list[bnd_rpct_poldiag_msg],    "poldiag_msg",   MAX_CLOWNIX_BOUND_LEN-1);
  strncpy(g_bound_list[bnd_rpct_pid_req],        "hop_pid_req",   MAX_CLOWNIX_BOUND_LEN-1);
  strncpy(g_bound_list[bnd_rpct_kil_req],        "hop_kil_req",   MAX_CLOWNIX_BOUND_LEN-1);
  strncpy(g_bound_list[bnd_rpct_pid_resp],       "hop_pid_resp",  MAX_CLOWNIX_BOUND_LEN-1);
}

/* Weak default for a receiver the linking process does not define. */
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define RECV_DEFAULT(name, args) \
__attribute__((weak)) void name args \
{ \
  static int count = 0; \
  if ((count % 1000) == 0) \
    KERR("WARNING %s reached a process that does not handle it", #name); \
  count += 1; \
}
RECV_DEFAULT(rpct_recv_kil_req, (int llid, int tid))
RECV_DEFAULT(rpct_recv_pid_req, (int llid, int tid, char *name, int num))
RECV_DEFAULT(rpct_recv_pid_resp, (int llid, int tid, char *name, int num, int toppid, int pid))
RECV_DEFAULT(rpct_recv_poldiag_msg, (int llid, int tid, char *line))
RECV_DEFAULT(rpct_recv_sigdiag_msg, (int llid, int tid, char *line))

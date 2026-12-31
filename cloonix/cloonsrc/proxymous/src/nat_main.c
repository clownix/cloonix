/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <sys/types.h> 
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <string.h>
#include <stdlib.h>
#include <netdb.h>
#include <signal.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/stat.h>
#include <errno.h>
#include <sys/select.h>
#include <fcntl.h>
#include <linux/tcp.h>

#include "io_clownix.h"
#include "proxy_box.h"
#include "nat_main.h"
#include "nat_host.h"

static t_ctx_nat *g_head_ctx_nat;

static t_ctx_nat *ctx_nat_find(char *nat)
{
  t_ctx_nat *cur = g_head_ctx_nat;
  while(cur)
    {
    if (!strcmp(cur->nat, nat))
      break;
    cur = cur->next;
    }
  return cur;
}

static t_ctx_nat *ctx_nat_find_with_llid_listen(int llid)
{
  t_ctx_nat *cur = g_head_ctx_nat;
  while(cur)
    {
    if ((llid) && (cur->llid_listen == llid))
      break;
    cur = cur->next;
    }
  return cur;
}

static t_ctx_nat *ctx_nat_find_with_llid_sig(int llid)
{
  t_ctx_nat *cur = g_head_ctx_nat;
  while(cur)
    {
    if ((llid) && (cur->llid_sig == llid))
      break;
    cur = cur->next;
    }
  return cur;
}

static void alloc_ctx_nat(char *nat, char *nat_prxy_path, int llid_listen)
{
  t_ctx_nat *cur = (t_ctx_nat *) malloc(sizeof(t_ctx_nat));
  memset(cur, 0, sizeof(t_ctx_nat));
  cur->llid_listen = llid_listen;
  strncpy(cur->nat, nat, MAX_NAME_LEN-1);
  strncpy(cur->nat_prxy_path, nat_prxy_path, MAX_PATH_LEN-1);
  if (g_head_ctx_nat)
    g_head_ctx_nat->prev = cur;
  cur->next = g_head_ctx_nat;
  g_head_ctx_nat = cur;
}

static void free_ctx_nat(t_ctx_nat *cur)
{
  if (cur->prev)
    cur->prev->next = cur->next;
  if (cur->next)
    cur->next->prev = cur->prev;
  if (g_head_ctx_nat == cur)
    g_head_ctx_nat = cur->next;
  free(cur);
}

#define NB_TORN_DOWN 64
static char g_torn_down[NB_TORN_DOWN][MAX_NAME_LEN];
static int  g_torn_down_idx;

static void note_torn_down(char *nat)
{
  memset(g_torn_down[g_torn_down_idx], 0, MAX_NAME_LEN);
  strncpy(g_torn_down[g_torn_down_idx], nat, MAX_NAME_LEN-1);
  g_torn_down_idx = (g_torn_down_idx + 1) % NB_TORN_DOWN;
}

static int was_torn_down(char *nat)
{
  int i;
  for (i = 0; i < NB_TORN_DOWN; i++)
    if (!strcmp(g_torn_down[i], nat))
      return 1;
  return 0;
}

static void delete_nat_ctx(t_ctx_nat *cur)
{
  note_torn_down(cur->nat);
  if ((cur->llid_listen) && (msg_exist_channel(cur->llid_listen)))
    {
    msg_delete_channel(cur->llid_listen);
    cur->llid_listen = 0;
    }
  if ((cur->llid_sig) && (msg_exist_channel(cur->llid_sig)))
    {
    msg_delete_channel(cur->llid_sig);
    cur->llid_sig = 0;
    }
  unlink(cur->nat_prxy_path);
  nat_host_stop(cur->nat);
  free_ctx_nat(cur);
}

static void err_nat_prxy_cb (int llid, int err, int from)
{
  t_ctx_nat *cur = ctx_nat_find_with_llid_sig(llid);
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (!cur)
    KERR("ERROR nat link llid %d closed, no nat of it", llid);
  else
    {
    cur->llid_sig = 0;
    delete_nat_ctx(cur);
    }
}
  
static void rx_nat_prxy_cb (int llid, int len, char *buf)
{ 
  if (rpct_decoder(llid, len, buf))
    KOUT("ERROR undecodable nat message: %.100s", buf);
} 

static void connect_from_nat_prxy_client(int llid, int llid_new)
{
  t_ctx_nat *cur = ctx_nat_find_with_llid_listen(llid);
  if (!cur)
    KERR("ERROR nat connect on llid %d (new %d): no nat listens there", llid,
         llid_new);
  else
    {
    msg_mngt_set_callbacks (llid_new, err_nat_prxy_cb, rx_nat_prxy_cb);
    msg_delete_channel(cur->llid_listen);
    cur->llid_listen = 0;
    cur->llid_sig = llid_new;
    }
}

int nat_main_request(char *nat, int on, char *ports, int expected)
{
  t_ctx_nat *cur;
  int llid_listen, result = -1;
  char nat_prxy_path[MAX_PATH_LEN], sock_path[MAX_PATH_LEN];
  if ((!nat) || (strlen(nat) == 0))
    KOUT("ERROR nat request with no name");
  cur = ctx_nat_find(nat);
  if ((on) && (cur) && (expected))
    {
    /* a port that cannot be held: the former ones stay as they are */
    result = nat_host_ports(nat, ports);
    }
  else if (on)
    {
    if (cur)
      {
      KERR("WARNING %s EXISTS, tearing down stale ctx before re-arming", nat);
      delete_nat_ctx(cur);
      cur = NULL;
      }
      {
      memset(nat_prxy_path, 0, MAX_PATH_LEN);
      snprintf(nat_prxy_path, MAX_PATH_LEN-1,"%s/%s/%s",
               get_proxyshare(), NAT_PROXY_DIR, nat);
      if (!access(nat_prxy_path, R_OK))
        {
        KERR("WARNING socket %s left by a previous run, erased",
             nat_prxy_path);
        unlink(nat_prxy_path);
        }
      llid_listen = string_server_unix(nat_prxy_path,
                                       connect_from_nat_prxy_client,
                                       "prxy");
      if (llid_listen == 0)
        KERR("ERROR nat %s: no listen on %s", nat, nat_prxy_path);
      else
        {
        alloc_ctx_nat(nat, nat_prxy_path, llid_listen);
        cur = ctx_nat_find(nat);
        snprintf(sock_path, MAX_PATH_LEN-1, "%s/%s/%s_sock",
                 get_proxyshare(), NAT_PROXY_DIR, nat);
        if (nat_host_start(nat, sock_path, ports))
          delete_nat_ctx(cur);
        else
          result = 0;
        }
      }
    }
  else
    {
    if (!cur)
      {
      /* Normal ordering, not an orphan */
      if (!was_torn_down(nat))
        KERR("ERROR nat %s: asked to stop, never known here", nat);
      else
        /* Nothing to do: success, so sig_process.c logs no ERROR of its own. */
        result = 0;
      }
    else
      {
      delete_nat_ctx(cur);
      result = 0;
      }
    }
  return result;
}

void rpct_recv_poldiag_msg(int llid, int tid, char *line)
{
  char nat[MAX_NAME_LEN];
  char msg[MAX_PATH_LEN];
  t_ctx_nat *cur = ctx_nat_find_with_llid_sig(llid);
  if (!cur)
    KERR("ERROR nat message on llid %d of no nat: %.100s", llid, line);
  else
    {
    if (sscanf(line,
    "nat_proxy_beat_req %63s", nat) == 1)
      {
      if (strcmp(nat, cur->nat))
        KERR("ERROR nat %s: a beat for nat %s on its link", cur->nat, nat);
      else
        {
        memset(msg, 0, MAX_PATH_LEN);
        snprintf(msg, MAX_PATH_LEN-1, "nat_proxy_beat_resp %s", nat);
        rpct_send_poldiag_msg(llid, tid, msg);
        }
      }
    else
      KERR("ERROR nat %s: a poldiag it does not know: %s", cur->nat, line);
    }
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  char nat[MAX_NAME_LEN];
  char buf[2*MAX_PATH_LEN];
  t_ctx_nat *cur = ctx_nat_find_with_llid_sig(llid);
  if (!cur)
    KERR("ERROR nat message on llid %d of no nat: %.100s", llid, line);
  else
    {
    memset(buf, 0, 2*MAX_PATH_LEN);
    if (sscanf(line,
    "nat_proxy_hello_req %63s", nat) == 1)
      {
      if (strcmp(nat, cur->nat))
        KERR("ERROR nat %s: a hello for nat %s on its link", cur->nat, nat);
      else
        {
        snprintf(buf, 2*MAX_PATH_LEN-1, "nat_proxy_hello_resp %s", nat);
        rpct_send_sigdiag_msg(llid, tid, buf);
        }
      }
    else
      KERR("ERROR nat %s: a sigdiag it does not know: %s", cur->nat, line);
    }
}

void nat_main_kil_req(void)
{
  t_ctx_nat *next, *cur = g_head_ctx_nat;
  while(cur)
    {
    next = cur->next;
    delete_nat_ctx(cur);
    cur = next;
    }
}

void nat_main_init(void)
{
  g_head_ctx_nat = NULL;
}

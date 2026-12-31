/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The clients of the doors: each speaks to the server, by a connection of its
   own to it, or to the agent of a guest, see llid_traffic.c. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include "io_clownix.h"
#include "doorways_sock.h"
#include "llid_traffic.h"
#include "dispach.h"

/* those of proxymous and those of the clients of this machine */
#define MAX_DOORS 1024

typedef struct t_transfert
{
  int dido_llid;
  int inside_llid;   /* to the server, 0 for a guest */
  t_relay_end in;    /* the reads from the client */
  t_relay_end out;   /* the reads from the server */
  struct t_transfert *prev;
  struct t_transfert *next;
} t_transfert;

t_relay_way g_ways[way_nb] = { {.name = "cli_in"}, {.name = "cli_out"},
                               {.name = "leg_in"}, {.name = "leg_out"} };
static t_transfert *g_head;
static t_transfert *g_dido_llid[CLOWNIX_MAX_CHANNELS];
static t_transfert *g_inside_llid[CLOWNIX_MAX_CHANNELS];
static int g_nb_doors;

static void transfert_alloc(int dido_llid, int inside_llid)
{
  t_transfert *cur = (t_transfert *) clownix_malloc(sizeof(t_transfert), 10);
  memset(cur, 0, sizeof(t_transfert));
  cur->dido_llid = dido_llid;
  cur->inside_llid = inside_llid;
  g_dido_llid[dido_llid] = cur;
  if (inside_llid)
    g_inside_llid[inside_llid] = cur;
  if (g_head)
    g_head->prev = cur;
  cur->next = g_head;
  g_head = cur;
}

/* both ends closed; that of the client comes back here with no record */
static void transfert_free(t_transfert *cur)
{
  g_dido_llid[cur->dido_llid] = NULL;
  g_inside_llid[cur->inside_llid] = NULL;
  doorways_clean_llid(cur->dido_llid);
  if (msg_exist_channel(cur->inside_llid))
    msg_delete_channel(cur->inside_llid);
  if (cur->prev)
    cur->prev->next = cur->next;
  else
    g_head = cur->next;
  if (cur->next)
    cur->next->prev = cur->prev;
  clownix_free(cur, __FUNCTION__);
}

static void no_transfert(int inside_llid, char *what)
{
  KERR("ERROR %s on llid %d, which has no transfer", what, inside_llid);
  if (msg_exist_channel(inside_llid))
    msg_delete_channel(inside_llid);
}

static void in_err(int inside_llid, int err, int from)
{
  t_transfert *cur = g_inside_llid[inside_llid];
  if (cur)
    transfert_free(cur);
  else
    no_transfert(inside_llid, "an end");
}

static void in_rx_switch(int inside_llid, int len, char *buf)
{
  t_transfert *cur = g_inside_llid[inside_llid];
  if (!cur)
    {
    no_transfert(inside_llid, "rx");
    return;
    }
  relay_read(&g_ways[way_cli_out], len);
  /* a frame that is not full ends a message: one that fills its last
     frame gets a space, in place of the zero after it */
  if ((len % (MAX_DOORWAYS_BUF_LEN - doorways_header_size())) == 0)
    buf[len++] = ' ';
  if (!msg_exist_channel(cur->dido_llid))
    transfert_free(cur);
  else if (doorways_tx_bufraw(cur->dido_llid, 0, doors_type_switch,
                              doors_val_none, len, buf))
    {
    KERR("ERROR %d bytes of the server not sent to a client, the transfer "
         "is closed", len);
    if ((cur = g_inside_llid[inside_llid]))
      transfert_free(cur);
    }
}

void dispach_door_llid(int listen_llid, int dido_llid)
{
  if ((dido_llid < 1) || (dido_llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR door llid %d out of range (listen llid %d)", dido_llid,
         listen_llid);
  g_nb_doors += 1;
  if (g_nb_doors > MAX_DOORS)
    {
    KERR("WARNING %d clients, the most, a new one closed", MAX_DOORS);
    doorways_clean_llid(dido_llid);
    }
}

static void door_end(int dido_llid)
{
  t_transfert *cur = g_dido_llid[dido_llid];
  llid_traf_client_gone(dido_llid);
  if (cur)
    transfert_free(cur);
}

/* once for each dispach_door_llid */
void dispach_door_closed(int dido_llid)
{
  g_nb_doors -= 1;
  door_end(dido_llid);
}

static void open_switch(int dido_llid, int len, char *buf)
{
  char *path = get_switch_path();
  int inside_llid;
  if (g_dido_llid[dido_llid])
    {
    KERR("ERROR second init_link on leg %d, closing it", dido_llid);
    door_end(dido_llid);
    return;
    }
  inside_llid = string_client_unix(path, in_err, in_rx_switch, "switch");
  if (!inside_llid)
    {
    KERR("ERROR cannot reach the switch on %s (%s), refusing leg %d of %s",
         path, access(path, F_OK) ? "socket file gone" : "no answer",
         dido_llid, doorways_peer(dido_llid));
    doorways_sig_bufraw(dido_llid, 0, doors_type_switch, doors_val_link_ko,
                        "KO");
    return;
    }
  transfert_alloc(dido_llid, inside_llid);
  doorways_tx_bufraw(dido_llid, inside_llid, doors_type_switch,
                     doors_val_link_ok, len, buf);
}

static void rx_switch(int dido_llid, int val, int len, char *buf)
{
  static char magic[8] = {'\xCA', '\xFE', '\xDE', '\xCA',
                          '\xCA', '\xFE', '\xDE', '\xCA'};
  t_transfert *cur = g_dido_llid[dido_llid];
  if (val == doors_val_init_link)
    open_switch(dido_llid, len, buf);
  else if ((val != doors_val_none) && (val != doors_val_c2c))
    KERR("ERROR doors value %d not expected here", val);
  else if (!cur)
    KERR("ERROR data on leg %d before it was opened, dropping", dido_llid);
  else if (!msg_exist_channel(cur->inside_llid))
    KERR("ERROR dispach fwd: inside_llid=%d channel DEAD - dropping",
         cur->inside_llid);
  else
    {
    if ((val == doors_val_c2c) &&
        ((len < 8) || memcmp(buf, magic, sizeof(magic))))
      string_tx(cur->inside_llid, sizeof(magic), magic);
    string_tx(cur->inside_llid, len, buf);
    }
}

static void rx_guest(int dido_llid, int val, int len, char *buf)
{
  static int reported;
  if ((val != doors_val_init_link) && (val != doors_val_none) &&
      (val != doors_val_sig) && (!reported))
    {
    reported = 1;
    KERR("ERROR dbssh leg %d: unknown doors val %d, expected %d, %d or %d. "
         "The client is not the same build as this cloonix",
         dido_llid, val, doors_val_init_link, doors_val_none, doors_val_sig);
    }
  if (!g_dido_llid[dido_llid])
    transfert_alloc(dido_llid, 0);
  llid_traf_rx_from_client(dido_llid, len, buf);
}

void doorways_rx_bufraw(int dido_llid, int tid,
                        int len_bufraw, char *doors_bufraw,
                        int type, int val, int len, char *buf)
{
  if ((dido_llid < 1) || (dido_llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR door llid %d out of range", dido_llid);
  if (type == doors_type_switch)
    {
    relay_read(&g_ways[way_cli_in], len);
    rx_switch(dido_llid, val, len, buf);
    }
  else if (type == doors_type_dbssh)
    {
    relay_read(&g_ways[way_leg_in], len);
    rx_guest(dido_llid, val, len, buf);
    }
  else
    {
    KERR("ERROR unknown doors type %d on leg %d, closing it", type,
         dido_llid);
    doorways_sig_bufraw(dido_llid, 0, type, doors_val_link_ko, "KO");
    door_end(dido_llid);
    }
}

/* the relays, at each beat while there is traffic */
void dispach_beat(void)
{
  t_transfert *cur;
  for (cur = g_head; cur; cur = cur->next)
    if (cur->inside_llid)
      {
      relay_flow(&g_ways[way_cli_out], &(cur->out), cur->inside_llid,
                 cur->dido_llid);
      relay_flow(&g_ways[way_cli_in], &(cur->in), cur->dido_llid,
                 cur->inside_llid);
      }
}

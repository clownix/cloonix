/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* the parts shared by the items of many attachments, sat, lte and nr,
   each a helper record of a2b.c: the settings they took and the
   capture of their medium, the sky of a sat, the air of an lte or an nr;
   the helper of an nr reads the words of an lte */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "a2b.h"
#include "item.h"
#include "sat.h"
#include "lte.h"
#include "bt.h"
#include "ack_pending.h"
#include "pcap_relay.h"


/* one record per attachment and key, the newest last; a key set for all
   removes the same key set for one */
static void keep(t_item_set *set, char *kind, char *name, char *iface,
                 char *key, char *val)
{
  int i, n;
  for (i = 0; i < ITEM_NB_SET; i++)
    if ((set[i].key[0]) && (!strcmp(set[i].key, key)) &&
        ((!iface[0]) || (!strcmp(set[i].iface, iface))))
      memset(&(set[i]), 0, sizeof(t_item_set));
  for (i = 0, n = 0; i < ITEM_NB_SET; i++)
    if (set[i].key[0])
      set[n++] = set[i];
  if (n == ITEM_NB_SET)
    {
    KERR("WARNING %s %s: %d settings kept, the oldest goes from dump "
         "commands", kind, name, ITEM_NB_SET);
    memmove(&(set[0]), &(set[1]), (ITEM_NB_SET - 1) * sizeof(t_item_set));
    n -= 1;
    }
  memset(&(set[n]), 0, (ITEM_NB_SET - n) * sizeof(t_item_set));
  strncpy(set[n].iface, iface, sizeof(set[n].iface) - 1);
  strncpy(set[n].key, key, sizeof(set[n].key) - 1);
  strncpy(set[n].val, val, sizeof(set[n].val) - 1);
}

/* [<iface>] k=v ..., a cnf the item took: a file by its path */
void item_keep(t_item_set *set, char *kind, char *name, char *cmd)
{
  char line[MAX_PATH_LEN], iface[MAX_NAME_LEN], *w, *eq, *save = NULL;
  int first = 1;
  memset(iface, 0, sizeof(iface));
  snprintf(line, sizeof(line), "%s", cmd);
  if ((w = strchr(line, '\n')) != NULL)
    *w = 0;
  for (w = strtok_r(line, " ", &save); w; w = strtok_r(NULL, " ", &save))
    {
    eq = strchr(w, '=');
    if (first && !eq)
      strncpy(iface, w, sizeof(iface) - 1);
    else if (eq)
      {
      *eq = 0;
      keep(set, kind, name, iface, w, eq + 1);
      }
    first = 0;
    }
}

/* [<iface>] k=v ..., one file after its first line, or show: the helper
   of the sat, the lte or the nr checks and answers; -1 with why when not
   asked */
int item_cnf(int llid, int tid, char *name, char *cmd, char *why)
{
  t_a2b *cur = a2b_exists(name);
  char *msg, *kind, *nl = strchr(cmd, '\n'), use[MAX_PATH_LEN];
  int len = strlen(cmd) + MAX_PATH_LEN;
  if ((!cur) || ((!cur->sat) && (!cur->lte) && (!cur->bt)))
    {
    if (cur)
      snprintf(why, MAX_PATH_LEN-1, "an a2b, its settings go after A2B or B2A");
    else if (cfg_name_is_in_use(0, name, use))
      snprintf(why, MAX_PATH_LEN-1, "%.200s, that goes on a sat, lte, nr or "
               "bt", use);
    else
      snprintf(why, MAX_PATH_LEN-1, "no a2b, sat, lte, nr or bt of that name");
    return -1;
    }
  kind = a2b_kind(cur);
  if (!helper_up(&(cur->h)))
    snprintf(why, MAX_PATH_LEN-1, "the %s is starting or stopping", kind);
  else if ((!cmd[0]) || (strlen(cmd) > MAX_SAT_CNF_LEN) ||
           ((nl ? nl - cmd : (int) strlen(cmd)) >= MAX_PATH_LEN))
    snprintf(why, MAX_PATH_LEN-1, "bad parameter");
  else if (cur->bt && (strstr(cmd, " x=") || strstr(cmd, " y=")))
    snprintf(why, MAX_PATH_LEN-1, "the place of a kvm on the air is its "
             "place on the map: cnf <kvm> x=<m> y=<m>");
  else
    {
    msg = (char *) clownix_malloc(len, 5);
    memset(msg, 0, len);
    snprintf(msg, len-1, "a2b_param_config %d %d %s %s %s", llid, tid,
             name, cur->sat ? "sat" : (cur->bt ? "bt" : "lte"), cmd);
    if (strcmp(cmd, "show") && strcmp(cmd, "show events"))
      a2b_cnf_asked(cur, llid, tid, cmd);
    rpct_send_sigdiag_msg(cur->h.llid, type_hop_a2b, msg);
    clownix_free(msg, __FUNCTION__);
    return 0;
    }
  return -1;
}

/* The capture of the medium: the helper serves it as the capture "<item>
   ITEM_SKY_NUM", which a webshark of the canvas or any subscriber of its
   socket reads. */

/* the word of the capture lines of the helper: an nr is an lte there */
static char *sky_kind(t_a2b *cur)
{
  return cur->sat ? "sat" : (cur->bt ? "bt" : "lte");
}

static t_sky *sky_of(char *name, char **kind)
{
  t_a2b *cur = a2b_exists(name);
  *kind = "item";
  if (cur && cur->sat)
    {
    *kind = "sat";
    return &(cur->sat->sky);
    }
  if (cur && cur->lte)
    {
    *kind = lte_kind(cur->lte);
    return &(cur->lte->sky);
    }
  if (cur && cur->bt)
    {
    *kind = "bt";
    return &(cur->bt->sky);
    }
  return NULL;
}

typedef struct t_sky_ctx
{
  char name[MAX_NAME_LEN];
  int on;
} t_sky_ctx;

static int sky_test(void *ctx, char *err)
{
  t_sky_ctx *c = (t_sky_ctx *) ctx;
  char *kind;
  t_sky *s = sky_of(c->name, &kind);
  if (!s)
    {
    snprintf(err, MAX_PATH_LEN-1, "%s is deleted", c->name);
    return -2;
    }
  if (s->want != c->on)
    {
    snprintf(err, MAX_PATH_LEN-1, "switched %s meanwhile",
             s->want ? "on" : "off");
    return -2;
    }
  if (s->why[0])
    {
    snprintf(err, MAX_PATH_LEN-1, "%s", s->why);
    return -2;
    }
  snprintf(err, MAX_PATH_LEN-1, "the %s did not answer", kind);
  return ((!s->asked) && (s->on == s->want));
}

/* cnf <item> sniff=on|off: ok once the helper serves it, or no more */
void item_sky(int llid, int tid, char *name, int on)
{
  t_a2b *cur = a2b_exists(name);
  char *kind;
  t_sky *s = sky_of(name, &kind);
  char msg[2 * MAX_PATH_LEN], why[MAX_PATH_LEN];
  t_sky_ctx *c;
  if ((!s) || (!helper_up(&(cur->h))))
    {
    KERR_WARN_KO(&llid, &tid, "cnf %s sniff=%s refused: %s%s%s", name,
                 on ? "on" : "off", s ? "the " : "no sat, lte, nr or bt of "
                 "that name", s ? kind : "", s ? " is starting or stopping" :
                 "");
    return;
    }
  s->want = on;
  memset(s->why, 0, sizeof(s->why));
  if (on)
    snprintf(msg, sizeof(msg), "%s_sky_on %s/%s_%d_pcap_sock", sky_kind(cur),
             utils_get_snf_pcap_dir(), name, ITEM_SKY_NUM);
  else
    {
    snprintf(msg, sizeof(msg), "%s_sky_off", sky_kind(cur));
    pcap_relay_gone(name, ITEM_SKY_NUM);
    }
  rpct_send_sigdiag_msg(cur->h.llid, type_hop_a2b, msg);
  s->asked += 1;
  c = (t_sky_ctx *) malloc(sizeof(t_sky_ctx));
  if (!c)
    KOUT("ERROR %s %s: out of memory", kind, name);
  memset(c, 0, sizeof(t_sky_ctx));
  strncpy(c->name, name, MAX_NAME_LEN-1);
  c->on = on;
  snprintf(why, MAX_PATH_LEN-1, "cnf %s sniff=%s", name, on ? "on" : "off");
  ack_pending(llid, tid, 10000, why, sky_test, c);
}

/* the helper serves its capture, or no more, or could not */
void item_sky_resp(char *name, int ok, int on, char *why)
{
  char *kind;
  t_sky *s = sky_of(name, &kind);
  if (!s)
    {
    KERR("ERROR a capture answer for no sat, lte or nr: %s", name);
    return;
    }
  if (s->asked > 0)
    s->asked -= 1;
  else
    KERR("ERROR %s %s: a capture answer that nobody asked for", kind, name);
  s->on = ok && on;
  if (!ok)
    {
    s->want = 0;
    snprintf(s->why, sizeof(s->why), "%s", why);
    }
  cfg_hysteresis_send_topo_info();
}

/* -1 no sat, lte or nr of that name, 1 captured or asked, 0 not captured */
int item_sky_on(char *name)
{
  char *kind;
  t_sky *s = sky_of(name, &kind);
  return s ? s->want : -1;
}

/* served: a webshark subscribes */
int item_sky_up(char *name)
{
  char *kind;
  t_sky *s = sky_of(name, &kind);
  return (s && s->want && s->on && (!s->asked));
}

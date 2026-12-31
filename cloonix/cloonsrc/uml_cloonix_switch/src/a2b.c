/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <arpa/inet.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "pcap_relay.h"
#include "a2b.h"
#include "sat.h"
#include "lte.h"
#include "bt.h"
#include "suid_power.h"
#include "lan_to_name.h"
#include "snf.h"
#include "pthexec.h"
#include "ack_pending.h"
#include "map.h"

static t_a2b *g_head_a2b;
static int g_nb_a2b;

/* A and B of an a2b, the attachments of a sat or of an lte */
int a2b_side_ok(t_a2b *cur, int num)
{
  if (cur->sat)
    return sat_side_ok(cur->sat, num);
  if (cur->lte)
    return lte_side_ok(cur->lte, num);
  if (cur->bt)
    return 0;
  return ((num == 0) || (num == 1));
}

char *a2b_kind(t_a2b *cur)
{
  if (cur->bt)
    return "bt";
  return cur->sat ? "sat" : (cur->lte ? lte_kind(cur->lte) : "a2b");
}

t_a2b *a2b_exists(char *name)
{
  t_a2b *cur = g_head_a2b;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

/* the subscribers of its capture are told before its helper ends */
static void sky_gone(t_a2b *cur)
{
  if (cur->sat || cur->lte || cur->bt)
    pcap_relay_gone(cur->name, ITEM_SKY_NUM);
}

static void free_a2b(char *name)
{
  t_a2b *cur = a2b_exists(name);
  int num;
  for (num=0; num<cur->nb_side; num++)
    {
    snf_set(name, num, 0);
    leg_free(&(cur->side[num].leg));
    }
  /* a setting its process did not answer */
  for (num=0; num<A2B_NB_ASKED; num++)
    if (cur->asked[num].cmd[0])
      KERR_KO(&(cur->asked[num].llid), &(cur->asked[num].tid), "%s %s gone "
              "before its answer to %.100s", a2b_kind(cur), name,
              cur->asked[num].cmd);
  cfg_free_obj_id(cur->a2b_id);
  helper_free(&(cur->h));
  CHAIN_OUT(g_head_a2b, cur);
  g_nb_a2b -= 1;
  sky_gone(cur);
  if (cur->bt)
    map_bt_gone(name);
  free(cur->sat);
  free(cur->lte);
  free(cur->bt);
  free(cur);
  cfg_hysteresis_send_topo_info();
}

/* an a2b: sat, lte and bt NULL, two sides; a sat: its gateways from side
   0, its terminals from SAT_MAX_GW; an lte: its pdns from side 0, its ues
   from LTE_MAX_PDN; a bt: none */
t_a2b *a2b_alloc(int cli_llid, int cli_tid, char *name,
                         t_sat *sat, t_lte *lte, t_bt *bt)
{
  char dir[MAX_PATH_LEN];
  int i;
  t_a2b *cur = (t_a2b *) malloc(sizeof(t_a2b));
  if (!cur)
    KOUT("ERROR add %s: out of memory", name);
  memset(cur, 0, sizeof(t_a2b));
  strncpy(cur->name, name, MAX_NAME_LEN-1);
  cur->a2b_id = cfg_alloc_obj_id();
  cur->sat = sat;
  cur->lte = lte;
  cur->bt = bt;
  cur->nb_side = sat ? SAT_MAX_GW + sat->st :
                 (lte ? LTE_MAX_PDN + lte->ue : (bt ? 0 : 2));
  for (i = 0; i < cur->nb_side; i++)
    if (a2b_side_ok(cur, i))
      {
      cur->side[i].endp_type = endp_type_ethv;
      leg_init(&(cur->side[i].leg), item_a2b, name, i,
               pthexec_lan_port(cur->a2b_id, i), NULL);
      }
  CHAIN_IN(g_head_a2b, cur);
  g_nb_a2b += 1;
  snprintf(dir, MAX_PATH_LEN, "%s/%s", cfg_get_root_work(), A2B_DIR);
  helper_init(&(cur->h), type_hop_a2b, "a2b_suidroot", a2b_kind(cur), name,
              dir, cli_llid, cli_tid, free_a2b);
  cfg_hysteresis_send_topo_info();
  return cur;
}

static char *g_cnf_word[A2B_NB_CNF] =
  { "delay", "loss", "rate", "silentms", "jitter", "qsize", "bsize",
    "burstms", "framems", "damams", "reorder" };

static uint64_t g_profile_epoch;

char *a2b_cnf_word(int i)
{
  return g_cnf_word[i];
}

/* A and B of an a2b, gw<k> and st<k> of a sat, pdn<k> and ue<k> of an
   lte, dn<k> and ue<k> of an nr */
char *a2b_side_word(char *name, int num)
{
  static char w[4][16];
  static int turn;
  t_a2b *cur = a2b_exists(name);
  char *s = w[turn];
  turn = (turn + 1) % 4;
  if (cur && cur->sat && (num >= 0) && (num < SAT_MAX_SIDE))
    sat_side_word(num, s, 16);
  else if (cur && cur->lte && (num >= 0) && (num < LTE_MAX_SIDE))
    lte_side_word(cur->lte, num, s, 16);
  else if (cur && (!cur->sat) && (!cur->lte) && (!cur->bt) &&
           a2b_side_ok(cur, num))
    snprintf(s, 16, "%c", 'A' + num);
  else
    snprintf(s, 16, "%d", num);
  return s;
}

/* dir=<d> profile <name>[\n<text>]: the name, off for none, NULL when cmd
   is no profile */
char *a2b_profile_name(char *cmd, int *dir)
{
  static char name[MAX_PATH_LEN];
  char *p;
  int n = 0;
  if ((sscanf(cmd, "dir=%d%n", dir, &n) != 1) || (!n) ||
      (strncmp(cmd + n, " profile ", strlen(" profile "))))
    return NULL;
  memset(name, 0, MAX_PATH_LEN);
  strncpy(name, cmd + n + strlen(" profile "), MAX_PATH_LEN-1);
  p = strchr(name, '\n');
  if (p)
    *p = 0;
  return name;
}

/* the clock of the profiles of the net, started by the first one given
   while none plays */
static uint64_t profile_epoch(void)
{
  t_a2b *cur;
  char *nm;
  int i, d;
  for (cur = g_head_a2b; cur; cur = cur->next)
    {
    if (cur->profile[0][0] || cur->profile[1][0])
      return g_profile_epoch;
    for (i = 0; i < A2B_NB_ASKED; i++)
      if ((nm = a2b_profile_name(cur->asked[i].cmd, &d)) &&
          strcmp(nm, "off"))
        return g_profile_epoch;
    }
  g_profile_epoch = cloonix_get_usec();
  return g_profile_epoch;
}

/* a setting the a2b took, kept for dump commands */
static void cnf_apply(t_a2b *cur, char *cmd)
{
  char word[MAX_NAME_LEN], *p;
  int i, dir, val;
  memset(word, 0, MAX_NAME_LEN);
  if (cur->sat)
    item_keep(cur->sat->set, "sat", cur->name, cmd);
  else if (cur->lte)
    item_keep(cur->lte->set, a2b_kind(cur), cur->name, cmd);
  else if (cur->bt)
    item_keep(cur->bt->set, "bt", cur->name, cmd);
  else if (sscanf(cmd, "dir=%d", &dir) != 1)
    KERR("ERROR a2b %s: %s kept for nothing, no dir", cur->name, cmd);
  else if ((dir != 0) && (dir != 1))
    KERR("ERROR a2b %s: %s kept for nothing, dir %d", cur->name, cmd, dir);
  else if ((p = a2b_profile_name(cmd, &dir)) != NULL)
    {
    memset(cur->profile[dir], 0, MAX_PATH_LEN);
    if (strcmp(p, "off"))
      strncpy(cur->profile[dir], p, MAX_PATH_LEN-1);
    }
  else if (sscanf(cmd, "dir=%d cmd=%63s val=%d", &dir, word, &val) == 3)
    {
    for (i = 0; (i < A2B_NB_CNF) && strcmp(word, g_cnf_word[i]); i++);
    if (i == A2B_NB_CNF)
      KERR("WARNING a2b %s: %s is no setting dump commands knows",
           cur->name, word);
    else
      {
      cur->cnf_set[dir][i] = 1;
      cur->cnf_val[dir][i] = val;
      /* rate sets qsize and bsize by itself */
      if (!strcmp(word, "rate"))
        cur->cnf_set[dir][5] = cur->cnf_set[dir][6] = 0;
      }
    }
  else if (strstr(cmd, "unreplace_ipsrc"))
    memset(cur->cnf_repsrc[dir], 0, MAX_NAME_LEN);
  else if (strstr(cmd, "unreplace_ipdst"))
    memset(cur->cnf_repdst[dir], 0, MAX_NAME_LEN);
  else if ((p = strstr(cmd, "replace_ipsrc ")) != NULL)
    {
    memset(cur->cnf_repsrc[dir], 0, MAX_NAME_LEN);
    strncpy(cur->cnf_repsrc[dir], p + strlen("replace_ipsrc "),
            MAX_NAME_LEN-1);
    }
  else if ((p = strstr(cmd, "replace_ipdst ")) != NULL)
    {
    memset(cur->cnf_repdst[dir], 0, MAX_NAME_LEN);
    strncpy(cur->cnf_repdst[dir], p + strlen("replace_ipdst "),
            MAX_NAME_LEN-1);
    }
}

/* the answer of the a2b to a setting: kept once it took it */
static void cnf_answer(t_a2b *cur, int llid, int tid, int ok)
{
  int i;
  for (i = 0; i < A2B_NB_ASKED; i++)
    if ((cur->asked[i].cmd[0]) && (cur->asked[i].llid == llid) &&
        (cur->asked[i].tid == tid))
      {
      if (ok)
        cnf_apply(cur, cur->asked[i].cmd);
      memset(&(cur->asked[i]), 0, sizeof(t_a2b_asked));
      return;
      }
  KERR("WARNING %s %s: an answer %d %d to a setting not recorded, dump "
       "commands does not know it", a2b_kind(cur), cur->name, llid, tid);
}

void a2b_cnf_asked(t_a2b *cur, int llid, int tid, char *cmd)
{
  char *p;
  int i;
  for (i = 0; (i < A2B_NB_ASKED) && (cur->asked[i].cmd[0]); i++);
  if (i == A2B_NB_ASKED)
    KERR("WARNING %s %s: %d settings waiting already, %.100s not recorded "
         "for dump commands", a2b_kind(cur), cur->name, A2B_NB_ASKED, cmd);
  else
    {
    cur->asked[i].llid = llid;
    cur->asked[i].tid = tid;
    /* a profile is kept by its name, the first line */
    strncpy(cur->asked[i].cmd, cmd, MAX_PATH_LEN-1);
    if ((p = strchr(cur->asked[i].cmd, '\n')) != NULL)
      *p = 0;
    }
}

static int replace_check(char *input, char *what, int *dir,
                         unsigned char targ[4], unsigned char src[4])
{
  char word[MAX_NAME_LEN], from[MAX_NAME_LEN], to[MAX_NAME_LEN], more;
  return ((sscanf(input, "dir=%d %63s %63s with %63s %c", dir, word, from,
                  to, &more) == 4) && (!strcmp(word, what)) &&
          (inet_pton(AF_INET, from, targ) == 1) &&
          (inet_pton(AF_INET, to, src) == 1));
}

static int param_config_check(char *input, int *dir,
                              unsigned char targ[4], unsigned char src[4])
{
  long long val;
  int result = -1;
  char cmd[MAX_PATH_LEN];
  if (sscanf(input, "dir=%d cmd=%299s val=%lld", dir, cmd, &val) == 3)
    {
    if ((val >= INT_MIN) && (val <= INT_MAX))
      result = 1;
    }
  else if (strstr(input, "unreplace_ipdst"))
    {
    if (sscanf(input, "dir=%d", dir) == 1)
      result = 2;
    }
  else if (strstr(input, "unreplace_ipsrc"))
    {
    if (sscanf(input, "dir=%d", dir) == 1)
      result = 3;
    }
  else if (replace_check(input, "replace_ipdst", dir, targ, src))
    result = 4;
  else if (replace_check(input, "replace_ipsrc", dir, targ, src))
    result = 5;
  return result;
}

void a2b_pid_resp(int llid, char *name, int pid)
{
  t_a2b *cur = a2b_exists(name);
  if (helper_pid_resp(llid, name, pid))
    {
    utils_send_status_ok(&(cur->h.cli_llid), &(cur->h.cli_tid));
    cfg_hysteresis_send_topo_info();
    }
}

void a2b_sigdiag_resp(int llid, char *line)
{
  char name[MAX_NAME_LEN];
  char why[MAX_PATH_LEN];
  t_a2b *cur;
  int cli_llid, cli_tid, n = 0;

  if (sscanf(line,
  "a2b_suidroot_ok %63s", name) == 1)
    helper_root_ok(llid);

  /* llid 0: a place of the map to an ue, or to a kvm of a bt */
  else if ((sscanf(line,
  "a2b_param_config_ok 0 %d %63s", &cli_tid, name) == 2))
    {
    cur = a2b_exists(name);
    if (!(cur && cur->bt))
      map_lte_resp(name, cli_tid, 1, NULL);
    }

  else if ((sscanf(line,
  "a2b_param_config_ko 0 %d %63s %n", &cli_tid, name, &n) == 2) && n)
    {
    cur = a2b_exists(name);
    if (cur && cur->bt)
      KERR("ERROR bt %s refused the place of a kvm: %s", name, line + n);
    else
      map_lte_resp(name, cli_tid, 0, line + n);
    }

  else if (sscanf(line,
  "a2b_param_config_ok %d %d %63s%n", &cli_llid, &cli_tid, name, &n) == 3)
    {
    /* a show of a sat or an lte answers its state after the name, it is
       not recorded */
    cur = a2b_exists(name);
    if (cur && (line[n] != ' '))
      cnf_answer(cur, cli_llid, cli_tid, 1);
    if (msg_exist_channel(cli_llid))
      send_status_ok(cli_llid, cli_tid, (line[n] == ' ') ? line + n + 1 :
                     name);
    else
      KERR("WARNING cnf a2b %s answered ok, its client left", name);
    }

  else if ((sscanf(line,
  "a2b_param_config_ko %d %d %63s %n", &cli_llid, &cli_tid, name, &n) == 3) && n)
    {
    cur = a2b_exists(name);
    if (cur)
      cnf_answer(cur, cli_llid, cli_tid, 0);
    if (msg_exist_channel(cli_llid))
      {
      if (line[n])
        snprintf(why, MAX_PATH_LEN-1, "cnf %s refused: %s", name, line + n);
      else
        snprintf(why, MAX_PATH_LEN-1, "cnf %s refused by the a2b", name);
      send_status_ko(cli_llid, cli_tid, why);
      }
    else
      KERR("WARNING cnf a2b %s answered ko, its client left", name);
    }

  else if (sscanf(line, "bt_kvm_up %63s %63s", name, why) == 2)
    bt_kvm_state(name, why, 1);

  else if (sscanf(line, "bt_kvm_down %63s %63s", name, why) == 2)
    bt_kvm_state(name, why, 0);

  else if ((sscanf(line, "sat_sky_ok %63s on=%d", name, &n) == 2) ||
           (sscanf(line, "lte_sky_ok %63s on=%d", name, &n) == 2) ||
           (sscanf(line, "bt_sky_ok %63s on=%d", name, &n) == 2))
    item_sky_resp(name, 1, n, NULL);

  else if (((sscanf(line, "sat_sky_ko %63s %n", name, &n) == 1) ||
            (sscanf(line, "lte_sky_ko %63s %n", name, &n) == 1) ||
            (sscanf(line, "bt_sky_ko %63s %n", name, &n) == 1)) && n)
    item_sky_resp(name, 0, 0, line + n);

  else
    KERR("ERROR a2b answer unknown: %s", line);
}

t_a2b *a2b_get_first(int *nb_a2b)
{
  *nb_a2b = g_nb_a2b;
  return g_head_a2b;
}

void a2b_topo_endp_push(void)
{
  t_a2b *cur;
  int i;
  for (cur = g_head_a2b; cur; cur = cur->next)
    for (i=0; i<cur->nb_side; i++)
      if (cur->side[i].leg.lan[0])
        cfg_topo_endp_push(cur->name, i, cur->side[i].endp_type,
                           cur->side[i].leg.lan);
}

void a2b_add(int cli_llid, int cli_tid, char *name)
{
  t_a2b *cur = a2b_alloc(cli_llid, cli_tid, name, NULL, NULL, NULL);
  char *argv[7] = { utils_bin("a2b"), cfg_get_cloonix_name(),
                    cfg_get_root_work(), name, cur->side[0].leg.vhost,
                    cur->side[1].leg.vhost, NULL };
  suid_power_spawn(argv);
}

static int leg_waits(t_a2b *cur)
{
  int i;
  for (i = 0; i < cur->nb_side; i++)
    if (cur->side[i].leg.wait)
      return 1;
  return 0;
}

/* 1 while a request on it is in flight, -1 no a2b of that name, 0 free */
int a2b_busy(char *name)
{
  t_a2b *cur = a2b_exists(name);
  if (!cur)
    return -1;
  return (cur->h.cli_llid || leg_waits(cur));
}

void a2b_left_lan(char *name)
{
  t_a2b *cur = a2b_exists(name);
  if (leg_waits(cur))
    return;
  if (!cur->h.stopped)
    {
    sky_gone(cur);
    /* its kvm off the air before the air goes */
    if (cur->bt)
      map_bt_gone(name);
    }
  helper_stop(&(cur->h));
}

void a2b_del(int cli_llid, int cli_tid, char *name)
{
  t_a2b *cur = a2b_exists(name);
  int num;
  if (a2b_busy(name))
    {
    /* no client: the del all, it asks again */
    if (cli_llid)
      del_when_free(cli_llid, cli_tid, name, "a2b", a2b_busy, a2b_del);
    return;
    }
  cur->h.cli_llid = cli_llid;
  cur->h.cli_tid = cli_tid;
  for (num=0; num<cur->nb_side; num++)
    {
    snf_set(name, num, 0);
    leg_leave(&(cur->side[num].leg));
    }
  a2b_left_lan(name);
}

/* 0: cmd is no profile; 6 a profile, a name of one line then its text;
   7 off; -1 a profile it cannot send */
static int profile_check(char *cmd, int *dir)
{
  char *name = a2b_profile_name(cmd, dir);
  char *text = strchr(cmd, '\n');
  int i;
  if (!name)
    return 0;
  if (((*dir != 0) && (*dir != 1)) || (!name[0]) ||
      (strlen(name) > MAX_A2B_PROFILE_NAME))
    return -1;
  for (i = 0; name[i]; i++)
    if ((unsigned char) name[i] < 0x20)
      return -1;
  if (!strcmp(name, "off"))
    return text ? -1 : 7;
  if ((!text) || (strlen(text + 1) > MAX_A2B_PROFILE_LEN))
    return -1;
  return 6;
}

int a2b_param_config(int llid, int tid, char *name, char *cmd)
{
  int ret, dir, result = -1, len = strlen(cmd) + 2 * MAX_PATH_LEN;
  char *msg;
  unsigned char targ[4];
  unsigned char src[4];
  t_a2b *cur = a2b_exists(name);
  if ((!cur) || cur->sat || cur->lte || cur->bt)
    return -1;
  msg = (char *) clownix_malloc(len, 5);
  memset(msg, 0, len);
  ret = profile_check(cmd, &dir);
  if (ret == 0)
    ret = param_config_check(cmd, &dir, targ, src);
  result = 0;
  if (ret == 1)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s dir_cmd_val=%s", llid, tid, name, cmd);
  else if (ret == 2)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s unreplace_ipdst dir=%d",
             llid, tid, name, dir);
  else if (ret == 3)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s unreplace_ipsrc dir=%d",
             llid, tid, name, dir);
  else if (ret == 4)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s replace_ipdst "
             "dir=%d %hhu.%hhu.%hhu.%hhu with %hhu.%hhu.%hhu.%hhu",
             llid, tid, name, dir,
             targ[0], targ[1], targ[2], targ[3],
             src[0], src[1], src[2], src[3]);
  else if (ret == 5)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s replace_ipsrc "
             "dir=%d %hhu.%hhu.%hhu.%hhu with %hhu.%hhu.%hhu.%hhu",
             llid, tid, name, dir,
             targ[0], targ[1], targ[2], targ[3],
             src[0], src[1], src[2], src[3]);
  else if (ret == 6)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s profile dir=%d epoch=%llu%s",
             llid, tid, name, dir, (unsigned long long) profile_epoch(),
             strchr(cmd, '\n'));
  else if (ret == 7)
    snprintf(msg, len-1,
             "a2b_param_config %d %d %s profile dir=%d off",
             llid, tid, name, dir);
  else
    result = -1;
  if (result == 0)
    {
    a2b_cnf_asked(cur, llid, tid, cmd);
    rpct_send_sigdiag_msg(cur->h.llid, type_hop_a2b, msg);
    }
  clownix_free(msg, __FUNCTION__);
  return result;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "leg.h"
#include "helper.h"
typedef struct t_side_a2b
{
  t_leg leg;
  int  endp_type;
} t_side_a2b;

/* the settings of an a2b, per direction, for dump commands */
#define A2B_NB_CNF 11
#define A2B_NB_ASKED 8
typedef struct t_a2b_asked
{
  int llid;
  int tid;
  char cmd[MAX_PATH_LEN];
} t_a2b_asked;

struct t_sat;
struct t_lte;
struct t_bt;

#if (LTE_MAX_SIDE > SAT_MAX_SIDE)
#error the sides of an lte do not fit those of a helper record
#endif

/* the record of a helper: an a2b of two sides, a sat or an lte of their
   attachments, a bt of none (sat.c, lte.c, bt.c) */
typedef struct t_a2b
{
  char name[MAX_NAME_LEN];
  int nb_side;
  struct t_sat *sat;
  struct t_lte *lte;
  struct t_bt *bt;
  t_side_a2b side[SAT_MAX_SIDE];
  int cnf_set[2][A2B_NB_CNF];
  int cnf_val[2][A2B_NB_CNF];
  char cnf_repsrc[2][MAX_NAME_LEN];
  char cnf_repdst[2][MAX_NAME_LEN];
  char profile[2][MAX_PATH_LEN];
  t_a2b_asked asked[A2B_NB_ASKED];
  t_helper h;
  int a2b_id;
  struct t_a2b *prev;
  struct t_a2b *next;
} t_a2b;

t_a2b *a2b_get_first(int *nb_a2b);
void a2b_pid_resp(int llid, char *name, int pid);
void a2b_sigdiag_resp(int llid, char *line);
t_a2b *a2b_exists(char *name);
int a2b_busy(char *name);
char *a2b_cnf_word(int i);
char *a2b_side_word(char *name, int num);
int a2b_side_ok(t_a2b *cur, int num);
t_a2b *a2b_alloc(int cli_llid, int cli_tid, char *name,
                         struct t_sat *sat, struct t_lte *lte,
                         struct t_bt *bt);
char *a2b_kind(t_a2b *cur);
void a2b_cnf_asked(t_a2b *cur, int llid, int tid, char *cmd);
char *a2b_profile_name(char *cmd, int *dir);

void a2b_add(int llid, int tid, char *name);
void a2b_del(int llid, int tid, char *name);
/* its delete goes on once its legs are out of their lans */
void a2b_left_lan(char *name);
void a2b_topo_endp_push(void);
int a2b_param_config(int llid, int tid, char *name, char *cmd);

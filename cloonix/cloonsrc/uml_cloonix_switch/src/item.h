/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* the parts shared by the items of many attachments, sat and lte: the
   settings they took, for dump commands, and the capture of their medium */
#ifndef ITEM_H
#define ITEM_H
#if (SAT_SKY_NUM != LTE_SKY_NUM)
#error the capture of a sat and of an lte share one num
#endif
#define ITEM_SKY_NUM SAT_SKY_NUM
#define ITEM_NB_SET 128
#if (MAX_SAT_VAL_LEN != MAX_LTE_VAL_LEN)
#error a setting of a sat and of an lte share one length
#endif
typedef struct t_item_set
{
  char iface[MAX_NAME_LEN];
  char key[24];
  char val[MAX_SAT_VAL_LEN + 1];
} t_item_set;

/* the capture of the medium of an item: asked, served, why it is not */
typedef struct t_sky
{
  int want;
  int on;
  /* asked of the helper, not answered */
  int asked;
  char why[MAX_PATH_LEN];
} t_sky;

void item_keep(t_item_set *set, char *kind, char *name, char *cmd);
int item_cnf(int llid, int tid, char *name, char *cmd, char *why);
void item_sky(int llid, int tid, char *name, int on);
void item_sky_resp(char *name, int ok, int on, char *why);
int item_sky_on(char *name);
int item_sky_up(char *name);
#endif

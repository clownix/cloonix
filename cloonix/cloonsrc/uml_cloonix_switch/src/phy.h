/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "leg.h"
typedef struct t_phy
{
  char name[MAX_NAME_LEN];
  unsigned char mac_addr[8];
  t_leg leg;
  /* the client of its add, then of its delete; its delete asked */
  int  llid;
  int  tid;
  int  del_sent;
  int  phy_id;
  int  num_macvlan;
  int  endp_type;
  struct t_phy *prev;
  struct t_phy *next;
} t_phy;

t_phy *phy_get_first(int *nb_phy);
void phy_resp_msg_phy(int is_ko, int is_add, char *name, int num, char *vhost);
int  phy_unfit(char *name, int absorb, char *why);
void phy_add(int llid, int tid, char *name, int type);
void phy_del(int llid, int tid, char *name);
/* its delete goes on, its leg out of its lan */
void phy_left_lan(char *name);
void phy_topo_endp_push(void);
t_phy *phy_exists_vhost(char *name);
int phy_busy(char *name);

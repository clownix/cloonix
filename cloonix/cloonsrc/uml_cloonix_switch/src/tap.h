/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "leg.h"
typedef struct t_tap
{
  char name[MAX_NAME_LEN];
  t_leg leg;
  unsigned char mac_addr[8];
  /* the client of its add, then of its delete; its delete asked */
  int  llid;
  int  tid;
  int  del_sent;
  int  tap_id;
  int  endp_type;
  struct t_tap *prev;
  struct t_tap *next;
} t_tap;

t_tap *tap_get_first(int *nb_tap);
void tap_resp_msg_tap(int is_ko, int is_add, char *name);
t_tap *tap_exists(char *name);
int tap_busy(char *name);
void tap_add(int llid, int tid, char *name);
void tap_del(int llid, int tid, char *name);
/* its delete goes on, its leg out of its lan */
void tap_left_lan(char *name);
void tap_topo_endp_push(void);

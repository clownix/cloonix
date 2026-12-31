/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef LEG_H
#define LEG_H
/* a leg: one end of an item that goes on a lan, the eth of a cnt or of a
   kvm, the side of an a2b, a tap, a phy, a nat; a c2c has its own way,
   c2c_chainlan.c */
typedef struct t_leg
{
  int item;
  char name[MAX_NAME_LEN];
  int num;
  char vhost[MAX_NAME_LEN];
  /* zeros for a nat, an a2b */
  unsigned char mac[6];
  /* the lan asked, then the lan cloonix-lan has it in */
  char lan_added[MAX_NAME_LEN];
  char lan[MAX_NAME_LEN];
  /* what cloonix-lan has yet to answer of it, the client that waits */
  int wait;
  int llid;
  int tid;
  /* the delete of its item runs */
  int stopped;
} t_leg;

void leg_init(t_leg *l, int item, char *name, int num, char *vhost,
              unsigned char *mac);
/* the leg num of the item of that name, NULL for none */
t_leg *leg_find(char *name, int num);
/* a plug or an unplug asked by a client, answered there or by the answer of
   cloonix-lan */
void leg_plug(t_leg *l, int llid, int tid, char *lan);
void leg_unplug(t_leg *l, int llid, int tid, char *lan);
/* its item is deleted: out of its lan; freed: nothing left behind */
void leg_leave(t_leg *l);
void leg_free(t_leg *l);
/* the answers of cloonix-lan */
void leg_plugged(t_leg *l, int is_ko, char *lan);
void leg_unplugged(t_leg *l, int is_ko, char *lan);
#endif

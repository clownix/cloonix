/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The lans, bridges of the kernel in the namespace of this process. Each
   function: 0 when what was asked is true, else -1 with its KERR. */
int lan_add(char *lan);
int lan_del(char *lan);
/* put with those that leave; those deleted, all at once */
int lan_leaves(char *lan);
int lans_left(void);
/* the spanning tree of a lan */
int lan_stp(char *lan, int on);
/* isolated: no frame between two ports that are so */
int lan_plug(char *lan, char *name, int num, char *vhost, int isolated);
int lan_unplug(char *lan, char *name, int num, char *vhost);
/* the mac of a port, a macvlan that takes its guest's */
int lan_port_mac(char *vhost, char *mac);
/* each LAN_BEAT cs */
void lan_beat(void *data);
#define LAN_BEAT 1000
/* a line for each lan and for each of its ports, or for lan alone: 0, or -1
   when it is not there; out is given each line */
int lan_dump(char *lan, void (*out)(char *line));

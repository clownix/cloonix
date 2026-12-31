/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The links between the host and the net: the veth of a tap, a card of the
   host taken whole or by a macvlan. Each function: 0, else -1 with its
   KERR. */
/* before this process enters the namespace of the net: what it keeps of the
   host, a socket for its links and its namespace */
void host_link_open(void);
/* once in it */
void host_link_net(void);
/* the net ends: the cards it still has go back to the host */
void host_link_end(void);
int host_tap_add(char *name, char *vhost, char *mac);
int host_tap_del(char *name, char *vhost);
int host_phy_add(char *name, char *vhost, char *mac);
int host_phy_del(char *name, char *vhost);
int host_macvlan_add(char *name, char *vhost, char *mac);
int host_macvlan_del(char *name, char *vhost);

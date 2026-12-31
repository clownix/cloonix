/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* before root is dropped, in the netns */
void port_ring_open(void);
/* its frames to the receivers of sock */
void port_ring_serve(char *sock);
/* the index of the port in the netns, 0 while it is not there */
void port_ring_index(int ifindex);
void port_ring_label_set(char *port, char *name_num);
char *port_ring_label(void);

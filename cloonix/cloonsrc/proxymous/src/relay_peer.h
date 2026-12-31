/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The connections of a tcp port of the net, each relayed to a unix socket
   behind: of the doors port to doorways, of the web port to the gui server. */

/* tls: NULL for a peer in clear; known: the back answered it, which it does
   past the password only, or by a 401 that ends */
typedef struct t_relay_peer
{
  struct t_relay_port *port;
  int llid_front;
  int llid_back;
  long long born;
  int got_bytes;
  int known;
  void *tls;
  int drain_beats;
  t_relay_end in;     /* the reads from the client */
  t_relay_end out;    /* the reads from the back */
  struct t_relay_peer *prev;
  struct t_relay_peer *next;
} t_relay_peer;

/* most: its connections; drain_max: the beats a client has to read the end
   of its answer; said_refused: a client that ends with no password shown */
typedef struct t_relay_port
{
  const char *name;
  int most;
  int drain_max;
  int said_refused;
  t_relay_way *in;
  t_relay_way *out;
  int nb;
  int draining;
  t_say full;
  unsigned long gave_place;
  t_relay_peer *head;
} t_relay_port;

/* room for one more, the oldest that has not shown the password closed for
   it; 0 when all have */
int  relay_peer_room(t_relay_port *port);
t_relay_peer *relay_peer_alloc(t_relay_port *port, int front, int back);
void relay_peer_free(t_relay_peer *cur);
t_relay_peer *relay_peer_find(t_relay_port *port, int llid);
/* the back is gone: the peer ends once its client has read */
void relay_peer_drain(t_relay_peer *cur);
void relay_peer_broken(t_relay_port *port, int llid);
/* bytes come from the client, -1 when they end it, and from the back */
int  relay_peer_from_front(t_relay_peer *cur, int len, char *buf);
void relay_peer_from_back(t_relay_peer *cur, int len, char *buf);
/* each beat with traffic, each second */
void relay_peer_beat(t_relay_port *port);
void relay_peer_second(t_relay_port *port);

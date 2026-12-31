/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "proxy_box.h"
#include "proxy_tls.h"
#include "relay_peer.h"

t_relay_peer *relay_peer_find(t_relay_port *port, int llid)
{
  t_relay_peer *cur = port->head;
  while (cur && (cur->llid_front != llid) && (cur->llid_back != llid))
    cur = cur->next;
  return cur;
}

void relay_peer_free(t_relay_peer *cur)
{
  if (cur->tls)
    proxy_tls_free(cur->tls);
  if (msg_exist_channel(cur->llid_front))
    msg_delete_channel(cur->llid_front);
  if (msg_exist_channel(cur->llid_back))
    msg_delete_channel(cur->llid_back);
  if (cur->next)
    cur->next->prev = cur->prev;
  if (cur->prev)
    cur->prev->next = cur->next;
  else
    cur->port->head = cur->next;
  cur->port->nb -= 1;
  free(cur);
}

t_relay_peer *relay_peer_alloc(t_relay_port *port, int front, int back)
{
  t_relay_peer *cur = (t_relay_peer *) calloc(1, sizeof(t_relay_peer));
  if (!cur)
    KOUT("ERROR %s port: no memory for a connection", port->name);
  cur->port = port;
  cur->llid_front = front;
  cur->llid_back = back;
  cur->born = peer_clock_ms();
  cur->next = port->head;
  if (port->head)
    port->head->prev = cur;
  port->head = cur;
  port->nb += 1;
  return cur;
}

int relay_peer_room(t_relay_port *port)
{
  t_relay_peer *cur, *oldest = NULL;
  if (port->nb < port->most)
    return 1;
  for (cur = port->head; cur; cur = cur->next)
    if ((!cur->known) && (!cur->drain_beats))
      oldest = cur;
  if (!oldest)
    {
    KERR("WARNING %s port: %d connections, the most, all with the password, "
         "a new one closed", port->name, port->most);
    return 0;
    }
  port->gave_place += 1;
  if (say_due(&(port->full)))
    KERR("WARNING %s port: %d connections, the most, the oldest with no "
         "password shown closed for a new one (%lu so far)", port->name,
         port->most, port->gave_place);
  relay_peer_free(oldest);
  return 1;
}

/* one timer a peer that drains */
static void drain_beat(void *data)
{
  t_relay_port *port = (t_relay_port *) data;
  t_relay_peer *next, *cur;
  int left, again = 0;
  for (cur = port->head; cur; cur = next)
    {
    next = cur->next;
    if (!cur->drain_beats)
      continue;
    cur->drain_beats -= 1;
    left = msg_exist_channel(cur->llid_front) ?
           (int) msg_mngt_get_tx_queue_len(cur->llid_front) : 0;
    if (left && cur->drain_beats)
      again = 1;
    else
      {
      if (left)
        KERR("ERROR %s port: a client stopped reading, %d bytes of its last "
             "answer dropped", port->name, left);
      relay_peer_free(cur);
      }
    }
  port->draining = again;
  if (again)
    clownix_timeout_add(1, drain_beat, data, NULL, NULL);
}

void relay_peer_drain(t_relay_peer *cur)
{
  if (msg_exist_channel(cur->llid_back))
    msg_delete_channel(cur->llid_back);
  cur->llid_back = 0;
  cur->drain_beats = cur->port->drain_max;
  if (!cur->port->draining)
    clownix_timeout_add(1, drain_beat, cur->port, NULL, NULL);
  cur->port->draining = 1;
}

void relay_peer_broken(t_relay_port *port, int llid)
{
  char who[MAX_NAME_LEN];
  t_relay_peer *cur = relay_peer_find(port, llid);
  if (!cur)
    {
    KERR("ERROR %s port: llid %d broken, it is of no connection", port->name,
         llid);
    return;
    }
  if (port->said_refused && (llid == cur->llid_back) && (!cur->known))
    {
    peer_of_fd(get_fd_with_llid(cur->llid_front), who, sizeof(who));
    KERR("WARNING %s port: %s refused, it has not shown the password",
         port->name, who);
    }
  if ((llid == cur->llid_back) && (!cur->drain_beats) &&
      (msg_exist_channel(cur->llid_front)) &&
      (msg_mngt_get_tx_queue_len(cur->llid_front)))
    relay_peer_drain(cur);
  else
    relay_peer_free(cur);
}

/* One that is behind stops the reads from the other. */
static void flow(t_relay_peer *cur)
{
  relay_flow(cur->port->out, &(cur->out), cur->llid_back, cur->llid_front);
  relay_flow(cur->port->in, &(cur->in), cur->llid_front, cur->llid_back);
}

static void plain_to_back(void *user, int len, char *buf)
{
  proxy_traf_unix_tx(((t_relay_peer *) user)->llid_back, len, buf);
}

static void cipher_to_front(void *user, int len, char *buf)
{
  proxy_traf_tcp_tx(((t_relay_peer *) user)->llid_front, len, buf);
}

int relay_peer_from_front(t_relay_peer *cur, int len, char *buf)
{
  relay_read(cur->port->in, len);
  if (!cur->tls)
    plain_to_back(cur, len, buf);
  else if (proxy_tls_rx_cipher(cur->tls, len, buf, plain_to_back,
                               cipher_to_front, cur))
    return -1;
  flow(cur);
  return 0;
}

void relay_peer_from_back(t_relay_peer *cur, int len, char *buf)
{
  cur->known = 1;
  relay_read(cur->port->out, len);
  if (!cur->tls)
    cipher_to_front(cur, len, buf);
  else if (proxy_tls_tx_plain(cur->tls, len, buf, cipher_to_front, cur))
    {
    relay_peer_broken(cur->port, cur->llid_back);
    return;
    }
  flow(cur);
}

void relay_peer_beat(t_relay_port *port)
{
  t_relay_peer *cur;
  for (cur = port->head; cur; cur = cur->next)
    if (!cur->drain_beats)
      flow(cur);
}

/* The connections that never sent a byte or never finished their tls
   handshake, closed after PEER_START_S. */
void relay_peer_second(t_relay_port *port)
{
  static t_say wrong;
  t_relay_peer *next, *cur;
  long long now = peer_clock_ms();
  int all = port->nb, nb = 0;
  for (cur = port->head; cur; cur = next)
    {
    next = cur->next;
    all -= 1;
    if ((!cur->drain_beats) && (now - cur->born >= PEER_START_S * 1000) &&
        ((!cur->got_bytes) || (cur->tls && (!proxy_tls_done(cur->tls)))))
      {
      relay_peer_free(cur);
      nb += 1;
      }
    }
  if (all && say_due(&wrong))
    KERR("ERROR %s port: %d connections counted that are not there",
         port->name, all);
  if (nb)
    KERR("WARNING %s port: %d connection(s) with no first byte or tls "
         "handshake in %d s, closed", port->name, nb, PEER_START_S);
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The gateway of a nat, a sat or an lte that is told of its plug by the
   kernel, in a namespace of a user: once when it is put on a lan, no more
   after; and when the kernel had more links to tell than its socket holds,
   once too often, with no error that the loop would take for its own. Built
   and run by check_io.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include "io_clownix.h"
#include "intf_flags.h"

#define MADE "ip link add x0 type veth peer name x1 && ip link add y0 type " \
             "veth peer name y1 && ip link add b0 type bridge && " \
             "ip link set x1 up && ip link set b0 up"
#define PLUG "ip link set x0 master b0 && ip link set x0 up"
#define CROWD "i=0; while [ $i -lt 3000 ]; do echo link set y0 mtu " \
              "$((1400 + i % 2)); i=$((i+1)); done | ip -batch -"

/* all that waits read, as many turns as it takes */
static int told(t_tap *t)
{
  char c;
  int said = tap_plugged(t);
  while (recv(t->plug_fd, &c, 1, MSG_PEEK) > 0)
    said |= tap_plugged(t);
  return said;
}

int main(void)
{
  static t_tap t;
  int i, first, plugged = 0, again, err = 0, crowd;
  socklen_t len = sizeof(err);
  if (system(MADE))
    {
    printf("(links_check: no veth nor bridge for a user here, skipped)\n");
    return 0;
    }
  strcpy(t.name, "x0");
  strcpy(t.label, "links_check");
  tap_plug_open(&t, "/proc/self/ns/net");
  first = told(&t);
  if (system(PLUG))
    return 1;
  for (i = 0; (i < 50) && (!plugged); i++)
    {
    usleep(100000);
    plugged = told(&t);
    }
  again = told(&t);
  if (system(CROWD))
    return 1;
  getsockopt(t.plug_fd, SOL_SOCKET, SO_ERROR, &err, &len);
  crowd = told(&t);
  printf("links_check: at rest %d, on a lan %d, then %d; behind a crowd of "
         "links %d, the error of its socket %d, then %d\n", first, plugged,
         again, crowd, err, told(&t));
  return (first || (!plugged) || again || (!crowd) || err);
}

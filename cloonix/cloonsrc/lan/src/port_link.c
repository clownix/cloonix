/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <errno.h>

#include "io_clownix.h"
#include "intf_flags.h"
#include "mtu_follow.h"
#include "port_link.h"

/* The interfaces whose cable is cut (link=down): kept down by a plug, which
   sets an interface up; forgotten at the birth of the interface (vhost_up),
   its name possibly of a gone one. */
#define MAX_CUT 512
static char g_cut[MAX_CUT][MAX_NAME_LEN];

static int cut_idx(char *vhost)
{
  int i;
  for (i = 0; i < MAX_CUT; i++)
    if ((g_cut[i][0]) && (!strcmp(g_cut[i], vhost)))
      return i;
  return -1;
}

static void cut_forget(char *vhost)
{
  int i = cut_idx(vhost);
  if (i >= 0)
    memset(g_cut[i], 0, MAX_NAME_LEN);
}

static int cut_keep(char *vhost)
{
  int i;
  if (cut_idx(vhost) >= 0)
    return 0;
  for (i = 0; i < MAX_CUT; i++)
    if (!g_cut[i][0])
      {
      strncpy(g_cut[i], vhost, MAX_NAME_LEN-1);
      return 0;
      }
  KERR("WARNING %d interfaces cut already, %s not cut", MAX_CUT, vhost);
  return -1;
}

int port_link_up_unless_cut(char *vhost)
{
  if (cut_idx(vhost) >= 0)
    {
    KTRC("%s kept down, its cable is cut", vhost);
    return 0;
    }
  return set_intf_flags_iff_up_down(vhost, 1);
}

int port_link_born(char *name, int num, char *vhost)
{
  int result;
  cut_forget(vhost);
  result = set_intf_flags_iff_up_down(vhost, 1);
  if (result)
    KERR("ERROR %s %d: %s cannot be set up: %s", name, num, vhost,
         strerror(errno));
  else
    mtu_follow_born(vhost);
  return result;
}

int port_link_set(char *name, int num, char *vhost, int up)
{
  int result;
  if (up)
    cut_forget(vhost);
  else if (cut_keep(vhost))
    return -1;
  result = set_intf_flags_iff_up_down(vhost, up);
  if (result)
    {
    KERR("ERROR %s %d: %s cannot be set %s: %s", name, num, vhost,
         up ? "up" : "down", strerror(errno));
    if (!up)
      cut_forget(vhost);
    }
  return result;
}

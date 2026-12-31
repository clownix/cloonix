/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>

#include "io_clownix.h"
#include "net_phy.h"

/* The cards of the host: the interfaces with a device under them. */
t_topo_info_phy *net_phy_get(int *nb)
{
  static t_topo_info_phy phy[MAX_PHY];
  char path[MAX_PATH_LEN];
  struct dirent *ent;
  DIR *dir = opendir("/sys/class/net");
  *nb = 0;
  memset(phy, 0, sizeof(phy));
  if (!dir)
    {
    KERR("ERROR /sys/class/net: %s", strerror(errno));
    return phy;
    }
  while ((ent = readdir(dir)) != NULL)
    {
    snprintf(path, sizeof(path), "/sys/class/net/%.200s/device/uevent",
             ent->d_name);
    if ((ent->d_name[0] == '.') || (access(path, F_OK)))
      continue;
    if (*nb == MAX_PHY)
      {
      KERR("WARNING more than %d physical interfaces, %s and those after are "
           "not told", MAX_PHY, ent->d_name);
      break;
      }
    strncpy(phy[*nb].name, ent->d_name, MAX_NAME_LEN-1);
    *nb += 1;
    }
  closedir(dir);
  return phy;
}

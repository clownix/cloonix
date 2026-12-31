/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <sys/stat.h>

#include "io_clownix.h"
#include "flow_item.h"

void rpct_recv_pid_req(int llid, int tid, char *name, int num)
{
  ctrl_link_pid_req(llid, tid, name, num);
}

void rpct_recv_kil_req(int llid, int tid)
{
  ctrl_link_stop();
}

void flow_item_args(t_flow_item *it, int argc, char **argv, int nb,
                    const char *dir)
{
  int i;
  if (argc != nb + 1)
    KOUT("ERROR %d arguments, %d expected", argc - 1, nb);
  for (i = 1; i < argc; i++)
    if ((i == 2) ? (!path_is_sane(argv[i])) : (!name_is_sane(argv[i])))
      KOUT("ERROR its argument %d refused", i);
  umask(0000);
  it->net = argv[1];
  it->root = argv[2];
  it->name = argv[3];
  snprintf(it->netns, sizeof(it->netns), "%s%s_%s", PATH_NAMESPACE,
           BASE_NAMESPACE, it->net);
  snprintf(it->ctrl, sizeof(it->ctrl), "%s/%s/c%s", it->root, dir, it->name);
  snprintf(it->stat, sizeof(it->stat), "%s/%s/%s.stats", it->root, dir,
           it->name);
  set_cloonix_name(it->net);
}

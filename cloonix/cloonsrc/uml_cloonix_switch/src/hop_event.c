/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "hop_event.h"
#include "doorways_mngt.h"
#include "lan_drv.h"
#include "snf.h"
#include "nat.h"
#include "a2b.h"
#include "c2c.h"
#include "suid_power.h"
#include "gui_server_mngt.h"
#include "proxymous.h"

void rpct_recv_pid_resp(int llid, int tid, char *name, int num,
                        int toppid, int pid)
{
  if (tid == type_hop_suid_power)
    suid_power_pid_resp(llid, tid, name, pid);
  else if (tid == type_hop_gui_server)
    gui_server_pid_resp(llid, tid, name, num, toppid, pid);
  else if (tid == type_hop_doors)
    doors_pid_resp(llid, name, pid);
  else if (tid == type_hop_snf)
    snf_pid_resp(llid, name, pid);
  else if (tid == type_hop_nat_main)
    nat_pid_resp(llid, name, pid);
  else if (tid == type_hop_proxymous)
    proxymous_pid_resp(llid, name, pid);
  else if (tid == type_hop_a2b)
    a2b_pid_resp(llid, name, pid);
  else if (tid == type_hop_c2c)
    c2c_pid_resp(llid, name, pid);
  else if (tid == type_hop_lan)
    lan_drv_pid_resp(llid, name, pid);
  else
    KERR("ERROR pid answer of unknown type %d for %s, pid %d", tid, name, pid);
}

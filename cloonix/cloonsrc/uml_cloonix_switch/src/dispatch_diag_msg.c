/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"

#include "cfg_store.h"
#include "automates.h"
#include "suid_power.h"
#include "hop_event.h"
#include "lan_drv.h"
#include "snf.h"
#include "nat.h"
#include "c2c.h"
#include "a2b.h"

void rpct_recv_poldiag_msg(int llid, int tid, char *line)
{
  if (get_glob_req_self_destruction())
    return;

  if (suid_power_diag_llid(llid))
    {
    suid_power_poldiag_resp(llid, tid, line);
    }
  else if (snf_diag_llid(llid))
    {
    snf_poldiag_resp(llid, tid, line);
    }
  else
    {
    static unsigned long nb_undispatched;
    nb_undispatched += 1;
    if ((nb_undispatched % 100) == 1)
      KERR("ERROR DISPATCH on llid %d, nothing owns it (%lu such messages "
           "so far): %s", llid, nb_undispatched, line);
    }
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  t_helper *h = helper_of_llid(llid);
  if (get_glob_req_self_destruction())
    return;

  if (suid_power_diag_llid(llid))
    {
    suid_power_sigdiag_resp(llid, tid, line);
    }
  else if (lan_drv_is_llid(llid))
    {
    lan_drv_rx(llid, tid, line);
    }
  else if (h && (h->type == type_hop_nat_main))
    {
    nat_sigdiag_resp(llid, line);
    }
  else if (h)
    {
    a2b_sigdiag_resp(llid, line);
    }
  else if (c2c_diag_llid(llid))
    {
    c2c_sigdiag_resp(llid, tid, line);
    }
  else
    {
    KERR("ERROR no handler for the diag message %s", line);
    }
}


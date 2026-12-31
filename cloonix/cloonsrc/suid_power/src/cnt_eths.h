/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The eths of a container, veths between the net and its namespace nspace:
   made by a child of the loop, 0, -1 and its KERR. */
int cnt_eths_make(char *name, char *nspace, int vm_id, int nb_eth,
                  t_eth_mac *eth_mac);
/* those of vm_id still in the net */
void cnt_eths_del(int vm_id);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "lte.h"

int main(int argc, char *argv[])
{
  int i, nb_enb, nb_gnb = 0, nb_pdn, nb_ue;
  if ((argc >= 2) && (!strcmp(argv[1], "nr")))
    {
    g_rat = g_rat_item = &g_rat_nr;
    argc -= 1;
    argv += 1;
    }
  if (argc < 9)
    KOUT("ERROR %d arguments, [nr] net root name cells[+en-gnbs] nets ues "
         "vhosts", argc - 1);
  if (sscanf(argv[4], "%d_%d", &nb_enb, &nb_gnb) < 1)
    nb_enb = 0;
  nb_pdn = atoi(argv[5]);
  nb_ue = atoi(argv[6]);
  if ((nb_enb < 1) || (nb_gnb < 0) || (nb_enb + nb_gnb > LTE_MAX_ENB) ||
      (nb_gnb && ((g_rat == &g_rat_nr) || (nb_ue > LTE_MAX_UE / 2))) ||
      (nb_pdn < 1) || (nb_pdn > LTE_MAX_PDN) || (nb_ue < 1) ||
      (nb_ue > LTE_MAX_UE) || (argc != 7 + nb_pdn + nb_ue))
    KOUT("ERROR refused %ss %s %ss %s ues %s", g_rat->cell, argv[4],
         g_rat->net, argv[5], argv[6]);
  memmove(argv + 4, argv + 7, (nb_pdn + nb_ue) * sizeof(char *));
  item_open(argv + 1, nb_pdn + nb_ue);
  for (i = 0; i < nb_pdn; i++)
    item_gate(i);
  lte_init(nb_enb, nb_gnb, nb_pdn, nb_ue);
  item_serve(item_path("%s/" A2B_DIR "/%s"));
  return 0;
}

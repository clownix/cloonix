/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>

#include "io_clownix.h"
#include "sat.h"

int main(int argc, char *argv[])
{
  int nb_gw, nb_st;
  if (argc < 7)
    KOUT("ERROR %d arguments, net root name gateways terminals vhosts",
         argc - 1);
  nb_gw = atoi(argv[4]);
  nb_st = atoi(argv[5]);
  if ((nb_gw < 1) || (nb_gw > SAT_MAX_GW) || (nb_st < 1) ||
      (nb_st > SAT_MAX_ST) || (argc != 6 + nb_gw + nb_st))
    KOUT("ERROR refused gateways %s terminals %s", argv[4], argv[5]);
  memmove(argv + 4, argv + 6, (nb_gw + nb_st) * sizeof(char *));
  item_open(argv + 1, nb_gw + nb_st);
  sat_init(nb_gw, nb_st);
  item_serve(item_path("%s/" A2B_DIR "/%s"));
  return 0;
}

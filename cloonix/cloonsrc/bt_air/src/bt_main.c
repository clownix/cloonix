/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-bt-air <net> <root> <air>: the controllers and the radio of a
   Bluetooth air. */
#include <stdio.h>

#include "io_clownix.h"
#include "bt.h"

int main(int argc, char **argv)
{
  if (argc == 4)
    return bt_run(argv);
  printf("cloonix-bt-air <net> <root> <air>\n");
  return 1;
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The machines of the lan of the nat, as the server lists them: each time all
   of them, between a begin and an end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "machine.h"
#include "nat_sock.h"
#include "nat.h"

typedef struct t_machine
{
  struct t_machine *next;
  uint8_t mac[6];
  char name[MAX_NAME_LEN];
  int listed;
} t_machine;

static t_machine *g_machine;

void machine_begin(void)
{
  t_machine *m;
  for (m = g_machine; m; m = m->next)
    m->listed = 0;
}

void machine_add(char *name, uint8_t *mac)
{
  t_machine *m = g_machine;
  while (m && memcmp(m->mac, mac, 6))
    m = m->next;
  if (!m)
    {
    m = (t_machine *) calloc(1, sizeof(t_machine));
    if (!m)
      KOUT("ERROR out of memory for a machine entry");
    memcpy(m->mac, mac, 6);
    m->next = g_machine;
    g_machine = m;
    }
  snprintf(m->name, MAX_NAME_LEN, "%s", name);
  m->listed = 1;
}

void machine_end(void)
{
  t_machine *m, **at = &g_machine;
  while ((m = *at))
    if (m->listed)
      at = &(m->next);
    else
      {
      *at = m->next;
      free(m);
      }
}

/* the last ipv4 of one of its macs, 0 for none */
uint32_t machine_ip_get(char *name)
{
  uint32_t ip = 0;
  t_machine *m;
  for (m = g_machine; m && !ip; m = m->next)
    if (!strcmp(m->name, name))
      ip = lan_ip_of_mac(m->mac);
  return ip;
}

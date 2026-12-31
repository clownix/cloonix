/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include "relay_stat.h"
/* what went to the switch and into the guests, and came back */
enum { way_cli_in = 0, way_cli_out, way_leg_in, way_leg_out, way_nb };
extern t_relay_way g_ways[way_nb];

void dispach_door_llid(int listen_llid, int llid);
void dispach_door_closed(int llid);
char *get_switch_path(void);
void doorways_rx_bufraw(int llid, int tid,
                        int len_bufraw, char *doors_bufraw,
                        int type, int val, int len, char *buf);
void dispach_beat(void);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdint.h>

#include "io_clownix.h"
#include "radio_beat.h"
#include "points.h"

static void (*g_tick)(void);
static uint64_t g_last, g_due;
static int g_rest;
static long long g_abs;
static int g_ref;

static void timer_beat(void *data);

static void arm(void)
{
  g_rest = (cloonix_get_msec() - g_last > RADIO_REST_MS);
  g_due = point_now() + (g_rest ? RADIO_REST_BEAT : 1) * 2000;
  clownix_timeout_add(g_rest ? RADIO_REST_BEAT : 1, timer_beat, NULL,
                      &g_abs, &g_ref);
}

static void timer_beat(void *data)
{
  uint64_t now = point_now();
  /* the loop waits by ms */
  if (now > g_due + 1000)
    point_note("tick", "late", now - g_due);
  part_turn();
  part("tick");
  g_tick();
  part(NULL);
  arm();
}

void radio_beat_start(void (*tick)(void))
{
  g_tick = tick;
  arm();
}

void radio_beat_in(void)
{
  g_last = cloonix_get_msec();
  if (!g_rest)
    return;
  clownix_timeout_del(g_abs, g_ref, __FILE__, __LINE__);
  timer_beat(NULL);
}

void radio_beat_out(void)
{
  g_last = cloonix_get_msec();
}

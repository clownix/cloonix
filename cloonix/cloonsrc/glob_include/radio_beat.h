/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef RADIO_BEAT_H
#define RADIO_BEAT_H
/* The beat of the clock of a sat or an lte, 2 ms: each while frames cross it,
   one in ten once none did for RADIO_REST_MS. The clock
   catches up the periods it owes: nothing is skipped, only late, and only
   what no frame waits for. */
#define RADIO_REST_MS 2000
#define RADIO_REST_BEAT 10
void radio_beat_start(void (*tick)(void));
/* a frame or a setting comes in: called before it is taken, the clock at
   rest is first brought to now */
void radio_beat_in(void);
/* a frame goes out */
void radio_beat_out(void);
#endif

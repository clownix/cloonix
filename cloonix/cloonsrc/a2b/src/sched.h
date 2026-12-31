/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A direction is of its thread, its settings set under ways_lock. */
typedef void (*t_sched_out)(int id, t_pkt *pkt);
void sched_inc_queue_stored(int id, t_pkt *pkt);
/* the frames due now given to out */
void sched_mngt(int id, uint64_t current_usec, uint64_t delta_usec,
                t_sched_out out);
int sched_clean(int id);
/* nothing set tells the frames of a large segment apart: it waits whole */
int sched_whole(int id);
/* len bytes in nb frames */
int sched_can_enqueue(int id, uint64_t len, int nb, uint64_t now);
uint64_t sched_release_usec(int id, uint64_t arrival);
int sched_ticks(int id);
void sched_beat(void);
/* of flow_stat.h */
void sched_stat(char *buf, int len);
int sched_cnf(int dir, char *type, int val, char *why, int len);

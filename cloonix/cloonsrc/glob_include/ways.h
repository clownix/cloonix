/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#pragma once
/* The threads that carry the frames of an item with two ends, each its lock,
   its number the one it was started with. The loop of the process keeps the
   control link, and changes what they use under ways_lock. */
#define WAYS_NB_MAX 8
/* those of a direction when they share it, one a cpu */
#define LANES_MAX (WAYS_NB_MAX / 2)
int ways_lanes(void);
typedef void *(*t_way)(void *id);
/* the threads 0 to nb - 1, after the daemon and the drop of root: a fork
   keeps no thread; way stays valid */
void ways_start(int nb, t_way *way, const char *kind, const char *name);
/* round a turn of the thread id */
void ways_enter(int id);
void ways_leave(int id);
/* in the loop, round a change */
void ways_lock(void);
void ways_unlock(void);

/* No thread logs: it says, and the loop, each second, writes a WARNING. */
void thread_say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void thread_say_flush(const char *kind, const char *name);

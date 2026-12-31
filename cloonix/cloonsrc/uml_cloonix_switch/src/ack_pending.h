/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* ok when the requested state IS, ko when it cannot be, never on mere */
/* acceptance: test() until 1 (ok), -1 (ko), or the limit. */
/* 1: done, 0: not yet (err may say where it stands, shown on a timeout),
   -1: failed with err filled, -2: refused, a delete or another request on
   the item came meanwhile, err filled */
typedef int (*t_ack_test)(void *ctx, char *err);
void ack_pending(int llid, int tid, int limit_ms, char *what,
                 t_ack_test test, void *ctx);
/* A request put aside until ready(ctx), limit_ms at most, then played by
   go(), its client there or not (llid 0). go() looks again at what was
   waited for: the limit may have passed. ctx is copied. */
typedef int (*t_ready)(void *ctx);
typedef void (*t_go)(int llid, int tid, void *ctx);
void go_when(int llid, int tid, int limit_ms, char *what,
             t_ready ready, t_go go, void *ctx, int len);
/* a message of a client or for it: the time of a request to its answer */
void ack_points(int llid, int is_tx, char *buf);
/* the loop served a message or lost a link: every wait tested now */
void ack_look_now(void);
/* A delete coming while a request on the item is in flight waits for it,
   10 s at most, instead of being refused: redo once busy() says free (0),
   ok at once when it says gone (-1). */
typedef int (*t_del_busy)(char *name);
typedef void (*t_del_redo)(int llid, int tid, char *name);
void del_when_free(int llid, int tid, char *name, char *kind,
                   t_del_busy busy, t_del_redo redo);
/* The same for a plug or an unplug: redone once free; the item gone, a
   plug is refused, an unplug ok; what names the request in the warnings. */
typedef int (*t_lan_busy)(char *name, int num);
typedef void (*t_lan_redo)(int llid, int tid, char *name, int num, char *lan);
void lan_when_free(int llid, int tid, char *name, int num, char *lan,
                   char *what, int unplug, t_lan_busy busy, t_lan_redo redo);
/* A delete answered once the item is gone, not when it is asked for:
   exists() tested, 25 s at most; llid and tid taken, zeroed. */
typedef int (*t_exists)(char *name);
void ack_when_gone(int *llid, int *tid, char *kind, char *name,
                   t_exists exists);

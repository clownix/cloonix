/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef HELPER_H
#define HELPER_H
/* the process behind a nat, an a2b, a sat, an lte, an nr or a bt: its birth,
   its beat, its end */
typedef struct t_helper
{
  /* its hop, and the message it answers with <message>_ok once root */
  int type;
  char *suidroot;
  char *kind;
  char name[MAX_NAME_LEN];
  char socket[MAX_PATH_LEN];
  int llid;
  int root;
  /* known once it is ready */
  int pid;
  int stopped;
  int lost;
  /* beats: of its birth or of its stop, since its last answer */
  int count;
  /* ms of its birth, then of its stop */
  long long at_ms;
  int silent;
  /* the client of its add, then of its delete */
  int cli_llid;
  int cli_tid;
  /* frees the item, with helper_free() */
  void (*end)(char *name);
  struct t_helper *prev;
  struct t_helper *next;
} t_helper;

void helper_init(t_helper *h, int type, char *suidroot, char *kind,
                 char *name, char *dir, int cli_llid, int cli_tid,
                 void (*end)(char *name));
/* connected and not being stopped */
int helper_up(t_helper *h);
/* told to end, its client answered once the item is gone; frees the item at
   once when there is no process to wait for */
void helper_stop(t_helper *h);
void helper_free(t_helper *h);
t_helper *helper_of_llid(int llid);
/* it is root: its pid asked */
void helper_root_ok(int llid);
/* 1 at its first pid once root: it is ready */
int helper_pid_resp(int llid, char *name, int pid);
void helper_llid_closed(int llid, int from_clone);
void helper_start_beat(void);
#endif

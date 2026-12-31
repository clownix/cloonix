/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
typedef int (*t_fct_to_launch)(void *data);
/* status: that of the child, 0 or 255 for a fct, else a signal */
typedef void (*t_launched_death)(void *data, int status, char *name);
/* fct(data_start) in a child, death(data_end) in the loop at its end; what
   the child writes in memory is lost, but in a map it shares. No process to
   be had: 0, then its death with 255 */
int pid_clone_launch(t_fct_to_launch fct, t_launched_death death,
                     void *data_start, void *data_end, char *name);
void pid_clone_kill_all(void);
void pid_clone_kill_single(int pid);
/* those left, at the last step of a stop */
void kerr_running_pids(void);

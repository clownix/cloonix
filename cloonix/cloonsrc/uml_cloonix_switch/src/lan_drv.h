/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The link with cloonix-lan, the daemon of the net that lives in its
   namespace and holds its lans. */
/* suid_power is root */
void lan_drv_start(void);
/* its namespace is there */
int  lan_drv_ready(void);
/* its pid, a pid in the namespace of the net, 0 when it is not known */
int  lan_drv_pid(void);
/* not yet told to end */
int  lan_drv_present(void);
/* the net stops: told to end once no guest is left */
void lan_drv_destroy(void);
void lan_drv_llid_closed(int llid, int from_clone);
int  lan_drv_is_llid(int llid);
void lan_drv_pid_resp(int llid, char *name, int pid);
void lan_drv_rx(int llid, int tid, char *line);
/* dump lans [<lan>]: answered when it is read, 0; -1 too many wait */
int  lan_drv_dump(int cli_llid, int cli_tid, char *lan);

/* a request, msg.c, answered by msg_answered(); -1 without a link */
int  lan_drv_ask(int tid, char *line);

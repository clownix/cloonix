/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef COMMUN_DAEMON_H
#define COMMUN_DAEMON_H
typedef struct t_llid_tid
{
  int llid;
  int tid;
} t_llid_tid;

#define STAT_FORMAT "%*d (%299s %*s %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u "\
                    "%lu %lu %lu %lu %*d %*d %*u %*u %*d %*u %lu"

typedef struct t_pid_info
{
        unsigned long      utime    ;
        unsigned long      cutime   ;
        unsigned long      stime    ;
        unsigned long      cstime   ;
        unsigned long      rss      ;
        char               comm[MAX_PATH_LEN];
} t_pid_info;

enum
  {
  auto_idle = 0,
  auto_disk,
  auto_launched,
  };

#define DIR_CONF "config"
#define FILE_COW "cow"
#define CLOONIX_FILE_NAME "name"
#define DIR_CLOONIX_DISKS "disks"
#define ORDER_UNIX "order"
#define QGA_UNIX "qga"
#define QBACKDOOR_UNIX "qdagent"

#endif

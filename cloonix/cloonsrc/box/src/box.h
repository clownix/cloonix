/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* the end of this process, why said to its caller */
void box_end(const char *fmt, ...)
  __attribute__((noreturn, format(printf, 1, 2)));
void box_warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* rest cut in nb words of buf, 2 * PATH_MAX bytes, what lacks empty */
void box_words(char *rest, char *buf, char **w, int nb);
/* txt written in a file of the kernel, -1 and errno when refused */
int box_write(char *path, char *txt);
/* cgroup <path> <uid> <gid>: the cgroup of the box made, given to its root,
   which may run a systemd; its fd, -1 and told on a host that has none */
int box_cgroup(char *rest);
void box_become_root(void);
/* the groups of the caller left */
void box_no_groups(void);
void box_privileges(void);
/* the system calls a box has not, refused from now on */
void box_calls(void);
void box_signals_reset(void);
/* the keys of the caller kept out of the box */
void box_keyring(void);
/* one more process in the box of pid, on the terminal of this one when it
   has one; its exit status */
int box_exec(int pid, char **argv);

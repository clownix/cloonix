/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Container consoles: entering the namespaces needs root. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "util_sock.h"
#include "glob_common.h"
#include "pthexec.h"
#include "console.h"
#include "box.h"
#include "box_utils.h"
#include "utils.h"

#define MAX_CONSOLE_REQ_LEN 512

static int g_listen_fd = -1;
static int g_listen_llid;
static char g_var_root[MAX_PATH_LEN];

char *get_net_name(void);

static char *console_sock_path(char *name)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, MAX_PATH_LEN-1, "%s/%s/cnt_%s", g_var_root, DTACH_SOCK, name);
  return path;
}

static int fork_console(char *name, char *sock, int box_pid)
{
  int pid, status, result = -1;
  char num[16];
  char net[MAX_NAME_LEN + 16], uid[40], gid[40];
  /* the shell is looked for inside the container */
  char *argv[] = {pthexec_dtach_bin(), "-n", sock, pthexec_box_bin(), "exec",
                  num, "/bin/sh", NULL};
  char *env[] = {"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:"
                 "/sbin:/bin", "TERM=xterm-256color", "LANG=C", "LC_ALL=C",
                 net, uid, gid, NULL};
  snprintf(net, sizeof(net), "CLOONIX_NET=%s", get_net_name());
  /* the socket of dtach is of the caller (dtach/src/main.c) */
  snprintf(uid, sizeof(uid), "CLOONIX_CALLER_UID=%d", (int) get_caller_uid());
  snprintf(gid, sizeof(gid), "CLOONIX_CALLER_GID=%d", (int) get_caller_gid());
  snprintf(num, sizeof(num), "%d", box_pid);
  pid = fork();
  if (pid < 0)
    KERR("ERROR fork console %s: %s", name, strerror(errno));
  else if (pid == 0)
    {
    signal(SIGCHLD, SIG_DFL);
    box_utils_guest_nice(name);
    execve(argv[0], argv, env);
    KOUT("ERROR execve %s: %s", argv[0], strerror(errno));
    }
  else
    {
    if (waitpid(pid, &status, 0) < 0)
      KERR("ERROR waitpid console %s: %s", name, strerror(errno));
    else if (!WIFEXITED(status))
      KERR("ERROR console %s died on signal", name);
    else if (WEXITSTATUS(status))
      KERR("ERROR console %s: dtach exited %d", name, WEXITSTATUS(status));
    else
      result = 0;
    }
  return result;
}

static int session_is_alive(char *path)
{
  struct sockaddr_un addr;
  int s, alive = 0;
  s = socket(AF_UNIX, SOCK_STREAM, 0);
  if (s < 0)
    {
    KERR("WARNING console %s: socket: %s", path, strerror(errno));
    return 0;
    }
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  snprintf(addr.sun_path, sizeof(addr.sun_path)-1, "%s", path);
  if (!connect(s, (struct sockaddr *) &addr, sizeof(addr)))
    alive = 1;
  close(s);
  if ((!alive) && (!access(path, F_OK)))
    {
    KERR("WARNING console socket %s is stale, a new session starts", path);
    cloonix_as_caller(1);
    unlink(path);
    cloonix_as_caller(0);
    }
  return alive;
}

static void console_box_req(int fd, char *name)
{
  char resp[MAX_CONSOLE_REQ_LEN];
  char *sock = console_sock_path(name);
  int pid = box_get_pid(name);
  memset(resp, 0, MAX_CONSOLE_REQ_LEN);
  if (!pid)
    {
    KERR("ERROR console asked for unknown container %s", name);
    snprintf(resp, MAX_CONSOLE_REQ_LEN-1, CONSOLE_BOX_KO, name);
    }
  else if (session_is_alive(sock))
    {
    /* A session is already up for this container; attaching to it is the
       point, a second one would be a second shell. */
    snprintf(resp, MAX_CONSOLE_REQ_LEN-1, CONSOLE_BOX_OK, name, sock);
    }
  else if (fork_console(name, sock, pid))
    snprintf(resp, MAX_CONSOLE_REQ_LEN-1, CONSOLE_BOX_KO, name);
  else
    snprintf(resp, MAX_CONSOLE_REQ_LEN-1, CONSOLE_BOX_OK, name, sock);
  if (write(fd, resp, strlen(resp) + 1) != (int) (strlen(resp) + 1))
    KERR("ERROR console response %s", resp);
}

static int console_rx_cb(int llid, int fd)
{
  char req[MAX_CONSOLE_REQ_LEN];
  char name[MAX_NAME_LEN];
  int len;
  memset(req, 0, MAX_CONSOLE_REQ_LEN);
  len = util_read(req, MAX_CONSOLE_REQ_LEN-1, fd);
  if (len <= 0)
    {
    if (msg_exist_channel(llid))
      msg_delete_channel(llid);
    return -1;
    }
  req[len] = 0;
  if (sscanf(req, CONSOLE_BOX_REQ, name) != 1)
    KERR("ERROR bad console request: %s", req);
  else if (!name_is_sane(name))
    KERR("ERROR console refused, bad guest name: %s", req);
  else
    console_box_req(fd, name);
  return 1;
}

static void console_err_cb(int llid, int err, int from)
{
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

static int console_listen_cb(int llid, int fd)
{
  int new_fd;
  util_fd_accept(g_listen_fd, &new_fd, __FUNCTION__);
  /* util_fd_accept tells its errors, EAGAIN is nominal */
  if (new_fd < 0)
    return 0;
  if (msg_watch_fd(new_fd, console_rx_cb, console_err_cb, "cons") <= 0)
    {
    KERR("ERROR console fd %d not watched", new_fd);
    close(new_fd);
    }
  return 1;
}

void console_init(char *var_root)
{
  char path[MAX_PATH_LEN];
  memset(g_var_root, 0, MAX_PATH_LEN);
  strncpy(g_var_root, var_root, MAX_PATH_LEN-1);
  snprintf(path, MAX_PATH_LEN-1, "%s/%s", var_root, CONSOLE_SOCK);
  g_listen_fd = util_socket_listen_unix(path);
  if (g_listen_fd < 0)
    KOUT("ERROR console listen %s", path);
  cloonix_as_caller(1);
  if (chmod(path, S_IRUSR | S_IWUSR))
    KERR("ERROR chmod %s: %s", path, strerror(errno));
  cloonix_as_caller(0);
  g_listen_llid = msg_watch_fd(g_listen_fd, console_listen_cb,
                               console_err_cb, "conl");
  if (g_listen_llid <= 0)
    KOUT("ERROR console watch listen");
}

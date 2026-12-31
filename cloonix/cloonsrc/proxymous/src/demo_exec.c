/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Runs a demo on the host for the gui server: the toy box has no python. */
/* A unix socket in the proxyshare directory carries the job. What travels */
/* is the demo as the gui server read it from its own disk, or its own lines */
/* around a lab in base64: never a script the browser sent. */
/* ->  RUN <net> <len>\n  followed by <len> bytes of script */
/* <-  O <line>\n         one per line of stdout and stderr */
/* <-  E <code>\n         last, then the connection is closed */
/* The listener does setsid, closes inherited descriptors, PDEATHSIG is */
/* SIGTERM so it unlinks its socket. Environment switches for bisecting: */
/* CLOONIX_DEMO_EXEC=0     do not start the runner */
/* CLOONIX_DEMO_NOFORK=1   bind the socket but do not fork the listener */
/* CLOONIX_DEMO_KEEPFD=1   keep the inherited descriptors */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <syslog.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>

#include "pthexec.h"
#include <sys/prctl.h>
#include <poll.h>

#include "io_clownix.h"
#include "util_sock.h"
#include "demo_exec.h"

#define DEMO_MAX_SCRIPT (4 * 1024 * 1024)
#define DEMO_MAX_LINE   4096
#define DEMO_MAX_FD     1024

static char g_sock_path[MAX_PATH_LEN];
/* of the process of a job: its script, the demo it runs */
static char g_job_script[] = "/tmp/cloonix_demo_XXXXXX";
static volatile int g_job_pid;

static int env_on(const char *name, int dflt)
{
  char *v = getenv(name);
  if (!v)
    return dflt;
  if ((!strcmp(v, "0")) || (!strcmp(v, "no")) || (!strcmp(v, "NO")))
    return 0;
  return 1;
}

static int read_all(int fd, char *buf, int len)
{
  int done = 0, n;
  while (done < len)
    {
    n = (int) read(fd, buf + done, len - done);
    if (n <= 0)
      {
      if ((n < 0) && (errno == EINTR))
        continue;
      return -1;
      }
    done += n;
    }
  return 0;
}

/* Read one byte at a time: the script bytes follow the line. */
static int read_line(int fd, char *buf, int max)
{
  int i = 0;
  char c;
  while (i < max - 1)
    {
    int n = (int) read(fd, &c, 1);
    if (n == 0)
      return -1;
    if (n < 0)
      {
      if (errno == EINTR)
        continue;
      return -1;
      }
    if (c == '\n')
      {
      buf[i] = 0;
      return 0;
      }
    buf[i++] = c;
    }
  return -1;
}

static void send_exit(int fd, int code)
{
  char msg[64];
  snprintf(msg, sizeof(msg), "E %d\n", code);
  (void) util_write_all(fd, msg, (int) strlen(msg));
}

static int job_spawn(char *script, char *net, int *in_fd, int *out_fd)
{
  int pin[2], pout[2], pid;
  char *path, *old = getenv("PATH");
  if (pipe(pin))
    return -1;
  if (pipe(pout))
    {
    close(pin[0]);
    close(pin[1]);
    return -1;
    }
  pid = fork();
  if (pid < 0)
    {
    KERR("ERROR demo: fork: %s", strerror(errno));
    close(pin[0]); close(pin[1]); close(pout[0]); close(pout[1]);
    return -1;
    }
  if (pid == 0)
    {
    setpgid(0, 0);
    dup2(pin[0], 0);
    dup2(pout[1], 1);
    dup2(pout[1], 2);
    close(pin[0]); close(pin[1]); close(pout[0]); close(pout[1]);
    setenv("CLOONIX_DEMO_KEY", "1", 1);
    /* The demo marks its history lines, the panel shows them in a popup. */
    setenv("CLOONIX_DEMO_STORY", "1", 1);
    if (asprintf(&path, "%s:%s", pthexec_self_bin_dir(),
                 old ? old : "/usr/bin:/bin") > 0)
      setenv("PATH", path, 1);
    execl(script, script, net, NULL);
    dprintf(1, "%s: %s\n", script, strerror(errno));
    _exit(127);
    }
  setpgid(pid, pid);
  close(pin[0]);
  close(pout[1]);
  *in_fd = pin[1];
  *out_fd = pout[0];
  return pid;
}

/* The gui server gone or asking to stop: the demo and all it started. */
static int job_stop(int pid)
{
  if (kill(-pid, SIGKILL) && (errno != ESRCH))
    KERR("ERROR demo job %d not killed: %s", pid, strerror(errno));
  return 1;
}

/* the listener ends: its demo with it, no script left in /tmp */
static void job_bye(int sig)
{
  (void) sig;
  if (g_job_pid > 0)
    kill(-g_job_pid, SIGKILL);
  unlink(g_job_script);
  _exit(0);
}

/* The last lines of the demo running, told in the syslog if it fails. */
#define DEMO_TAIL 8
#define DEMO_TAIL_LEN 160
static char g_tail[DEMO_TAIL][DEMO_TAIL_LEN];
static int g_tail_nb;

static void tail_keep(char *line)
{
  snprintf(g_tail[g_tail_nb % DEMO_TAIL], DEMO_TAIL_LEN, "%s", line);
  g_tail_nb += 1;
}

/* a lab whose tests fail, an exercise not repaired yet: one line is enough */
static int tail_says_not_ok(void)
{
  int i;
  for (i = 0; (i < DEMO_TAIL) && (i < g_tail_nb); i++)
    if (!strncmp(g_tail[i], "not ok ", strlen("not ok ")))
      return 1;
  return 0;
}

/* *stopped: its peer asked for the stop or left */
static int job_relay(int fd, int in_fd, int out_fd, int pid, int *stopped)
{
  char obuf[DEMO_MAX_LINE], kbuf[DEMO_MAX_LINE], out[DEMO_MAX_LINE + 8];
  int oused = 0, kused = 0, nb_lines = 0, n, i, start, peer_gone = 0;
  struct pollfd pfd[2];

  while (1)
    {
    pfd[0].fd = out_fd;
    pfd[0].events = POLLIN;
    pfd[1].fd = fd;
    pfd[1].events = peer_gone ? 0 : POLLIN;
    if (poll(pfd, 2, -1) < 0)
      {
      if (errno == EINTR)
        continue;
      break;
      }
    if (pfd[0].revents & (POLLIN | POLLHUP | POLLERR))
      {
      if (oused >= (int) sizeof(obuf) - 1)
        oused = 0;
      n = (int) read(out_fd, obuf + oused, sizeof(obuf) - 1 - oused);
      if (n <= 0)
        break;
      oused += n;
      start = 0;
      for (i = 0; i < oused; i++)
        {
        if (obuf[i] != '\n')
          continue;
        obuf[i] = 0;
        if ((i > start) && (obuf[i-1] == '\r'))
          obuf[i-1] = 0;
        tail_keep(obuf + start);
        snprintf(out, sizeof(out), "O %s\n", obuf + start);
        if ((!peer_gone) && (util_write_all(fd, out, (int) strlen(out))))
          {
          KERR("WARNING demo job: its peer left after %d lines", nb_lines);
          peer_gone = job_stop(pid);
          }
        nb_lines++;
        start = i + 1;
        }
      if (start > 0)
        {
        memmove(obuf, obuf + start, oused - start);
        oused -= start;
        }
      }
    if ((!peer_gone) && (pfd[1].revents & (POLLIN | POLLHUP | POLLERR)))
      {
      if (kused >= (int) sizeof(kbuf) - 1)
        kused = 0;
      n = (int) read(fd, kbuf + kused, sizeof(kbuf) - 1 - kused);
      if (n <= 0)
        {
        peer_gone = job_stop(pid);
        continue;
        }
      kused += n;
      start = 0;
      for (i = 0; i < kused; i++)
        {
        if (kbuf[i] != '\n')
          continue;
        if ((i - start >= 2) && (!strncmp(kbuf + start, "K ", 2)))
          (void) util_write_all(in_fd, kbuf + start + 2, i - start - 1);
        start = i + 1;
        }
      if (start > 0)
        {
        memmove(kbuf, kbuf + start, kused - start);
        kused -= start;
        }
      }
    }
  *stopped = peer_gone;
  return nb_lines;
}

/* The first line of a demo after its shebang, quotes stripped. */
static void demo_ident(char *script, char *ident, int len)
{
  char *p = script, *e;
  if (!strncmp(p, "#!", 2) && (e = strchr(p, '\n')))
    p = e + 1;
  if (((*p == 'r') || (*p == 'R')) && ((p[1] == '"') || (p[1] == '\'')))
    p++;
  while ((*p == '"') || (*p == '\'') || (*p == '#') || (*p == ' '))
    p++;
  snprintf(ident, len, "%.*s", (int) strcspn(p, "\n"), p);
}

static void handle_job(int fd)
{
  char line[DEMO_MAX_LINE], net[MAX_NAME_LEN];
  char *tmp = g_job_script, *script = NULL, ident[DEMO_TAIL_LEN];
  int len = 0, tmpfd, rc = 0, code, nb_lines = 0, child_pid, in_fd, out_fd;
  int i, passed, stopped;

  signal(SIGCHLD, SIG_DFL);
  signal(SIGTERM, job_bye);
  KTRC("demo job started, pid %d", (int) getpid());
  if (read_line(fd, line, sizeof(line)))
    {
    KERR("ERROR demo job: no request line");
    return;
    }
  /* Width 63: %64s would write 65 bytes into MAX_NAME_LEN. */
  if (sscanf(line, "RUN %63s %d", net, &len) != 2)
    {
    KERR("ERROR demo job: bad request [%s]", line);
    return;
    }
  if (!net_name_is_sane(net))
    {
    KERR("ERROR demo job refused: bad net name");
    return;
    }
  if ((len <= 0) || (len > DEMO_MAX_SCRIPT))
    {
    KERR("ERROR demo job refused: script of %d bytes", len);
    return;
    }
  KTRC("demo job for net %s, a script of %d bytes", net, len);
  script = (char *) malloc(len + 1);
  if (!script)
    {
    KERR("ERROR demo job: out of memory for %d bytes", len);
    return;
    }
  if (read_all(fd, script, len))
    {
    KERR("ERROR demo job: its script came short");
    free(script);
    return;
    }
  script[len] = 0;
  demo_ident(script, ident, sizeof(ident));

  tmpfd = mkstemp(tmp);
  if (tmpfd < 0)
    {
    KERR("ERROR demo job: mkstemp: %s", strerror(errno));
    free(script);
    send_exit(fd, 254);
    return;
    }
  if (util_write_all(tmpfd, script, len))
    {
    KERR("ERROR demo job: write of the script: %s", strerror(errno));
    close(tmpfd);
    unlink(tmp);
    free(script);
    send_exit(fd, 254);
    return;
    }
  close(tmpfd);
  free(script);
  if (chmod(tmp, 0700))
    KERR("ERROR demo job: chmod %s: %s", tmp, strerror(errno));

  KTRC("demo job spawns %s %s", tmp, net);
  child_pid = g_job_pid = job_spawn(tmp, net, &in_fd, &out_fd);
  if (child_pid <= 0)
    {
    KERR("ERROR demo job: spawn failed: %s", strerror(errno));
    unlink(tmp);
    send_exit(fd, 254);
    return;
    }
  nb_lines = job_relay(fd, in_fd, out_fd, child_pid, &stopped);
  close(in_fd);
  close(out_fd);
  while ((waitpid(child_pid, &rc, 0) < 0) && (errno == EINTR))
    ;
  unlink(tmp);
  code = WIFEXITED(rc) ? WEXITSTATUS(rc) : 255;
  KTRC("demo job done, %d lines, code %d", nb_lines, code);
  if (code && !stopped)
    {
    KERR_HEAD(passed, "WARNING demo exited %d after %d lines: %s",
              code, nb_lines, ident);
    i = (g_tail_nb > DEMO_TAIL) ? g_tail_nb - DEMO_TAIL : 0;
    for (; (i < g_tail_nb) && (!tail_says_not_ok()); i++)
      KERR_MORE(passed, "WARNING demo %s | %s", ident,
                g_tail[i % DEMO_TAIL]);
    }
  send_exit(fd, code);
}

/* PDEATHSIG is SIGTERM so the socket file gets unlinked. */
static void listener_bye(int sig)
{
  unlink(g_sock_path);
  signal(SIGTERM, SIG_IGN);
  killpg(getpgrp(), SIGTERM);
  _exit(0);
}

static void drop_inherited_fds(int keep)
{
  int i, fd;
  closelog();
  for (i = 3; i < DEMO_MAX_FD; i++)
    {
    if (i != keep)
      close(i);
    }
  fd = open("/dev/null", O_RDWR);
  if (fd >= 0)
    {
    dup2(fd, 0);
    dup2(fd, 1);
    dup2(fd, 2);
    if (fd > 2)
      close(fd);
    }
  openlog("cloonix-proxymous", LOG_PID, LOG_DAEMON);
}

static void accept_loop(int srv, int parent)
{
  int fd, pid, nb = 0;

  if (setsid() < 0)
    KERR("ERROR demo listener: setsid: %s", strerror(errno));
  prctl(PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0);
  /* gone before that, its port taken by a net that runs: no signal comes */
  if (getppid() != parent)
    _exit(0);
  signal(SIGTERM, listener_bye);
  signal(SIGINT, listener_bye);
  signal(SIGHUP, SIG_IGN);
  signal(SIGPIPE, SIG_IGN);
  signal(SIGCHLD, SIG_IGN);
  if (env_on("CLOONIX_DEMO_KEEPFD", 0))
    KTRC("demo listener keeps the inherited fds, as asked");
  else
    drop_inherited_fds(srv);
  KTRC("demo listener up, pid %d session %d on %s",
       (int) getpid(), (int) getsid(0), g_sock_path);

  for (;;)
    {
    fd = accept(srv, NULL, NULL);
    if (fd < 0)
      {
      if ((errno == EINTR) || (errno == ECONNABORTED))
        continue;
      KERR("ERROR demo listener: accept: %s, leaving", strerror(errno));
      unlink(g_sock_path);
      _exit(1);
      }
    nb++;
    KTRC("demo listener connection %d", nb);
    pid = fork();
    if (pid < 0)
      KERR("ERROR demo: fork: %s", strerror(errno));
    if (pid == 0)
      {
      close(srv);
      handle_job(fd);
      close(fd);
      _exit(0);
      }
    close(fd);
    }
}

int demo_exec_init(char *proxyshare)
{
  struct sockaddr_un addr;
  int srv, pid, parent = getpid();

  if (!env_on("CLOONIX_DEMO_EXEC", 1))
    {
    KTRC("demo exec disabled by CLOONIX_DEMO_EXEC");
    return 0;
    }
  KTRC("demo exec init, pid %d, share %s", (int) getpid(), proxyshare);

  memset(g_sock_path, 0, MAX_PATH_LEN);
  snprintf(g_sock_path, MAX_PATH_LEN-1, "%s/%s", proxyshare, DEMO_EXEC_SOCK);
  if (strlen(g_sock_path) >= sizeof(addr.sun_path))
    {
    KERR("ERROR demo socket path too long: %s", g_sock_path);
    return -1;
    }
  unlink(g_sock_path);
  srv = socket(AF_UNIX, SOCK_STREAM, 0);
  if (srv < 0)
    {
    KERR("ERROR demo listener: socket: %s", strerror(errno));
    return -1;
    }
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  strncpy(addr.sun_path, g_sock_path, sizeof(addr.sun_path) - 1);
  if (bind(srv, (struct sockaddr *) &addr, sizeof(addr)))
    {
    KERR("ERROR demo listener: bind %s: %s", g_sock_path, strerror(errno));
    close(srv);
    return -1;
    }
  if (chmod(g_sock_path, 0600))
    KERR("ERROR demo listener: chmod %s: %s", g_sock_path, strerror(errno));
  if (listen(srv, 8))
    {
    KERR("ERROR demo listener: listen %s: %s", g_sock_path, strerror(errno));
    close(srv);
    unlink(g_sock_path);
    return -1;
    }
  KTRC("demo exec listens on %s, fd %d", g_sock_path, srv);

  if (env_on("CLOONIX_DEMO_NOFORK", 0))
    {
    KTRC("demo exec forks no listener, as asked, its socket stays bound");
    return 0;
    }
  pid = fork();
  if (pid < 0)
    {
    KERR("ERROR demo listener: fork: %s", strerror(errno));
    close(srv);
    unlink(g_sock_path);
    return -1;
    }
  if (pid == 0)
    {
    accept_loop(srv, parent);
    _exit(0);
    }
  close(srv);
  KTRC("demo listener forked, pid %d, proxymous carries on", pid);
  return 0;
}

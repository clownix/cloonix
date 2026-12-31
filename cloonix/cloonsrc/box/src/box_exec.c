/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#include "box.h"

#define ENV_MAX (64 * 1024)
#define ENVS_MAX 256

static volatile sig_atomic_t g_resized = 1;
static void resized(int sig) { (void) sig; g_resized = 1; }

/* The namespaces of pid that are not ours, a toy shares its own. */
static int others(int pid)
{
  static struct { char *name; int flag; } ns[] = {
    {"user", CLONE_NEWUSER}, {"mnt", CLONE_NEWNS}, {"pid", CLONE_NEWPID},
    {"net", CLONE_NEWNET}, {"ipc", CLONE_NEWIPC}, {"uts", CLONE_NEWUTS},
    {"cgroup", CLONE_NEWCGROUP} };
  char path[64], its[64], ours[64];
  int i, n, m, flags = 0;
  for (i = 0; i < (int) (sizeof(ns) / sizeof(ns[0])); i++)
    {
    snprintf(path, sizeof(path), "/proc/%d/ns/%s", pid, ns[i].name);
    n = readlink(path, its, sizeof(its));
    snprintf(path, sizeof(path), "/proc/self/ns/%s", ns[i].name);
    m = readlink(path, ours, sizeof(ours));
    if (n <= 0)
      box_end("no box of pid %d: %s", pid, strerror(errno));
    if ((n != m) || memcmp(its, ours, n))
      flags |= ns[i].flag;
    }
  return flags;
}

/* under the caps of the box; none in a toy */
static void in_its_cgroup(int pid)
{
  char path[PATH_MAX + 64], line[PATH_MAX];
  FILE *fp;
  snprintf(path, sizeof(path), "/proc/%d/cgroup", pid);
  fp = fopen(path, "r");
  do
    if ((!fp) || (!fgets(line, sizeof(line), fp)))
      line[0] = 0;
    while (line[0] && strncmp(line, "0::/", 4));
  if (fp)
    fclose(fp);
  line[strcspn(line, "\n")] = 0;
  if (!line[0])
    return;
  snprintf(path, sizeof(path), "/sys/fs/cgroup%s/cgroup.procs", line + 3);
  fp = fopen(path, "w");
  if (fp)
    {
    fprintf(fp, "%d\n", (int) getpid());
    fclose(fp);
    }
}

/* the variables its first process was started with */
static char **env_of(int pid)
{
  static char buf[ENV_MAX], *env[ENVS_MAX];
  char path[64], *ptr;
  int fd, len, n = 0;
  snprintf(path, sizeof(path), "/proc/%d/environ", pid);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  len = (fd < 0) ? 0 : read(fd, buf, ENV_MAX - 1);
  if (fd >= 0)
    close(fd);
  for (ptr = buf; (len > 0) && (ptr < buf + len) && *ptr &&
       (n < ENVS_MAX - 1); ptr += strlen(ptr) + 1)
    env[n++] = ptr;
  return env;
}

/* For root, a process of a box of its caller and no other: the number of one
   that ended goes to any program. */
static int is_callers(int pid)
{
  char path[64], *caller = getenv("CLOONIX_CALLER_UID");
  int uid = -1;
  FILE *fp;
  if ((!caller) || (atoi(caller) == 0))
    return 1;
  snprintf(path, sizeof(path), "/proc/%d/uid_map", pid);
  fp = fopen(path, "r");
  if (fp && (fscanf(fp, "%*u %d", &uid) != 1))
    uid = -1;
  if (fp)
    fclose(fp);
  return (uid == atoi(caller));
}

static void send_all(int fd, char *buf, int len)
{
  int n;
  while (len > 0)
    {
    n = write(fd, buf, len);
    if ((n < 0) && (errno == EAGAIN))
      poll(&(struct pollfd) {fd, POLLOUT, 0}, 1, -1);
    else if ((n < 0) && (errno != EINTR))
      break;
    buf += (n > 0) ? n : 0;
    len -= (n > 0) ? n : 0;
    }
}

/* Between our terminal and the one of the box, until its last writer ends.
   What the box does not read yet waits here: its output is read meanwhile,
   a box that waits for that would never read. */
static void relay(int ptm)
{
  struct pollfd pfd[2] = { {0, POLLIN, 0}, {ptm, POLLIN, 0} };
  struct winsize ws;
  char buf[4096], late[4096];
  int n, len = 0, done = 0, over = 0;
  fcntl(ptm, F_SETFL, O_RDWR | O_NONBLOCK);
  for (;;)
    {
    if (g_resized)
      {
      g_resized = 0;
      if (!ioctl(0, TIOCGWINSZ, &ws))
        ioctl(ptm, TIOCSWINSZ, &ws);
      }
    pfd[0].fd = ((done < len) || over) ? -1 : 0;
    pfd[1].events = POLLIN | ((done < len) ? POLLOUT : 0);
    if (poll(pfd, 2, -1) < 0)
      {
      if (errno == EINTR)
        continue;
      break;
      }
    if (pfd[1].revents & ~POLLOUT)
      {
      n = read(ptm, buf, sizeof(buf));
      if ((n == 0) || ((n < 0) && (errno != EAGAIN) && (errno != EINTR)))
        break;
      if (n > 0)
        send_all(1, buf, n);
      }
    if ((pfd[0].fd == 0) && pfd[0].revents)
      {
      done = 0;
      len = read(0, late, sizeof(late));
      over = (len <= 0);
      }
    if (done < len)
      {
      n = write(ptm, late + done, len - done);
      done += (n > 0) ? n : 0;
      }
    }
}

int box_exec(int pid, char **argv)
{
  struct sigaction on_resize = { .sa_handler = resized };
  struct termios was, raw;
  struct rlimit lim;
  int child, status = 0, tty = isatty(0), ptm = -1, pts = -1;
  struct pollfd its = { syscall(SYS_pidfd_open, pid, 0), POLLIN, 0 };
  char **env = env_of(pid);
  int flags = others(pid);
  if ((its.fd < 0) || (!is_callers(pid)) || poll(&its, 1, 0))
    box_end("pid %d: no box of its caller", pid);
  in_its_cgroup(pid);
  /* what its first process has, not what a daemon of the net has */
  if (prlimit(pid, RLIMIT_NOFILE, NULL, &lim) ||
      setrlimit(RLIMIT_NOFILE, &lim))
    box_warn("a process of the box of pid %d keeps the limits of its caller: "
             "%s", pid, strerror(errno));
  umask(022);
  box_keyring();
  if (flags && setns(its.fd, flags))
    box_end("the box of pid %d not entered: %s", pid, strerror(errno));
  close(its.fd);
  if (flags & CLONE_NEWUSER)
    {
    box_become_root();
    box_no_groups();
    }
  if (chdir("/"))
    box_end("/ of the box: %s", strerror(errno));
  if (tty)
    {
    ptm = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC);
    child = 0;
    if ((ptm < 0) || ioctl(ptm, TIOCSPTLCK, &child) ||
        ((pts = ioctl(ptm, TIOCGPTPEER, O_RDWR | O_NOCTTY)) < 0))
      box_end("no terminal in the box: %s", strerror(errno));
    }
  child = fork();
  if (child < 0)
    box_end("fork: %s", strerror(errno));
  if (child == 0)
    {
    setsid();
    if (tty)
      {
      ioctl(pts, TIOCSCTTY, 0);
      dup2(pts, 0);
      dup2(pts, 1);
      dup2(pts, 2);
      }
    box_privileges();
    box_signals_reset();
    syscall(SYS_close_range, 3, ~0U, 0);
    execvpe(argv[0], argv, env);
    fprintf(stderr, "%s: %s\n", argv[0], strerror(errno));
    _exit(127);
    }
  if (tty)
    {
    close(pts);
    sigaction(SIGWINCH, &on_resize, NULL);
    tcgetattr(0, &was);
    raw = was;
    cfmakeraw(&raw);
    tcsetattr(0, TCSANOW, &raw);
    relay(ptm);
    tcsetattr(0, TCSANOW, &was);
    }
  while ((waitpid(child, &status, 0) < 0) && (errno == EINTR));
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

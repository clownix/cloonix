/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The agent of a cnt: doorways connects to the socket of mountbear. For an
   image of docker: ip by that name, "as" starts a program, "own" gives the
   files their owners, "log" keeps what the program says. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <grp.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/select.h>

#include "glob_common.h"
#include "sock.h"
#include "commun.h"

#define LOG_MAX (16 << 20)

/* as <uid>:<gid>[,<gid>...] <program> [args...] */
static int run_as(char *who, char **argv)
{
  gid_t gids[NGROUPS_MAX];
  struct stat st;
  char *end;
  int fd, done, nb = 0;
  uid_t uid = strtoul(who, &end, 10);
  while ((end != who) && *end && (nb < NGROUPS_MAX))
    {
    who = end + 1;
    gids[nb++] = strtoul(who, &end, 10);
    }
  if (!nb || (end == who) || *end || !argv[0])
    {
    fprintf(stderr, "as <uid>:<gid>[,<gid>...] <program> [args...]\n");
    return 1;
    }
  /* opened again by the program as /dev/stdout; never a device, the
     /dev/null of a cnt is the one of the host */
  for (fd = 1; fd <= 2; fd++)
    if (!fstat(fd, &st) && !S_ISCHR(st.st_mode))
      done = fchown(fd, uid, gids[0]);
  (void) done;
  /* ignored in what a shell starts in the background */
  signal(SIGINT, SIG_DFL);
  signal(SIGQUIT, SIG_DFL);
  if (setgroups(nb, gids) || setgid(gids[0]) || setuid(uid))
    {
    fprintf(stderr, "as: uid %u gid %u: %s\n", uid, gids[0], strerror(errno));
    /* a toy with no newuidmap has root alone */
    if (errno != EINVAL)
      return 126;
    fprintf(stderr, "as: this container has no such user, root takes its "
                    "place\n");
    }
  execvp(argv[0], argv);
  fprintf(stderr, "as: %s: %s\n", argv[0], strerror(errno));
  return (errno == ENOENT) ? 127 : 126;
}

/* own <file>, its lines: <uid> <gid> <mode in octal> <path> */
static int run_own(char *file)
{
  FILE *fp = fopen(file, "r");
  char *line = NULL, *path, *end, first[300];
  size_t size = 0;
  ssize_t len;
  struct stat st;
  unsigned int n[3];
  int nb = 0, wrong = 0;
  if (!fp)
    {
    fprintf(stderr, "own: %s: %s\n", file, strerror(errno));
    return 1;
    }
  while ((len = getline(&line, &size, fp)) > 0)
    {
    if (line[len - 1] == '\n')
      line[len - 1] = 0;
    nb++;
    errno = EINVAL;
    end = scan_numbers(line, "%d %d %o ", n);
    path = end ? end : line;
    if (end && !lstat(path, &st))
      {
      /* a file already right is not copied in the overlay */
      if ((st.st_uid == n[0]) && (st.st_gid == n[1]) &&
          (S_ISLNK(st.st_mode) || ((st.st_mode & 07777) == n[2])))
        continue;
      if (!lchown(path, n[0], n[1]) &&
          (S_ISLNK(st.st_mode) || !chmod(path, n[2])))
        continue;
      }
    if (end && (errno == ENOENT))
      continue;
    if (!wrong++)
      snprintf(first, sizeof(first), "%s: %s", path, strerror(errno));
    }
  free(line);
  fclose(fp);
  if (wrong)
    fprintf(stderr, "own: %d of %d not done, first %s\n", wrong, nb, first);
  return (wrong != 0);
}

/* log <file>: stdin put at its end, erased when it is over LOG_MAX */
static int run_log(char *file)
{
  static char buf[65536];
  char *said = "cloonix: over 16 MB, what was before is erased\n";
  struct stat st;
  ssize_t len;
  int fd = open(file, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fd < 0)
    {
    fprintf(stderr, "log: %s: %s\n", file, strerror(errno));
    return 1;
    }
  while (((len = read(0, buf, sizeof(buf))) > 0) ||
         ((len < 0) && (errno == EINTR)))
    {
    if (len < 0)
      continue;
    if (!fstat(fd, &st) && (st.st_size > LOG_MAX) && !ftruncate(fd, 0))
      dprintf(fd, "%s", said);
    /* a full disk: the program goes on, its words are lost */
    if (write(fd, buf, len) != len)
      continue;
    }
  return 0;
}

int main(int argc, char *argv[])
{
  int fd, fd_listen;
  fd_set infd;
  char *name = strrchr(argv[0], '/');
  name = name ? name + 1 : argv[0];
  if (!strcmp(name, "cloonix-cxp-srv"))
    return cxp_srv(argc, argv);
  if (!strcmp(name, "ip"))
    return small_ip(argv);
  if ((argc == 3) && !strcmp(argv[1], "dhcp"))
    return dhcp(argv[2]);
  if ((argc > 1) && !strcmp(argv[1], "as"))
    return run_as((argc > 3) ? argv[2] : "", argv + 3);
  if ((argc > 1) && !strcmp(argv[1], "own"))
    return run_own((argc > 2) ? argv[2] : "");
  if ((argc > 1) && !strcmp(argv[1], "log"))
    return run_log((argc > 2) ? argv[2] : "");
  agent_init();
  fd_listen = util_socket_listen_unix(BOXSOCK);
  if (fd_listen < 0)
    KOUT("Bad box socket %s", BOXSOCK);
  FD_ZERO(&infd);
  FD_SET(fd_listen, &infd);
  if ((select(fd_listen + 1, &infd, NULL, NULL, NULL) <= 0) ||
      (!FD_ISSET(fd_listen, &infd)))
    KOUT("Bad box socket %s", BOXSOCK);
  fd = sock_fd_accept(fd_listen);
  if (fd < 0)
    KOUT("Bad box socket %s", BOXSOCK);
  agent_run(fd);
  return 0;
}

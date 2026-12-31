/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-box: a process in a box of its own, a container of a net or a toy.
     cloonix-box create <file> <pid file>   made, waiting, its pid written
     cloonix-box create - -                 by its stdin and its stdout
     kill -USR1 <pid>                       its program starts
     cloonix-box exec <pid> <prog> [args]   one more process in it
   A line of <file> is a word and what it sets, below; the mounts
   are done in their order. What fails is said on stderr, exit status 1; a
   warning, and what fails once the box waits, goes to the syslog. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <syslog.h>
#include <grp.h>
#include <limits.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <linux/capability.h>
#include <linux/sched.h>
#include <linux/close_range.h>
#include <linux/keyctl.h>
#include <linux/openat2.h>

#include "box.h"

#ifndef OPEN_TREE_CLONE
#define OPEN_TREE_CLONE 1
#endif
#ifndef OPEN_TREE_CLOEXEC
#define OPEN_TREE_CLOEXEC O_CLOEXEC
#endif
#ifndef MOVE_MOUNT_F_EMPTY_PATH
#define MOVE_MOUNT_F_EMPTY_PATH 0x00000004
#endif
#ifndef MOVE_MOUNT_T_EMPTY_PATH
#define MOVE_MOUNT_T_EMPTY_PATH 0x00000040
#endif
#ifndef MOUNT_ATTR_RDONLY
#define MOUNT_ATTR_RDONLY 0x00000001
#endif

#define FILE_MAX (64 * 1024)
#define LINES_MAX 256
#define USERNS_HINT ", does this host let a user have a user namespace ?"
/* where the tree is hung before it becomes the root */
#define HANG "/usr"

typedef struct t_line
{
  char *word, *rest;
  int fd;
} t_line;
static char g_file[FILE_MAX];
static t_line g_line[LINES_MAX];
static int g_nb;
static char *g_net = "-";
/* to the process that creates, once in the box */
static int g_sync = -1;

/* always, then those the host has */
static struct { char *path; int must; int fd; } g_dev[] = {
  {"/dev/null", 1, -1}, {"/dev/zero", 1, -1}, {"/dev/full", 1, -1},
  {"/dev/tty", 1, -1}, {"/dev/random", 1, -1}, {"/dev/urandom", 1, -1},
  {"/dev/kvm", 0, -1}, {"/dev/vhost-net", 0, -1}, {"/dev/net/tun", 0, -1},
  {"/dev/rfkill", 0, -1}, {NULL, 0, -1} };

static struct { char *name; unsigned long flag; } g_flag[] = {
  {"nosuid", MS_NOSUID}, {"nodev", MS_NODEV}, {"noexec", MS_NOEXEC},
  {"strictatime", MS_STRICTATIME}, {NULL, 0} };

void box_warn(const char *fmt, ...)
{
  char txt[2 * PATH_MAX];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(txt, sizeof(txt), fmt, ap);
  va_end(ap);
  syslog(LOG_ERR | LOG_USER, "KERR: %s box.c WARNING %s", g_net, txt);
}

void box_end(const char *fmt, ...)
{
  char txt[2 * PATH_MAX];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(txt, sizeof(txt), fmt, ap);
  va_end(ap);
  if (g_sync < 0)
    fprintf(stderr, "%s\n", txt);
  else if (send(g_sync, txt, strlen(txt), MSG_NOSIGNAL) < 0)
    syslog(LOG_ERR | LOG_USER, "KERR: %s box.c ERROR %s", g_net, txt);
  _exit(1);
}

static int set_mounts(int tree, uint64_t flags, uint64_t propagation)
{
  struct { uint64_t set, clr, propagation, userns; } attr = {
    flags, 0, propagation, 0 };
  return syscall(SYS_mount_setattr, tree, "", AT_EMPTY_PATH | AT_RECURSIVE,
                 &attr, sizeof(attr));
}

/* A copy of the mounts at path, hung nowhere, on its own: what is mounted on
   it later is not seen outside. */
static int tree_of(int dir, char *path)
{
  int err, tree = syscall(SYS_open_tree, dir, path, OPEN_TREE_CLONE |
                          AT_RECURSIVE | OPEN_TREE_CLOEXEC |
                          (path[0] ? 0 : AT_EMPTY_PATH));
  if ((tree >= 0) && set_mounts(tree, 0, MS_PRIVATE))
    {
    err = errno;
    close(tree);
    errno = err;
    tree = -1;
    }
  return tree;
}

static int hang(int tree, int on)
{
  return syscall(SYS_move_mount, tree, "", on, "",
                 MOVE_MOUNT_F_EMPTY_PATH | MOVE_MOUNT_T_EMPTY_PATH);
}

static int read_only(int tree)
{
  return set_mounts(tree, MOUNT_ATTR_RDONLY, 0);
}

static int look_in(int root, char *path)
{
  struct open_how how = { .flags = O_PATH | O_CLOEXEC,
                          .resolve = RESOLVE_IN_ROOT };
  return syscall(SYS_openat2, root, path, &how, sizeof(how));
}

/* path under root, whatever the links of the image say, made when absent:
   directories, the last one a file for a bind of a file */
static int place_in(int root, char *path, int is_file)
{
  char at[PATH_MAX];
  char *end = at, *name;
  int fd, dir, last;
  if (strlen(path) >= PATH_MAX)
    box_end("a path too long: %.200s", path);
  strcpy(at, path);
  fd = look_in(root, at);
  if ((fd >= 0) || (errno != ENOENT))
    return fd;
  dir = fcntl(root, F_DUPFD_CLOEXEC, 3);
  do
    {
    name = end + strspn(end, "/");
    end = name + strcspn(name, "/");
    last = (end[strspn(end, "/")] == 0);
    *end = 0;
    fd = look_in(root, at);
    if ((fd < 0) && (errno == ENOENT))
      {
      if (!(last && is_file))
        fd = mkdirat(dir, name, 0755);
      else if ((fd = openat(dir, name, O_CREAT | O_EXCL | O_CLOEXEC, 0644))
               >= 0)
        close(fd);
      fd = (fd < 0) ? -1 : look_in(root, at);
      }
    close(dir);
    dir = fd;
    if (!last)
      *end++ = '/';
    } while ((!last) && (fd >= 0));
  return fd;
}

static void read_box(char *path)
{
  int n, len = 0;
  int fd = strcmp(path, "-") ? open(path, O_RDONLY | O_CLOEXEC) : 0;
  char *ptr, *next;
  while ((n = read(fd, g_file + len, FILE_MAX - 1 - len)) > 0)
    len += n;
  if ((n < 0) || (len == 0) || (len == FILE_MAX - 1))
    box_end("%s not read, or too big: %s", path, strerror(errno));
  close(fd);
  for (ptr = g_file; ptr; ptr = next)
    {
    next = strchr(ptr, '\n');
    if (next)
      *next++ = 0;
    if ((*ptr == 0) || (*ptr == '#'))
      continue;
    if (g_nb == LINES_MAX)
      box_end("%s has more than %d lines", path, LINES_MAX);
    g_line[g_nb].word = strsep(&ptr, " ");
    g_line[g_nb].rest = ptr ? ptr : "";
    g_line[g_nb++].fd = -1;
    }
}

/* the value of the last line of that word, NULL without one */
static char *value(char *word)
{
  int i;
  for (i = g_nb - 1; i >= 0; i--)
    if (!strcmp(g_line[i].word, word))
      return g_line[i].rest;
  return NULL;
}

/* rest cut in nb words, what lacks empty */
void box_words(char *rest, char *buf, char **w, int nb)
{
  int i;
  if (strlen(rest) >= 2 * PATH_MAX)
    box_end("a line too long: %.200s", rest);
  strcpy(buf, rest);
  for (i = 0; i < nb; i++)
    if (!(w[i] = strsep(&buf, " ")))
      w[i] = "";
}

int box_write(char *path, char *txt)
{
  int err = 0, fd = open(path, O_WRONLY | O_CLOEXEC);
  if ((fd < 0) || (write(fd, txt, strlen(txt)) < 0))
    err = errno;
  if (fd >= 0)
    close(fd);
  errno = err;
  return err ? -1 : 0;
}

/* The ids: written by root, else by newuidmap and newgidmap of the host for
   more than the user himself. */
static void ids_of(int pid, char *kind)
{
  char path[64], num[16], tool[32], txt[1024];
  char *arg[40], *ptr, *save, copy[1024];
  int i, len = 0, nb = 0, n = 0, status;
  for (i = 0; i < g_nb; i++)
    if (!strcmp(g_line[i].word, kind))
      {
      len += snprintf(txt + len, sizeof(txt) - len, "%s\n", g_line[i].rest);
      nb += 1;
      if (len >= (int) sizeof(txt))
        box_end("too many %s lines", kind);
      }
  snprintf(path, sizeof(path), "/proc/%d/%s_map", pid, kind);
  if ((geteuid() == 0) || (nb == 1))
    {
    if (geteuid() && (!strcmp(kind, "gid")))
      {
      snprintf(copy, sizeof(copy), "/proc/%d/setgroups", pid);
      box_write(copy, "deny");
      }
    if (box_write(path, txt))
      box_end("%s refused \"%s\": %s", path, txt, strerror(errno));
    return;
    }
  snprintf(tool, sizeof(tool), "new%smap", kind);
  snprintf(num, sizeof(num), "%d", pid);
  strcpy(copy, txt);
  arg[n++] = tool;
  arg[n++] = num;
  for (ptr = strtok_r(copy, " \n", &save); ptr && (n < 39);
       ptr = strtok_r(NULL, " \n", &save))
    arg[n++] = ptr;
  arg[n] = NULL;
  i = fork();
  if (i == 0)
    {
    execvp(tool, arg);
    fprintf(stderr, "%s: %s\n", tool, strerror(errno));
    _exit(1);
    }
  if ((i < 0) || (waitpid(i, &status, 0) != i) || status)
    box_end("%s did not write the ids of the box", tool);
}

/* The sources of the binds and the devices, as trees apart. By the root of
   the box, in it: what the user it is can reach, with his groups, and what
   the host mounts read only or without devices stays so for it. */
static void sources_open(void)
{
  char buf[2 * PATH_MAX], *w[1];
  int i;
  for (i = 0; i < g_nb; i++)
    if ((!strcmp(g_line[i].word, "bind")) || (!strcmp(g_line[i].word, "root")))
      {
      box_words(g_line[i].rest, buf, w, 1);
      g_line[i].fd = tree_of(AT_FDCWD, w[0]);
      if (g_line[i].fd < 0)
        box_end("%s cannot be mounted: %s", w[0], strerror(errno));
      }
  for (i = 0; g_dev[i].path; i++)
    {
    g_dev[i].fd = tree_of(AT_FDCWD, g_dev[i].path);
    if ((g_dev[i].fd < 0) && g_dev[i].must)
      box_end("%s: %s", g_dev[i].path, strerror(errno));
    }
}

static int is_file(int fd)
{
  struct stat sb;
  return ((!fstat(fd, &sb)) && (!S_ISDIR(sb.st_mode)));
}

/* bind <source> <place> [ro] */
static void bind_in(int root, t_line *l)
{
  char buf[2 * PATH_MAX], *w[3];
  int on;
  box_words(l->rest, buf, w, 3);
  if ((!strcmp(w[2], "ro")) && read_only(l->fd))
    box_end("%s not made read only: %s", w[0], strerror(errno));
  on = place_in(root, w[1], is_file(l->fd));
  if ((on < 0) || hang(l->fd, on))
    box_end("%s not mounted on %s: %s", w[0], w[1], strerror(errno));
  close(on);
  close(l->fd);
}

/* mount <type> <place> <flags or -> <data or -> [rshared]. What the kernel
   refuses in a box inside a box is bound from the one around. */
static void mount_in(int root, t_line *l)
{
  char buf[2 * PATH_MAX], at[64], *w[5], *f;
  unsigned long flags = 0;
  int i, on, tree;
  box_words(l->rest, buf, w, 5);
  while ((f = strsep(&(w[2]), ",")))
    for (i = 0; g_flag[i].name; i++)
      if (!strcmp(f, g_flag[i].name))
        flags |= g_flag[i].flag;
  on = place_in(root, w[1], 0);
  if (on < 0)
    box_end("no %s in the image: %s", w[1], strerror(errno));
  snprintf(at, sizeof(at), "/proc/self/fd/%d", on);
  if (mount(w[0], at, w[0], flags, strcmp(w[3], "-") ? w[3] : NULL))
    {
    i = errno;
    tree = (i == EPERM || i == EBUSY) ? tree_of(AT_FDCWD, w[1]) : -1;
    if ((tree < 0) || hang(tree, on))
      box_end("no %s on %s: %s", w[0], w[1], strerror(i));
    close(tree);
    }
  close(on);
  if (!strcmp(w[4], "rshared"))
    {
    on = look_in(root, w[1]);
    snprintf(at, sizeof(at), "/proc/self/fd/%d", on);
    if (mount(NULL, at, NULL, MS_SHARED | MS_REC, NULL))
      box_end("%s not shared: %s", w[1], strerror(errno));
    close(on);
    }
}

static void devices_in(int root)
{
  static char *link[][2] = { {"/proc/self/fd", "fd"},
    {"/proc/self/fd/0", "stdin"}, {"/proc/self/fd/1", "stdout"},
    {"/proc/self/fd/2", "stderr"}, {"/proc/kcore", "core"},
    {"pts/ptmx", "ptmx"} };
  int i, on, dev;
  for (i = 0; g_dev[i].path; i++)
    {
    if (g_dev[i].fd < 0)
      continue;
    on = place_in(root, g_dev[i].path, 1);
    if ((on < 0) || hang(g_dev[i].fd, on))
      box_end("no %s in the box: %s", g_dev[i].path, strerror(errno));
    close(on);
    close(g_dev[i].fd);
    }
  dev = look_in(root, "/dev");
  for (i = 0; i < (int) (sizeof(link) / sizeof(link[0])); i++)
    if (symlinkat(link[i][0], dev, link[i][1]) && (errno != EEXIST))
      box_end("/dev/%s: %s", link[i][1], strerror(errno));
  close(dev);
}

/* mask <path>, ro <path>: what a box is not to read, or to write; a path
   this kernel has not is nothing to do */
static void hide(int root, t_line *l)
{
  int tree, on = look_in(root, l->rest);
  char at[64];
  if (on < 0)
    return;
  snprintf(at, sizeof(at), "/proc/self/fd/%d", on);
  if (!strcmp(l->word, "ro"))
    {
    tree = tree_of(on, "");
    if ((tree < 0) || read_only(tree) || hang(tree, on))
      box_end("%s not made read only: %s", l->rest, strerror(errno));
    close(tree);
    }
  else if (is_file(on))
    {
    if (mount("/dev/null", at, NULL, MS_BIND, NULL))
      box_end("%s not masked: %s", l->rest, strerror(errno));
    }
  else if (mount("tmpfs", at, "tmpfs", MS_RDONLY, "size=0k"))
    box_end("%s not masked: %s", l->rest, strerror(errno));
  close(on);
}

/* sysctl <path under /proc/sys> <value> */
static void sysctl_in(int root, t_line *l)
{
  char buf[2 * PATH_MAX], path[PATH_MAX], *w[2];
  int fd, on;
  box_words(l->rest, buf, w, 2);
  snprintf(path, sizeof(path), "/proc/sys/%s", w[0]);
  on = look_in(root, path);
  snprintf(path, sizeof(path), "/proc/self/fd/%d", on);
  fd = (on < 0) ? -1 : open(path, O_WRONLY | O_CLOEXEC);
  if ((fd < 0) || (write(fd, w[1], strlen(w[1])) < 0))
    {
    /* without it its pids begin at 1, no more */
    if (strcmp(w[0], "kernel/ns_last_pid"))
      box_end("sysctl %s=%s: %s", w[0], w[1], strerror(errno));
    box_warn("sysctl %s=%s: %s", w[0], w[1], strerror(errno));
    }
  close(fd);
  close(on);
}

/* An empty session keyring, before the ids change: the quota of keys of a
   user is small, that of root is not. A kernel without keys has none. */
void box_keyring(void)
{
  if ((syscall(SYS_keyctl, KEYCTL_JOIN_SESSION_KEYRING, NULL) < 0) &&
      (errno != ENOSYS))
    box_warn("the box keeps the session keyring of its caller: %s",
             strerror(errno));
}

/* Every capability, those of its user namespace only, nothing more by a
   setuid program, and the calls of box_calls.c refused. */
void box_privileges(void)
{
  struct __user_cap_header_struct h = { _LINUX_CAPABILITY_VERSION_3, 0 };
  struct __user_cap_data_struct d[2];
  int i;
  if (syscall(SYS_capget, &h, d))
    box_end("capget: %s", strerror(errno));
  for (i = 0; i < 2; i++)
    d[i].effective = d[i].inheritable = d[i].permitted;
  if (syscall(SYS_capset, &h, d))
    box_end("capset: %s", strerror(errno));
  for (i = 0; i < 64; i++)
    if (d[i / 32].permitted & (1u << (i % 32)))
      prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_RAISE, i, 0, 0);
  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
    box_end("no_new_privs: %s", strerror(errno));
  box_calls();
}

void box_become_root(void)
{
  if (setresgid(0, 0, 0) || setresuid(0, 0, 0))
    box_end("not root of the box: %s", strerror(errno));
}

void box_no_groups(void)
{
  if (setgroups(0, NULL) && (errno != EPERM))
    box_end("setgroups: %s", strerror(errno));
}

/* The signals as a program expects them at its start. */
void box_signals_reset(void)
{
  sigset_t none;
  int i;
  for (i = 1; i < NSIG; i++)
    signal(i, SIG_DFL);
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, NULL);
}

static void run(void)
{
  static char *arg[LINES_MAX], *env[LINES_MAX];
  int i, na = 0, ne = 0;
  char *cwd = value("cwd");
  for (i = 0; i < g_nb; i++)
    {
    if (!strcmp(g_line[i].word, "arg"))
      arg[na++] = g_line[i].rest;
    else if (!strcmp(g_line[i].word, "env"))
      env[ne++] = g_line[i].rest;
    }
  if (cwd && chdir(cwd))
    box_end("cwd %s: %s", cwd, strerror(errno));
  box_signals_reset();
  if (na)
    {
    environ = env;
    execvpe(arg[0], arg, env);
    }
  syslog(LOG_ERR | LOG_USER, "KERR: %s box.c ERROR %s not started: %s",
         g_net, na ? arg[0] : "(no program)", strerror(errno));
  _exit(127);
}

/* nofile <soft> <hard>: no more than its maker has */
static void descriptors(char *rest)
{
  char buf[2 * PATH_MAX], *w[2];
  struct rlimit lim;
  rlim_t soft, hard;
  box_words(rest, buf, w, 2);
  soft = strtoul(w[0], NULL, 10);
  hard = strtoul(w[1], NULL, 10);
  if (getrlimit(RLIMIT_NOFILE, &lim))
    box_end("nofile: %s", strerror(errno));
  if (lim.rlim_max > hard)
    lim.rlim_max = hard;
  lim.rlim_cur = (soft < lim.rlim_max) ? soft : lim.rlim_max;
  if (setrlimit(RLIMIT_NOFILE, &lim))
    box_end("nofile: %s", strerror(errno));
}

/* The one process of the box, from its clone to its program. */
static void inside(int as_root)
{
  char go;
  sigset_t usr1;
  int i, root = -1, on, nul;
  if (recv(g_sync, &go, 1, 0) != 1)
    _exit(1);
  box_keyring();
  if (value("uid"))
    box_become_root();
  setsid();
  if (unshare(CLONE_NEWCGROUP))
    box_end("no cgroup namespace: %s", strerror(errno));
  if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL))
    box_end("the mounts not made private: %s%s", strerror(errno),
            as_root ? "" : USERNS_HINT);
  sources_open();
  if (value("uid"))
    box_no_groups();
  for (i = 0; i < g_nb; i++)
    if (!strcmp(g_line[i].word, "root"))
      root = g_line[i].fd;
  if (root < 0)
    box_end("no root line");
  on = open(HANG, O_PATH | O_DIRECTORY | O_CLOEXEC);
  if ((on < 0) || hang(root, on))
    box_end("%s not mounted: %s", value("root"), strerror(errno));
  close(on);
  for (i = 0; i < g_nb; i++)
    {
    if (!strcmp(g_line[i].word, "bind"))
      bind_in(root, &(g_line[i]));
    else if (!strcmp(g_line[i].word, "mount"))
      mount_in(root, &(g_line[i]));
    }
  devices_in(root);
  for (i = 0; i < g_nb; i++)
    {
    if (!strcmp(g_line[i].word, "sysctl"))
      sysctl_in(root, &(g_line[i]));
    else if ((!strcmp(g_line[i].word, "mask")) ||
             (!strcmp(g_line[i].word, "ro")))
      hide(root, &(g_line[i]));
    }
  if (fchdir(root) || syscall(SYS_pivot_root, ".", ".") ||
      umount2(".", MNT_DETACH) || chdir("/"))
    box_end("the root not changed: %s", strerror(errno));
  close(root);
  if (value("shared") && mount(NULL, "/", NULL, MS_SHARED, NULL))
    box_end("the root not shared: %s", strerror(errno));
  if (value("host") && sethostname(value("host"), strlen(value("host"))))
    box_end("hostname: %s", strerror(errno));
  umask(022);
  if (value("nofile"))
    descriptors(value("nofile"));
  box_privileges();
  if (value("quiet"))
    {
    nul = open("/dev/null", O_RDWR);
    for (i = 0; i < 3; i++)
      dup2(nul, i);
    if (nul > 2)
      close(nul);
    }
  syscall(SYS_close_range, 3, ~0U, CLOSE_RANGE_CLOEXEC);
  if (send(g_sync, "", 1, MSG_NOSIGNAL) != 1)
    _exit(1);
  close(g_sync);
  g_sync = -1;
  sigemptyset(&usr1);
  sigaddset(&usr1, SIGUSR1);
  while (sigwaitinfo(&usr1, NULL) != SIGUSR1);
  run();
}

/* Born in its cgroup: put there later, the kernel would hold every fork of
   the machine, and the box 10 ms. */
static int box_clone(unsigned long flags, int cgroup)
{
  struct clone_args args = { .flags = flags | CLONE_INTO_CGROUP,
                             .exit_signal = SIGCHLD, .cgroup = cgroup };
  int pid = -1;
  if (cgroup >= 0)
    {
    pid = syscall(SYS_clone3, &args, sizeof(args));
    if (pid < 0)
      box_warn("the box is not in its cgroup, cpu= and ram= cannot be "
               "applied: %s", strerror(errno));
    }
  return (pid < 0) ? (int) syscall(SYS_clone, flags | SIGCHLD, NULL, NULL,
                                   NULL, NULL) : pid;
}

static void create(char *file, char *pid_file)
{
  char tmp[PATH_MAX], said[2 * PATH_MAX];
  int len, pid, cgroup, sync[2], as_root = (geteuid() == 0);
  unsigned long flags = CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWNET |
                        CLONE_NEWIPC | CLONE_NEWUTS;
  sigset_t usr1;
  FILE *fp;
  read_box(file);
  g_net = value("net") ? value("net") : "-";
  openlog("cloonix-box", LOG_NDELAY | LOG_PID, LOG_USER);
  if (value("uid"))
    flags |= CLONE_NEWUSER;
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sync))
    box_end("socketpair: %s", strerror(errno));
  sigemptyset(&usr1);
  sigaddset(&usr1, SIGUSR1);
  sigprocmask(SIG_BLOCK, &usr1, NULL);
  cgroup = value("cgroup") ? box_cgroup(value("cgroup")) : -1;
  pid = box_clone(flags, cgroup);
  if (pid < 0)
    box_end("the namespaces of the box refused: %s%s", strerror(errno),
            as_root ? "" : USERNS_HINT);
  if (pid == 0)
    {
    close(sync[0]);
    g_sync = sync[1];
    inside(as_root);
    }
  close(sync[1]);
  if (value("uid"))
    {
    ids_of(pid, "uid");
    ids_of(pid, "gid");
    }
  if (send(sync[0], "g", 1, MSG_NOSIGNAL) != 1)
    box_end("the box ended at once");
  len = recv(sync[0], said, sizeof(said) - 1, 0);
  if ((len != 1) || said[0])
    {
    said[(len > 0) ? len : 0] = 0;
    waitpid(pid, NULL, 0);
    box_end("%s", said[0] ? said : "the box ended without a word");
    }
  if (!strcmp(pid_file, "-"))
    {
    printf("%d\n", pid);
    return;
    }
  snprintf(tmp, sizeof(tmp), "%s.new", pid_file);
  fp = fopen(tmp, "w");
  if ((!fp) || (fprintf(fp, "%d\n", pid) < 0) || fclose(fp) ||
      rename(tmp, pid_file))
    {
    kill(pid, SIGKILL);
    box_end("%s not written: %s", pid_file, strerror(errno));
    }
}

int main(int argc, char **argv)
{
  if ((argc == 4) && (!strcmp(argv[1], "create")))
    create(argv[2], argv[3]);
  else if ((argc >= 4) && (!strcmp(argv[1], "exec")) && (atoi(argv[2]) > 0))
    return box_exec(atoi(argv[2]), argv + 3);
  else
    {
    fprintf(stderr, "cloonix-box create <file> <pid file>\n"
                    "cloonix-box exec <pid> <program> [arguments]\n");
    return 1;
    }
  return 0;
}

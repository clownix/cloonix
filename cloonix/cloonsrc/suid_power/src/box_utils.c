/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <poll.h>
#include <dirent.h>
#include <ctype.h>
#include <sys/prctl.h>
#include <ftw.h>
#include <sys/xattr.h>
#include <sys/syscall.h>
#include <sys/mount.h>
#include <sched.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "box.h"
#include "box_utils.h"

#include "utils.h"
#include "idmap.h"
#include "cnt_eths.h"
#include "netns_file.h"
#include "guard.h"
#include "points.h"

/* A container has a handful of mounts, not hundreds. */
#define MAX_UMOUNT_TREE 64
#define UMOUNT_TRIES 10

#define CGROUPS "/sys/fs/cgroup"

char *get_net_name(void);
char *get_root_path(void);

/* The socket of the agent of name, in memory: <root>/sock/cnt_<name>, bound
   to /cloonixmnt/mountbear of the container, doorways connects to its sock;
   on the disk a busy journal held that connect for seconds. */
char *box_utils_mountsock(char *name)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/%s/cnt_%s", get_root_path(), SOCK_DIR,
           name);
  return path;
}

/* Its cgroup, below the one of the net: the same whatever the init of the
   host, whose systemd leaves it alone. */
static char *cgroup_path(char *name, char *file)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s/%s_%s%s%s%s", CGROUPS, BASE_CGROUP,
           get_net_name(), name[0] ? "/" : "", name, file);
  return path;
}

int get_cloonix_llid(void);

/* What suid_power does that a "cloonix cli trace" reports, sent up to the
   switch. */
void suid_trace(int kind, char *name, char *txt)
{
  char resp[6*MAX_PATH_LEN];
  int llid = get_cloonix_llid();
  if (llid)
    {
    memset(resp, 0, 6*MAX_PATH_LEN);
    snprintf(resp, 6*MAX_PATH_LEN-1,
             "cloonsuid_trace kind=%d name=%s txt=%s", kind, name, txt);
    rpct_send_sigdiag_msg(llid, type_hop_suid_power, resp);
    }
}

/* The namespaces a container is given, in the order box makes them. */
static const char *g_nspace_types[] =
  {"net", "mnt", "uts", "ipc", "pid", "cgroup", "user", NULL};

static int nspace_ids(int pid, char *out, int outlen)
{
  char path[MAX_PATH_LEN], its[MAX_NAME_LEN], ours[MAX_NAME_LEN];
  int i, n, len = 0;
  for (i=0; g_nspace_types[i]; i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "/proc/%d/ns/%s", pid, g_nspace_types[i]);
    n = readlink(path, its, MAX_NAME_LEN-1);
    if (n <= 0)
      continue;
    its[n] = 0;
    snprintf(path, MAX_PATH_LEN-1, "/proc/self/ns/%s", g_nspace_types[i]);
    n = readlink(path, ours, MAX_NAME_LEN-1);
    if (n <= 0)
      n = 0;
    ours[n] = 0;
    len += snprintf(out+len, outlen-len-1, " %s%s", its,
                    strcmp(its, ours) ? "" : "=host");
    }
  return len;
}

void box_utils_nspace_deleted(t_box *cur)
{
  char txt[MAX_PATH_LEN];
  snprintf(txt, MAX_PATH_LEN-1, "deleted %s", cur->nspace);
  suid_trace(trace_kind_nspace, cur->name, txt);
}

void box_utils_nspace_created(t_box *cur)
{
  char txt[4*MAX_PATH_LEN];
  int len = snprintf(txt, sizeof(txt), "created %s box_pid=%d", cur->nspace,
                     cur->box_pid);
  /* Said explicitly: an empty set would read as no namespaces. */
  if (!nspace_ids(cur->box_pid, txt+len, sizeof(txt)-len))
    snprintf(txt+len, sizeof(txt)-len, " /proc/%d/ns unreadable",
             cur->box_pid);
  suid_trace(trace_kind_nspace, cur->name, txt);
}

static int mkdir_for_guest(char *path)
{
  if (my_mkdir(path))
    return -1;
  cloonix_as_caller(1);
  if (chmod(path, 0755))
    KERR("ERROR chmod %s: %s", path, strerror(errno));
  cloonix_as_caller(0);
  return 0;
}

/* its directory, those of its mounts, and the one of the agent socket */
static int dirs_make(t_box *cur)
{
  static char *subs[] = {"/mountbear", "/mountbear/mountbear",
                         "/mountbear/cnf_fs", "/mounttmp", "/" TMPFS, NULL};
  char path[MAX_PATH_LEN], *sock = box_utils_mountsock(cur->name);
  int i;
  if (mkdir_for_guest(cur->dir))
    {
    KERR("WARNING %s busy, its old mounts are taken down", cur->dir);
    box_utils_umount_tree(cur->dir);
    if (mkdir_for_guest(cur->dir))
      return -1;
    }
  for (i = 0; subs[i]; i++)
    {
    snprintf(path, sizeof(path), "%s%s", cur->dir, subs[i]);
    if (mkdir_for_guest(path))
      return -1;
    }
  if (mkdir_for_guest(sock))
    return -1;
  /* /cloonixmnt/tmp and the dir of the agent socket are used by the root of
     the container alone (the host reaches the socket as the caller, its root
     too): closed to the other users of the container */
  snprintf(path, sizeof(path), "%s/mounttmp", cur->dir);
  cloonix_as_caller(1);
  if (chmod(path, 0700) || chmod(sock, 0700))
    KERR("ERROR chmod of a private dir of %s: %s", cur->name,
         strerror(errno));
  cloonix_as_caller(0);
  return 0;
}

/* Its image as the lower of its mounts, in place: itself, or idmapped to its
   users by mnt on a directory of the container. */
static int lower_place(t_box *cur, char *place,
                       int (*mnt)(char *, char *, int, int, int, int, int,
                                  int))
{
  if (cur->is_privileged || (!strcmp(cur->image, "self_rootfs")))
    {
    snprintf(place, MAX_PATH_LEN, "%s", cur->lower);
    return 0;
    }
  snprintf(place, MAX_PATH_LEN, "%s/%s", cur->dir, LOWER);
  return (mkdir_for_guest(place) ||
          mnt(cur->lower, place, cur->uid_image, (int) get_caller_gid(),
              cur->subuid_start, cur->subuid_qty, cur->subgid_start,
              cur->subgid_qty)) ? -1 : 0;
}

/* A lower the toy does not own: overlayfs cannot copy a directory up */
/* /usr and the rest stay in the lower, read-only, shared. */
static const char *g_precopy_full[] = {"/etc", "/root", "/home", "/var", NULL};
static int g_precopy_lower_len;
static char g_precopy_upper[MAX_PATH_LEN];

static int precopy_is_full(const char *rel)
{
  int i, len;
  for (i=0; g_precopy_full[i]; i++)
    {
    len = strlen(g_precopy_full[i]);
    if ((!strncmp(rel, g_precopy_full[i], len)) &&
        ((rel[len] == 0) || (rel[len] == '/')))
      return 1;
    }
  return 0;
}

static int g_precopy_unreadable;
static char g_precopy_first_unreadable[MAX_PATH_LEN];

/* An unreadable file (shadow, apt locks: 0600 of an unmapped owner) gets an
   empty stand-in of the same mode. */
static int precopy_file(const char *src, const char *dst, mode_t mode)
{
  int in, out, result = -1;
  ssize_t len;
  static char buf[65536];
  in = open(src, O_RDONLY);
  if (in < 0)
    {
    if (g_precopy_unreadable == 0)
      strncpy(g_precopy_first_unreadable, src, MAX_PATH_LEN-1);
    g_precopy_unreadable += 1;
    }
  out = open(dst, O_WRONLY|O_CREAT|O_TRUNC, mode & 07777);
  if (out >= 0)
    {
    result = 0;
    while ((in >= 0) && ((len = read(in, buf, sizeof(buf))) > 0))
      {
      if (write(out, buf, len) != len)
        {
        result = -1;
        break;
        }
      }
    if (fchmod(out, mode & 07777))
      KERR("WARNING precopy, the mode of a copy not set: %s",
           strerror(errno));
    close(out);
    }
  if (in >= 0)
    close(in);
  return result;
}

static int precopy_walk(const char *path, const struct stat *sb,
                        int flag, struct FTW *ftw)
{
  char dst[MAX_PATH_LEN], target[MAX_PATH_LEN];
  const char *rel = path + g_precopy_lower_len;
  int len;
  if (rel[0] == 0)
    return 0;
  snprintf(dst, MAX_PATH_LEN-1, "%s%s", g_precopy_upper, rel);
  if ((flag == FTW_D) || (flag == FTW_DNR))
    {
    if (mkdir(dst, sb->st_mode & 07777) && (errno != EEXIST))
      KERR("ERROR precopy mkdir %s: %s", dst, strerror(errno));
    else if (chmod(dst, sb->st_mode & 07777))
      KERR("WARNING precopy chmod %s: %s", dst, strerror(errno));
    if ((flag == FTW_DNR) &&
        (setxattr(dst, "user.overlay.opaque", "y", 1, 0)))
      KERR("WARNING precopy %s: cannot mark opaque: %s", dst,
           strerror(errno));
    }
  else if (!precopy_is_full(rel))
    return 0;
  else if (flag == FTW_SL)
    {
    len = readlink(path, target, MAX_PATH_LEN-1);
    if (len < 0)
      KERR("ERROR precopy readlink %s: %s", path, strerror(errno));
    else
      {
      target[len] = 0;
      if (symlink(target, dst) && (errno != EEXIST))
        KERR("ERROR precopy symlink %s: %s", dst, strerror(errno));
      }
    }
  else if (flag == FTW_F)
    {
    if (S_ISREG(sb->st_mode))
      {
      if (precopy_file(path, dst, sb->st_mode))
        KERR("ERROR precopy file %s: %s", dst, strerror(errno));
      }
    else
      KTRC("precopy skips %s, not a regular file", path);
    }
  else
    KERR("WARNING precopy %s: flag %d", path, flag);
  return 0;
}

static int precopy_upper(char *lower, char *upper)
{
  static const char *mnt[] = {"/cloonixmnt", "/dev", "/proc", "/run",
                              "/sys", "/tmp", "/etc", "/var", NULL};
  char path[MAX_PATH_LEN];
  int i;
  g_precopy_lower_len = strlen(lower);
  g_precopy_unreadable = 0;
  memset(g_precopy_first_unreadable, 0, MAX_PATH_LEN);
  strncpy(g_precopy_upper, upper, MAX_PATH_LEN-1);
  if (nftw(lower, precopy_walk, 64, FTW_PHYS|FTW_MOUNT))
    {
    KERR("ERROR precopy of %s into %s: %s", lower, upper, strerror(errno));
    return -1;
    }
  for (i=0; mnt[i]; i++)
    {
    snprintf(path, MAX_PATH_LEN-1, "%s%s", upper, mnt[i]);
    if (mkdir(path, 0755) && (errno != EEXIST))
      KERR("ERROR precopy mkdir %s: %s", path, strerror(errno));
    }
  if (g_precopy_unreadable)
    KERR("WARNING image %s: %d file(s) this toy cannot read (first %s), "
         "each replaced by an empty file of the same mode",
         lower, g_precopy_unreadable, g_precopy_first_unreadable);
  return 0;
}

/* The tree as well as its top: a sudo tar in a directory of the user. */
static int lower_is_foreign(char *lower)
{
  static char *in[] = { "", "/usr", "/etc", NULL };
  char path[MAX_PATH_LEN];
  struct stat sb;
  int i;
  for (i = 0; (get_caller_uid() == 0) && in[i]; i++)
    {
    snprintf(path, sizeof(path), "%s%s", lower, in[i]);
    if ((!lstat(path, &sb)) && (sb.st_uid != 0))
      return 1;
    }
  return 0;
}

/* its root is the image, written in: its users mapped, but in a toy */
static int root_persistent(t_box *cur)
{
  char place[MAX_PATH_LEN];
  return lower_place(cur, place, idmap_mount);
}

/* its root is an overlay in memory over the image, read only */
static int root_overlay(t_box *cur)
{
  char at[MAX_NAME_LEN], opts[4*MAX_PATH_LEN], path[MAX_PATH_LEN];
  char place[MAX_PATH_LEN], *userxattr = "";
  int on;
  snprintf(path, sizeof(path), "%s/%s", cur->dir, TMPFS);
  snprintf(opts, sizeof(opts), "mode=0755,uid=%d,gid=%d",
           (int) get_caller_uid(), (int) get_caller_gid());
  on = guard_mount_point(path, at, sizeof(at));
  if ((on < 0) || mount("tmpfs", at, "tmpfs", 0, opts))
    {
    KERR("ERROR cnt %s: no tmpfs on %s: %s", cur->name, path,
         strerror(errno));
    return -1;
    }
  close(on);
  snprintf(path, sizeof(path), "%s/%s/%s", cur->dir, TMPFS, WORKDIR);
  if (my_mkdir(path))
    return -1;
  snprintf(path, sizeof(path), "%s/%s", cur->dir, ROOTFS);
  if (mkdir_for_guest(path))
    return -1;
  snprintf(path, sizeof(path), "%s/%s/%s", cur->dir, TMPFS, UPPER);
  if (mkdir_for_guest(path) || lower_place(cur, place, idmap_mount_ro))
    return -1;
  if (lower_is_foreign(place))
    {
    KTRC("%s: image %s owned by another user, copying its writable "
         "trees into the upper", cur->name, place);
    precopy_upper(place, path);
    userxattr = ",userxattr";
    }
  snprintf(opts, sizeof(opts), "index=off,xino=off,redirect_dir=nofollow,"
           "metacopy=off%s,lowerdir=%s,upperdir=%s,workdir=%s/%s/%s",
           userxattr, place, path, cur->dir, TMPFS, WORKDIR);
  snprintf(path, sizeof(path), "%s/%s", cur->dir, ROOTFS);
  on = guard_mount_point(path, at, sizeof(at));
  if ((on < 0) || mount("overlay", at, "overlay", MS_NODEV, opts))
    {
    KERR("ERROR cnt %s: no overlay on %s: %s, %s", cur->name, path,
         strerror(errno), opts);
    return -1;
    }
  close(on);
  return 0;
}

/* One line of a file, or "" */
static char *read_first_line(char *path, char *out, int outlen)
{
  FILE *fp = fopen(path, "r");
  memset(out, 0, outlen);
  if (fp)
    {
    if (fgets(out, outlen-1, fp))
      out[strcspn(out, "\n")] = 0;
    fclose(fp);
    }
  return out;
}

/* The processes of a container the oom killer took, -1 if unknown. */
int box_utils_oom_kills(char *name)
{
  char line[MAX_PATH_LEN];
  FILE *fp = fopen(cgroup_path(name, "/memory.events"), "r");
  int kills = -1;
  if (fp)
    {
    while (fgets(line, MAX_PATH_LEN, fp))
      if (sscanf(line, "oom_kill %d", &kills) == 1)
        break;
    fclose(fp);
    }
  return kills;
}

/* The cap written, then read back as the kernel holds it, so the ok means
   something. */
static int cap_set(char *name, char *file, char *want, char *why, int why_len)
{
  char line[MAX_PATH_LEN];
  char *path = cgroup_path(name, file);
  FILE *fp = fopen(path, "r+");
  if (fp == NULL)
    {
    snprintf(why, why_len-1, "no %s on this host: %s", path, strerror(errno));
    return -1;
    }
  fprintf(fp, "%s\n", want);
  if (fclose(fp))
    {
    snprintf(why, why_len-1, "%s refused '%s': %s", path, want,
             strerror(errno));
    return -1;
    }
  read_first_line(path, line, MAX_PATH_LEN);
  if (strcmp(line, want))
    {
    snprintf(why, why_len-1, "%s is '%s' not '%s'", path, line, want);
    return -1;
    }
  return 0;
}

/* cpu in percent of one core, ram in mega bytes, 0 lifts the cap; no swap
   under a ram cap, or it would be dodged. */
int box_utils_update(char *name, int is_privileged, int cpu, int ram,
                      char *why, int why_len)
{
  char want[MAX_NAME_LEN];
  int i;
  memset(why, 0, why_len);
  if (is_privileged)
    {
    snprintf(why, why_len-1, "a container of a toy has no cgroup of its "
             "own, cpu= and ram= cannot be applied in a toy");
    return -1;
    }
  snprintf(want, sizeof(want), "%s 100000", "max");
  if (cpu)
    snprintf(want, sizeof(want), "%d 100000", cpu * 1000);
  i = cap_set(name, "/cpu.max", want, why, why_len);
  snprintf(want, sizeof(want), "max");
  if (ram)
    snprintf(want, sizeof(want), "%lld", (long long) ram * 1048576);
  if (!i)
    i = cap_set(name, "/memory.max", want, why, why_len);
  if ((!i) && (!access(cgroup_path(name, "/memory.swap.max"), F_OK)))
    i = cap_set(name, "/memory.swap.max", ram ? "0" : "max", why, why_len);
  return i;
}

/* Under a ram cap the kernel must take what the user runs, never pid 1 nor
   the agents that inherit this; they set their children back to 0. */
static void oom_protect(char *name, int pid)
{
  char path[MAX_PATH_LEN];
  FILE *fp;
  snprintf(path, sizeof(path), "/proc/%d/oom_score_adj", pid);
  fp = fopen(path, "w");
  if ((fp == NULL) || (fprintf(fp, "-1000\n") < 0) || fclose(fp))
    KERR("WARNING %s: %s not written: %s, a ram cap can kill pid 1",
         name, path, strerror(errno));
}

/* What runs in a container weighs less than the daemons of its net: a
   machine full of guests still serves their loops (one cgroup in a toy). */
void box_utils_guest_nice(char *name)
{
  errno = 0;
  if ((nice(CNT_NICE) == -1) && errno)
    KERR("WARNING %s: nice %d refused (%s), its processes weigh as much as "
         "the daemons of the net", name, CNT_NICE, strerror(errno));
}

static int read_all(int fd, char *txt, int len)
{
  int n, got = 0;
  while ((got < len - 1) && ((n = read(fd, txt + got, len - 1 - got)) > 0))
    got += n;
  txt[got] = 0;
  close(fd);
  return got;
}

/* why it is not made, for its user, by the pipe of its pid: none, then it */
static void why_say(t_box *cur, char *why)
{
  int none = 0;
  if ((write(cur->pid_pipe[1], &none, sizeof(int)) != sizeof(int)) ||
      (write(cur->pid_pipe[1], why, strlen(why)) < 0))
    KERR("ERROR %s: why it is not made not said: %s", cur->name,
         strerror(errno));
}

/* The orders by the stdin of cloonix-box, the pid by its stdout, why it
   failed by its stderr: no file between, the user has the directories of the
   net. The pid of the first process of the container, 0: none. */
static int box_run(t_box *cur, char *orders)
{
  char *name = cur->name;
  char said[MAX_PATH_LEN], num[16];
  int n, left = strlen(orders), pid, in[2], out[2], err[2], status = -1;
  if (pipe2(in, O_CLOEXEC) || pipe2(out, O_CLOEXEC) || pipe2(err, O_CLOEXEC))
    {
    KERR("ERROR %s: no pipe: %s", name, strerror(errno));
    return 0;
    }
  pid = fork();
  if (pid == 0)
    {
    box_utils_guest_nice(name);
    dup2(in[0], 0);
    dup2(out[1], 1);
    dup2(err[1], 2);
    syscall(SYS_close_range, 3, ~0U, 0);
    execl(pthexec_box_bin(), pthexec_box_bin(), "create", "-", "-", NULL);
    fprintf(stderr, "%s: %s", pthexec_box_bin(), strerror(errno));
    _exit(1);
    }
  close(in[0]);
  close(out[1]);
  close(err[1]);
  /* one that ends before it read them says why */
  while ((left > 0) && ((n = write(in[1], orders, left)) > 0))
    {
    orders += n;
    left -= n;
    }
  close(in[1]);
  read_all(err[0], said, sizeof(said));
  read_all(out[0], num, sizeof(num));
  if ((pid > 0) && (waitpid(pid, &status, 0) == pid) && (status == 0) &&
      (atoi(num) > 1))
    return atoi(num);
  said[strcspn(said, "\n")] = 0;
  KERR("ERROR %s: no container: %s", name, said[0] ? said : "nothing said");
  why_say(cur, said);
  return 0;
}

void box_utils_trace(t_box *cur)
{
  char cmd[2*MAX_PATH_LEN];
  snprintf(cmd, sizeof(cmd), "%s create - - < %s/%s", pthexec_box_bin(),
           cur->dir, BOX_CNF);
  suid_trace(trace_kind_box, cur->name, cmd);
}

/* A cgroup and those made in it, whatever their depth, once empty. */
static int cgroup_rmdir(int in, char *name)
{
  int fd = openat(in, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  struct dirent *ent;
  DIR *dir = (fd < 0) ? NULL : fdopendir(fd);
  while (dir && (ent = readdir(dir)))
    if ((ent->d_type == DT_DIR) && (ent->d_name[0] != '.'))
      cgroup_rmdir(fd, ent->d_name);
  if (dir)
    closedir(dir);
  return (unlinkat(in, name, AT_REMOVEDIR) && (errno != ENOENT)) ? -1 : 0;
}

/* Every process of its cgroup killed. */
static void cgroup_kill(char *name)
{
  FILE *fp = fopen(cgroup_path(name, "/cgroup.kill"), "w");
  if (fp)
    {
    fprintf(fp, "1\n");
    fclose(fp);
    }
}

/* At the end of the net, its containers just killed. */
void box_utils_net_cgroup_del(void)
{
  int i;
  if (pthexec_running_in_toy(NULL) || access(cgroup_path("", ""), F_OK))
    return;
  cgroup_kill("");
  for (i = 0; cgroup_rmdir(AT_FDCWD, cgroup_path("", "")) && (i < 200); i++)
    usleep(5000);
  if (i == 200)
    KERR("WARNING %s stays: %s", cgroup_path("", ""), strerror(errno));
}

/* Before the start of a net whose suid_power was killed: its containers, the
   files of their namespaces. */
void box_utils_net_left(void)
{
  char base[2*MAX_NAME_LEN], name[NAME_MAX+1], path[2*MAX_PATH_LEN], *ptr;
  int i, len = snprintf(base, sizeof(base), "%s_%s_", BASE_NAMESPACE,
                        get_net_name());
  struct dirent *ent;
  DIR *dir = opendir(PATH_NAMESPACE);
  box_utils_net_cgroup_del();
  while (dir && ((ent = readdir(dir)) != NULL))
    {
    if (strncmp(ent->d_name, base, len))
      continue;
    /* <container>_<rank>_<vm_id> */
    snprintf(name, sizeof(name), "%s", ent->d_name + len);
    for (i = 0; (i < 2) && ((ptr = strrchr(name, '_')) != NULL); i++)
      *ptr = 0;
    snprintf(path, sizeof(path), "%s/%s/%s", get_root_path(), CNT_DIR, name);
    if ((i == 2) && name[0] && (!access(path, F_OK)))
      netns_file_del(ent->d_name);
    }
  if (dir)
    closedir(dir);
}

/* In its cgroup or one made in it: a systemd moves itself to init.scope. */
int box_utils_is_its_pid(t_box *cur)
{
  char path[MAX_NAME_LEN], line[2*MAX_PATH_LEN], *at = NULL;
  char *top = cgroup_path(cur->name, "") + strlen(CGROUPS);
  FILE *fp;
  if (cur->is_privileged)
    return guard_pid_is_callers(cur->box_pid);
  snprintf(path, sizeof(path), "/proc/%d/cgroup", cur->box_pid);
  fp = fopen(path, "r");
  while (fp && ((!at) || (!strchr("/\n", at[strlen(top)]))) &&
         fgets(line, sizeof(line), fp))
    at = strstr(line, top);
  if (fp)
    fclose(fp);
  return (at && strchr("/\n", at[strlen(top)]));
}

/* those of a make, of a start and of an unmake */
enum { at_fork, at_left, at_dirs, at_root, at_box, at_netns, at_eths,
       at_program, at_end, at_cgroup, at_umount, at_files, at_eths_del,
       at_nb };

static void step(t_box *cur, int i)
{
  uint64_t now = point_now();
  cur->steps[i] = (uint32_t) (now - cur->step_us);
  cur->step_us = now;
}

void box_utils_steps_note(t_box *cur)
{
  static const char *name[at_nb] = {"fork", "left", "dirs", "root", "box",
                                    "netns", "eths", "program", "end",
                                    "cgroup", "umount", "files", "eths_del"};
  int i;
  for (i = 0; i < at_nb; i++)
    if (cur->steps[i])
      point_note("cnt", name[i], cur->steps[i]);
  memset(cur->steps, 0, at_nb * sizeof(uint32_t));
}

/* What a container of that name left, cleaned before its create. */
static void left_before(t_box *cur)
{
  char line[MAX_PATH_LEN];
  if (!strcmp(read_first_line(cgroup_path(cur->name, "/cgroup.events"), line,
                              MAX_PATH_LEN), "populated 1"))
    {
    KERR("WARNING %s: a container of that name still ran, killed before the "
         "create", cur->name);
    cgroup_kill(cur->name);
    }
  cnt_eths_del(cur->vm_id);
}

enum { no_dirs = 1, no_root, no_orders, no_pid, no_netns, no_eths };

char *box_utils_make_why(int rc)
{
  static char *why[] = {"", "its_directories_not_made",
                        "overlay_mount_failed", "no_memory_for_its_orders",
                        "box_create_gave_no_pid", "net_namespace",
                        "veth_creation"};
  return (rc <= no_eths) ? why[rc] : "the_child_that_makes_it_ended";
}

int box_utils_make(t_box *cur)
{
  char from[MAX_NAME_LEN], *orders;
  int pid;
  step(cur, at_fork);
  left_before(cur);
  step(cur, at_left);
  if (dirs_make(cur))
    return no_dirs;
  step(cur, at_dirs);
  if (cur->is_persistent ? root_persistent(cur) : root_overlay(cur))
    {
    KERR("ERROR %s: its root of %s could not be mounted in %s", cur->name,
         cur->lower, cur->dir);
    why_say(cur, idmap_why());
    return no_root;
    }
  step(cur, at_root);
  orders = box_utils_cnf(cur);
  if (!orders)
    return no_orders;
  pid = box_run(cur, orders);
  if (!pid)
    return no_pid;
  if (write(cur->pid_pipe[1], &pid, sizeof(int)) != sizeof(int))
    KERR("ERROR %s: its pid %d not said: %s", cur->name, pid,
         strerror(errno));
  if (!cur->is_privileged)
    oom_protect(cur->name, pid);
  step(cur, at_box);
  snprintf(from, sizeof(from), "/proc/%d/ns/net", pid);
  if (netns_file_make(cur->nspace, from))
    return no_netns;
  step(cur, at_netns);
  if (cnt_eths_make(cur->name, cur->nspace, cur->vm_id, cur->nb_eth,
                    cur->eth_mac))
    return no_eths;
  step(cur, at_eths);
  return 0;
}

int box_utils_umount_tree(char *path)
{
  FILE *fp;
  char line[2*MAX_PATH_LEN];
  char mnt[2*MAX_PATH_LEN];
  char list[MAX_UMOUNT_TREE][2*MAX_PATH_LEN];
  int i, j, len, nb = 0, more = 0;
  fp = fopen("/proc/1/mounts", "r");
  if (fp == NULL)
    fp = fopen("/proc/self/mounts", "r");
  if (fp == NULL)
    {
    KERR("ERROR cannot read the mount table, cannot unmount %s", path);
    return -1;
    }
  len = strlen(path);
  while (fgets(line, sizeof(line), fp))
    {
    if (sscanf(line, "%*s %599s", mnt) != 1)
      continue;
    if (strncmp(mnt, path, len))
      continue;
    if ((mnt[len] != 0) && (mnt[len] != '/'))
      continue;
    if (nb == MAX_UMOUNT_TREE)
      {
      more += 1;
      continue;
      }
    snprintf(list[nb], 2*MAX_PATH_LEN, "%s", mnt);
    nb += 1;
    }
  fclose(fp);
  if (more)
    KERR("WARNING %d mount(s) under %s beyond the %d of one pass, left for "
         "the next", more, path, MAX_UMOUNT_TREE);
  for (i = 0; i < nb; i++)
    for (j = i+1; j < nb; j++)
      if (strlen(list[j]) > strlen(list[i]))
        {
        char tmp[2*MAX_PATH_LEN];
        memcpy(tmp, list[i], 2*MAX_PATH_LEN);
        memcpy(list[i], list[j], 2*MAX_PATH_LEN);
        memcpy(list[j], tmp, 2*MAX_PATH_LEN);
        }
  for (i = 0; i < nb; i++)
    {
    if (utils_umount(list[i], 0) == 0)
      continue;
    if (utils_umount(list[i], MNT_DETACH))
      KERR("ERROR could not unmount %s, even lazily: %s", list[i],
           strerror(errno));
    else
      KERR("WARNING %s needed a lazy unmount, something still held it",
           list[i]);
    }
  return nb;
}

/* its mounts, those of its make in their reverse order, then any other */
static void umount_all(t_box *cur)
{
  static char *subs[] = {ROOTFS, LOWER, TMPFS};
  char path[MAX_PATH_LEN];
  int i, nb;
  for (i = 0; i < 3; i++)
    {
    snprintf(path, sizeof(path), "%s/%s", cur->dir, subs[i]);
    if (utils_umount(path, 0))
      KERR("WARNING %s: %s not unmounted at once: %s", cur->name, path,
           strerror(errno));
    }
  for (i = 0; (nb = box_utils_umount_tree(cur->dir)) > 0; i++)
    {
    if (i == UMOUNT_TRIES)
      {
      KERR("ERROR %s: giving up after %d tries, %d mount(s) under %s, which "
           "cannot be removed until they are gone", cur->name, i, nb,
           cur->dir);
      break;
      }
    if (i == 0)
      KERR("WARNING %s: %d mount(s) more than those of its make, unmounted",
           cur->name, nb);
    else
      usleep(500000);
    }
}

/* 5 ms apart: a killed container with big processes takes seconds */
#define DELETE_TRIES 1000
#define DELETE_MS (5 * DELETE_TRIES)

/* Its first process ended, a zombie included: the kernel ends the others
   before it. */
static int is_gone(int pid)
{
  char path[MAX_NAME_LEN], line[MAX_PATH_LEN], *ptr;
  snprintf(path, sizeof(path), "/proc/%d/stat", pid);
  ptr = strrchr(read_first_line(path, line, MAX_PATH_LEN), ')');
  return ((!ptr) || (ptr[2] == 'Z'));
}

/* until the end of its first process, killed: that of the others before */
static void wait_end(char *name, int pid)
{
  struct pollfd p = { .fd = syscall(SYS_pidfd_open, pid, 0),
                      .events = POLLIN };
  if ((p.fd >= 0) && (poll(&p, 1, DELETE_MS) == 0))
    KERR("ERROR %s: pid %d still there %d ms after its SIGKILL", name, pid,
         DELETE_MS);
  if (p.fd >= 0)
    close(p.fd);
}

int box_utils_unmake(t_box *cur)
{
  int i, nspace_gone, eths;
  step(cur, at_fork);
  /* the kernel takes 10 to 20 ms for the eths, the rest goes meanwhile;
     begun before its namespace ends, whose end is as long */
  eths = fork();
  if (eths <= 0)
    cnt_eths_del(cur->vm_id);
  if (eths == 0)
    _exit(0);
  if (cur->box_pid)
    wait_end(cur->name, cur->box_pid);
  step(cur, at_end);
  if (!cur->is_privileged)
    {
    cgroup_kill(cur->name);
    for (i = 0; cgroup_rmdir(AT_FDCWD, cgroup_path(cur->name, "")) &&
         (i < DELETE_TRIES); i++)
      usleep(5000);
    if (i == DELETE_TRIES)
      KERR("ERROR %s: its cgroup stays: %s", cur->name, strerror(errno));
    }
  step(cur, at_cgroup);
  umount_all(cur);
  step(cur, at_umount);
  box_utils_unlink_sub_dir_files(cur->dir);
  box_utils_unlink_sub_dir_files(box_utils_mountsock(cur->name));
  step(cur, at_files);
  if (eths > 0)
    waitpid(eths, NULL, 0);
  step(cur, at_eths_del);
  nspace_gone = (netns_file_del(cur->nspace) == 0);
  return nspace_gone ? BOX_NSPACE_GONE : 0;
}

int box_utils_start(t_box *cur)
{
  char path[MAX_NAME_LEN], line[MAX_PATH_LEN];
  int i;
  step(cur, at_fork);
  if (guard_kill(cur->box_pid, SIGUSR1))
    {
    KERR("ERROR %s: its first process %d is gone: %s", cur->name,
         cur->box_pid, strerror(errno));
    return -1;
    }
  snprintf(path, sizeof(path), "/proc/%d/cmdline", cur->box_pid);
  for (i = 0; (i < DELETE_MS * 5) && (!is_gone(cur->box_pid)); i++)
    {
    if (strcmp(read_first_line(path, line, MAX_PATH_LEN), pthexec_box_bin()))
      {
      step(cur, at_program);
      return 0;
      }
    usleep(200);
    }
  KERR("ERROR %s: its program did not start", cur->name);
  return -1;
}

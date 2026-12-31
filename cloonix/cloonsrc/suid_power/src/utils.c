/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <dirent.h>
#include <ctype.h>
#include <sys/prctl.h>
#include <sys/mount.h>

#include "io_clownix.h"
#include "file_read_write.h"
#include "box_utils.h"
#include "guard.h"
#include "utils.h"

char *get_net_name(void);
int get_cloonix_rank(void);

/* where the pids of a namespace begin again, RESERVED_PIDS of the kernel */
#define FIRST_PID 300
#define MAX_CMD_POPEN 5000

static char g_var_log[MAX_PATH_LEN];

void log_write_req(char *line)
{
  FILE *fp_log;
  cloonix_as_caller(1);
  log_bound(g_var_log);
  fp_log = fopen(g_var_log, "a+");
  if (fp_log)
    {
    fprintf(fp_log, "%s\n", line);
    fflush(fp_log);
    fclose(fp_log);
    }
  cloonix_as_caller(0);
}

/* what the caller has, or what is in a directory of the caller */
int box_utils_unlink_sub_dir_files(char *dir)
{
  char path[MAX_PATH_LEN], cmd[2*MAX_PATH_LEN], *name;
  char err[MAX_PATH_LEN];
  struct stat top, st;
  int fd, len, result = -1;
  snprintf(path, sizeof(path), "%s", dir);
  for (len = strlen(path); (len > 1) && (path[len-1] == '/'); len--)
    path[len-1] = 0;
  name = strrchr(path, '/');
  if ((!name) || (name == path))
    {
    KERR("ERROR REFUSED erase of %s, its path has no parent directory", dir);
    return -1;
    }
  *name++ = 0;
  fd = open(path, O_PATH | O_DIRECTORY | O_CLOEXEC);
  if ((fd < 0) || fstat(fd, &top) ||
      fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW))
    {
    if (errno == ENOENT)
      result = 0;
    else
      KERR("ERROR %s not erased: %s", dir, strerror(errno));
    }
  else if ((st.st_uid != get_caller_uid()) && (top.st_uid != get_caller_uid()))
    KERR("ERROR REFUSED erase of %s, of uid %d", dir, (int) st.st_uid);
  else
    {
    snprintf(cmd, sizeof(cmd), "erase %s", dir);
    log_write_req(cmd);
    result = rm_tree_at(fd, name, err);
    if (result)
      KERR("ERROR under %s, %s", dir, err);
    }
  if (fd >= 0)
    close(fd);
  return result;
}

int my_mkdir(char *dst_dir)
{
  char cmd[MAX_PATH_LEN];
  int result = -1;
  if (box_utils_unlink_sub_dir_files(dst_dir) == 0)
    {
    memset(cmd, 0, MAX_PATH_LEN);
    snprintf(cmd, MAX_PATH_LEN-1, "mkdir %s", dst_dir);
    log_write_req(cmd);
    cloonix_as_caller(1);
    result = mkdir(dst_dir, 0755);
    if (result)
      {
      if (errno != EEXIST)
        KERR("ERROR mkdir %s: %s", dst_dir, strerror(errno));
      else
        KERR("WARNING %s exists already", dst_dir);
      }
    cloonix_as_caller(0);
    }
  return result;
}

static void drain_available(int fd, char *out, int out_len, int *len)
{
  char buf[1024];
  int i, n;
  while ((n = read(fd, buf, sizeof(buf))) > 0)
    for (i = 0; (i < n) && (*len < out_len - 1); i++)
      out[(*len)++] = (buf[i] == '\n') ? ' ' : buf[i];
}

/* The words of cmd run as root, no shell: 0 when it exited 0 within
   CMD_WAIT_MS, else what it said is logged. */
#define CMD_WAIT_MS 6000
#define CMD_WORDS 200
int execute_cmd(char *cmd)
{
  char words[MAX_CMD_POPEN], said[MAX_PATH_LEN], *argv[CMD_WORDS];
  int pdes[2], pid, rc, wstatus = 0, len = 0;
  uint64_t end = cloonix_get_msec() + CMD_WAIT_MS;
  log_write_req(cmd);
  snprintf(words, sizeof(words), "%s", cmd);
  if ((strlen(cmd) >= sizeof(words)) || (!pthexec_words(words, argv, CMD_WORDS)))
    {
    KERR("ERROR not run, no command or too long a one: %.100s", cmd);
    return -1;
    }
  if (pipe2(pdes, O_CLOEXEC))
    {
    KERR("ERROR pipe: %s, not run: %s", strerror(errno), cmd);
    return -1;
    }
  if ((pid = fork()) < 0)
    {
    KERR("ERROR fork: %s, not run: %s", strerror(errno), cmd);
    close(pdes[0]);
    close(pdes[1]);
    return -1;
    }
  if (pid == 0)
    {
    lio_clean_all_llid();
    dup2(pdes[1], 1);
    dup2(pdes[1], 2);
    execv(argv[0], argv);
    KERR("ERROR execv %s: %s", argv[0], strerror(errno));
    _exit(127);
    }
  close(pdes[1]);
  if (fcntl(pdes[0], F_SETFL, O_NONBLOCK))
    KERR("ERROR could not set the pipe non-blocking for: %s", cmd);
  while ((rc = waitpid(pid, &wstatus, WNOHANG)) == 0)
    {
    drain_available(pdes[0], said, sizeof(said), &len);
    if (cloonix_get_msec() > end)
      {
      KERR("WARNING still running after %d s, killed: %s",
           CMD_WAIT_MS / 1000, cmd);
      kill(pid, SIGKILL);
      rc = waitpid(pid, &wstatus, 0);
      break;
      }
    usleep(1000);
    }
  drain_available(pdes[0], said, sizeof(said), &len);
  close(pdes[0]);
  said[len] = 0;
  if (rc != pid)
    {
    KERR("ERROR waitpid on pid %d failed, running: %s", pid, cmd);
    return -1;
    }
  if (!wstatus)
    return 0;
  if (WIFEXITED(wstatus))
    KERR("ERROR %s: exit status %d: %s", cmd, WEXITSTATUS(wstatus),
         len ? said : "nothing said");
  else
    KERR("ERROR killed by signal %d: %s", WTERMSIG(wstatus), cmd);
  log_write_req("PREVIOUS CMD KO 1");
  return -1;
}

/* 0: path unmounted, or no mount there; -1 with errno. */
int utils_umount(char *path, int flags)
{
  if (umount2(path, flags | UMOUNT_NOFOLLOW) && (errno != EINVAL) &&
      (errno != ENOENT))
    return -1;
  return 0;
}

static int write_new_file(char *file_name, char *buf, int len)
{
  int result = -1;
  int fd, writelen;
  /* in a directory of the user: never through a link of his */
  cloonix_as_caller(1);
  unlink(file_name);
  fd = open(file_name, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644);
  if (fd >= 0)
    {
    writelen = write(fd, buf, len);
    if (writelen != len)
      KERR("ERROR write of file %s, %d of %d bytes: %s", file_name, writelen,
           len, strerror(errno));
    else
      result = 0;
    close (fd);
    }
  else
    KERR("ERROR open of file %s: %s", file_name, strerror(errno));
  cloonix_as_caller(0);
  return result;
}

/* What a box always holds: the mounts of a container, in their order, then
   what of the host's kernel it neither reads nor writes. rp_filter 0: a new
   network namespace takes the host's, which drops what enters through an
   interface without address, a VRF device. */
#define BOX_COMMON \
"mount tmpfs /tmp nosuid,nodev mode=1777\n"\
"mount tmpfs /dev nosuid,strictatime mode=755\n"\
"mount tmpfs /dev/net nosuid,strictatime mode=755\n"\
"mount tmpfs /dev/shm nosuid,noexec,nodev mode=1777\n"\
"mount devpts /dev/pts nosuid,noexec newinstance,ptmxmode=0666,mode=0666\n"\
"mount mqueue /dev/mqueue nosuid,noexec,nodev -\n"\
"mount sysfs /sys nosuid,noexec,nodev -\n"\
"mount cgroup2 /sys/fs/cgroup nosuid,noexec,nodev -\n"\
"mount proc /proc nosuid,noexec,nodev -\n"\
"sysctl net/ipv4/conf/all/rp_filter 0\n"\
"sysctl net/ipv4/conf/default/rp_filter 0\n"\
"mask /proc/acpi\nmask /proc/asound\nmask /proc/kcore\nmask /proc/keys\n"\
"mask /proc/latency_stats\nmask /proc/timer_list\nmask /proc/timer_stats\n"\
"mask /proc/sched_debug\nmask /proc/scsi\nmask /sys/firmware\n"\
"ro /proc/bus\nro /proc/fs\nro /proc/irq\nro /proc/sysrq-trigger\n"\
"env HOME=/root\nenv TERM=xterm\n"\
"env PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin\n"

/* its variables, for its agent, then the orders of cloonix-box for it, to
   free, NULL without memory. A copy to read is left as box.cnf. */
char *box_utils_cnf(t_box *cur)
{
  char file[MAX_PATH_LEN], *item, *sep, *next, *orders = NULL;
  char *agent = pthexec_agent_dir_cnt();
  struct dirent *ent;
  DIR *dir;
  size_t len;
  uint32_t top = 0, id = get_cloonix_rank() * MAX_VM + cur->vm_id;
  FILE *fp_max, *fp = open_memstream(&orders, &len);
  if (!fp)
    {
    KERR("ERROR %s: its orders not written: %s", cur->name, strerror(errno));
    return NULL;
    }
  snprintf(file, sizeof(file), "%s/mountbear/cnf_fs/startup_env", cur->dir);
  write_new_file(file, cur->env, strlen(cur->env));
  fprintf(fp, "net %s\nhost %s\nnofile 1024 524288\nquiet\ncwd /\n",
          get_net_name(), cur->name);
  if (cur->is_persistent && cur->is_privileged)
    fprintf(fp, "root %s\n", cur->lower);
  else
    fprintf(fp, "root %s/%s\n", cur->dir,
            cur->is_persistent ? LOWER : ROOTFS);
  if (!cur->is_privileged)
    {
    fprintf(fp, "cgroup %s_%s/%s %d %d\n", BASE_CGROUP, get_net_name(),
            cur->name, cur->uid_image, cur->uid_image);
    fprintf(fp, "uid 0 %d 1\ngid 0 %d 1\n", cur->uid_image, cur->uid_image);
    if (cur->subuid_start && cur->subuid_qty && cur->subgid_start &&
        cur->subgid_qty)
      fprintf(fp, "uid 1 %d %d\ngid 1 %d %d\n", cur->subuid_start,
              cur->subuid_qty, cur->subgid_start, cur->subgid_qty);
    else
      KERR("ERROR %s: no /etc/subuid range for uid %d, the container will "
           "see everything as nobody", cur->name, cur->uid_image);
    }
  for (item = cur->vmount; item && *item; item = next)
    {
    next = strchr(item, ' ');
    if (next)
      *next++ = 0;
    sep = strchr(item, ':');
    if (sep && sep[1])
      fprintf(fp, "bind %.*s %s\n", (int) (sep - item), item, sep + 1);
    else if (*item)
      KERR("WARNING vmount '%s' of %s is not host:guest, ignored", item,
           cur->name);
    }
  fprintf(fp, "bind %s/mountbear /cloonixmnt\n"
          "mount tmpfs /run nosuid,nodev mode=755\n"
          "mount tmpfs /run/lock nosuid,nodev mode=1777\n", cur->dir);
  if (!strcmp(cur->image, "self_rootfs"))
    fprintf(fp, "mount tmpfs /var - mode=0755\n"
            "bind /dev/null /etc/cloonix.cfg ro\n");
  fprintf(fp, "%sbind %s/mounttmp /cloonixmnt/tmp\n"
          "bind %s /cloonixmnt/mountbear\n", BOX_COMMON, cur->dir,
          box_utils_mountsock(cur->name));
  /* The kernel knows the hostapd of a radio by its netlink port, made of its
     pid, the namespace forgotten: the same port closed in another container
     stops it. The pids of each begin apart, spread by the golden ratio. */
  if (cur->nb_vwif)
    {
    fp_max = fopen("/proc/sys/kernel/pid_max", "r");
    if (fp_max && (fscanf(fp_max, "%u", &top) == 1) && (top > FIRST_PID) &&
        (!access("/proc/sys/kernel/ns_last_pid", F_OK)))
      fprintf(fp, "sysctl kernel/ns_last_pid %u\n", FIRST_PID + (uint32_t)
              (((uint64_t) (id * 2654435769U) * (top - FIRST_PID)) >> 32));
    else
      KERR("WARNING %s: no pids of its own, its access point may be stopped "
           "by the end of another container", cur->name);
    if (fp_max)
      fclose(fp_max);
    }
  /* the agent is that of the install, read only */
  dir = opendir(agent);
  if (!dir)
    KERR("ERROR %s: no agent for it, %s: %s", cur->name, agent,
         strerror(errno));
  while (dir && ((ent = readdir(dir)) != NULL))
    if (ent->d_name[0] != '.')
      fprintf(fp, "bind %s/%s /cloonixmnt/cnf_fs/%s ro\n", agent,
              ent->d_name, ent->d_name);
  if (dir)
    closedir(dir);
  for (item = cur->env; item && *item; item = next)
    {
    next = strchr(item, ' ');
    if (*item != ' ')
      fprintf(fp, "env %.*s\n", (int) strcspn(item, " "), item);
    next = next ? next + 1 : NULL;
    }
  /* exec: a shell that forks would keep pid 1, which a systemd must have */
  fprintf(fp, "arg /bin/sh\narg -c\n"
          "arg exec /cloonixmnt/cnf_fs/cloonixsbininit\n");
  if (fclose(fp))
    {
    KERR("ERROR %s: its orders not written: %s", cur->name, strerror(errno));
    free(orders);
    return NULL;
    }
  snprintf(file, sizeof(file), "%s/%s", cur->dir, BOX_CNF);
  write_new_file(file, orders, len);
  return orders;
}

void utils_init(char *log)
{
  if (access(pthexec_box_bin(), X_OK))
    KERR("ERROR %s not executable: %s", pthexec_box_bin(), strerror(errno));
  memset(g_var_log, 0, MAX_PATH_LEN);
  snprintf(g_var_log, MAX_PATH_LEN-1, "%s/%s/%s",
           log, LOG_DIR, DEBUG_LOG_SUID);
}


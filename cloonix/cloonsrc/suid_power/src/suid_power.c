/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/time.h>
#include <math.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sched.h>
#include <sys/mount.h>
#include <limits.h>
#include <time.h>

#include "io_clownix.h"
#include "points.h"
#include "rpc_clownix.h"
#include "box.h"
#include "console.h"
#include "net_phy.h"
#include "netns_file.h"
#include "box_utils.h"
#include "utils.h"
#include "pthexec.h"
#include "vwifi.h"
#include "guard.h"

/* The only root process of a cloonix net. */
static int  g_cloonix_rank;
static int  g_llid;
static uid_t g_caller_uid;
static gid_t g_caller_gid;
static int  g_watchdog_ok;
static pid_t g_server_pid;
static char g_network_name[MAX_NAME_LEN];
static char g_root_path[MAX_PATH_LEN];
static char g_root_work_kvm[MAX_PATH_LEN];
static char g_bin_dir[MAX_PATH_LEN];
enum {
  state_idle = 1,
  state_running,
  state_lost_pid,
};

/* of 100 ms, for an exec */
#define EXEC_BEATS 50
typedef struct t_vmon
{
  int  state;
  char name[MAX_NAME_LEN];
  int  vm_id;
  int  pid;
  int  count;
  struct t_vmon *prev;
  struct t_vmon *next;
} t_vmon;

static t_vmon *g_head_vmon;

char *get_root_path(void)
{
  return g_root_path;
}

char *get_net_name(void)
{
  return g_network_name;
}

static t_vmon *find_vmon_by_name(char *name)
{
  t_vmon *cur = g_head_vmon;
  while(cur)
    {
    if (!strcmp(name, cur->name))
      break;
    cur = cur->next;
    }
  return cur;
}

static t_vmon *find_vmon_by_vm_id(int vm_id)
{
  t_vmon *cur = g_head_vmon;
  while(cur)
    {
    if (vm_id == cur->vm_id)
      break;
    cur = cur->next;
    }
  return cur;
}

static t_vmon *alloc_vmon(char *name, int vm_id)
{
  t_vmon *cur = NULL;
  if (find_vmon_by_vm_id(vm_id))
    KERR("ERROR %s: vm_id %d is still monitored for %s", name, vm_id,
         find_vmon_by_vm_id(vm_id)->name);
  else if (find_vmon_by_name(name))
    KERR("ERROR %s: already monitored as vm_id %d", name,
         find_vmon_by_name(name)->vm_id);
  else
    {
    cur = (t_vmon *) malloc(sizeof(t_vmon));
    memset(cur, 0, sizeof(t_vmon));
    cur->state = state_idle;
    strncpy(cur->name, name, MAX_NAME_LEN-1);
    cur->vm_id = vm_id;
    CHAIN_IN(g_head_vmon, cur);
    }
  return cur;
}

static void free_vmon(t_vmon *cur)
{
  CHAIN_OUT(g_head_vmon, cur);
  free(cur);
}

static char *get_work_vm_path(int vm_id)
{
  static char path[MAX_PATH_LEN];
  char *root = g_root_work_kvm;
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path,MAX_PATH_LEN-1, "%s/vm%d", root, vm_id);
  return(path);
}

/* 1 for the kvm vm_id, -1 with no command line */
static int check_pid_is_clownix( int pid, int vm_id)
{
  int result = 0;
  int i, len, fd;
  char path[MAX_PATH_LEN];
  char ndpath[MAX_PATH_LEN];
  static char cmd[MAX_BIG_BUF];
  snprintf(path, MAX_PATH_LEN-1, "/proc/%d/cmdline", pid);
  fd = open(path, O_RDONLY);
  if (fd >= 0)
    {
    memset(cmd, 0, MAX_BIG_BUF);
    len = read(fd, cmd, MAX_BIG_BUF-2);
    if (len > 0)
      {
      for (i=0; i<len; i++)
        if (cmd[i] == 0)
          cmd[i] = ' ';
      snprintf(ndpath, MAX_PATH_LEN-1, "%s/", get_work_vm_path(vm_id));
      if (strstr(cmd, ndpath))
        result = 1;
      }
    else if (len == 0)
      result = -1;
    if (close(fd))
      KOUT("ERROR close of a /proc fd: %s", strerror(errno));
    }
  return result;
}

/* A machine that resets execs its program again: no command line then, for
   a moment, and its first thread ended, as another one does it. The line may
   be back since it was looked at. One that has ended has one thread left. */
static int is_in_exec(int pid, int vm_id)
{
  char path[MAX_NAME_LEN], buf[512], *end, state = 'X';
  int fd, len, threads = 0;
  snprintf(path, sizeof(path), "/proc/%d/stat", pid);
  fd = open(path, O_RDONLY);
  if (fd < 0)
    return 0;
  len = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  buf[(len > 0) ? len : 0] = 0;
  end = strrchr(buf, ')');
  if (end)
    sscanf(end + 1, " %c %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s %*s "
           "%*s %*s %*s %*s %d", &state, &threads);
  return (((!strchr("ZX", state)) || (threads != 1)) &&
          check_pid_is_clownix(pid, vm_id));
}

static int read_umid_pid(int vm_id)
{
  FILE *fhd;
  char path[MAX_PATH_LEN];
  int pid;
  int result = 0;
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path,MAX_PATH_LEN-1, "%s/%s/pid",get_work_vm_path(vm_id),DIR_UMID);
  fhd = fopen(path, "r");
  if (fhd)
    {
    if (fscanf(fhd, "%d", &pid) == 1)
      {
      if (check_pid_is_clownix(pid, vm_id) == 1)
        result = pid;
      }
    if (fclose(fhd))
      KOUT("ERROR fclose of a umid pid file: %s", strerror(errno));
    }
  return result;
}

/* Launched, its pid not written yet: a kvm and its dtach, found by their
   program and their line. */
static void kill_with_no_pid(int vm_id)
{
  char path[MAX_NAME_LEN], exe[MAX_PATH_LEN];
  struct dirent *ent;
  DIR *dir = opendir("/proc");
  int pid, len;
  while (dir && ((ent = readdir(dir)) != NULL))
    {
    pid = atoi(ent->d_name);
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    len = (pid > 0) ? readlink(path, exe, sizeof(exe) - 1) : 0;
    exe[(len > 0) ? len : 0] = 0;
    if (((!strcmp(exe, pthexec_kvm_bin())) ||
         (!strcmp(exe, pthexec_dtach_bin()))) &&
        (check_pid_is_clownix(pid, vm_id) == 1))
      kill(pid, SIGKILL);
    }
  if (dir)
    closedir(dir);
}

uid_t get_caller_uid(void)
{
  return g_caller_uid;
}

gid_t get_caller_gid(void)
{
  return g_caller_gid;
}

static int check_and_set_uid(void)
{
  int result = -1;
  uid_t uid;
  if ((getuid() == 0) && getgid() == 0)
    {
    result = 0;
    }
  else
    {
    if (seteuid(0))
      KERR("ERROR seteuid 0: %s", strerror(errno));
    if (setegid(0))
      KERR("ERROR setegid 0: %s", strerror(errno));
    uid = geteuid();
    if (uid == 0)
      {
      result = 0;
      umask(0000);
      if (setuid(0))
        KOUT("ERROR setuid 0: %s", strerror(errno));
      if (setgid(0))
        KOUT("ERROR setgid 0: %s", strerror(errno));
      }
    else
      KERR("ERROR euid %d after seteuid 0, not root", uid);
    }
  return result;
}

static void look_birth(t_vmon *cur)
{
  char resp[MAX_PATH_LEN];
  int pid = read_umid_pid(cur->vm_id);
  if (pid > 0)
    {
    snprintf(resp, MAX_PATH_LEN-1,
             "cloonsuid_resp_pid_ok vm_id=%d pid=%d", cur->vm_id, pid);
    rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, resp);
    cur->pid = pid;
    cur->state = state_running;
    }
}

/* a kvm just launched: looked at each 10 ms; the server gives it 20 s, then
   its kill frees the record */
static void timer_birth(void *data)
{
  t_vmon *cur = find_vmon_by_vm_id((int) (unsigned long) data);
  if ((cur) && (cur->state == state_idle))
    {
    look_birth(cur);
    clownix_timeout_add(1, timer_birth, data, NULL, NULL);
    }
}

static void automate_pid_monitor(void)
{
  char resp[MAX_PATH_LEN];
  int pid;
  t_vmon *next, *cur = g_head_vmon;
  while(cur)
    {
    next = cur->next;
    if (cur->state == state_running)
      {
      pid = read_umid_pid(cur->vm_id);
      if ((pid == 0) && (cur->count < EXEC_BEATS) &&
          is_in_exec(cur->pid, cur->vm_id))
        cur->count += 1;
      else if (pid == 0)
        {
        cur->count = 0;
        memset(resp, 0, MAX_PATH_LEN);
        snprintf(resp, MAX_PATH_LEN-1,
                 "cloonsuid_resp_pid_ko vm_id=%d", cur->vm_id);
        rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, resp);
        cur->state = state_lost_pid;
        if (cur->pid > 0)
          guard_kill(cur->pid, SIGKILL);
        }
      else if (pid != cur->pid)
        KERR("ERROR %s: pid file now says %d, monitored pid is %d",
             cur->name, pid, cur->pid);
      else
        cur->count = 0;
      }
    else if (cur->state == state_lost_pid)
      {
      cur->count += 1;
      if (cur->count > 10)
        free_vmon(cur);
      }
    cur = next;
    }
}

static void timer_guests(void *data)
{
  (void) data;
  automate_pid_monitor();
  box_beat();
  clownix_timeout_every(10, timer_guests, NULL);
}

static void req_kill_clean_all(void)
{
  char path[MAX_PATH_LEN];
  char *root = g_root_path;
  int pid;
  t_vmon *next, *cur = g_head_vmon;

  box_kill_all();
  while(cur)
    {
    next = cur->next;
    pid = read_umid_pid(cur->vm_id);

    if (pid > 0)
      guard_kill(pid, SIGKILL);
    else
      kill_with_no_pid(cur->vm_id);
    free_vmon(cur);
    cur = next;
    }
  snprintf(path, MAX_PATH_LEN-1,"%s/%s", root, CNT_DIR);
  box_utils_unlink_sub_dir_files(path);
  /* still there when cloonix-lan was killed: the taps on the host stay with
     it */
  snprintf(path, MAX_PATH_LEN-1, "%s_%s", BASE_NAMESPACE, get_net_name());
  netns_file_del(path);
}

void rpct_recv_pid_req(int llid, int tid, char *name, int num)
{
  if (llid != g_llid)
    KERR("ERROR pid request on llid %d, its llid is %d", llid, g_llid);
  if (tid != type_hop_suid_power)
    KERR("ERROR pid request of hop %d, not hop %d", tid, type_hop_suid_power);
  rpct_send_pid_resp(llid, tid, name, num, cloonix_get_pid(), getpid());
  g_watchdog_ok = 1;
}

void rpct_recv_kil_req(int llid, int tid)
{
  req_kill_clean_all();
  exit(0);
}

static void kvm_launch(char *name, int vm_id, int argc,
                        char *line, char *resp, int llid, int tid)
{
  int result;
  char *ptr_start, *ptr;
  t_vmon *cur = alloc_vmon(name, vm_id);
  if (cur == NULL)
    {
    snprintf(resp, MAX_PATH_LEN-1,
             "cloonsuid_resp_launch_vm_ko name=%s", name);
    rpct_send_sigdiag_msg(llid, tid, resp);
    return;
    }
  ptr_start = strchr(line, ':');
  if (!ptr_start)
    KOUT("ERROR launch line without a colon: %.100s", line);
  ptr = strchr(ptr_start, '"');
  while(ptr)
    {
    *ptr = ' ';
    ptr = strchr(ptr, '"');
    } 
  /* Runs as root: each word is checked. */
  if (!guard_launch_line(ptr_start+1))
    result = -1;
  else
    result = execute_cmd(ptr_start+1);
  if (result)
    {
    snprintf(resp, MAX_PATH_LEN-1,
             "cloonsuid_resp_launch_vm_ko name=%s", name);
    rpct_send_sigdiag_msg(llid, tid, resp);
    free_vmon(cur);
    }
  else
    {
    snprintf(resp, MAX_PATH_LEN-1,
             "cloonsuid_resp_launch_vm_ok name=%s",name);
    rpct_send_sigdiag_msg(llid, tid, resp);
    clownix_timeout_add(1, timer_birth, (void *) (unsigned long) vm_id,
                        NULL, NULL);
    }
}

static char *cloonix_resp_phy(int nb_phy, t_topo_info_phy *phy)
{
  int i, ln, len = MAX_PATH_LEN + (nb_phy * MAX_NAME_LEN * 4);
  char *buf = (char *) malloc(len);
  memset(buf, 0, len);
  ln = sprintf(buf, "cloonsuid_resp_phy nb_phys=%d", nb_phy);
  for (i=0; i<nb_phy; i++)
    ln += sprintf(buf+ln, " phy_name:%s", phy[i].name);
  return buf;
}

static int peer_uid_is_owner(int llid)
{
  struct ucred cred;
  socklen_t len = sizeof(cred);
  int fd = get_fd_with_llid(llid);
  if (fd < 0)
    {
    KERR("ERROR suid_power refused a connection: llid %d has no fd", llid);
    return 0;
    }
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len))
    {
    KERR("ERROR suid_power refused a connection, its uid unknown: %s",
         strerror(errno));
    return 0;
    }
  if ((cred.uid == g_caller_uid) || (cred.uid == 0))
    return 1;
  KERR("ERROR suid_power refused connection from uid %d", (int)cred.uid);
  return 0;
}

static int spawn_token_safe(char *t)
{
  int i, len;
  if ((!t) || (!t[0]))
    return 0;
  len = strlen(t);
  if (len >= MAX_PATH_LEN)
    return 0;
  if (t[0] == '-')
    return 0;
  if (strstr(t, ".."))
    return 0;
  for (i=0; i<len; i++)
    {
    char c = t[i];
    if ((c>='a')&&(c<='z')) continue;
    if ((c>='A')&&(c<='Z')) continue;
    if ((c>='0')&&(c<='9')) continue;
    if ((c=='_')||(c=='-')||(c=='.')||(c=='/')) continue;
    return 0;
    }
  return 1;
}

static int spawn_bin_allowed(char *bin)
{
  static const char * const names[] = {
  "cloonix-lan", "cloonix-snf", "cloonix-a2b",
  "cloonix-sat", "cloonix-lte", "cloonix-c2c",
  "cloonix-nat", "cloonix-bt-air"};
  char expected[MAX_PATH_LEN];
  int i;
  if (g_bin_dir[0] != '/')
    return 0;
  for (i=0; i < (int) (sizeof(names) / sizeof(names[0])); i++)
    {
    snprintf(expected, MAX_PATH_LEN-1, "%s/cloonfs/bin/%s", g_bin_dir, names[i]);
    if (!strcmp(bin, expected))
      return 1;
    }
  return 0;
}

#define NS_MAX_PIDS 512

typedef struct t_ns_pid
{
  char name[MAX_NAME_LEN];
  int pid;
  unsigned long ino[7];
} t_ns_pid;

static t_ns_pid g_ns_pids[NS_MAX_PIDS];
static int g_nb_ns_pids;

static const char *g_ns_kind[7] =
  {"net", "mnt", "pid", "uts", "ipc", "user", "cgroup"};
static const char *g_ns_flag[7] =
  {"-n", "-m", "-p", "-u", "-i", "-U", "-C"};

static unsigned long ns_inode(int pid, const char *kind)
{
  char path[MAX_PATH_LEN], link[MAX_PATH_LEN];
  char *p;
  ssize_t len;
  snprintf(path, MAX_PATH_LEN-1, "/proc/%d/ns/%s", pid, kind);
  len = readlink(path, link, MAX_PATH_LEN-2);
  if (len <= 0)
    return 0;
  link[len] = 0;
  p = strchr(link, '[');
  if (!p)
    return 0;
  return strtoul(p+1, NULL, 10);
}

static int g_ns_mark;

static void ns_line(int llid, int tid, const char *txt)
{
  char resp[MAX_PRINT_LEN];
  snprintf(resp, MAX_PRINT_LEN-1, "cloonsuid_resp_ns_line mark=%d %s",
           g_ns_mark, txt);
  rpct_send_sigdiag_msg(llid, tid, resp);
}

static void req_ns_pid(char *line)
{
  char name[MAX_NAME_LEN];
  int pid, k;
  if (sscanf(line, "cloonsuid_req_ns_pid name=%63s pid=%d", name, &pid) != 2)
    {
    KERR("ERROR bad ns request %s", line);
    return;
    }
  if (g_nb_ns_pids >= NS_MAX_PIDS)
    return;
  memset(&(g_ns_pids[g_nb_ns_pids]), 0, sizeof(t_ns_pid));
  strncpy(g_ns_pids[g_nb_ns_pids].name, name, MAX_NAME_LEN-1);
  g_ns_pids[g_nb_ns_pids].pid = pid;
  for (k=0; k<7; k++)
    g_ns_pids[g_nb_ns_pids].ino[k] = ns_inode(pid, g_ns_kind[k]);
  g_nb_ns_pids += 1;
}

static void req_ns_go(int llid, int tid)
{
  char txt[MAX_PRINT_LEN], resp[MAX_PRINT_LEN];
  unsigned long mine[7], done[NS_MAX_PIDS];
  int k, i, j, nb_done, len, first_pid, nb_ns = 0;

  for (k=0; k<7; k++)
    mine[k] = ns_inode(getpid(), g_ns_kind[k]);

  ns_line(llid, tid, "kind    id           members  (from /proc/<pid>/ns, "
                     "one line per namespace)");
  for (k=0; k<7; k++)
    {
    nb_done = 0;
    for (i=0; i<g_nb_ns_pids; i++)
      {
      unsigned long ino = g_ns_pids[i].ino[k];
      if (ino == 0)
        continue;
      for (j=0; j<nb_done; j++)
        if (done[j] == ino)
          break;
      if (j < nb_done)
        continue;
      done[nb_done++] = ino;
      nb_ns += 1;
      first_pid = g_ns_pids[i].pid;
      len = snprintf(txt, MAX_PRINT_LEN-1, "%-7s %-12lu", g_ns_kind[k], ino);
      for (j=i; (j<g_nb_ns_pids) && (len < MAX_PRINT_LEN-100); j++)
        if (g_ns_pids[j].ino[k] == ino)
          len += snprintf(txt+len, MAX_PRINT_LEN-1-len, " %s",
                          g_ns_pids[j].name);
      if (ino == mine[k])
        len += snprintf(txt+len, MAX_PRINT_LEN-1-len,
                        "   <- where cloonix was started (the host)");
      ns_line(llid, tid, txt);
      if (ino != mine[k])
        {
        snprintf(txt, MAX_PRINT_LEN-1,
                 "        enter:  sudo nsenter -t %d %s %s", first_pid,
                 g_ns_flag[k],
                 (k == 0) ? "ip addr" :
                 (k == 2) ? "-m ps aux" :
                 (k == 1) ? "ls /" : "bash");
        ns_line(llid, tid, txt);
        }
      }
    }
  ns_line(llid, tid, "");
  ns_line(llid, tid, "nsenter (util-linux) runs a command inside the "
                     "namespaces of a target process -t <pid>:");
  ns_line(llid, tid, "  -n network   ip addr, ip route, ss -tunap, tcpdump");
  ns_line(llid, tid, "  -p -m pid    ps needs the pid AND the mount namespace, "
                     "its /proc is there: nsenter -t <pid> -p -m ps aux");
  ns_line(llid, tid, "  -m mount     ls /, cat /etc/hostname");
  ns_line(llid, tid, "  -u uts       hostname;  -i ipc;  -U user;  -C cgroup");
  ns_line(llid, tid, "  -a           all of them, then a shell: "
                     "sudo nsenter -t <pid> -a bash");
  ns_line(llid, tid, "  a kvm guest is not a namespace: its network is the "
                     "vhost of the namespace of the net, the guest itself is reached "
                     "with cloonix cli <net> ssh");
  snprintf(resp, MAX_PRINT_LEN-1, "%d namespaces over %d processes",
           nb_ns, g_nb_ns_pids);
  ns_line(llid, tid, resp);
  g_nb_ns_pids = 0;
  snprintf(resp, MAX_PRINT_LEN-1, "cloonsuid_resp_ns_end mark=%d",
           g_ns_mark);
  rpct_send_sigdiag_msg(llid, tid, resp);
}
/* A daemon takes most of a second to start before its first process exits:
   waited in a grandchild that init reaps, the loop goes on. Nothing comes
   back to the switch from a spawn, the daemon connects to it. */
static void execute_detached(char *cmd)
{
  int status, pid = fork();
  if (pid == 0)
    {
    if (fork() == 0)
      _exit(execute_cmd(cmd) ? 1 : 0);
    _exit(0);
    }
  if (pid < 0)
    KERR("ERROR no child to start %s: %s", cmd, strerror(errno));
  else
    waitpid(pid, &status, 0);
}


static void req_spawn(char *line)
{
  char copy[MAX_PRINT_LEN];
  char *args, *tok, *sav, *first = NULL, *net = NULL;
  int dir = 0;
  args = line + strlen("cloonsuid_req_spawn");
  while (*args == ' ')
    args++;
  if (strlen(args) >= MAX_PRINT_LEN - 100)
    {
    KERR("ERROR spawn line too long");
    return;
    }
  strncpy(copy, args, MAX_PRINT_LEN-1);
  copy[MAX_PRINT_LEN-1] = 0;
  tok = strtok_r(copy, " ", &sav);
  while (tok)
    {
    if (!spawn_token_safe(tok))
      {
      KERR("ERROR spawn refused token %.40s: a-z A-Z 0-9 _ - . / only",
           tok);
      return;
      }
    /* <helper> [nr] <net> <its directory, or a socket in it> ... */
    if (!first)
      first = tok;
    else if ((!dir) && (tok[0] != '/'))
      net = tok;
    else if ((!dir) && ((!net) || strcmp(net, g_network_name) ||
             (strcmp(tok, g_root_path) && (!guard_path_in_root(tok)))))
      {
      KERR("ERROR spawn refused, %.80s is not of this net", tok);
      return;
      }
    else
      dir = 1;
    tok = strtok_r(NULL, " ", &sav);
    }
  if ((!dir) || (!spawn_bin_allowed(first)))
    {
    KERR("ERROR spawn refused binary");
    return;
    }
  execute_detached(args);
}

static int erase_workdir(char *net_name)
{
  char path[MAX_PATH_LEN], real[PATH_MAX], tree[PATH_MAX + MAX_NAME_LEN];
  struct stat stat_path;
  if (!net_name_is_sane(net_name))
    {
    printf("ERROR, refused cloonix name: %s\n", net_name);
    KERR("ERROR refused cloonix name: %s", net_name);
    return -1;
    }
  if (check_and_set_uid())
    {
    printf("ERROR, cloonix-suid-power is not suid root\n");
    KERR("ERROR cloonix-suid-power is not suid root");
    return -1;
    }
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1, "/var/lib/cloonix/%s", net_name);
  if (lstat(path, &stat_path) == 0)
    {
    if ((g_caller_uid != 0) && (stat_path.st_uid != g_caller_uid))
      {
      printf("ERROR, %s belongs to uid %d, not to you\n",
             path, (int)stat_path.st_uid);
      KERR("ERROR %s belongs to uid %d, not to uid %d", path,
           (int)stat_path.st_uid, (int)g_caller_uid);
      return -1;
      }
    snprintf(g_network_name, MAX_NAME_LEN, "%s", net_name);
    snprintf(g_root_path, MAX_PATH_LEN, "%s", path);
    box_utils_net_left();
    /* those of containers left by a suid_power that was killed; path itself
       may be a link of the caller to any mount */
    if (realpath("/var/lib/cloonix", real))
      {
      snprintf(tree, sizeof(tree), "%s/%s", real, net_name);
      box_utils_umount_tree(tree);
      }
    if (box_utils_unlink_sub_dir_files(path))
      {
      printf("Path: %s already exists please remove and restart\n", path);
      KERR("ERROR %s of a previous run could not be erased", path);
      return -1;
      }
    printf("Path: %s already exists, removing it\n", path);
    }
  return 0;
}

void rpct_recv_poldiag_msg(int llid, int tid, char *line)
{
  t_topo_info_phy *net_phy;
  int nb_phy;
  char *str_net_phy;
  if (llid != g_llid)
    KERR("ERROR message on llid %d, its llid is %d: %.100s", llid, g_llid,
         line);
  else if (!strncmp(line,
  "cloonsuid_req_phy", strlen("cloonsuid_req_phy")))
    {
    net_phy = net_phy_get(&nb_phy);
    str_net_phy = cloonix_resp_phy(nb_phy, net_phy);
    rpct_send_poldiag_msg(llid, tid, str_net_phy);
    free(str_net_phy);
    }
  else
    KERR("ERROR message unknown: %.100s", line);
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  char name[MAX_NAME_LEN];
  char resp[MAX_PATH_LEN];
  char dtach[MAX_PATH_LEN];
  int  argc, vm_id, pid;
  t_vmon *cur;

  memset(resp, 0, MAX_PATH_LEN);
  if (llid != g_llid)
    KERR("ERROR message on llid %d, its llid is %d", llid, g_llid);
  if (tid != type_hop_suid_power)
    KERR("ERROR message of hop %d, not hop %d", tid, type_hop_suid_power);
  if (!strncmp(line,
  "cloonsuid_req_suidroot", strlen("cloonsuid_req_suidroot")))
    {
    if (check_and_set_uid())
      rpct_send_sigdiag_msg(llid, tid, "cloonsuid_resp_suidroot_ko");
    else
      {
      vwifi_after_suidroot_init();
      rpct_send_sigdiag_msg(llid, tid, "cloonsuid_resp_suidroot_ok");
      }
    }
  else if (sscanf(line, 
  "cloonsuid_req_launch name=%63s vm_id=%d dtach=%299s argc=%d:",
         name, &vm_id, dtach, &argc) == 4)
    {
    kvm_launch(name, vm_id, argc, line, resp, llid, tid);
    }
  else if (sscanf(line,
  "cloonsuid_req_known name=%63s vm_id=%d pid=%d", name, &vm_id, &pid) == 3)
    {
    cur = alloc_vmon(name, vm_id);
    if (cur && pid && (!read_umid_pid(vm_id)) && (!is_in_exec(pid, vm_id)))
      {
      snprintf(resp, sizeof(resp), "cloonsuid_resp_pid_ko vm_id=%d", vm_id);
      rpct_send_sigdiag_msg(llid, tid, resp);
      free_vmon(cur);
      }
    else if (cur)
      timer_birth((void *) (unsigned long) vm_id);
    }
  else if (sscanf(line,
  "cloonsuid_req_vm_kill vm_id: %d", &vm_id) == 1)
    {
    cur = find_vmon_by_vm_id(vm_id);
    pid = (cur && (cur->pid > 0)) ? cur->pid : cur ? read_umid_pid(vm_id) : 0;
    if (!cur)
      KTRC("vm_kill for vm_id %d: no record, already gone", vm_id);
    else if (pid > 0)
      guard_kill(pid, SIGKILL);
    else
      kill_with_no_pid(vm_id);
    if (cur)
      free_vmon(cur);
    /* its directory is erased on this answer */
    snprintf(resp, sizeof(resp), "cloonsuid_resp_pid_ko vm_id=%d", vm_id);
    rpct_send_sigdiag_msg(g_llid, type_hop_suid_power, resp);
    }
  else if (sscanf(line,
  "cloonsuid_req_pid_kill pid: %d", &pid) == 1)
    {
    if (guard_kill(pid, SIGKILL) && (errno != ESRCH) && (errno != EPERM))
      KERR("ERROR could not kill pid %d: %s", pid, strerror(errno));
    }
  else if (!strncmp(line,
  "cloonsuid_req_ns_pid", strlen("cloonsuid_req_ns_pid")))
    {
    req_ns_pid(line);
    }
  else if (sscanf(line, "cloonsuid_req_ns_go mark=%d", &g_ns_mark) == 1)
    {
    req_ns_go(llid, tid);
    }
  else if (!strncmp(line,
  "cloonsuid_req_spawn", strlen("cloonsuid_req_spawn")))
    {
    req_spawn(line);
    }
  else if (!strncmp(line,
  "cloonsuid_box", strlen("cloonsuid_box")))
    {
    box_recv_sigdiag_msg(line);
    }
  else if (!strncmp(line,
  "cloonsuid_air_", strlen("cloonsuid_air_")))
    {
    vwifi_air_msg(llid, tid, line);
    }
  else
    KERR("ERROR message unknown: %.100s", line);
}

static void err_ctrl_cb (int llid, int err, int from)
{
  KERR("ERROR SUIDPOWER RECEIVED DISCONNECT %d %d", err, from);
  req_kill_clean_all();
  exit(0);
}

/* Control messages run at most CTRL_SLICE_MS per loop turn, the rest
   queued with the ctrl socket unread, so the airs are served meanwhile.
   A message held over CTRL_WAIT_MS beyond the run of those ahead of it
   is said: a burst of box creations queues by itself. */
#define CTRL_SLICE_MS 200
#define CTRL_WAIT_MS  1000

typedef struct t_ctrl_msg
{
  int llid;
  int len;
  uint64_t in_ms;
  uint64_t work_at_in;
  struct t_ctrl_msg *next;
  char buf[0];
} t_ctrl_msg;

static t_ctrl_msg *g_ctrl_head, *g_ctrl_tail;
static long long g_slice_turn;
static uint64_t g_slice_ms;
static uint64_t g_ctrl_work_ms;
static int g_ctrl_armed, g_ctrl_nb, g_ctrl_late;

static int slice_left(void)
{
  long long turn = channel_turn_count();
  if (turn != g_slice_turn)
    {
    g_slice_turn = turn;
    g_slice_ms = 0;
    }
  return (g_slice_ms < CTRL_SLICE_MS);
}

/* A message holding the loop 1.5 s is named for the late loop channel
   tells with its figures. */
static void ctrl_do(int llid, int len, char *buf)
{
  uint64_t ms, t0 = cloonix_get_msec();
  if (rpct_decoder(llid, len, buf))
    KOUT("ERROR undecodable message: %.100s", buf);
  ms = cloonix_get_msec() - t0;
  g_slice_ms += ms;
  g_ctrl_work_ms += ms;
  if (ms > 1500)
    KTRC("a control message held the loop %llu ms: %.*s",
         (unsigned long long) ms, (len < 120) ? len : 120, buf);
}

static void timer_ctrl_drain(void *data)
{
  static t_say say;
  uint64_t wait, ahead;
  t_ctrl_msg *cur;
  int llid = 0;
  g_ctrl_armed = 0;
  while (g_ctrl_head && slice_left())
    {
    cur = g_ctrl_head;
    g_ctrl_head = cur->next;
    if (!g_ctrl_head)
      g_ctrl_tail = NULL;
    llid = cur->llid;
    wait = cloonix_get_msec() - cur->in_ms;
    ahead = g_ctrl_work_ms - cur->work_at_in;
    point_note("held", "ctrl", wait * 1000);
    if (wait > ahead + CTRL_WAIT_MS)
      {
      g_ctrl_late += 1;
      if (say_due(&say))
        {
        KERR("WARNING a control message waited %llu ms in the queue, %llu "
             "of them on the run of those ahead, %d behind it, %d so late "
             "so far: %.*s", (unsigned long long) wait,
             (unsigned long long) ahead, g_ctrl_nb - 1, g_ctrl_late,
             (cur->len < 120) ? cur->len : 120, cur->buf);
        }
      }
    ctrl_do(cur->llid, cur->len, cur->buf);
    free(cur);
    g_ctrl_nb -= 1;
    }
  if (g_ctrl_head)
    {
    g_ctrl_armed = 1;
    clownix_timeout_add(1, timer_ctrl_drain, NULL, NULL, NULL);
    }
  else if (llid)
    channel_rx_local_flow_ctrl(llid, 0);
}

static void rx_ctrl_cb (int llid, int len, char *buf)
{
  t_ctrl_msg *cur;
  if ((!g_ctrl_head) && slice_left())
    {
    ctrl_do(llid, len, buf);
    return;
    }
  cur = (t_ctrl_msg *) malloc(sizeof(t_ctrl_msg) + len + 1);
  if (!cur)
    KOUT("ERROR out of memory for a message of %d bytes", len);
  cur->llid = llid;
  cur->len = len;
  cur->in_ms = cloonix_get_msec();
  cur->work_at_in = g_ctrl_work_ms;
  cur->next = NULL;
  memcpy(cur->buf, buf, len);
  cur->buf[len] = 0;
  if (g_ctrl_tail)
    g_ctrl_tail->next = cur;
  else
    g_ctrl_head = cur;
  g_ctrl_tail = cur;
  g_ctrl_nb += 1;
  channel_rx_local_flow_ctrl(llid, 1);
  if (!g_ctrl_armed)
    {
    g_ctrl_armed = 1;
    clownix_timeout_add(1, timer_ctrl_drain, NULL, NULL, NULL);
    }
}

static void connect_from_ctrl_client(int llid, int llid_new)
{
  if (!peer_uid_is_owner(llid_new))
    {
    if (msg_exist_channel(llid_new))
      msg_delete_channel(llid_new);
    return;
    }
  msg_mngt_set_callbacks (llid_new, err_ctrl_cb, rx_ctrl_cb);
  g_llid = llid_new;
  g_watchdog_ok = 1;
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

/* A server that ends closes its link, err_ctrl_cb; one that says nothing is
   waited for. No link: it ended before it, nothing to clean. */
#define BEAT_S 2
#define BIRTH_BEATS 6
static void timer_heartbeat(void *data)
{
  static int count = 0;
  count = g_watchdog_ok ? 0 : count + 1;
  if ((!g_llid) && ((count == BIRTH_BEATS) || (g_server_pid != getppid())))
    KOUT("ERROR no link from the server, %d s after the birth of suid_power",
         count * BEAT_S);
  if (count && ((count % 10) == 0))
    KERR("WARNING no word from the server for %d s", count * BEAT_S);
  g_watchdog_ok = 0;
  clownix_timeout_every(100 * BEAT_S, timer_heartbeat, NULL);
}

int get_cloonix_rank(void)
{
  return (g_cloonix_rank);
}

/* 0 while the switch is not connected: nothing can be sent to it then. */
int get_cloonix_llid(void)
{
  return (g_llid);
}

/* What the programs started here read of it is not left to the caller; whose
   rights they take for what they do by a path (name_sane.c) is told there. */
static void env_clean(void)
{
  char *v = getenv("CLOONIX_LOG_SOCKET"), txt[MAX_PATH_LEN];
  snprintf(txt, sizeof(txt), "%s", v ? v : "");
  if (g_caller_uid)
    {
    clearenv();
    if (txt[0])
      setenv("CLOONIX_LOG_SOCKET", txt, 1);
    }
  snprintf(txt, sizeof(txt), "%d", (int) g_caller_uid);
  setenv("CLOONIX_CALLER_UID", txt, 1);
  snprintf(txt, sizeof(txt), "%d", (int) g_caller_gid);
  setenv("CLOONIX_CALLER_GID", txt, 1);
}

static void run_dir_create(void)
{
  struct stat st, top;
  char path[MAX_PATH_LEN];
  int fd;
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1, "/var/lib/cloonix");
  check_and_set_uid();
  /* Sticky: any user may create a net dir, only its owner may remove or
     rename it. */
  if ((mkdir(path, 01777) && (errno != EEXIST)) || chmod(path, 01777))
    KERR("ERROR %s: mode 01777 not set: %s", path, strerror(errno));
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1, "/var/lib/cloonix/bulk");
  /* a sticky bit put by hand stays; a link is one of root, what it led to
     when it was opened is what changes */
  if (mkdir(path, 0777) && (errno != EEXIST))
    KERR("ERROR mkdir %s: %s", path, strerror(errno));
  fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if ((fd < 0) || fstat(fd, &st) || lstat(path, &top) ||
      (top.st_uid && ((top.st_ino != st.st_ino) ||
                      (top.st_dev != st.st_dev))) ||
      (((st.st_mode & 0777) != 0777) &&
       fchmod(fd, (st.st_mode & 07777) | 0777)))
    KERR("ERROR %s: mode 0777 not set: %s", path, strerror(errno));
  if (fd >= 0)
    close(fd);
}

int main (int argc, char *argv[])
{
  unsigned seed = 0;
  int fd;
  struct timespec ts;
  char ctrl_path[MAX_PATH_LEN];
  char *root;
  g_head_vmon = NULL;
  g_llid = 0;
  g_watchdog_ok = 0;
  g_server_pid = getppid();
  /* the medium started again by a suid_power that is root already */
  g_caller_uid = getuid() ? getuid() : (uid_t) cloonix_caller_uid();
  g_caller_gid = getuid() ? getgid() : (gid_t) cloonix_caller_gid();
  env_clean();
  if (!guard_group_allows(g_caller_uid))
    {
    printf("ERROR, uid %d is not a member of group %s\n",
           (int)g_caller_uid, CLOONIX_GROUP);
    KOUT("ERROR uid %d is not a member of group %s",
         (int)g_caller_uid, CLOONIX_GROUP);
    }
  if ((argc == 3) && (!strcmp(argv[2], "erase_workdir")))
    {
    run_dir_create();
    return erase_workdir(argv[1]);
    }
  umask(0000);
  fd = open("/dev/urandom", O_RDONLY);
  if (fd >= 0)
    {
    if (read(fd, &seed, sizeof(seed)) != sizeof(seed))
      KERR("ERROR /dev/urandom");
    close(fd);
    }
  if (clock_gettime(CLOCK_MONOTONIC, &ts))
    KOUT("ERROR clock_gettime: %s", strerror(errno));
  seed += ts.tv_nsec;
  srand(seed);
  /* 7: the process of the wifi medium, started by vwifi_init */
  if ((argc != 5) && (argc != 7))
    KOUT("ERROR %d arguments, 4 or 6 expected", argc - 1);
  msg_mngt_init("suid_power", IO_MAX_BUF_LEN);
  memset(g_network_name, 0, MAX_NAME_LEN);
  memset(ctrl_path, 0, MAX_PATH_LEN);
  memset(g_root_path, 0, MAX_PATH_LEN);
  memset(g_root_work_kvm, 0, MAX_PATH_LEN);
  strncpy(g_network_name, argv[1], MAX_NAME_LEN-1);
  set_cloonix_name(g_network_name);
  strncpy(g_root_path, argv[2], MAX_PATH_LEN-1);
  /* The bin dir is the installed one; argv[3] only has to agree. */
  memset(g_bin_dir, 0, MAX_PATH_LEN);
  strncpy(g_bin_dir, pthexec_usr_libexec_cloonix(), MAX_PATH_LEN-1);
  if (strcmp(argv[3], g_bin_dir))
    KOUT("ERROR bin dir %s is not %s", argv[3], g_bin_dir);
  /* Net name and root path are checked, not taken from the caller as is. */
  if (!net_name_is_sane(argv[1]))
    KOUT("ERROR bad net name %s", argv[1]);
  snprintf(ctrl_path, MAX_PATH_LEN-1, "/var/lib/cloonix/%s", argv[1]);
  if (strcmp(argv[2], ctrl_path))
    KOUT("ERROR root path %s is not %s", argv[2], ctrl_path);
  guard_init(g_caller_uid, g_caller_gid, g_network_name, g_root_path);
  /* the net of the KERR lines of kvm and box, children of this one */
  if (setenv("CLOONIX_NET", g_network_name, 1))
    KERR("ERROR setenv CLOONIX_NET: %s", strerror(errno));
  if (sscanf(argv[4], "%d", &g_cloonix_rank) != 1)
    KOUT("ERROR rank %s is not a number", argv[4]);
  pthexec_set_rank(g_cloonix_rank);
  if (argc == 7)
    {
    medium_main(atoi(argv[5]), atoi(argv[6]));
    return 0;
    }
  root = g_root_path;
  box_init(root);
  snprintf(g_root_work_kvm, MAX_PATH_LEN-1, "%s/%s", root, VM_WORKDIR);
  snprintf(ctrl_path,MAX_PATH_LEN-1,"%s/%s", root, SUID_POWER_SOCK_DIR);
  clownix_timeout_every(10, timer_guests, NULL);
  string_server_unix(ctrl_path, connect_from_ctrl_client, "ctrl");
  cloonix_as_caller(1);
  if (chmod(ctrl_path, S_IRUSR | S_IWUSR))
    KERR("ERROR chmod %s: %s", ctrl_path, strerror(errno));
  cloonix_as_caller(0);
  console_init(root);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon: %s", strerror(errno));
  vwifi_init();
  if (seteuid(getuid()))
    KOUT("ERROR seteuid back to %d: %s", (int) getuid(), strerror(errno));
  cloonix_set_pid(getpid());
  snprintf(ctrl_path, MAX_PATH_LEN - 1, "%s/" LOG_DIR "/suid_power.points", root);
  points_start(ctrl_path);
  clownix_timeout_every(100 * BEAT_S, timer_heartbeat, NULL);
  msg_mngt_loop();
  return 0;
}


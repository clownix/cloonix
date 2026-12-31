/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The containers: one is made by one request, unmade by another, each by a
   child of the loop, that goes on meanwhile. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/mman.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "box_utils.h"
#include "cnt_eths.h"
#include "netns_file.h"
#include "utils.h"
#include "box.h"
#include "tar_img.h"
#include "vwifi.h"
#include "guard.h"
#include "pthexec.h"
#include "points.h"

int get_cloonix_rank(void);
int get_cloonix_llid(void);
char *get_net_name(void);
char *get_root_path(void);

#define RADIOS_WAIT_MS 10000
#define OOM_CHECK_MS 10000
/* never the answer of an unmake */
#define CHILD_KILLED 255
#define UNMAKE_AGAIN 5

static t_box *g_head_box;

static t_box *find_box(char *name)
{
  t_box *cur = g_head_box;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

static void unwatch(int *llid)
{
  if (*llid)
    msg_delete_channel(*llid);
  *llid = 0;
}

static t_box *new_box(void)
{
  t_box *cur = (t_box *) malloc(sizeof(t_box));
  if (!cur)
    KOUT("ERROR out of memory for a container");
  memset(cur, 0, sizeof(t_box));
  cur->pid_pipe[0] = -1;
  cur->image_fd = -1;
  cur->steps = (uint32_t *) mmap(NULL, BOX_STEPS_LEN, PROT_READ | PROT_WRITE,
                                 MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (cur->steps == MAP_FAILED)
    KOUT("ERROR out of memory for a container");
  return cur;
}

static void drop_box(t_box *cur)
{
  if (cur->image_fd >= 0)
    close(cur->image_fd);
  munmap(cur->steps, BOX_STEPS_LEN);
  free(cur);
}

static void free_box(t_box *cur)
{
  CHAIN_OUT(g_head_box, cur);
  unwatch(&(cur->child_llid));
  unwatch(&(cur->life_llid));
  if (cur->pid_pipe[0] >= 0)
    close(cur->pid_pipe[0]);
  drop_box(cur);
}

int box_image_user(char *lower)
{
  t_box *cur = g_head_box;
  while (cur && strcmp(cur->lower, lower))
    cur = cur->next;
  return cur ? (cur->is_persistent ? 2 : 1) : 0;
}

__attribute__((format(printf, 1, 2)))
static void answer(char *format, ...)
{
  char resp[MAX_PATH_LEN + MAX_NAME_LEN];
  va_list ap;
  va_start(ap, format);
  vsnprintf(resp, sizeof(resp), format, ap);
  va_end(ap);
  if (get_cloonix_llid())
    rpct_send_sigdiag_msg(get_cloonix_llid(), type_hop_suid_power, resp);
}

/* The end of a child or of a container, an event of the loop. */
static void watch_err(int llid, int err, int from)
{
  KERR("ERROR the watch of a process failed: llid %d, %d", llid, err);
}

static int pid_watch(int pid, t_fd_event rx, char *what)
{
  int llid = 0, fd = syscall(SYS_pidfd_open, pid, 0);
  if ((fd < 0) && (errno != ESRCH))
    KERR("ERROR pid %d not watched: %s", pid, strerror(errno));
  if ((fd >= 0) && (!(llid = msg_watch_fd(fd, rx, watch_err, what))))
    close(fd);
  return llid;
}

static void child_end(t_box *cur)
{
  int status = 0;
  unwatch(&(cur->child_llid));
  if (waitpid(cur->child, &status, 0) != cur->child)
    KERR("ERROR %s: its child is lost: %s", cur->name, strerror(errno));
  else if (!WIFEXITED(status))
    KERR("ERROR %s: its child ended on signal %d", cur->name,
         WTERMSIG(status));
  cur->child = 0;
  box_utils_steps_note(cur);
  cur->next_step(cur, WIFEXITED(status) ? WEXITSTATUS(status) : CHILD_KILLED);
}

static int child_rx(int llid, int fd)
{
  t_box *cur = g_head_box;
  while (cur && (cur->child_llid != llid))
    cur = cur->next;
  if (cur)
    child_end(cur);
  return 1;
}

/* work() by a child which touches no channel, then next() with its exit
   status, by the loop; -1: no child. Its caller has done with cur. */
static int by_child(t_box *cur, int (*work)(t_box *cur),
                    void (*next)(t_box *cur, int rc))
{
  cur->next_step = next;
  cur->step_us = point_now();
  cur->child = fork();
  if (cur->child == 0)
    _exit(work(cur));
  if (cur->child < 0)
    {
    KERR("ERROR %s: no child for it: %s", cur->name, strerror(errno));
    cur->child = 0;
    return -1;
    }
  cur->child_llid = pid_watch(cur->child, child_rx, "child");
  if (!cur->child_llid)
    child_end(cur);
  return 0;
}

/* the oom kills of a container, by its ram= cap or the host's */
static void oom_say(t_box *cur)
{
  int kills = cur->is_privileged ? 0 : box_utils_oom_kills(cur->name);
  if (kills > cur->oom_kills)
    {
    KERR("WARNING %s: %d process(es) killed for lack of memory, by its ram= "
         "cap or the host's, %d in all", cur->name, kills - cur->oom_kills,
         kills);
    cur->oom_kills = kills;
    }
}

/* the name is free for a create only now */
static void delete_end(t_box *cur)
{
  KTRC("%s teardown done, the entry is freed", cur->name);
  if (cur->why[0])
    answer("cloonsuid_box_create_resp_ko name=%s reason=%s", cur->name,
           cur->why);
  if (cur->delete_asked)
    answer("cloonsuid_box_delete_resp_ok name=%s", cur->name);
  free_box(cur);
}

static void unmade(t_box *cur, int rc)
{
  /* its child was killed: what it left is unmade by one more */
  if ((rc == CHILD_KILLED) && (cur->unmade_again < UNMAKE_AGAIN))
    {
    cur->unmade_again += 1;
    if (!by_child(cur, box_utils_unmake, unmade))
      return;
    }
  if (rc == BOX_NSPACE_GONE)
    box_utils_nspace_deleted(cur);
  delete_end(cur);
}

static void unmake(t_box *cur)
{
  if (cur->radios_ms)
    point_note("cnt", "radios_del",
               (cloonix_get_msec() - cur->radios_ms) * 1000);
  cur->radios_ms = 0;
  if (cur->box_pid)
    {
    oom_say(cur);
    guard_kill(cur->box_pid, SIGKILL);
    }
  if (by_child(cur, box_utils_unmake, unmade))
    unmade(cur, box_utils_unmake(cur));
}

/* Its radios first, their maker closed deletes them in that call: those of
   a namespace that dies, the kernel deletes them later. */
static void teardown(t_box *cur)
{
  KTRC("%s teardown, pid %d", cur->name, cur->box_pid);
  unwatch(&(cur->life_llid));
  cur->deleting = 1;
  if (cur->nb_vwif && !vwifi_radios_delete(cur->name))
    cur->radios_ms = cloonix_get_msec();
  else
    unmake(cur);
}

void box_radios_gone(char *name)
{
  t_box *next, *cur;
  for (cur = g_head_box; cur; cur = next)
    {
    next = cur->next;
    if (cur->radios_ms && ((!name) || (!strcmp(cur->name, name))))
      unmake(cur);
    }
}

/* The file of its namespace, shared with the other nets of the host, stays
   the one it made: twice not so, no delete is under way. */
static void ns_look(t_box *cur)
{
  char path[MAX_PATH_LEN + 32];
  struct stat st;
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, cur->nspace);
  if (stat(path, &st))
    {
    if (errno != ENOENT)
      return;
    st.st_ino = 0;
    }
  if (!cur->ns_ino)
    cur->ns_ino = st.st_ino;
  if (cur->ns_ino && (cur->ns_ino == st.st_ino))
    cur->ns_lost = 0;
  else if (++cur->ns_lost == 2)
    KERR("ERROR %s: %s is not its namespace any more, taken away or made by "
         "another", cur->name, path);
}

void box_beat(void)
{
  uint64_t now = cloonix_get_msec();
  t_box *next, *cur;
  for (cur = g_head_box; cur; cur = next)
    {
    next = cur->next;
    if (cur->radios_ms && (now - cur->radios_ms > RADIOS_WAIT_MS))
      {
      KERR("WARNING %s: its radios not said gone by the medium in %d s",
           cur->name, RADIOS_WAIT_MS / 1000);
      unmake(cur);
      }
    else if (cur->box_pid && (!cur->deleting) &&
             (now - cur->oom_check_ms > OOM_CHECK_MS))
      {
      cur->oom_check_ms = now;
      oom_say(cur);
      if (cur->life_llid && (!cur->child))
        ns_look(cur);
      if (box_utils_is_its_pid(cur))
        cur->cgroup_looks = 2;
      else if (cur->cgroup_looks && (--cur->cgroup_looks == 0))
        KERR("WARNING %s: its first process %d is no longer in its cgroup, "
             "cpu= and ram= hold it no more", cur->name, cur->box_pid);
      }
    }
}

/* Its first process died, unasked: the server says it and asks for the
   delete; its number may be that of another program now. */
static int life_rx(int llid, int fd)
{
  t_box *cur = g_head_box;
  while (cur && (cur->life_llid != llid))
    cur = cur->next;
  if (cur)
    {
    unwatch(&(cur->life_llid));
    answer("cloonsuid_box_killed name=%s box_pid=%d", cur->name,
           cur->box_pid);
    oom_say(cur);
    cur->box_pid = 0;
    }
  return 1;
}

/* What was made of it is unmade, then its create is refused. */
static void create_refused(t_box *cur, char *why)
{
  strncpy(cur->why, why, MAX_PATH_LEN-1);
  teardown(cur);
}

static void started(t_box *cur, int rc)
{
  if (cur->deleting || rc)
    create_refused(cur, cur->deleting ? "deleted_while_starting" :
                   "box_start_failed");
  else
    {
    cur->life_llid = pid_watch(cur->box_pid, life_rx, "life");
    answer("cloonsuid_box_create_resp_ok name=%s box_pid=%d", cur->name,
           cur->box_pid);
    if (!cur->life_llid)
      answer("cloonsuid_box_killed name=%s box_pid=%d", cur->name,
             cur->box_pid);
    }
}

static void pid_take(t_box *cur)
{
  int pid;
  if (read(cur->pid_pipe[0], &pid, sizeof(int)) == sizeof(int))
    cur->box_pid = pid;
}

/* its pid comes by the pipe, known even when a later step fails, or none and
   why */
static void made(t_box *cur, int rc)
{
  char why[MAX_PATH_LEN];
  uint64_t t0;
  int n, no_radio;
  close(cur->pid_pipe[1]);
  pid_take(cur);
  n = read(cur->pid_pipe[0], why, sizeof(why) - 1);
  why[(n > 0) ? n : 0] = 0;
  if (cur->deleting)
    create_refused(cur, "deleted_while_starting");
  else if (rc)
    create_refused(cur, why[0] ? why : box_utils_make_why(rc));
  else
    {
    box_utils_nspace_created(cur);
    t0 = point_now();
    no_radio = cur->nb_vwif &&
               vwifi_radios_create(cur->name, cur->vm_id, cur->nspace,
                                   cur->nb_vwif, cur->mac_vwif);
    if (cur->nb_vwif)
      point_note("cnt", "radios", point_now() - t0);
    if (no_radio)
      create_refused(cur, vwifi_why_no_radio());
    else if (by_child(cur, box_utils_start, started))
      create_refused(cur, "box_start_failed");
    }
}

/* txt: twelve digits for each */
static int macs_read(char *txt, int nb, t_eth_mac *mac)
{
  int i, k;
  for (i = 0; i < nb; i++)
    for (k = 0; k < 6; k++, txt += 2)
      if (sscanf(txt, "%2hhx", &(mac[i].mac[k])) != 1)
        return -1;
  return 0;
}

/* what is between <tag> and </tag>, cut there; NULL when it lacks */
static char *tagged(char *line, char *tag)
{
  char open[MAX_NAME_LEN], *from, *to;
  snprintf(open, sizeof(open), "<%s>", tag);
  from = strstr(line, open);
  snprintf(open, sizeof(open), "</%s>", tag);
  to = from ? strstr(from, open) : NULL;
  if (!to)
    return NULL;
  *to = 0;
  return from + strlen(open) - 1;
}

/* the words of the request read in cur, NULL or why it is refused */
static char *create_read(t_box *cur, char *line, char *why)
{
  char bulk[MAX_PATH_LEN], macs[12 * MAX_ETH_VM + 2], radio[MAX_NAME_LEN];
  char *vmount = tagged(line, "startup_vmount");
  char *env = tagged(line, "startup_env_keyid");
  int nb = sscanf(line, "%*s name=%63s vm_id=%d bulk=%299s "
                  "image=%63s is_persistent=%d nb_vwif=%d mac_vwif=%63s "
                  "nb_eth=%d macs=%385s box_pid=%d", cur->name,
                  &(cur->vm_id), bulk, cur->image, &(cur->is_persistent),
                  &(cur->nb_vwif), radio, &(cur->nb_eth), macs,
                  &(cur->box_pid));
  if ((nb != 10) || (!env) || (!vmount) || (cur->nb_eth < 0) ||
      (cur->nb_eth > MAX_ETH_VM) || macs_read(macs, cur->nb_eth, cur->eth_mac)
      || macs_read(radio, 1, (t_eth_mac *) cur->mac_vwif))
    return "a_request_that_cannot_be_read";
  if (find_box(cur->name))
    {
    snprintf(why, MAX_PATH_LEN, "%s", find_box(cur->name)->deleting ?
             "the previous one is still being torn down, retry in a moment" :
             "already_exists");
    return why;
    }
  /* the orders of the box are lines */
  if (strpbrk(env, "\r\n") || strpbrk(vmount, "\r\n"))
    return "an_end_of_line_in_env_or_vmount";
  cur->env = env;
  cur->vmount = vmount;
  snprintf(cur->lower, MAX_PATH_LEN, "%s/%s", bulk, cur->image);
  if (tar_img_check(cur, why))
    return why;
  cur->is_privileged = (cur->uid_image == 0);
  if (cur->is_privileged && (!pthexec_running_in_toy(NULL)))
    return "net_run_by_root";
  snprintf(cur->nspace, MAX_PATH_LEN, "%s_%s_%s_%d_%d", BASE_NAMESPACE,
           get_net_name(), cur->name, get_cloonix_rank(), cur->vm_id);
  snprintf(cur->dir, MAX_PATH_LEN, "%s/%s/%s", get_root_path(), CNT_DIR,
           cur->name);
  return NULL;
}

/* env and vmount are of the line: for the child alone */
static void create_box(char *line)
{
  char buf[MAX_PATH_LEN], *why;
  t_box *cur = new_box();
  why = create_read(cur, line, buf);
  if ((!why) && pipe2(cur->pid_pipe, O_CLOEXEC | O_NONBLOCK))
    why = strerror(errno);
  if (why)
    {
    /* its KERR is that of the server */
    KTRC("container %s refused: %s", cur->name, why);
    answer("cloonsuid_box_create_resp_ko name=%s reason=%s", cur->name, why);
    drop_box(cur);
    return;
    }
  CHAIN_IN(g_head_box, cur);
  cur->oom_check_ms = cloonix_get_msec();
  box_utils_trace(cur);
  if (by_child(cur, box_utils_make, made))
    {
    close(cur->pid_pipe[1]);
    create_refused(cur, "no_child_for_it");
    }
}

/* One made by a suid_power that is gone, its radios with it. */
static void known_box(char *line)
{
  char buf[MAX_PATH_LEN], *why;
  int pid;
  t_box *cur = new_box();
  why = create_read(cur, line, buf);
  if (why)
    {
    KERR("ERROR container %s of the previous suid_power not taken: %s",
         cur->name, why);
    drop_box(cur);
    return;
    }
  cur->nb_vwif = 0;
  cur->oom_kills = box_utils_oom_kills(cur->name);
  /* unknown, no cgroup in a toy: none to tell */
  if (cur->oom_kills < 0)
    cur->oom_kills = 0;
  CHAIN_IN(g_head_box, cur);
  pid = cur->box_pid;
  if (!box_utils_is_its_pid(cur))
    cur->box_pid = 0;
  else
    cur->life_llid = pid_watch(pid, life_rx, "life");
  if (pid && (!cur->life_llid))
    answer("cloonsuid_box_killed name=%s box_pid=%d", cur->name, pid);
}

static void delete_box(char *name)
{
  t_box *cur = find_box(name);
  if (cur == NULL)
    {
    /* its create was refused */
    KTRC("%s: delete of a cnt that has no record", name);
    answer("cloonsuid_box_delete_resp_ok name=%s", name);
    return;
    }
  /* answered by delete_end */
  cur->delete_asked = 1;
  if (cur->deleting)
    KTRC("%s: delete asked while its teardown is running", name);
  else if (cur->child)
    /* torn down once the child that makes it ends, not beside it */
    cur->deleting = 1;
  else
    teardown(cur);
}

static void update_box(char *name, int cpu, int ram)
{
  char why[MAX_PATH_LEN];
  t_box *cur = find_box(name);
  if ((!cur) || cur->deleting || (!cur->box_pid))
    {
    KERR("ERROR %s: update asked, no running container of that name", name);
    answer("cloonsuid_box_update_resp_ko name=%s reason=it does not run", name);
    }
  else if (box_utils_update(name, cur->is_privileged, cpu, ram, why,
                            MAX_PATH_LEN))
    answer("cloonsuid_box_update_resp_ko name=%s reason=%s", name, why);
  else
    answer("cloonsuid_box_update_resp_ok name=%s", name);
}

void box_recv_sigdiag_msg(char *line)
{
  char name[MAX_NAME_LEN];
  int cpu, ram;
  if ((sscanf(line, "cloonsuid_box_%*s name=%63s", name) != 1) ||
      (!name_is_sane(name)))
    KERR("ERROR refused request, bad guest name: %.200s", line);
  else if (!strncmp(line, "cloonsuid_box_create ", 21))
    create_box(line);
  else if (!strncmp(line, "cloonsuid_box_known ", 20))
    known_box(line);
  else if (!strncmp(line, "cloonsuid_box_delete ", 21))
    delete_box(name);
  else if (sscanf(line, "cloonsuid_box_update name=%*s cpu=%d ram=%d", &cpu,
                  &ram) == 2)
    update_box(name, cpu, ram);
  else
    KERR("ERROR message unknown: %.200s", line);
}

/* The end of the net: all torn down at once, each waited for. */
void box_kill_all(void)
{
  t_box *cur;
  for (cur = g_head_box; cur; cur = cur->next)
    {
    unwatch(&(cur->life_llid));
    unwatch(&(cur->child_llid));
    if (cur->child && (cur->next_step != unmade))
      {
      kill(cur->child, SIGKILL);
      waitpid(cur->child, NULL, 0);
      cur->child = 0;
      pid_take(cur);
      }
    if (cur->child)
      continue;
    if (cur->box_pid)
      guard_kill(cur->box_pid, SIGKILL);
    cur->child = fork();
    if (cur->child <= 0)
      box_utils_unmake(cur);
    if (cur->child == 0)
      _exit(0);
    }
  for (cur = g_head_box; cur; cur = cur->next)
    if (cur->child > 0)
      waitpid(cur->child, NULL, 0);
  box_utils_net_cgroup_del();
}

int box_get_pid(char *name)
{
  t_box *cur = find_box(name);
  return (cur && (!cur->deleting)) ? cur->box_pid : 0;
}

void box_init(char *var_root)
{
  g_head_box = NULL;
  utils_init(var_root);
}

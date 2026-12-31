/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* cloonix-lan, one for each net: it makes the namespace of the net, lives in
   it, and does there what the main server asks for, one line of text a
   request: the bridges of the lans, their ports, the taps and the cards of
   the host. The answer is that line behind OK or KO. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <fcntl.h>
#include <errno.h>
#include <sched.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include "io_clownix.h"
#include "points.h"
#include "stall_detect.h"
#include "file_read_write.h"
#include "intf_flags.h"
#include "host_link.h"
#include "lan_bridge.h"
#include "mtu_follow.h"
#include "netns_file.h"
#include "port_link.h"

#if MAX_NAME_LEN != 64
#error "the sscanf %63s widths below assume MAX_NAME_LEN 64"
#endif

#define BEAT_MS 500
#define SILENCE_MS 20000

static char g_ns[MAX_NAME_LEN];
static int g_llid;
static int g_server_pid;
static int g_tid;
static int g_beats_unheard;
static t_stall g_stall;

static void ns_enter_new(void)
{
  if (unshare(CLONE_NEWNET))
    KOUT("ERROR no namespace for %s: %s", g_ns, strerror(errno));
  if (netns_file_make(g_ns, "/proc/self/ns/net"))
    KOUT("ERROR the namespace %s cannot be reached", g_ns);
}

/* The work dir stays: the server erases it at its stop, the next start what
   a crash left, read before it. */
static void end_of_net(void)
{
  host_link_end();
  netns_file_del(g_ns);
  exit(0);
}

/* the lans deleted in a turn go at once, at its end, or before a request that
   may name one of them; each is answered then */
#define LEAVING_MAX 64
static struct { int tid; char lan[MAX_NAME_LEN]; } g_leaving[LEAVING_MAX];
static int g_nb_leaving;

static void lans_leave(void)
{
  char answer[MAX_PATH_LEN];
  int i, ko;
  if (!g_nb_leaving)
    return;
  /* the ok of the unplug before does not wait */
  channel_send_now(g_llid);
  ko = lans_left();
  for (i = 0; i < g_nb_leaving; i++)
    {
    snprintf(answer, sizeof(answer), "%s del_lan lan=%s",
             (ko && lan_del(g_leaving[i].lan)) ? "KO" : "OK",
             g_leaving[i].lan);
    rpct_send_sigdiag_msg(g_llid, g_leaving[i].tid, answer);
    }
  g_nb_leaving = 0;
}

/* 1, answered later, or that of one that cannot wait */
static int lan_leaving(char *lan)
{
  if (lan_leaves(lan))
    return lan_del(lan);
  g_leaving[g_nb_leaving].tid = g_tid;
  strcpy(g_leaving[g_nb_leaving++].lan, lan);
  if (g_nb_leaving == LEAVING_MAX)
    lans_leave();
  return 1;
}

static void dump_line(char *line)
{
  char txt[MAX_PATH_LEN + 8];
  snprintf(txt, sizeof(txt), "LINE %s", line);
  rpct_send_sigdiag_msg(g_llid, g_tid, txt);
}

/* 0, -1, or 1 for a request that is answered by itself */
static int request(char *line)
{
  char lan[MAX_NAME_LEN], name[MAX_NAME_LEN], vhost[MAX_NAME_LEN];
  char mac[MAX_NAME_LEN], txt[MAX_NAME_LEN];
  int num, val;
  if (sscanf(line, "del_lan lan=%63s", lan) == 1)
    return lan_leaving(lan);
  if (sscanf(line, "unplug name=%63s num=%d vhost=%63s lan=%63s",
             name, &num, vhost, lan) == 4)
    return lan_unplug(lan, name, num, vhost);
  lans_leave();
  if (sscanf(line, "vhost_up name=%63s num=%d vhost=%63s",
             name, &num, vhost) == 3)
    return port_link_born(name, num, vhost);
  if (sscanf(line, "vhost_link name=%63s num=%d vhost=%63s up=%d",
             name, &num, vhost, &val) == 4)
    return port_link_set(name, num, vhost, val);
  if (sscanf(line, "port_mac vhost=%63s mac=%63s", vhost, mac) == 2)
    return lan_port_mac(vhost, mac);
  if (sscanf(line, "add_lan lan=%63s", lan) == 1)
    return lan_add(lan);
  if (sscanf(line, "stp_lan lan=%63s val=%d", lan, &val) == 2)
    return lan_stp(lan, val);
  if (sscanf(line, "plug name=%63s num=%d vhost=%63s lan=%63s isolated=%d",
             name, &num, vhost, lan, &val) == 5)
    return lan_plug(lan, name, num, vhost, val);
  if (sscanf(line, "add_tap name=%63s vhost=%63s mac=%63s",
             name, vhost, mac) == 3)
    return host_tap_add(name, vhost, mac);
  if (sscanf(line, "del_tap name=%63s vhost=%63s", name, vhost) == 2)
    return host_tap_del(name, vhost);
  if (sscanf(line, "add_phy name=%63s vhost=%63s mac=%63s num_macvlan=%d",
             name, vhost, mac, &val) == 4)
    return val ? host_macvlan_add(name, vhost, mac) :
                 host_phy_add(name, vhost, mac);
  if (sscanf(line, "del_phy name=%63s vhost=%63s num_macvlan=%d",
             name, vhost, &val) == 3)
    return val ? host_macvlan_del(name, vhost) : host_phy_del(name, vhost);
  if (!strncmp(line, "dump lan=", strlen("dump lan=")))
    {
    snprintf(txt, sizeof(txt), "END status=%d",
             lan_dump(line + strlen("dump lan="), dump_line));
    rpct_send_sigdiag_msg(g_llid, g_tid, txt);
    return 1;
    }
  KERR("ERROR request unknown: %.200s", line);
  return -1;
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  char answer[MAX_PATH_LEN + 4];
  int err;
  if (!strcmp(line, "destroy"))
    end_of_net();
  if (strlen(line) >= MAX_PATH_LEN)
    {
    KERR("ERROR a request of %d bytes, %d at most: %.100s",
         (int) strlen(line), MAX_PATH_LEN - 1, line);
    return;
    }
  g_tid = tid;
  err = request(line);
  if (err > 0)
    return;
  snprintf(answer, sizeof(answer), "%s %s", err ? "KO" : "OK", line);
  rpct_send_sigdiag_msg(llid, tid, answer);
}

void rpct_recv_kil_req(int llid, int tid)
{
  KOUT("ERROR kill request: it ends by its destroy only");
}

void rpct_recv_pid_req(int llid, int tid, char *name, int num)
{
  rpct_send_pid_resp(llid, tid, name, 0, getpid(), getpid());
  g_server_pid = num;
  g_beats_unheard = 0;
  stall_answered(&g_stall);
}

/* one line of a /proc file of pid, the first starting with key, or the
   first line when key is empty; "?" when it cannot be read */
static void proc_line(int pid, char *file, char *key, char *out, int max)
{
  char path[MAX_PATH_LEN], line[MAX_PATH_LEN];
  FILE *fp;
  snprintf(out, max, "?");
  snprintf(path, sizeof(path), "/proc/%d/%s", pid, file);
  fp = fopen(path, "r");
  if (!fp)
    return;
  while (fgets(line, sizeof(line), fp))
    {
    if ((!key[0]) || (!strncmp(line, key, strlen(key))))
      {
      line[strcspn(line, "\n")] = 0;
      snprintf(out, max, "%s", line);
      break;
      }
    }
  fclose(fp);
}

/* what the server is doing when it stops answering: gone, blocked in a
   call, or turning without coming back to its loop */
static void tell_server_state(void)
{
  char state[MAX_NAME_LEN], wchan[MAX_NAME_LEN], sysc[MAX_NAME_LEN];
  char stat[MAX_PATH_LEN];
  if (g_server_pid <= 0)
    KERR("ERROR the server never said its pid");
  else if (kill(g_server_pid, 0))
    KERR("ERROR the server pid %d is gone: %s", g_server_pid, strerror(errno));
  else
    {
    proc_line(g_server_pid, "status", "State:", state, sizeof(state));
    proc_line(g_server_pid, "wchan", "", wchan, sizeof(wchan));
    proc_line(g_server_pid, "syscall", "", sysc, sizeof(sysc));
    proc_line(g_server_pid, "stat", "", stat, sizeof(stat));
    KERR("ERROR the server pid %d is there: %s, wchan %s, syscall %s, "
         "stat %.200s", g_server_pid, state, wchan, sysc, stat);
    /* its own handler logs rip and backtrace, then it dies */
    if (kill(g_server_pid, SIGQUIT))
      KERR("ERROR SIGQUIT to the server pid %d: %s", g_server_pid, strerror(errno));
    else
      usleep(500000);
    }
}

/* stopped by a signal, or blocked in the kernel by a disk: not its fault */
static int server_is_held(void)
{
  char state[MAX_NAME_LEN];
  proc_line(g_server_pid, "status", "State:", state, sizeof(state));
  return ((strlen(state) > 7) && (strchr("TtD", state[7]) != NULL));
}

/* Its file, shared with the other nets of the host, is that of its
   namespace: twice not so, a stop of the net is not under way. */
#define NS_LOOK_MS 10000
static void ns_look(void)
{
  static int lost;
  char path[MAX_PATH_LEN];
  struct stat own, held;
  snprintf(path, sizeof(path), "%s%s", PATH_NAMESPACE, g_ns);
  if (stat("/proc/self/ns/net", &own))
    return;
  if ((!stat(path, &held)) && (held.st_ino == own.st_ino) &&
      (held.st_dev == own.st_dev))
    lost = 0;
  else if (++lost == 2)
    KERR("ERROR %s is not the namespace of this net any more, taken away or "
         "made by another", path);
}

static void timer_beat(void *data)
{
  static int looks;
  int credit, gap = stall_beat(&g_stall);
  if ((++looks % (NS_LOOK_MS / BEAT_MS)) == 0)
    ns_look();
  if (gap > 0)
    KERR("WARNING this loop did not beat for %d ms (%s): %d beat(s) not "
         "counted against the server", gap, stall_why(&g_stall),
         gap / BEAT_MS);
  g_beats_unheard += 1;
  credit = stall_credit_ms(&g_stall) / BEAT_MS;
  if ((g_beats_unheard > SILENCE_MS / BEAT_MS + credit) && server_is_held())
    {
    KERR("WARNING the server silent for %d beats, stopped by a signal or by "
         "its disk: waited for", g_beats_unheard);
    g_beats_unheard = 0;
    }
  if (g_beats_unheard > SILENCE_MS / BEAT_MS + credit)
    {
    KERR("ERROR the server silent for %d beats, %d of them forgiven as this "
         "process was not running: the net ends", g_beats_unheard, credit);
    tell_server_state();
    end_of_net();
    }
  if (stall_credit_exhausted(&g_stall))
    KERR("WARNING the forgiveness for not being scheduled is used up: the "
         "server is judged as if this machine were idle");
  clownix_timeout_every(BEAT_MS / 10, timer_beat, NULL);
}

static void timer_beat_start(void *data)
{
  g_beats_unheard = 0;
  stall_init(&g_stall, BEAT_MS, SILENCE_MS);
  clownix_timeout_every(BEAT_MS / 10, timer_beat, NULL);
}

static void server_rx_cb(int llid, int len, char *buf)
{
  if (rpct_decoder(llid, len, buf))
    KOUT("ERROR undecodable message: %.100s", buf);
}

static void server_err_cb(int llid, int err, int from)
{
  KERR("ERROR link to the server lost, the net ends");
  end_of_net();
}

static void server_connect(int llid, int llid_new)
{
  msg_mngt_set_callbacks(llid_new, server_err_cb, server_rx_cb);
  g_llid = llid_new;
}

/* The handler only notes the signal: the end logs, which a handler may not. */
static volatile sig_atomic_t g_interrupt;

static void on_interrupt(int signo)
{
  g_interrupt = signo;
}

static void timer_interrupt(void *data)
{
  if (g_interrupt)
    {
    KERR("ERROR signal %d: the net ends", (int) g_interrupt);
    end_of_net();
    }
  clownix_timeout_every(10, timer_interrupt, NULL);
}

static int mtu_rx_cb(int llid, int fd)
{
  mtu_follow_rx(fd);
  return 1;
}

static void mtu_err_cb(int llid, int err, int from)
{
  KERR("WARNING the mtu set in a container is not followed any more: %d", err);
}

/* net, sock: a setuid program, its arguments are not trusted */
int main(int argc, char *argv[])
{
  char points[MAX_PATH_LEN];
  int fd;
  if (seteuid(0) || setegid(0))
    KERR("ERROR not root, sudo chmod u+s cloonix-suid-power: %s",
         strerror(errno));
  umask(0000);
  if ((argc != 3) || (!name_is_sane(argv[1])) || (!path_is_sane(argv[2])))
    KOUT("ERROR refused: a net and the path of a socket are its arguments");
  set_cloonix_name(argv[1]);
  cloonix_set_pid(getpid());
  msg_mngt_init("lan", IO_MAX_BUF_LEN);
  snprintf(g_ns, sizeof(g_ns), "%s_%s", BASE_NAMESPACE, argv[1]);
  signal(SIGINT, on_interrupt);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon %s", strerror(errno));
  host_link_open();
  ns_enter_new();
  host_link_net();
  /* L2 only: no address nor solicitation on its devices */
  ipv6_off("all");
  ipv6_off("default");
  fd = mtu_follow_open();
  if ((fd >= 0) && (!msg_watch_fd(fd, mtu_rx_cb, mtu_err_cb, "mtu")))
    KOUT("ERROR the links not watched");
  if (!string_server_unix(argv[2], server_connect, "lan"))
    KOUT("ERROR listen on %s refused", argv[2]);
  snprintf(points, sizeof(points), "%s.points", argv[2]);
  cloonix_as_caller(1);
  points_start(points);
  cloonix_as_caller(0);
  clownix_timeout_add(6000, timer_beat_start, NULL, NULL, NULL);
  clownix_timeout_every(10, timer_interrupt, NULL);
  clownix_timeout_every(LAN_BEAT, lan_beat, NULL);
  channel_turn_end_add(lans_leave);
  msg_mngt_loop();
  return 0;
}

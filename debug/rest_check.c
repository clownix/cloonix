/* The common loop of the daemons: it sleeps until its next timer, and
   loses nothing by it. Timers due on time across a sleep and beyond the
   slots of their table, in their order, one deleted never called; a timer
   set by an event counts from that event; the beat runs once after the last
   event; a signal of the sleep is served; a channel paused by empty reads
   or by flow control resumes; a loop stopped gives no burst of beats; an fd
   closed and opened again behind its channel is found; a forked child that
   deletes its channels leaves those of its parent alone; after daemon(3) a
   channel deleted whose fd another process keeps open turns no loop; epoll
   is told of a channel only when it changes. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include "io_clownix.h"
#include "channel.h"

long long channel_turn_count(void);
void cloonix_set_pid(int pid);

#define BEAT_MS 2
/* wide: the machine that builds may be loaded; a wakeup missed costs 1 s */
#define LATE_MS 600
#define NB_IDLE 100
#define NB_HOT 5000

static int g_nb_ctl, g_bad, g_beats, g_order, g_deleted, g_empty, g_step;
static int g_ticks, g_got_paused, g_hot, g_ctl0;
static int g_ev, g_ev_flow, g_ev_again, g_ev_hot, g_ev_child, g_llid_flow;
static long long g_start, g_ev_ms, g_flow_ms, g_turns, g_beat_ms, g_child_ms;
static volatile long long g_sig_ms;

int __real_epoll_ctl(int epfd, int op, int fd, struct epoll_event *ev);
int __wrap_epoll_ctl(int epfd, int op, int fd, struct epoll_event *ev)
{
  g_nb_ctl += 1;
  return __real_epoll_ctl(epfd, op, fd, ev);
}

static long long now_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void bad(const char *what, long long got, long long min, long long max)
{
  if ((got >= min) && (got <= max))
    return;
  printf("rest_check: %s: %lld, %lld to %lld expected\n", what, got, min, max);
  g_bad += 1;
}

static void ring(int fd)
{
  uint64_t one = 1;
  if (write(fd, &one, 8) != 8)
    { printf("rest_check: write\n"); exit(1); }
}

static void take(int fd)
{
  uint64_t nb;
  if (read(fd, &nb, 8) != 8)
    { printf("rest_check: nothing to read\n"); g_bad += 1; }
}

static void err(int llid, int e, int from)
{
  printf("rest_check: channel %d closed, error %d from %d\n", llid, e, from);
  g_bad += 1;
}

static void beat(int delta)
{
  (void) delta;
  g_beats += 1;
  if (g_sig_ms && !g_beat_ms)
    g_beat_ms = now_ms();
}

/* a timer of a known number of beats: when, and in what order */
static void due(void *data)
{
  int nb = (int) (long) data;
  char what[64];
  snprintf(what, sizeof(what), "a timer of %d beats, in ms", nb);
  bad(what, now_ms() - g_start, nb * BEAT_MS - BEAT_MS, nb * BEAT_MS + LATE_MS);
  if (nb < g_order)
    { printf("rest_check: the timer of %d beats after that of %d\n", nb, g_order); g_bad += 1; }
  g_order = nb;
}

static void never(void *data) { (void) data; g_deleted += 1; }

static void after_event(void *data)
{
  (void) data;
  bad("a timer of 25 beats set by an event, in ms", now_ms() - g_ev_ms, 24 * BEAT_MS, 25 * BEAT_MS + LATE_MS);
}

static int rx_event(int llid, int fd)
{
  (void) llid;
  take(fd);
  g_ev_ms = now_ms();
  clownix_timeout_add(25, after_event, NULL, NULL, NULL);
  return 1;
}

/* read at its 15th call only: paused after 11 empty ones */
static int rx_empty(int llid, int fd)
{
  (void) llid;
  g_empty += 1;
  if (g_empty < 15)
    return 0;
  take(fd);
  g_got_paused += 1;
  return 1;
}

static void flow_on(void *data) { (void) data; g_flow_ms = now_ms(); channel_rx_local_flow_ctrl(g_llid_flow, 0); }

static int rx_flow(int llid, int fd)
{
  (void) llid;
  if (!g_flow_ms)
    { printf("rest_check: read while its flow control said stop\n"); g_bad += 1; }
  bad("the read after flow control let go, in ms", now_ms() - g_flow_ms, 0, LATE_MS);
  take(fd);
  g_flow_ms = 1;
  return 1;
}

static int rx_again(int llid, int fd) { (void) llid; take(fd); g_step |= 1; return 1; }

static int rx_child(int llid, int fd)
{
  (void) llid;
  take(fd);
  bad("an event after a child deleted its channels, in ms", now_ms() - g_child_ms, 0, LATE_MS);
  g_step |= 2;
  return 1;
}

static int rx_hot(int llid, int fd)
{
  (void) llid;
  take(fd);
  g_hot += 1;
  if (g_hot < NB_HOT)
    ring(fd);
  else
    /* one more in a second when the turns last that long */
    bad("epoll_ctl calls of 5000 turns with 100 channels at rest", g_nb_ctl - g_ctl0, 0, 4 * (NB_IDLE + 20));
  return 1;
}

static int rx_idle(int llid, int fd) { (void) llid; take(fd); return 1; }

static void on_sig(int sig) { (void) sig; g_sig_ms = now_ms(); }

static void tick(void *data)
{
  (void) data;
  g_ticks += 1;
  if (g_ticks < 1000000)
    clownix_timeout_add(1, tick, NULL, NULL, NULL);
}

static void end(void *data)
{
  (void) data;
  bad("beats given in the 100 ms after a stop of 600 ms", g_ticks, 1, 100 / BEAT_MS + 3);
  bad("timers called after their delete", g_deleted, 0, 0);
  bad("the read after eleven empty ones", g_got_paused, 1, 1);
  bad("the read under flow control", g_flow_ms, 1, 1);
  bad("the fd closed and opened again", g_step & 1, 1, 1);
  bad("the event after a child deleted its channels", g_step & 2, 2, 2);
  bad("the turns of a busy channel", g_hot, NB_HOT, NB_HOT);
  if (g_bad)
    { printf("rest_check: %d fault(s)\n", g_bad); exit(1); }
  printf("rest_check: the loop sleeps until its next timer, nothing late or lost\n");
  exit(0);
}

static void stop(void *data)
{
  (void) data;
  clownix_timeout_add(1, tick, NULL, NULL, NULL);
  usleep(600000);
  g_ticks = 0;
  clownix_timeout_add(100 / BEAT_MS, end, NULL, NULL, NULL);
}

static void hot(void *data)
{
  int i;
  (void) data;
  for (i = 0; i < NB_IDLE; i++)
    msg_watch_fd(eventfd(0, EFD_NONBLOCK), rx_idle, err, "rest_idle");
  g_ctl0 = g_nb_ctl;
  ring(g_ev_hot);
  clownix_timeout_add(600, stop, NULL, NULL, NULL);
}

/* the signal came in the sleep: a beat follows it at once */
static void sig_seen(void *data)
{
  (void) data;
  bad("the beat after a signal, in ms", g_sig_ms ? g_beat_ms - g_sig_ms : -1, 0, LATE_MS);
  clownix_timeout_add(1, hot, NULL, NULL, NULL);
}

static void turns(void *data)
{
  (void) data;
  bad("turns of a loop at rest in 1.6 s", channel_turn_count() - g_turns, 1, 12);
  clownix_timeout_add(400, sig_seen, NULL, NULL, NULL);
}

static void rest(void *data)
{
  int fd;
  (void) data;
  bad("a loop at rest for 200 ms, its beats of channels", g_beats, 0, 8);
  g_turns = channel_turn_count();
  clownix_timeout_add(800, turns, NULL, NULL, NULL);
  /* behind its channel, and no other fd takes its number */
  close(g_ev_again);
  fd = eventfd(1, EFD_NONBLOCK);
  if (fd != g_ev_again)
    { printf("rest_check: fd %d in the place of %d\n", fd, g_ev_again); exit(1); }
}

static void quiet(void *data)
{
  int pid = fork();
  (void) data;
  if (!pid)
    {
    lio_clean_all_llid();
    _exit(0);
    }
  waitpid(pid, NULL, 0);
  g_child_ms = now_ms();
  ring(g_ev_child);
  g_beats = 0;
  clownix_timeout_add(100, rest, NULL, NULL, NULL);
}

/* the event and the signal come from another process, in the sleep */
static void helper(int pid)
{
  usleep(333000);
  ring(g_ev);
  usleep(4350000);
  kill(pid, SIGUSR1);
  _exit(0);
}

static int g_out, g_kept, g_llid_gone;

static void stale_end(void *data)
{
  int nb = (int) (channel_turn_count() - g_turns);
  (void) data;
  if (write(g_out, &nb, sizeof(nb)) != sizeof(nb))
    _exit(1);
  _exit(0);
}

static void stale(void *data)
{
  (void) data;
  if (msg_mngt_daemon())
    _exit(1);
  g_turns = channel_turn_count();
  msg_delete_channel(g_llid_gone);
  ring(g_kept);
  clownix_timeout_add(100, stale_end, NULL, NULL, NULL);
}

/* a clone keeps the fds of the server it left: here a dup of the fd */
static void after_daemon(void)
{
  int p[2], nb = -1, pid, ev;
  if (pipe(p))
    exit(1);
  pid = fork();
  if (!pid)
    {
    close(p[0]);
    g_out = p[1];
    ev = eventfd(0, EFD_NONBLOCK);
    g_kept = dup(ev);
    msg_mngt_init("stale", 100000);
    g_llid_gone = msg_watch_fd(ev, rx_idle, err, "rest_gone");
    clownix_timeout_add(1, stale, NULL, NULL, NULL);
    msg_mngt_loop();
    }
  close(p[1]);
  if (read(p[0], &nb, sizeof(nb)) != sizeof(nb))
    nb = -1;
  close(p[0]);
  waitpid(pid, NULL, 0);
  bad("turns in a second with a channel deleted after daemon(3)", nb, 1, 200);
}

int main(void)
{
  static const int beats[] = { 1, 2, 7, 50, 130, 131, 500, 1023, 1024, 1025, 1100 };
  long long abs;
  int i, ref, pid, ev_empty;
  struct sigaction sa;
  setbuf(stdout, NULL);
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_sig;
  sigaction(SIGUSR1, &sa, NULL);
  set_cloonix_name("rest");
  cloonix_set_pid(getpid());
  after_daemon();
  msg_mngt_init("rest", 100000);
  channel_heartbeat_ms_set(BEAT_MS / 2);
  msg_mngt_heartbeat_init(beat);
  g_ev = eventfd(0, EFD_NONBLOCK);
  g_ev_flow = eventfd(1, EFD_NONBLOCK);
  g_ev_again = eventfd(0, EFD_NONBLOCK);
  g_ev_hot = eventfd(0, EFD_NONBLOCK);
  g_ev_child = eventfd(0, EFD_NONBLOCK);
  ev_empty = eventfd(1, EFD_NONBLOCK);
  msg_watch_fd(g_ev, rx_event, err, "rest_event");
  g_llid_flow = msg_watch_fd(g_ev_flow, rx_flow, err, "rest_flow");
  msg_watch_fd(g_ev_again, rx_again, err, "rest_again");
  msg_watch_fd(g_ev_hot, rx_hot, err, "rest_hot");
  msg_watch_fd(g_ev_child, rx_child, err, "rest_child");
  msg_watch_fd(ev_empty, rx_empty, err, "rest_empty");
  channel_rx_local_flow_ctrl(g_llid_flow, 1);
  pid = getpid();
  if (!fork())
    helper(pid);
  g_start = now_ms();
  for (i = (int) (sizeof(beats) / sizeof(beats[0])) - 1; i >= 0; i--)
    clownix_timeout_add(beats[i], due, (void *) (long) beats[i], NULL, NULL);
  clownix_timeout_add(60, never, NULL, &abs, &ref);
  clownix_timeout_del(abs, ref, __FILE__, __LINE__);
  clownix_timeout_add(1060, never, NULL, &abs, &ref);
  clownix_timeout_del(abs, ref, __FILE__, __LINE__);
  clownix_timeout_add(400, flow_on, NULL, NULL, NULL);
  clownix_timeout_add(1200, quiet, NULL, NULL, NULL);
  msg_mngt_loop();
  return 0;
}

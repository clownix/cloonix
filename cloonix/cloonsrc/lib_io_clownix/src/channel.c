/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/sockios.h>
#include <asm/types.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <pthread.h>
#include <signal.h>

#include "io_clownix.h"
#include "points.h"
#include "channel.h"
#include "util_sock.h"
#include "msg_layer.h"
#include "stall_detect.h"

#define HEARTBEAT_DEFAULT_TIMEOUT 5
/* the longest wait of a loop at rest */
#define REST_MAX_MS 1000
/* every channel armed again in epoll, its fd checked, that often */
#define ARM_ALL_MS 1000
#define MAX_EPOLL_EVENTS_PER_RUN 50
#define PERSEC_COUNTER_INSANE 3000000

static unsigned long g_new_second_arrival_count;
static long long last_heartbeat;
static int channel_modification_occurence = 0;
static int g_epfd;
/* the process of that epoll: a forked child shares it, and must not take
   the channels of its parent out of it */
static int g_epoll_pid;

static int g_count_eintr;

typedef struct t_io_channel
  {
  int fd;
  int epollhup_count;
  int zero_count_read_total;
  int zero_count_read;
  int zero_count_write_total;
  int zero_count_write;
  int must_reactivate_read;
  int must_reactivate_write;
  int red_to_stop_reading;
  int rdhup_seen;
  int red_to_stop_writing;
  t_fd_event rx_cb;
  t_fd_event tx_cb;
  t_fd_error err_cb;
  int kind;
  dev_t dev;
  ino_t ino;
  char little_name[MAX_NAME_LEN];
  struct epoll_event epev;
  } t_io_channel;

typedef struct t_llid_pool
  {
  int fifo_free_index[CLOWNIX_MAX_CHANNELS];
  int read_idx;
  int write_idx;
  } t_llid_pool;
static int slipery_select;
static t_io_channel g_channel[MAX_SELECT_CHANNELS];
static int current_max_channels;
static t_heartbeat_cb channel_beat;
static int llid_2_cidx[CLOWNIX_MAX_CHANNELS];
static int cidx_2_llid[MAX_SELECT_CHANNELS];
static t_llid_pool llid_pool;
static int glob_heartbeat_ms_timeout;
/* events since the last beat: the next one is waited for, then the next
   timer only */
static int g_awake = 1;
/* the beats the current wait is for */
static int g_planned = 1;
/* a channel out of epoll until the next turn */
static int g_reactivate;

static void zero_channel(int idx)
{
  memset(&(g_channel[idx]), 0, sizeof(t_io_channel));
  g_channel[idx].fd = -1;
  g_channel[idx].epev.data.fd = -1;
}

/* in tenths of a ms */
static long long beat_now(void)
{
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts))
    KOUT("ERROR clock_gettime: %s", strerror(errno));
  return (long long) ts.tv_sec * 10000 + ts.tv_nsec / 100000;
}

int get_fd_with_cidx(int cidx)
{
  return g_channel[cidx].fd; 
}

int get_clownix_channels_nb(void)
{
  return current_max_channels;
}

static int get_llid(int cidx)
{
return (cidx_2_llid[cidx]);
}

int channel_get_llid_with_cidx(int cidx)
{
  return get_llid(cidx);
}

static int get_cidx(int llid)
{
return (llid_2_cidx[llid]);
}

char *channel_get_little_name(int llid)
{
  int cidx = get_cidx(llid);
  return(g_channel[cidx].little_name);
}

int get_fd_with_llid(int llid)
{
  int cidx, result = -1;
  if (msg_exist_channel(llid))
    {
    cidx = get_cidx(llid);
    result = get_fd_with_cidx(cidx);
    }
  return result;
}

static void set_llid_cidx(int llid, int cidx)
{
  cidx_2_llid[cidx] = llid;
  llid_2_cidx[llid] = cidx;
}

static void unset_llid_cidx(int llid, int cidx)
{
  cidx_2_llid[cidx] = 0;
  llid_2_cidx[llid] = 0;
}

int msg_exist_channel(int llid)
{
  int result = 0;
  int cidx;
  if (llid < 0)
    KOUT("ERROR llid %d is negative", llid);
  if (llid >= CLOWNIX_MAX_CHANNELS)
    KOUT("ERROR llid %d, %d at most", llid, CLOWNIX_MAX_CHANNELS - 1);
  if (llid != 0)
    {
    cidx = get_cidx (llid);
    if ((cidx > 0) && (cidx <= current_max_channels) && 
        (get_llid(cidx) == llid) && (g_channel[cidx].fd != -1))
      result = 1;
    }
  return result;
}

int channel_check_llid(int llid, const char *fct)
{
  int cidx = 0;
  if (llid <= 0) 
    KOUT("ERROR %s: llid %d is not positive", fct, llid);
  if (llid >= CLOWNIX_MAX_CHANNELS)
    KOUT("ERROR %s: llid %d, %d at most", fct, llid, CLOWNIX_MAX_CHANNELS - 1);
  cidx = get_cidx (llid);
  if (cidx <= 0) 
    KERR("ERROR %s: llid %d has no channel", fct, llid);
  else
    {
    if (cidx > current_max_channels)
      KOUT("ERROR %s: llid %d on channel %d, %d channels in use", fct, llid,
           cidx, current_max_channels);
    if (get_llid(cidx) != llid)
      KOUT("ERROR %s: channel %d belongs to llid %d, not %d", fct, cidx,
           get_llid(cidx), llid);
    if (g_channel[cidx].fd == -1)
      KOUT("ERROR %s: llid %d has a channel with no fd", fct, llid);
    }
  return (cidx);
}

static int alloc_cidx(int fd)
{
  int cidx;
  channel_modification_occurence = 1;
  if (fd < 0)
    KOUT("ERROR a channel for fd %d", fd);
  if (fd >= MAX_SELECT_CHANNELS-1)
    KOUT("ERROR fd %d, %d at most: too many fds open", fd,
         MAX_SELECT_CHANNELS - 2);
  cidx = fd + 1;
  if (cidx > current_max_channels)
    current_max_channels = cidx;
  g_channel[cidx].fd = fd;
  return cidx;
}

static void release_cidx(int cidx)
{
  channel_modification_occurence = 1;
  zero_channel(cidx);
  while ((current_max_channels > 1) &&
         (g_channel[current_max_channels].fd == -1))
    current_max_channels -= 1;
}

static void llid_pool_init(void)
{
  int i;
  for(i = 0; i < CLOWNIX_MAX_CHANNELS; i++)
    llid_pool.fifo_free_index[i] = i;
  llid_pool.read_idx = 1;
  llid_pool.write_idx =  CLOWNIX_MAX_CHANNELS - 1;
}

static int llid_pool_alloc(void)
{
  int llid;
  if(llid_pool.read_idx != llid_pool.write_idx)
    {
    llid = llid_pool.fifo_free_index[llid_pool.read_idx];
    llid_pool.read_idx = (llid_pool.read_idx + 1) % CLOWNIX_MAX_CHANNELS;
    if (llid_pool.read_idx == 0)
      llid_pool.read_idx = 1;
    }
  else
    KOUT("ERROR no llid left, %d in use", CLOWNIX_MAX_CHANNELS);
  return llid;
}

static void llid_pool_release(int llid)
{
  if ((llid <= 0) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR release of llid %d, out of range", llid);
  llid_pool.fifo_free_index[llid_pool.write_idx] =  llid;
  llid_pool.write_idx = (llid_pool.write_idx + 1) % CLOWNIX_MAX_CHANNELS;
  if (llid_pool.write_idx == 0)
    llid_pool.write_idx = 1;
  if (called_from_channel_free_llid && !i_am_a_clone())
    called_from_channel_free_llid(llid);
}

static void alloc_llid_cidx(int *llid, int *cidx, int fd)
{
  *cidx = alloc_cidx(fd);
  *llid = llid_pool_alloc();
  if (*llid <= 0)
    KOUT("ERROR llid %d allocated", *llid);
  if (*llid >= CLOWNIX_MAX_CHANNELS)
    KOUT("ERROR llid %d allocated, %d at most", *llid,
         CLOWNIX_MAX_CHANNELS - 1);
  if (*cidx <= 0)
    KOUT("ERROR channel %d allocated for fd %d", *cidx, fd);
  if (*cidx >= MAX_SELECT_CHANNELS)
    KOUT("ERROR channel %d allocated for fd %d, %d at most", *cidx, fd,
         MAX_SELECT_CHANNELS - 1);
  set_llid_cidx(*llid, *cidx);
}

static void release_llid_cidx(int llid, int cidx)
{
  release_cidx(cidx);
  llid_pool_release(llid);
  unset_llid_cidx(llid, cidx);
}

void channel_rx_local_flow_ctrl(int llid, int stop)
{
  int cidx;
  if (msg_exist_channel(llid))
    {
    cidx = get_cidx(llid);
    if (stop)
      g_channel[cidx].red_to_stop_reading = 1;
    else
      g_channel[cidx].red_to_stop_reading = 0;
    }
}

void channel_tx_local_flow_ctrl(int llid, int stop)
{
  int cidx;
  if (msg_exist_channel(llid))
    {
    cidx = get_cidx(llid);
    if (stop)
      g_channel[cidx].red_to_stop_writing = 1;
    else
      g_channel[cidx].red_to_stop_writing = 0;
    }
}

void channel_heartbeat_ms_set (int heartbeat_ms)
{
  glob_heartbeat_ms_timeout = heartbeat_ms;
}

int clownix_second_beats(void)
{
  return 500 / glob_heartbeat_ms_timeout;
}

/* A beat is two heartbeat periods of monotonic time, not of wakeups. The
   wait of the turn: to the next beat after an event, to the next timer at
   rest. */
static int wait_ms_get(void)
{
  int left, unit = glob_heartbeat_ms_timeout * 20;
  if (g_awake)
    g_planned = 1;
  else
    g_planned = clownix_timer_next((REST_MAX_MS * 10) / unit);
  if (g_reactivate)
    return glob_heartbeat_ms_timeout;
  left = (g_planned * unit) - (int) (beat_now() - last_heartbeat);
  return (left > 0) ? ((left + 9) / 10) : 0;
}

int heartbeat_mngt(int type)
{
  static int heart_count=0;
  long long cur;
  int cidx, delta, nb, unit = glob_heartbeat_ms_timeout * 20, result = 0;
  if (g_reactivate)
    {
    g_reactivate = 0;
    for (cidx=1; cidx<=current_max_channels; cidx++)
      {
      if (g_channel[cidx].must_reactivate_write)
        {
        g_channel[cidx].red_to_stop_writing = 0;
        g_channel[cidx].must_reactivate_write = 0;
        }
      if (g_channel[cidx].must_reactivate_read)
        {
        g_channel[cidx].red_to_stop_reading = 0;
        g_channel[cidx].must_reactivate_read = 0;
        }
      }
    }
  if (type == 1)
    heart_count++;
  cur = beat_now();
  if (cur / 10000 > last_heartbeat / 10000)
    g_new_second_arrival_count = 0;
  delta = (int) (cur - last_heartbeat);
  if (delta >= unit)
    {
    /* A loop later than what it waited for gives no more beats than that,
       and starts again from now: no burst of beats. */
    nb = delta / unit;
    if (nb > g_planned)
      {
      nb = g_planned;
      last_heartbeat = cur;
      }
    else
      last_heartbeat += nb * unit;
    g_awake = 0;
    while (nb-- > 0)
      clownix_timer_beat();
    kerr_gate_flush();
    if (glob_heartbeat_ms_timeout < 50)
      {
      if (heart_count > 60000)
        {
        KERR("WARNING long epoll wait, type %d", type);
        result = 1;
        }
      }
    heart_count=0;
    if (channel_beat)
      {
      long long t0 = stall_now_ms();
      channel_beat(delta);
      clownix_timer_note("the beat", (int) (stall_now_ms() - t0));
      }
    }
  return result;
}

static void fd_check(int fd, int line, char *little_name)
{
  int flags;
  flags = fcntl(fd, F_GETFD);
  if (flags == -1)
    KERR("ERROR fd %d of %s is not valid (line %d)", fd, little_name, line);
  flags = fcntl(fd, F_GETFL, 0);
  if (flags == -1)
    KERR("ERROR fd %d of %s is not valid (line %d)", fd, little_name, line);
}

unsigned long channel_get_tx_queue_len(int llid)
{
  int cidx = channel_check_llid(llid, __FUNCTION__);
  int result = 0;
  if (cidx != 0) 
    result = get_tot_txq_size(cidx);
  return result;
}

static void apply_epoll_ctl(int llid, int cidx, uint32_t evt)
{
  int res, fd;
  g_channel[cidx].epev.events = evt;
  fd = g_channel[cidx].fd;
  res = epoll_ctl(g_epfd, EPOLL_CTL_MOD, fd, &(g_channel[cidx].epev));
  if (res)
    {
    if (errno == ENOENT)
      {
      KERR("WARNING fd %d of %s left epoll: closed and opened again behind "
           "its channel", fd, g_channel[cidx].little_name);
      if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, fd, &(g_channel[cidx].epev)))
        KERR("ERROR epoll_ctl on %s: %s", g_channel[cidx].little_name, strerror(errno));
      }
    else
      {
      if (errno == EBADF)
        {
        KERR("ERROR epoll_ctl on %s: bad fd", g_channel[cidx].little_name);
        if (g_channel[cidx].err_cb)
          g_channel[cidx].err_cb(llid, errno, 1111);
        if (msg_exist_channel(llid))
          channel_delete(llid);
        }
      else
        KERR("ERROR epoll_ctl on %s: %s", g_channel[cidx].little_name, strerror(errno));
      }
    }
}

/* 0 for an fd closed behind its channel; its number given again to another
   file is said. */
static int check_fd_is_valid(int fd)
{
  t_io_channel *cur = &(g_channel[fd + 1]);
  struct stat st;
  if (fstat(fd, &st))
    return (errno != EBADF);
  if ((st.st_ino != cur->ino) || (st.st_dev != cur->dev))
    {
    KERR("ERROR %s: fd %d, kind %d, is another file, its own was closed "
         "behind its channel", cur->little_name, fd, cur->kind);
    cur->ino = st.st_ino;
    cur->dev = st.st_dev;
    }
  return 1;
}

static void chan_end(int cidx, int llid, int err, int from)
{
  if (g_channel[cidx].err_cb)
    g_channel[cidx].err_cb(llid, err, from);
  channel_delete(llid);
}

/* What each channel waits for now, told to epoll when it changed; all of
   them once in ARM_ALL_MS, for an fd closed behind its channel. */
static void prepare_rx_tx_events(void)
{
  static long long armed_ms;
  long long now = stall_now_ms();
  int llid, cidx, fd, all = (now - armed_ms >= ARM_ALL_MS);
  uint32_t evt;
  if (all)
    armed_ms = now;
  for (cidx=1; cidx<=current_max_channels; cidx++)
    {
    fd = g_channel[cidx].fd;
    if (fd != -1)
      {
      llid = get_llid(cidx);
      if (!llid)
        KOUT("ERROR channel %d of fd %d (kind %d) has no llid", cidx, fd,
             g_channel[cidx].kind);
      if ((fd + 1) != cidx)
        KOUT("ERROR fd %d is on channel %d", fd, cidx);
      if (all && !check_fd_is_valid(fd))
        {
        KERR("ERROR fd %d of channel kind %d is no longer valid", fd,
             g_channel[cidx].kind);
        chan_end(cidx, llid, errno, 514);
        }
      else
        {
        evt = 0;
        /* EPOLLRDHUP must be asked for explicitly or a channel is blind to
           its peer going away. */
        if ((g_channel[cidx].kind != kind_server)                 &&
            (g_channel[cidx].kind != kind_server_doors)           &&
            (g_channel[cidx].kind != kind_simple_watch)           &&
            (g_channel[cidx].kind != kind_simple_watch_connect))
          {
          if (g_channel[cidx].rx_cb)
            evt |= EPOLLRDHUP;
          else
            {
            /* Counted, so the build is checkable and a channel stuck in setup
               does not go unnoticed. */
            static unsigned long nb_not_ready;
            nb_not_ready += 1;
            if ((nb_not_ready % 5000) == 1)
              KTRC("rdhup needs rx_cb: %lu event registrations skipped "
                   "on channels still being set up", nb_not_ready);
            }
          }
        if (g_channel[cidx].kind == kind_simple_watch_connect)
          evt |= EPOLLOUT;
        else
          {
          if (get_tot_txq_size(cidx))
            {
            if (!g_channel[cidx].red_to_stop_reading)
              evt |= EPOLLIN;
            if (!g_channel[cidx].red_to_stop_writing)
              evt |= EPOLLOUT;
            }
          else 
            {
            if (!g_channel[cidx].red_to_stop_reading)
              evt |= EPOLLIN;
            }
          }
        if (all || (evt != g_channel[cidx].epev.events))
          apply_epoll_ctl(llid, cidx, evt);
        }
      }
    }
}

int channel_is_connect_wait(int llid)
{
  int result = 0;
  if (msg_exist_channel(llid))
    result = (g_channel[get_cidx(llid)].kind == kind_simple_watch_connect);
  return result;
}

void channel_delete(int llid)
{
  int cidx, fd;
  if (msg_exist_channel(llid))
    {
    cidx = get_cidx(llid);
    fd = g_channel[cidx].fd;
    if (getpid() == g_epoll_pid)
      epoll_ctl(g_epfd, EPOLL_CTL_DEL, fd, NULL);
    if (g_channel[cidx].kind != kind_simple_watch_connect)
      util_free_fd(fd);
    release_llid_cidx(llid, cidx);
    }
}

int channel_create(int fd, int kind, char *little_name, 
                   t_fd_event rx_cb, t_fd_event tx_cb, t_fd_error err_cb)
{
  int llid = 0, cidx;
  struct stat st;
  if (fd < 0)
    KERR("ERROR channel asked for fd %d", fd);
  else if ((fd < MAX_SELECT_CHANNELS - 1) && (g_channel[fd + 1].fd == fd))
    KERR("ERROR %s: fd %d already has a channel", little_name, fd);
  else
    {
    alloc_llid_cidx(&llid, &cidx, fd);
    if (cidx != fd+1)
      KOUT("ERROR channel %d given to fd %d", cidx, fd);
    /* Not inherited across exec */
    if (fcntl(fd, F_SETFD, FD_CLOEXEC))
      KERR("ERROR FD_CLOEXEC on fd %d (%s): %s", fd, little_name,
           strerror(errno));
    g_channel[cidx].kind       = kind;
    g_channel[cidx].rx_cb      = rx_cb;
    g_channel[cidx].tx_cb      = tx_cb;
    g_channel[cidx].err_cb     = err_cb;
    g_channel[cidx].epev.events = 0;
    g_channel[cidx].epev.data.fd = fd;
    fd_check(fd, __LINE__, little_name);
    if (!fstat(fd, &st))
      {
      g_channel[cidx].ino = st.st_ino;
      g_channel[cidx].dev = st.st_dev;
      }
    if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, fd, &(g_channel[cidx].epev)))
      {
      KERR("ERROR %s: epoll_ctl add of fd %d: %s", little_name, fd,
           strerror(errno));
      release_llid_cidx(llid, cidx);
      llid = 0;
      }
    else
      strncpy(g_channel[cidx].little_name, little_name, MAX_NAME_LEN-1);
    }
  return (llid);
}

/* Called at each beat while the loop has events and at the one that follows
   its last, then with the timers only: for what the traffic moves. */
void channel_beat_set (t_heartbeat_cb beat)
{
  channel_beat = beat;
}

/* The slowest callback of the current turn, named by its channel. */
#define CB_NAME_LEN (2 * MAX_NAME_LEN + 32)
static int g_cb_worst_ms;
static char g_cb_worst_name[CB_NAME_LEN];

/* A callback or the timers of CB_TRACE_MS or more: a KTRC, at two sites,
   a slow channel and slow timers do not fold into one line; each with what
   its turn did up to it, the reading of the late loop. */
#define CB_TRACE_MS 200

#define SO_FAR_LEN 320
/* The start of the current turn, back from epoll_wait. */
static long long g_turn_cpu_back;
static long long g_turn_base_ms;
static struct rusage g_turn_ru_back;
static long long g_turn_total;

/* The watcher, when started: a thread that sees a turn last WATCH_MS and
   reads where the loop is, its state, the number of its syscall and its
   wchan, told with the slow callback. It looks less often at a loop at
   rest, under WATCH_REST_HZ turns a second. */
#define WATCH_MS 300
#define WATCH_LOOK_MS 100
#define WATCH_REST_MS 500
#define WATCH_REST_HZ 40
static int g_watch_tid;
static int g_watch_busy;
static long long g_watch_back;
static long long g_watch_turn = -1;
static char g_watch_said[160];
/* its own wake up to that late since the last late-loop count, or its
   sleep begun that long ago and not over: then the whole process had no
   cpu, not the loop alone */
static int g_watch_late;
static long long g_watch_slept;
static int g_watch_nap = WATCH_LOOK_MS;

/* a /proc file of the loop thread, as much as out holds */
static void watch_read(const char *file, char *out, int len)
{
  char path[64];
  int fd, n = 0;
  snprintf(path, sizeof(path), "/proc/self/task/%d/%s", g_watch_tid, file);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd >= 0)
    {
    n = (int) read(fd, out, len - 1);
    close(fd);
    }
  out[(n > 0) ? n : 0] = 0;
}

static void *watch_thread(void *arg)
{
  char st[256], sc[32], wc[64], *p;
  long long turn, prev = 0, ms, slept;
  int late, max, nap = WATCH_LOOK_MS;
  (void) arg;
  for (;;)
    {
    slept = stall_now_ms();
    __atomic_store_n(&g_watch_nap, nap, __ATOMIC_RELAXED);
    __atomic_store_n(&g_watch_slept, slept, __ATOMIC_RELAXED);
    usleep(nap * 1000);
    late = (int) (stall_now_ms() - slept) - nap;
    max = __atomic_load_n(&g_watch_late, __ATOMIC_RELAXED);
    while ((late > max) &&
           (!__atomic_compare_exchange_n(&g_watch_late, &max, late, 0,
                                         __ATOMIC_RELAXED, __ATOMIC_RELAXED)))
      ;
    turn = __atomic_load_n(&g_turn_total, __ATOMIC_ACQUIRE);
    nap = (__atomic_load_n(&g_watch_busy, __ATOMIC_ACQUIRE) ||
           ((turn - prev) * 1000 > WATCH_REST_HZ * nap)) ?
           WATCH_LOOK_MS : WATCH_REST_MS;
    prev = turn;
    if ((!__atomic_load_n(&g_watch_busy, __ATOMIC_ACQUIRE)) ||
        (turn == g_watch_turn))
      continue;
    ms = stall_now_ms() - __atomic_load_n(&g_watch_back, __ATOMIC_ACQUIRE);
    if (ms < WATCH_MS)
      continue;
    watch_read("stat", st, sizeof(st));
    watch_read("syscall", sc, sizeof(sc));
    watch_read("wchan", wc, sizeof(wc));
    if (turn != __atomic_load_n(&g_turn_total, __ATOMIC_ACQUIRE))
      continue;
    p = strrchr(st, ')');
    sc[strcspn(sc, " \n")] = 0;
    wc[strcspn(wc, "\n")] = 0;
    snprintf(g_watch_said, sizeof(g_watch_said), "; at %lld ms state %c, "
             "syscall %s, wchan %s", ms, (p && p[1] && p[2]) ? p[2] : '?',
             sc[0] ? sc : "?", wc[0] ? wc : "?");
    if (late >= WATCH_MS)
      snprintf(g_watch_said + strlen(g_watch_said),
               sizeof(g_watch_said) - strlen(g_watch_said),
               ", its watcher %d ms late too", late);
    __atomic_store_n(&g_watch_turn, turn, __ATOMIC_RELEASE);
    }
  return NULL;
}

static void turn_rebase(void);

/* a forked child has no watcher: none of the parent's said is its own, nor
   the use of its thread, counted from zero again */
static void watch_child(void)
{
  g_watch_tid = 0;
  g_watch_busy = 0;
  g_watch_turn = -1;
  g_watch_said[0] = 0;
  g_watch_late = 0;
  turn_rebase();
}

/* In the thread of the loop, after the fork of daemon(3): msg_mngt_daemon. */
void channel_watch_start(void)
{
  static int atfork;
  pthread_attr_t attr;
  pthread_t th;
  sigset_t all, old;
  int err;
  if (g_watch_tid)
    return;
  if (!atfork)
    {
    atfork = 1;
    pthread_atfork(NULL, NULL, watch_child);
    }
  /* the turn of the fork of daemon(3) began in the parent, whose epoll set
     is that of the child now */
  turn_rebase();
  g_epoll_pid = getpid();
  g_watch_tid = (int) syscall(SYS_gettid);
  g_watch_slept = stall_now_ms();
  sigfillset(&all);
  pthread_sigmask(SIG_BLOCK, &all, &old);
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  err = pthread_create(&th, &attr, watch_thread, NULL);
  pthread_attr_destroy(&attr);
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  if (err)
    {
    g_watch_tid = 0;
    KERR("ERROR the watcher of the loop: %s", strerror(err));
    }
}

static long long turn_cpu_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return ((((long long) ts.tv_sec) * 1000) + (ts.tv_nsec / 1000000));
}

/* the use of this thread counted from now on, the start of a turn */
static void turn_rebase(void)
{
  g_turn_base_ms = stall_now_ms();
  g_turn_cpu_back = turn_cpu_ms();
  getrusage(RUSAGE_THREAD, &g_turn_ru_back);
}

typedef struct t_turn_use
{
  int cpu_ms;
  long vol;
  long forced;
  long majflt;
  long kb_read;
  long kb_written;
} t_turn_use;

/* this thread since the turn began; blocks of 512 bytes */
static void turn_use(t_turn_use *u)
{
  struct rusage ru;
  getrusage(RUSAGE_THREAD, &ru);
  u->cpu_ms = (int) (turn_cpu_ms() - g_turn_cpu_back);
  u->vol = ru.ru_nvcsw - g_turn_ru_back.ru_nvcsw;
  u->forced = ru.ru_nivcsw - g_turn_ru_back.ru_nivcsw;
  u->majflt = ru.ru_majflt - g_turn_ru_back.ru_majflt;
  u->kb_read = (ru.ru_inblock - g_turn_ru_back.ru_inblock) / 2;
  u->kb_written = (ru.ru_oublock - g_turn_ru_back.ru_oublock) / 2;
}

static void turn_so_far(char *out, int len)
{
  t_turn_use u;
  turn_use(&u);
  snprintf(out, len, "%d ms of cpu, %ld voluntary and %ld forced switches, "
           "%ld major faults, %ld KB read from disk and %ld KB written "
           "in its turn%s", u.cpu_ms, u.vol, u.forced, u.majflt, u.kb_read,
           u.kb_written, (__atomic_load_n(&g_watch_turn, __ATOMIC_ACQUIRE) ==
                          g_turn_total) ? g_watch_said : "");
}

static int cb_worst(int ms, char *name)
{
  if (ms > g_cb_worst_ms)
    {
    g_cb_worst_ms = ms;
    snprintf(g_cb_worst_name, CB_NAME_LEN, "%s", name);
    }
  return ms;
}

/* What a callback names as its slowest piece of work, a message it served. */
static int g_cb_label_ms;
static char g_cb_label[MAX_NAME_LEN];

void channel_cb_label(const char *label, uint64_t us)
{
  int ms = (int) (us / 1000);
  point_note("msg", label, us);
  if ((!g_cb_label[0]) || (ms > g_cb_label_ms))
    {
    g_cb_label_ms = ms;
    snprintf(g_cb_label, MAX_NAME_LEN, "%s", label);
    }
}

static int cb_timed(int cidx, int is_rx, int llid)
{
  uint64_t t0 = point_now();
  char name[MAX_NAME_LEN], named[CB_NAME_LEN], so_far[SO_FAR_LEN];
  int ms, len, fd = g_channel[cidx].fd, waits = get_tot_txq_size(cidx);
  /* copied first: the callback may delete its channel */
  memcpy(name, g_channel[cidx].little_name, MAX_NAME_LEN);
  g_cb_label[0] = 0;
  if (is_rx)
    len = g_channel[cidx].rx_cb(llid, fd);
  else
    len = g_channel[cidx].tx_cb(llid, fd);
  if (g_cb_label[0])
    snprintf(named, sizeof(named), "%s (%s %d ms)", name, g_cb_label,
             g_cb_label_ms);
  else
    memcpy(named, name, MAX_NAME_LEN);
  t0 = point_now() - t0;
  /* of a kind, not of each item: a2b:nr1 */
  name[strcspn(name, ":")] = 0;
  point_note(is_rx ? "read" : "write", name, t0);
  if (!is_rx)
    point_note("queue", name, waits);
  ms = cb_worst((int) (t0 / 1000), named);
  if (ms >= CB_TRACE_MS)
    {
    turn_so_far(so_far, sizeof(so_far));
    KTRC("the callback of %s took %d ms (%s)", named, ms, so_far);
    }
  return len;
}

/* the timers, with the slowest of them named */
static int hb_timed(int type)
{
  long long t0 = stall_now_ms();
  char name[MAX_NAME_LEN], so_far[SO_FAR_LEN];
  const char *slow;
  int ms, result = heartbeat_mngt(type);
  slow = clownix_timer_slowest(&ms);
  if (stall_now_ms() == t0)
    return result;
  if (slow && (ms > 0))
    snprintf(name, MAX_NAME_LEN, "the timers (%s %d ms)", slow, ms);
  else
    snprintf(name, MAX_NAME_LEN, "the timers");
  ms = cb_worst((int) (stall_now_ms() - t0), name);
  if (ms >= CB_TRACE_MS)
    {
    turn_so_far(so_far, sizeof(so_far));
    KTRC("%s took %d ms (%s)", name, ms, so_far);
    }
  return result;
}

/* what a peer sent before it closed, still to be read */
int channel_bytes_left(int fd)
{
  int nb = 0;
  return ((!ioctl(fd, FIONREAD, &nb)) && (nb > 0));
}

/* the llid of an event and its channel, 0 when it is gone since */
static int event_llid(struct epoll_event *ev, int *cidx)
{
  if (ev->data.fd == -1)
    return 0;
  *cidx = ev->data.fd + 1;
  return (g_channel[*cidx].fd == -1) ? 0 : get_llid(*cidx);
}

/* A channel opened or closed ends the turn: each one begins one event further,
   for a crowd that comes and goes not to hide the others. */
static int handle_io_on_fd(int nb, struct epoll_event *events)
{
  static unsigned int first;
  struct epoll_event *ev;
  int llid, cidx, len, k, result = -1;
  uint32_t evt;
  first += 1;

  for(k=0; (!channel_modification_occurence) && (k<nb); k++)
    {
    ev = &(events[(first + k) % nb]);
    llid = event_llid(ev, &cidx);
    if (llid == 0)
      continue;
    evt = ev->events;
    if (evt & EPOLLERR)
      {
      int so_err = 0;
      socklen_t so_len = sizeof(so_err);
      getsockopt(g_channel[cidx].fd, SOL_SOCKET, SO_ERROR, &so_err, &so_len);
      /* ENOBUFS: a netlink queue overflowed, messages lost, socket alive */
      if (so_err == ENOBUFS)
        KERR("WARNING llid %d fd %d kind %d: ENOBUFS, the kernel dropped "
             "messages", llid, g_channel[cidx].fd, g_channel[cidx].kind);
      else
        {
        /* a reset or a broken pipe is the peer closing: nominal; refused,
           a peer not started yet, that its owner tells once */
        if ((so_err != ECONNRESET) && (so_err != EPIPE) &&
            ((so_err != ECONNREFUSED) ||
             (g_channel[cidx].kind != kind_simple_watch_connect)))
          KERR("WARNING llid %d fd %d kind %d: EPOLLERR (%s), closed", llid,
               g_channel[cidx].fd, g_channel[cidx].kind,
               so_err ? strerror(so_err) : "no socket error");
        /* its last bytes first: the error is taken, the end comes by the
           hang up once they are read */
        if (((so_err == ECONNRESET) || (so_err == EPIPE)) &&
            channel_bytes_left(g_channel[cidx].fd))
          continue;
        chan_end(cidx, llid, so_err, 5312);
        continue;
        }
      }
    if (evt & EPOLLRDHUP)
      {
      /* Only if the channel is ready to be read. */
      if ((g_channel[cidx].red_to_stop_reading) &&
          (g_channel[cidx].rx_cb))
        {
        g_channel[cidx].red_to_stop_reading = 0;
        g_channel[cidx].rdhup_seen += 1;
        if (g_channel[cidx].rdhup_seen == 1)
          KTRC("llid=%d peer closed while reading was stopped, "
               "flow control lifted so the close can be seen", llid);
        }
      }
    if (evt & EPOLLHUP)
      {
      /* Hung up: closed when nothing is left to read, the owner's err_cb
         tells. No EPOLLIN says so only if it was asked for: with reading
         stopped it was not, the last bytes are still in the socket. */
      if ((!(g_channel[cidx].epev.events & EPOLLIN)) &&
          (g_channel[cidx].rx_cb))
        {
        g_channel[cidx].red_to_stop_reading = 0;
        continue;
        }
      g_channel[cidx].epollhup_count += 1;
      if ((!(evt & EPOLLIN)) || (g_channel[cidx].epollhup_count > 200))
        {
        if (g_channel[cidx].epollhup_count > 200)
          KERR("WARNING llid %d fd %d kind %d: hung up and still readable "
               "after %d turns, closed", llid, g_channel[cidx].fd,
               g_channel[cidx].kind, g_channel[cidx].epollhup_count);
        chan_end(cidx, llid, errno, 5112);
        }
      continue;
      }
    g_channel[cidx].epollhup_count = 0;
    }
  for(k=0; (!channel_modification_occurence) && (k<nb); k++) 
    {
    ev = &(events[(first + k) % nb]);
    llid = event_llid(ev, &cidx);
    if (llid == 0)
      continue;
    evt = ev->events;
    if (evt & EPOLLOUT)
      {
      len = cb_timed(cidx, 0, llid);
      if (len < 0)
        {
        if (g_channel[cidx].fd != -1)
          {
          chan_end(cidx, llid, errno, 512);
          }
        }
      else
        {
        if (len == 0)
          {
          g_channel[cidx].zero_count_write += 1;
          g_channel[cidx].zero_count_write_total += 1;
          }
        else  
          {
          g_channel[cidx].zero_count_write = 0;
          g_channel[cidx].zero_count_write_total = 0;
          }
        if (g_channel[cidx].zero_count_write > 10)
          {
          g_channel[cidx].red_to_stop_writing = 1;
          g_channel[cidx].must_reactivate_write = 1;
          g_reactivate = 1;
          KERR("WARNING llid %d (fd %d, kind %d): %d writes in a row wrote "
               "nothing, its writes wait a beat", llid, g_channel[cidx].fd,
               g_channel[cidx].kind, g_channel[cidx].zero_count_write);
          }
        if (g_channel[cidx].zero_count_write_total > 5000)
          {
          KERR("ERROR llid %d (fd %d, kind %d): 5000 writes wrote nothing, "
               "closed", llid, g_channel[cidx].fd, g_channel[cidx].kind);
          chan_end(cidx, llid, errno, 1532);
          }

        result = 0;
        }
      }
    }

  for(k=0; (!channel_modification_occurence) && (k<nb); k++) 
    {
    ev = &(events[(first + k) % nb]);
    llid = event_llid(ev, &cidx);
    if (llid == 0)
      continue;
    evt = ev->events;
    if ((evt & EPOLLIN) &&
        (g_channel[cidx].kind != kind_simple_watch_connect))
      {
      len = cb_timed(cidx, 1, llid);
      if (len < 0)
        {
        if (g_channel[cidx].fd != -1)
          {
          chan_end(cidx, llid, errno, 513);
          }
        }
      else
        {
        if (len == 0)
          {
          g_channel[cidx].zero_count_read += 1;
          g_channel[cidx].zero_count_read_total += 1;
          } 
        else  
          {
          g_channel[cidx].zero_count_read = 0;
          g_channel[cidx].zero_count_read_total = 0;
          }
        /* A watch rx_cb must return >0 when it consumed something: eleven
           zeros in a row take the fd out of epoll until the next beat. */
        if (g_channel[cidx].zero_count_read > 10)
          {
          g_channel[cidx].zero_count_read = 0;
          g_channel[cidx].red_to_stop_reading = 1;
          g_channel[cidx].must_reactivate_read = 1;
          g_reactivate = 1;
          }
        if (g_channel[cidx].zero_count_read_total > 5000)
          {
          g_channel[cidx].zero_count_read_total = 0;
          if (g_channel[cidx].kind == kind_server_proxy_traf_inet)
            {
            KERR("WARNING llid %d fd %d: 5000 empty reads in a row on a "
                 "proxy inet channel, closed", llid, g_channel[cidx].fd);
            chan_end(cidx, llid, errno, 1533);
            }
          }
        result = 0;
        }
      }
    }
  return result;
}

/* Where a late loop lost its time, once per window: cpu wait after
   epoll_wait, or one callback turn (little cpu: a callback blocked). */
#define TURN_SLOW_MS   2000
#define TURN_WINDOW_MS 10000
static long long g_turn_window_ms;
static int g_turn_nb, g_wait_sum, g_wait_worst;
static int g_work_sum, g_work_worst;
static t_turn_use g_work_worst_use;
static int g_work_worst_cb_ms;
static char g_work_worst_cb[CB_NAME_LEN];
static char g_work_worst_said[sizeof(g_watch_said)];
/* the cpu of the machine over the window, read at each of its ends */
static t_stall g_turn_machine;

/* Changes at each turn of the loop. */
long long channel_turn_count(void)
{
  return g_turn_total;
}

static void turn_account(int wait_ms, int work_ms)
{
  long long now = stall_now_ms(), stale;
  char cb[CB_NAME_LEN + 48], late[128], machine[180];
  int watch_late, slow;
  g_turn_nb += 1;
  if (wait_ms > 0)
    g_wait_sum += wait_ms;
  if (wait_ms > g_wait_worst)
    g_wait_worst = wait_ms;
  g_work_sum += work_ms;
  if (work_ms > g_work_worst)
    {
    g_work_worst = work_ms;
    turn_use(&g_work_worst_use);
    g_work_worst_cb_ms = g_cb_worst_ms;
    memcpy(g_work_worst_cb, g_cb_worst_name, CB_NAME_LEN);
    /* what the watcher saw of that turn, the one before g_turn_total */
    if (__atomic_load_n(&g_watch_turn, __ATOMIC_ACQUIRE) == g_turn_total - 1)
      memcpy(g_work_worst_said, g_watch_said, sizeof(g_work_worst_said));
    else
      g_work_worst_said[0] = 0;
    }
  g_cb_worst_ms = 0;
  g_cb_worst_name[0] = 0;
  if (g_turn_window_ms == 0)
    {
    g_turn_window_ms = now;
    stall_machine(&g_turn_machine, 0, machine, sizeof(machine));
    }
  if (now - g_turn_window_ms < TURN_WINDOW_MS)
    return;
  watch_late = __atomic_exchange_n(&g_watch_late, 0, __ATOMIC_RELAXED);
  /* the loop back first from a stop, its watcher not yet run */
  stale = now - __atomic_load_n(&g_watch_slept, __ATOMIC_RELAXED) -
          __atomic_load_n(&g_watch_nap, __ATOMIC_RELAXED);
  if (g_watch_tid && (stale > watch_late))
    watch_late = (int) stale;
  slow = (g_wait_worst > TURN_SLOW_MS) || (g_work_worst > TURN_SLOW_MS);
  stall_machine(&g_turn_machine, slow, machine, sizeof(machine));
  if (slow)
    {
    late[0] = 0;
    if (g_watch_tid && (watch_late >= WATCH_MS))
      snprintf(late, sizeof(late), "; its watcher thread woke %d ms late "
               "at worst: no cpu for the process", watch_late);
    else if (g_watch_tid)
      snprintf(late, sizeof(late), "; its watcher thread at most %d ms "
               "late, asleep since %lld ms: the process had its cpu",
               watch_late, now - __atomic_load_n(&g_watch_slept,
                                                  __ATOMIC_RELAXED));
    else
      snprintf(late, sizeof(late), "; its watcher thread not started");
    if (g_work_worst_cb_ms > 0)
      snprintf(cb, sizeof(cb), "its slowest callback %s with %d ms",
               g_work_worst_cb[0] ? g_work_worst_cb : "unnamed",
               g_work_worst_cb_ms);
    else
      snprintf(cb, sizeof(cb), "no callback of it took a ms");
    KERR("WARNING late loop, %d turns in %lld ms: epoll_wait came back "
         "late by %d ms in all, %d ms at worst (the cpu was not given); "
         "the callbacks took %d ms in all, one turn %d ms at worst with "
         "%d ms of cpu, %ld voluntary and %ld forced switches, %ld major "
         "faults, %ld KB read from disk and %ld KB written (voluntary: it "
         "blocked in a call, a major fault on a page read back from disk; "
         "forced only: preempted and not run again), %s%s%s%s", g_turn_nb,
         now - g_turn_window_ms, g_wait_sum, g_wait_worst, g_work_sum,
         g_work_worst, g_work_worst_use.cpu_ms, g_work_worst_use.vol,
         g_work_worst_use.forced, g_work_worst_use.majflt,
         g_work_worst_use.kb_read, g_work_worst_use.kb_written, cb,
         g_work_worst_said, late, machine);
    }
  g_turn_window_ms = now;
  g_turn_nb = 0;
  g_wait_sum = 0;
  g_wait_worst = 0;
  g_work_sum = 0;
  g_work_worst = 0;
  g_work_worst_said[0] = 0;
  memset(&g_work_worst_use, 0, sizeof(g_work_worst_use));
}

/* called before each epoll_wait: what a turn batched leaves in it */
#define TURN_END_MAX 4
static t_turn_end g_turn_end[TURN_END_MAX];
static int g_turn_end_nb;

void channel_turn_end_add(t_turn_end cb)
{
  if (g_turn_end_nb == TURN_END_MAX)
    KOUT("ERROR %d end of turn callbacks already", TURN_END_MAX);
  g_turn_end[g_turn_end_nb++] = cb;
}

/* The set made again from the channels: an fd closed here and still open in
   another process stays in the old one, with nobody to read it. */
static void epoll_renew(void)
{
  int cidx;
  close(g_epfd);
  g_epfd = epoll_create1(EPOLL_CLOEXEC);
  if (g_epfd < 0)
    KOUT("ERROR epoll_create1: %s", strerror(errno));
  for (cidx = 1; cidx <= current_max_channels; cidx++)
    if ((g_channel[cidx].fd != -1) &&
        (epoll_ctl(g_epfd, EPOLL_CTL_ADD, g_channel[cidx].fd,
                   &(g_channel[cidx].epev))))
      KERR("ERROR epoll_ctl on %s: %s", g_channel[cidx].little_name,
           strerror(errno));
}

/* The events of a turn that did nothing of them. */
static void events_told(int nb, struct epoll_event *events)
{
  int k, cidx;
  for (k = 0; k < nb; k++)
    {
    cidx = events[k].data.fd + 1;
    KERR("WARNING event loop: fd %d %s kind %d llid %d, event %08X",
         events[k].data.fd, (g_channel[cidx].fd == -1) ? "with no channel" :
         g_channel[cidx].little_name, g_channel[cidx].kind, get_llid(cidx),
         events[k].events);
    }
}

/* What a turn queued leaves at its end: EPOLLOUT is asked only for what a
   socket did not take. */
static void send_queued(void)
{
  int cidx;
  for (cidx = 1; cidx <= current_max_channels; cidx++)
    if ((g_channel[cidx].fd != -1) && get_tot_txq_size(cidx) &&
        g_channel[cidx].tx_cb && (!g_channel[cidx].red_to_stop_writing) &&
        (g_channel[cidx].kind != kind_simple_watch_connect) &&
        (!(g_channel[cidx].epev.events & EPOLLOUT)))
      cb_timed(cidx, 0, get_llid(cidx));
}

void channel_send_now(int llid)
{
  int cidx = channel_check_llid(llid, __FUNCTION__);
  if (cidx && get_tot_txq_size(cidx))
    cb_timed(cidx, 0, llid);
}

void channel_loop(void)
{
  long long t_call, t_back = 0;
  int wait_ms = 0, asked_ms;
  int k, result, pb = 0;
  static struct epoll_event events[MAX_EPOLL_EVENTS_PER_RUN];
  last_heartbeat = beat_now();
  g_epoll_pid = getpid();
  for(;;)
    {
    if ((current_max_channels<=0) || 
        (current_max_channels >= MAX_SELECT_CHANNELS))
      KOUT("ERROR %d channels in use, %d at most", current_max_channels,
           MAX_SELECT_CHANNELS - 1); 
    g_new_second_arrival_count += 1;
    __atomic_store_n(&g_turn_total, g_turn_total + 1, __ATOMIC_RELEASE);
    for (k = 0; k < g_turn_end_nb; k++)
      g_turn_end[k]();
    send_queued();
    prepare_rx_tx_events();
    t_call = stall_now_ms();
    if (t_back)
      turn_account(wait_ms, (int) (t_call - t_back));
    asked_ms = wait_ms_get();
    __atomic_store_n(&g_watch_busy, 0, __ATOMIC_RELEASE);
    result = epoll_wait(g_epfd, events, MAX_EPOLL_EVENTS_PER_RUN, asked_ms);
    t_back = stall_now_ms();
    __atomic_store_n(&g_watch_back, t_back, __ATOMIC_RELEASE);
    __atomic_store_n(&g_watch_busy, 1, __ATOMIC_RELEASE);
    if (t_back != g_turn_base_ms)
      turn_rebase();
    wait_ms = (int) (t_back - t_call) - asked_ms;
    if (g_new_second_arrival_count > PERSEC_COUNTER_INSANE)
      KERR("ERROR the event loop turned %lu times in this second: it spins",
           g_new_second_arrival_count);
    if ( result < 0 )
      {
      if (errno == EINTR)
        {
        g_count_eintr += 1;
        if (g_count_eintr > 1000)
          KOUT("ERROR epoll_wait interrupted 1000 times in a row");
        /* what the handler left is for the next beat */
        g_awake = 1;
        continue;
        }
      KOUT("ERROR epoll_wait: %s", strerror(errno));
      }
    g_count_eintr = 0;
    if (result == 0)
      {
      hb_timed(0);
      continue;
      }
    else
      pb = hb_timed(1);
    g_awake = 1;
    slipery_select++;

    channel_modification_occurence = 0;
    if (!handle_io_on_fd(result, events))
      slipery_select = 0;

    if (slipery_select == 1000)
      {
      KERR("ERROR %d turns of the event loop did nothing of their events, "
           "its epoll set is made again", slipery_select);
      events_told(result, events);
      epoll_renew();
      }
    if (pb || (slipery_select >= 5000))
      {
      events_told(result, events);
      KOUT("ERROR the event loop is stuck: %d events, %d turns that did "
           "nothing of them, pb %d", result, slipery_select, pb);
      }
    }
}

void channel_init(void)
{
  int i;
  g_count_eintr = 0;
  g_new_second_arrival_count = 0;
  last_heartbeat = beat_now();
  for (i=0; i<MAX_SELECT_CHANNELS; i++)
    {
    zero_channel(i);
    cidx_2_llid[i] = 0;
    }
  for (i=0; i<CLOWNIX_MAX_CHANNELS; i++)
    llid_2_cidx[i] = 0;
  current_max_channels = 0;
  glob_heartbeat_ms_timeout = HEARTBEAT_DEFAULT_TIMEOUT;
  channel_beat = NULL;
  llid_pool_init();
  clownix_timer_init();
  g_epoll_pid = getpid();
  g_epfd = epoll_create1(EPOLL_CLOEXEC);
  if (g_epfd < 0)
    KOUT("ERROR epoll_create1: %s", strerror(errno));
}


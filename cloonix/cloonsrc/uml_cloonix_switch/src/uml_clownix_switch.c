/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <pwd.h>
#include <dirent.h>
#include <ctype.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <stddef.h>
#include <malloc.h>

#include "io_clownix.h"
#include "points.h"
#include "util_sock.h"
#include "pcap_relay.h"
#include "rpc_clownix.h"
#include "doors_rpc.h"
#include "cfg_store.h"
#include "heartbeat.h"
#include "commun_daemon.h"
#include "event_subscriber.h"
#include "system_callers.h"
#include "pid_clone.h"
#include "automates.h"
#include "lan_to_name.h"
#include "llid_trace.h"
#include "eventfull.h"
#include "slowperiodic.h"
#include "targz.h"
#include "file_read_write.h"
#include "utils_cmd_line_maker.h"
#include "kvm_order.h"
#include "doorways_mngt.h"
#include "gui_server_mngt.h"
#include "doorways_sock.h"
#include "hop_event.h"
#include "cloonix_conf_info.h"
#include "qga_dialog.h"
#include "lan_drv.h"
#include "kvm.h"
#include "msg.h"
#include "snf.h"
#include "nat.h"
#include "tap.h"
#include "phy.h"
#include "a2b.h"
#include "map.h"
#include "sat.h"
#include "lte.h"
#include "bt.h"
#include "c2c.h"
#include "suid_power.h"
#include "cnt.h"
#include "mactopo.h"
#include "box.h"
#include "proxymous.h"
#include "proxybox.h"
#include "ack_pending.h"

static t_topo_clc g_clc;
static t_cloonix_conf_info *g_cloonix_conf_info;
static int g_i_am_inside_cloonix;
static char g_i_am_inside_cloonix_name[MAX_NAME_LEN];
static char g_proxymous_dir[MAX_PATH_LEN];

static int g_uml_cloonix_started;
static int g_cloonix_lock_fd;
static char g_config_path[MAX_PATH_LEN];
static int g_conf_rank;
static int g_running_in_toy;

/* the end of a start that cannot be: whole for who typed it, its first line
   for the syslog */
#define SAY_KOUT(format, a...) \
  do { char said_[3*MAX_PATH_LEN]; \
       snprintf(said_, sizeof(said_), format, ## a); \
       printf("\nERROR %s\n\n", said_); \
       KOUT("ERROR %.*s", (int) strcspn(said_, "\n"), said_); } while (0)

char *get_proxymous_dir(void)
{
  return g_proxymous_dir;
}

static char *lock_path(void)
{
  static char path[MAX_PATH_LEN+16];
  snprintf(path, sizeof(path), "%s/cloonix_lock", g_proxymous_dir);
  return path;
}

t_cloonix_conf_info *get_cloonix_conf_info(void)
{
  return g_cloonix_conf_info;
}

int get_running_in_toy(void)
{
  return g_running_in_toy;
}

int get_uml_cloonix_started(void)
{
  return g_uml_cloonix_started;
}

int get_conf_rank(void)
{
  return g_conf_rank;
}

void cloonix_lock_fd_close(void)
{
  if (g_cloonix_lock_fd)
    close(g_cloonix_lock_fd);
}

static void usage(char *name)
{
  KERR("ERROR usage: %s <config file> <net name>", name);
  exit(-1);
}

static void check_for_another_instance(char *clownlock, int keep_fd)
{
  int fd;
  struct flock lock;
  fd = open (clownlock, O_WRONLY|O_CREAT, S_IRWXU);
  if (fd < 0)
    SAY_KOUT("lock file %s: %s", clownlock, strerror(errno));
  memset (&lock, 0, sizeof(lock));
  lock.l_type = F_WRLCK;
  lock.l_whence = SEEK_SET;
  lock.l_pid = getpid();
  if (fcntl (fd, F_SETLK, &lock) == -1)
    {
    close(fd);
    fd = open (clownlock, O_RDONLY);
    if (fd == -1)
      SAY_KOUT("lock file %s: %s", clownlock, strerror(errno));
    memset (&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    if (fcntl (fd, F_GETLK, &lock))
      {
      lock.l_pid = 0;
      KERR("ERROR fcntl F_GETLK %s: %s", clownlock, strerror(errno));
      }
    SAY_KOUT("cloonix-main-server (pid=%d) already running\nto stop it:\n"
             "cloonix stop %s", lock.l_pid, cfg_get_cloonix_name());
    }
  if (!keep_fd)
   {
    lock.l_type = F_UNLCK;
    fcntl (fd, F_SETLK, &lock);
    close(fd);
    }
  else
    g_cloonix_lock_fd = fd;
}

static void mk_and_tst_work_path(void)
{
  struct stat st;
  char *root = cfg_get_root_work(), *net = cfg_get_cloonix_name();
  if (my_mkdir(root, 0))
    SAY_KOUT("%s cannot be made: %s", root, strerror(errno));
  my_mkdir(cfg_get_bulk(), 1);
  /* Known name in /dev/shm: 0700 and ours, or another user owns the
     sockets. The lock there, before its dirs are reset: a toy of the same
     name shares it. */
  snprintf(g_proxymous_dir, MAX_PATH_LEN-1, "%s_%s", PROXYSHARE_IN, net);
  my_mkdir(g_proxymous_dir, 0);
  if ((stat(g_proxymous_dir, &st)) || (st.st_uid != getuid()))
    SAY_KOUT("%s exists and is not yours", g_proxymous_dir);
  check_for_another_instance(lock_path(), 0);
  mk_mem_dirs(g_proxymous_dir);
  mk_cnt_dir();
  my_mkdir(utils_get_nat_proxy_dir(), 1);
} 

void uml_clownix_switch_error_cb(int llid, int err, int from)
{
  recv_held_drop_llid(llid);
  llid_trace_free(llid, 0, __FUNCTION__);
  doorways_err_cb (llid);
  ack_look_now();
}

static void uml_clownix_switch_rx(int llid, int len, char *buf)
{
  int result;
  if (recv_hold_during_del_all(llid, len, buf))
    return;
  result = doors_io_basic_decoder(llid, len, buf);
  if (result == -1)
    result = doors_json_decoder(llid, len, buf);
  if (result == -1)
    result = rpct_decoder(llid, len, buf);
  /* The ko must leave before the channel: a close here would drop it
     (msg_delete_channel purges the tx chain), so the client closes. */
  if (result == -1)
    {
    KERR("ERROR unknown json message received: %.*s",
         (int) strcspn(buf, "\n"), buf);
    send_status_ko(llid, 0, "unknown message for this server");
    }
  else if (result == DECODE_REFUSED)
    send_status_ko(llid, 0, "a message the server cannot decode");
}

void uml_clownix_switch_rx_cb(int llid, int len, char *buf)
{
  uml_clownix_switch_rx(llid, len, buf);
  ack_look_now();
}

static void connect_from_client_unix(int llid, int llid_new)
{
  llid_trace_alloc(llid_new);
  msg_mngt_set_callbacks (llid_new, uml_clownix_switch_error_cb, 
                                    uml_clownix_switch_rx_cb);
}

static int passwd_is_shipped_default(char *passwd);

/* where to go next, each line ready to paste */
static void say_the_canvas(char *net, int web_port, char *passwd)
{
  if (web_port)
    printf("the canvas, in a browser:\nhttps://127.0.0.1:%d   user %s   "
           "password %s\n\n", web_port, net,
           passwd_is_shipped_default(passwd) ? passwd :
           "its cloonix_passwd in cloonix.cfg");
  printf("a first demo:\ncloonix cli %s demo cloonix/cnt.py\n\n", net);
}

/* the start of the net, each step since the one before, those made beside
   each other since their launch: "net:erase" */
static uint64_t g_step_us;
void net_step(const char *name)
{
  point_note("net", name, point_now() - g_step_us);
}

static void net_step_next(const char *name)
{
  net_step(name);
  g_step_us = point_now();
}

static void everything_is_ready(void)
{
  char points[MAX_PATH_LEN];
  net_step_next("programs");
  printf("\n    %s NOW RUNNING\n\n", cfg_get_cloonix_name());
  say_the_canvas(cfg_get_cloonix_name(), cfg_get_web_port(),
                 g_cloonix_conf_info->passwd);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon %s", strerror(errno));
  net_step_next("daemon");
  snprintf(points, sizeof(points), "%s/" LOG_DIR "/server.points",
           cfg_get_root_work());
  points_start(points);
  gui_server_init(cfg_get_cloonix_name(), cfg_get_root_work(),
                  cfg_get_web_port(), g_cloonix_conf_info->passwd,
                  g_cloonix_conf_info->doors);
  g_uml_cloonix_started = 1;
  KERR("INFO started, version %s, doors port %d, https port %d%s",
       cfg_get_version(), cfg_get_server_port(), cfg_get_web_port(),
       passwd_is_shipped_default(g_cloonix_conf_info->passwd) ?
       ", with the shipped cloonix_passwd" : "");
  proxybox_transmit_write_start_status_file_ready();
}

static void timer_lans_ok(void *data)
{
  if (proxybox_connect_proxy_ok() && lan_drv_ready())
    everything_is_ready();
  else
    clownix_timeout_add(1, timer_lans_ok, NULL, NULL, NULL);
}

static void launching(void)
{
  char *net = cfg_get_cloonix_name();
  g_running_in_toy = pthexec_running_in_toy(NULL);
  printf("\n\n");
  printf("     Version:      %s\n",cfg_get_version());
  printf("     Name:         %s (rank:%d)\n", net, get_conf_rank());
  printf("     Config:       %s\n", g_config_path);
  printf("     Binaries:     %s/cloonfs\n",cfg_get_bin_dir());
  printf("     Work Zone:    %s\n",cfg_get_root_work());
  printf("     Bulk Path:    %s\n",cfg_get_bulk());
  printf("     Share Path:   %s\n", CLOONIX_SHARE_DIR);
  printf("     Sock Dir:     %s\n", g_proxymous_dir);
  printf("     Doors Port:   %d\n",cfg_get_server_port());
  if (cfg_get_web_port())
    printf("     Https Port:   %d\n", cfg_get_web_port());
  else
    printf("     Https Port:   none, this net has no canvas\n");
  printf("\n\n\n");
  msg_init();
  snf_init();
  helper_start_beat();
  map_init();
  c2c_init();
  doorways_first_start();
  suid_power_first_start();
  check_for_another_instance(lock_path(), 1);
  proxymous_init(g_cloonix_conf_info->passwd);
  clownix_timeout_add(1, timer_lans_ok, NULL, NULL, NULL);
}

static t_topo_clc *get_parsed_config(char *name)
{
  t_topo_clc *conf = NULL;
  t_cloonix_conf_info *cloonix_conf;
  struct passwd *pw;
  cloonix_conf = cloonix_cnf_info_get(name, &g_conf_rank);
  if (!cloonix_conf)
    SAY_KOUT("name:%s not in config file", name);
  else if (!net_name_is_sane(name))
    SAY_KOUT("net %s refused: /var/lib/cloonix/%s is its work directory, "
             "erased at its start and stop; rename it in cloonix.cfg",
             name, name);
  else
    {
    conf = &g_clc;
    memset(conf, 0, sizeof(t_topo_clc));
    snprintf(conf->version,MAX_NAME_LEN-1,"%s",cloonix_conf_info_get_version());
    pw = getpwuid(getuid());
    if (pw)
      snprintf(conf->username, MAX_NAME_LEN, "%s", pw->pw_name);
    else
      snprintf(conf->username, MAX_NAME_LEN, "uid%d", getuid());
    snprintf(conf->network, MAX_NAME_LEN, "%s", cloonix_conf->name); 
    conf->network[MAX_NAME_LEN-1] = 0;
    conf->server_port = cloonix_conf->port;
    conf->web_port = cloonix_conf->web_port; 
    strcpy(conf->bin_dir, pthexec_usr_libexec_cloonix());
    g_cloonix_conf_info = cloonix_conf;
    }
  return conf;
}

/* A net killed a second ago still holds the port while it finishes. */
static int wait_port_free(int port, int msecs)
{
  int i, busy = util_port_busy(port);
  if (busy)
    printf("Port: %d is busy, waiting for it\n", port);
  for (i = 0; busy && (i < msecs); i += 25)
    {
    usleep(25000);
    busy = util_port_busy(port);
    }
  if (i > 500)
    KERR("WARNING port %d was %s after %d ms", port,
         busy ? "still in use" : "free", i);
  return busy;
}

/* One server of a net, from its start to its end: a second start would erase
   the directories of the first. The end of one that stops is waited for. */
static void only_one(char *net)
{
  struct sockaddr_un addr;
  int i, len, fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    KOUT("ERROR socket: %s", strerror(errno));
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  /* an abstract name, gone with the process */
  len = snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1,
                 "cloonix_server_%s", net);
  len += 1 + offsetof(struct sockaddr_un, sun_path);
  for (i = 0; bind(fd, (struct sockaddr *) &addr, len); i++)
    {
    if (i == 0)
      printf("%s runs or starts already, waiting for its end\n", net);
    if (i == 400)
      SAY_KOUT("the server of %s runs already", net);
    usleep(25000);
    }
}

int inside_cloonix(char **name)
{
  *name = g_i_am_inside_cloonix_name;
  return g_i_am_inside_cloonix;
}

static int passwd_is_shipped_default(char *passwd)
{
  char shipped[MAX_NAME_LEN + 8];
  snprintf(shipped, sizeof(shipped), "%sclown", cfg_get_cloonix_name());
  return (!strcmp(passwd, shipped));
}

static int check_for_work_dir_inexistance(char *net_name)
{
  FILE *fp;
  char line[MAX_PATH_LEN];
  char cmd[MAX_PATH_LEN];
  struct stat stat_path;
  int child_pid, result = 0;

  memset(cmd, 0, MAX_PATH_LEN);
  snprintf(cmd, MAX_PATH_LEN-1, "%s %s erase_workdir",
           pthexec_cloonfs_suid_power(), net_name);
  fp = pthexec_popen(cmd, &child_pid);
  if (fp == NULL)
    KERR("ERROR popen of %s: %s", cmd, strerror(errno));
  else
    {
    memset(line, 0, MAX_PATH_LEN);
    /* it says something only off the nominal path */
    while (fgets(line, MAX_PATH_LEN-1, fp))
      {
      printf("\n%s", line);
      line[strcspn(line, "\n")] = 0;
      KERR("WARNING suid_power erase_workdir: %s", line);
      }
    pthexec_pclose(fp, child_pid);
    }
  if (stat(cfg_get_root_work(), &stat_path) == 0)
    result = -1;
  return result;
}

/* the programs of that net that run, in one walk of /proc, named when asked */
static int tst_binaries_with_cloonix_name(char *cloonix_name, int say)
{
  char *bin[] = { pthexec_cloonfs_doorways(), pthexec_cloonfs_lan(),
                  pthexec_cloonfs_suid_power() };
  char net[MAX_PATH_LEN], path[MAX_NAME_LEN], line[2*MAX_PATH_LEN], *at;
  struct dirent *ent;
  int i, fd, len, result = 0;
  DIR *dir = opendir("/proc");
  if (!dir)
    KERR("ERROR opendir of /proc: %s", strerror(errno));
  snprintf(net, sizeof(net), "/var/lib/cloonix/%s", cloonix_name);
  while ((dir) && ((ent = readdir(dir)) != NULL))
    {
    if (!isdigit(ent->d_name[0]))
      continue;
    snprintf(path, sizeof(path), "/proc/%.20s/cmdline", ent->d_name);
    /* none left: it ended meanwhile */
    fd = open(path, O_RDONLY | O_CLOEXEC);
    len = (fd >= 0) ? read(fd, line, sizeof(line) - 1) : 0;
    if (fd >= 0)
      close(fd);
    for (i = 0; i < len; i++)
      if (!line[i])
        line[i] = ' ';
    line[(len > 0) ? len : 0] = 0;
    /* its whole name: nemo is not nemo2 */
    at = strstr(line, net);
    if ((!at) || (!strchr(" /", at[strlen(net)])))
      continue;
    for (i = 0; i < 3; i++)
      if (strstr(line, bin[i]))
        {
        if (say)
          KERR("ERROR %s still runs from a previous start", bin[i]);
        result = 1;
        }
    }
  if (dir)
    closedir(dir);
  return result;
}

/* a start typed right after a stop: the last programs of the net end; a
   doorways whose server was killed at its birth, after 10 s */
static int binaries_still_run(char *cloonix_name)
{
  int i;
  for (i = 0; i < 600; i++)
    {
    if (!tst_binaries_with_cloonix_name(cloonix_name, 0))
      return 0;
    if (i == 0)
      printf("The last programs of %s are ending, waiting for them\n",
             cloonix_name);
    usleep(25000);
    }
  return tst_binaries_with_cloonix_name(cloonix_name, 1);
}

static void helper_check_main_binaries(char *bin)
{
  if (!file_exists(bin, X_OK))
    SAY_KOUT("File: \"%s\" not found or not executable", bin);
}

/* a copy of the files or a chown takes the setuid bit away */
static void check_suid_bit(char *bin)
{
  struct stat st;
  if ((getuid() == 0) || stat(bin, &st) ||
      ((st.st_uid == 0) && (st.st_mode & S_ISUID)))
    return;
  SAY_KOUT("%s is not setuid root, no net can start\nto repair it:\n"
           "sudo chown root:root %s\nsudo chmod 4755 %s", bin, bin, bin);
}

static void check_main_binaries(void)
{
  helper_check_main_binaries(pthexec_box_bin());
  helper_check_main_binaries(pthexec_dtach_bin());
  helper_check_main_binaries(pthexec_cloonfs_lan());
  helper_check_main_binaries(pthexec_cloonfs_suid_power());
  helper_check_main_binaries(pthexec_cloonfs_doorways());
  helper_check_main_binaries(pthexec_cloonfs_gui_server());
  check_suid_bit(pthexec_cloonfs_suid_power());
}

int main (int argc, char *argv[])
{
  uint64_t date_us;
  t_topo_clc *conf;
  struct timespec ts;
  int llid;
  /* stdout may be a file: a line at a time, none carried across a fork */
  setvbuf(stdout, NULL, _IOLBF, 0);
  g_step_us = point_now();
  g_uml_cloonix_started = 0;
  g_cloonix_lock_fd = 0;
  umask(0000);
  /* the 20 MB of a list of lines: pages asked for and given back, not a heap
     cleared at each dump commands */
  mallopt(M_MMAP_THRESHOLD, 0x100000);
  util_fd_limit();
  if (clock_gettime(CLOCK_MONOTONIC, &ts))
    KOUT("ERROR clock_gettime: %s", strerror(errno));
  pthexec_init();
  check_main_binaries();
  g_i_am_inside_cloonix = i_am_inside_cloonix(g_i_am_inside_cloonix_name);
  memset(g_proxymous_dir, 0, MAX_PATH_LEN);

  recv_init();
  if (argc != 3)
    usage(argv[0]);
  memset(g_config_path, 0, MAX_PATH_LEN);
  strncpy(g_config_path, argv[1], MAX_PATH_LEN-1);
  if (cloonix_conf_info_init(g_config_path))
    KOUT("ERROR config file %s unreadable", argv[1]);
  conf = get_parsed_config(argv[2]);
  pthexec_set_rank(get_conf_rank());
  cfg_init();
  cfg_set_host_conf(conf);
  /* Before the first KERR: the net of every line comes from here. */
  set_cloonix_name(cfg_get_cloonix_name());
  /* the net of the KERR lines of its children */
  if (setenv("CLOONIX_NET", cfg_get_cloonix_name(), 1))
    KERR("ERROR setenv CLOONIX_NET: %s", strerror(errno));
  lan_init();
  llid_trace_init();
  event_subscriber_init();
  doors_io_basic_json_init(string_tx);
  event_trace_json_init();

  msg_mngt_init(cfg_get_cloonix_name(), IO_MAX_BUF_LEN);
  only_one(cfg_get_cloonix_name());
  if (wait_port_free(conf->server_port, 10000))
    SAY_KOUT("another program has the port %d\nwhich one:\n"
             "sudo ss -ltnp 'sport = :%d'", conf->server_port,
             conf->server_port);
  if (conf->web_port && wait_port_free(conf->web_port, 2000))
    printf("WARNING no canvas until the port %d is free, which program has "
           "it:\nsudo ss -ltnp 'sport = :%d'\n",
           conf->web_port, conf->web_port);
  if (binaries_still_run(cfg_get_cloonix_name()))
    SAY_KOUT("A cloonix binary is running with %s", cfg_get_cloonix_name());
  net_step_next("checks");
  doorways_sock_init(0);
  if (passwd_is_shipped_default(g_cloonix_conf_info->passwd))
    {
    printf("\nWARNING: the password of %s is the one shipped, known to "
           "anyone; to change it, edit %s\n\n", cfg_get_cloonix_name(),
           g_config_path);
    }
  doorways_init(cfg_get_cloonix_name(), cfg_get_root_work(),
                g_cloonix_conf_info->passwd);
  eventfull_init();
  slowperiodic_init();
  targz_init();
  if (check_for_work_dir_inexistance(cfg_get_cloonix_name()))
    SAY_KOUT("%s of the previous start is not erased", cfg_get_root_work());
  net_step_next("erase");
  mk_and_tst_work_path();
  my_mkdir(cfg_get_work(), 1);
  init_heartbeat();
  mactopo_init();
  kvm_order_init();
  qga_dialog_init();
  suid_power_init();
  date_us = cloonix_get_usec();
  srand((int) (date_us & 0xFFFF));
  llid = string_server_unix(utils_get_cloonix_switch_path(),
                            connect_from_client_unix, "main_unix");
  if (llid <= 0)
    SAY_KOUT("no listen on %s", utils_get_cloonix_switch_path());
  llid_trace_alloc(llid);
  launching();
  net_step_next("launch");

  msg_mngt_loop();
  return 0;
}

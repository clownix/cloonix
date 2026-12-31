/* io_check - the openers of lib_io_clownix in one loop: string, sig and
   traffic servers and clients, their refusals, a second watch of one fd.
   Built and run by check_io.sh; exit 0 when every step was seen. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "io_clownix.h"
#include "util_sock.h"

#define MAGIC "\xCA\xFE\xDE\xCA\xCA\xFE\xDE\xCA"

enum {
  s_str_srv, s_str_cli, s_str_rx1, s_str_rx2, s_str_back1, s_str_back2,
  s_sig_srv, s_sig_cli, s_sig_rx, s_sig_back,
  s_traf_srv, s_traf_rx, s_traf_back,
  s_traf_cli, s_unix_rx, s_unix_back,
  s_no_str, s_no_sig, s_no_traf, s_port_taken,
  s_str_end, s_traf_end,
  s_twice_refused, s_twice_rx, s_twice_back, s_twice_said,
  s_last
};
static const char *g_name[s_last] = {
  "string server", "string client", "string rx 1", "string rx 2",
  "string answer 1", "string answer 2",
  "sig server", "sig client", "sig rx", "sig answer",
  "traffic tcp server", "traffic tcp rx", "traffic tcp answer",
  "traffic unix client", "traffic unix rx", "traffic unix answer",
  "string client to nothing refused", "sig client to nothing refused",
  "traffic client to nothing refused", "a port taken is busy",
  "string server told of the end", "traffic server told of the end",
  "second watch of one fd refused", "first watch still reads",
  "first watch still answered", "second watch said in a KERR",
};
static int g_seen[s_last];
static int g_log, g_str_cli, g_sig_cli, g_traf_cli, g_raw_tcp;
static int g_raw_unix, g_port_traf, g_unix_rx_nb;
static char g_dir[60], g_path[5][100];
static int g_traf_srv;

static void seen(int step)
{
  g_seen[step] += 1;
}

static int g_done;
static void read_log(int show)
{
  char b[2048];
  int n;
  while ((n = (int) recv(g_log, b, sizeof(b) - 1, 0)) > 0)
    {
    b[n] = 0;
    if (strstr(b, "raw_twice: fd") && strstr(b, "already has a channel"))
      seen(s_twice_said);
    if (show && strstr(b, "KERR"))
      printf("io_check: stopped, the library said %s", strstr(b, "KERR"));
    }
}

/* a KOUT of the library ends the process: its line shown */
static void at_exit(void)
{
  if (!g_done)
    read_log(1);
}

/* a port the kernel gives, its socket held until both are known */
static int free_port(int *fd)
{
  struct sockaddr_in a;
  socklen_t l = sizeof(a);
  *fd = socket(AF_INET, SOCK_STREAM, 0);
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if ((*fd < 0) || bind(*fd, (struct sockaddr *) &a, sizeof(a)) ||
      getsockname(*fd, (struct sockaddr *) &a, &l))
    {
    printf("io_check: no free port: %s\n", strerror(errno));
    exit(1);
    }
  return ntohs(a.sin_port);
}

static int tcp_to(int port)
{
  struct sockaddr_in a;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if ((fd < 0) || connect(fd, (struct sockaddr *) &a, sizeof(a)))
    {
    printf("io_check: no tcp connection to %d: %s\n", port, strerror(errno));
    exit(1);
    }
  return fd;
}

static void put(int fd, const char *buf, int len)
{
  if (write(fd, buf, len) != len)
    {
    printf("io_check: write: %s\n", strerror(errno));
    exit(1);
    }
}

static void srv_err(int llid, int err, int from)
{
  (void) err; (void) from;
  if (llid == g_traf_srv)
    seen(s_traf_end);
  else
    seen(s_str_end);
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

static void srv_rx(int llid, int len, char *buf)
{
  char rep[100];
  if (!strcmp(buf, "{ping 1}"))
    seen(s_str_rx1);
  else if (!strcmp(buf, "{ping 2}"))
    seen(s_str_rx2);
  snprintf(rep, sizeof(rep), MAGIC "{re %.*s}", len - 2, buf + 1);
  string_tx(llid, strlen(rep) + 1, rep);
}

static void str_conn(int llid, int new)
{
  (void) llid;
  msg_mngt_set_callbacks(new, srv_err, srv_rx);
}

static void cli_err(int llid, int err, int from)
{
  (void) err; (void) from;
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

static void cli_rx(int llid, int len, char *buf)
{
  (void) llid; (void) len;
  if (!strcmp(buf, "{re ping 1}"))
    seen(s_str_back1);
  else if (!strcmp(buf, "{re ping 2}"))
    seen(s_str_back2);
}

static void sig_srv_rx(int llid, int len, char *buf)
{
  if ((len == 9) && !memcmp(buf, "sig hello", 9))
    seen(s_sig_rx);
  proxy_sig_tx(llid, 12, "re sig hello");
}

static void sig_conn(int llid, int new)
{
  (void) llid;
  msg_mngt_set_callbacks(new, srv_err, sig_srv_rx);
}

static void sig_cli_rx(int llid, int len, char *buf)
{
  (void) llid;
  if ((len == 12) && !memcmp(buf, "re sig hello", 12))
    seen(s_sig_back);
}

static void traf_srv_rx(int llid, int len, char *buf)
{
  if ((len == 3) && !memcmp(buf, "abc", 3))
    seen(s_traf_rx);
  proxy_traf_tcp_tx(llid, len, buf);
}

static void traf_conn(int llid, int new)
{
  (void) llid;
  g_traf_srv = new;
  msg_mngt_set_callbacks(new, srv_err, traf_srv_rx);
  channel_rx_local_flow_ctrl(new, 0);
}

static void traf_cli_rx(int llid, int len, char *buf)
{
  (void) llid;
  if ((len == 4) && !memcmp(buf, "back", 4))
    seen(g_unix_rx_nb > 1 ? s_twice_back : s_unix_back);
}

static void raw_err(int llid, int err, int from)
{
  (void) err; (void) from;
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
}

static int raw_rx(int llid, int fd)
{
  char b[200];
  int n = read(fd, b, sizeof(b) - 1);
  if (n > 0)
    {
    b[n] = 0;
    if ((fd == g_raw_tcp) && !strcmp(b, "abc"))
      seen(s_traf_back);
    else if (fd == g_raw_unix)
      {
      g_unix_rx_nb += 1;
      if (!strcmp(b, "xyz"))
        seen(s_unix_rx);
      else if (!strcmp(b, "two"))
        seen(s_twice_rx);
      put(fd, "back", 4);
      }
    }
  else if (n == 0)
    {
    msg_delete_channel(llid);
    close(fd);
    }
  return n > 0 ? n : 0;
}

static void t_go(void *d)
{
  struct sockaddr_un a;
  int listen_fd;
  (void) d;
  if (string_server_unix(g_path[0], str_conn, "io_str") > 0)
    seen(s_str_srv);
  g_str_cli = string_client_unix(g_path[0], cli_err, cli_rx, "io_cli");
  if (g_str_cli > 0)
    {
    seen(s_str_cli);
    string_tx(g_str_cli, 17, MAGIC "{ping 1}");
    string_tx(g_str_cli, 17, MAGIC "{ping 2}");
    }
  if (proxy_sig_server(g_path[1], sig_conn) > 0)
    seen(s_sig_srv);
  g_sig_cli = proxy_sig_client(g_path[1], cli_err, sig_cli_rx);
  if (g_sig_cli > 0)
    {
    seen(s_sig_cli);
    proxy_sig_tx(g_sig_cli, 9, "sig hello");
    }
  if (proxy_traf_tcp_server(g_port_traf, traf_conn) > 0)
    seen(s_traf_srv);
  g_raw_tcp = tcp_to(g_port_traf);
  msg_watch_fd(g_raw_tcp, raw_rx, raw_err, "raw_tcp");
  put(g_raw_tcp, "abc", 3);
  listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
  memset(&a, 0, sizeof(a));
  a.sun_family = AF_UNIX;
  snprintf(a.sun_path, sizeof(a.sun_path), "%s", g_path[2]);
  if ((listen_fd < 0) || bind(listen_fd, (struct sockaddr *) &a, sizeof(a)) ||
      listen(listen_fd, 5))
    {
    printf("io_check: unix listen %s: %s\n", g_path[2], strerror(errno));
    exit(1);
    }
  g_traf_cli = proxy_traf_unix_client(g_path[2], cli_err, traf_cli_rx);
  if (g_traf_cli > 0)
    seen(s_traf_cli);
  g_raw_unix = accept(listen_fd, NULL, NULL);
  close(listen_fd);
  msg_watch_fd(g_raw_unix, raw_rx, raw_err, "raw_unix");
  if (g_traf_cli > 0)
    proxy_traf_unix_tx(g_traf_cli, 3, "xyz");
}

static void t_refuse(void *d)
{
  (void) d;
  if (string_client_unix(g_path[3], cli_err, cli_rx, "io_none") == 0)
    seen(s_no_str);
  if (proxy_sig_client(g_path[3], cli_err, sig_cli_rx) == 0)
    seen(s_no_sig);
  if (proxy_traf_unix_client(g_path[3], cli_err, traf_cli_rx) == 0)
    seen(s_no_traf);
  if (util_port_busy(g_port_traf))
    seen(s_port_taken);
}

static void t_close(void *d)
{
  (void) d;
  msg_delete_channel(g_str_cli);
  shutdown(g_raw_tcp, SHUT_WR);
}

static void t_twice(void *d)
{
  (void) d;
  if (msg_watch_fd(g_raw_unix, raw_rx, raw_err, "raw_twice") == 0)
    seen(s_twice_refused);
  proxy_traf_unix_tx(g_traf_cli, 3, "two");
}

static void t_end(void *d)
{
  int i, bad = 0;
  (void) d;
  read_log(0);
  for (i = 0; i < s_last; i++)
    if (g_seen[i] != 1)
      {
      printf("io_check: %s seen %d times, once expected\n", g_name[i],
             g_seen[i]);
      bad += 1;
      }
  g_done = 1;
  for (i = 0; i < 5; i++)
    unlink(g_path[i]);
  unlink(strcat(g_dir, "/log"));
  *strrchr(g_dir, '/') = 0;
  rmdir(g_dir);
  if (bad)
    exit(1);
  printf("io_check: the %d steps of the io library seen once each\n", s_last);
  exit(0);
}

int main(void)
{
  struct sockaddr_un a;
  int i, fd1;
  snprintf(g_dir, sizeof(g_dir), "/tmp/cloonix_io_check_%d", getpid());
  if (mkdir(g_dir, 0700))
    {
    printf("io_check: mkdir %s: %s\n", g_dir, strerror(errno));
    return 1;
    }
  for (i = 0; i < 5; i++)
    snprintf(g_path[i], sizeof(g_path[i]), "%s/%s", g_dir,
             (const char *[]) {"str", "sig", "traf", "none", "hold"}[i]);
  memset(&a, 0, sizeof(a));
  a.sun_family = AF_UNIX;
  snprintf(a.sun_path, sizeof(a.sun_path), "%s/log", g_dir);
  g_log = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
  if ((g_log < 0) || bind(g_log, (struct sockaddr *) &a, sizeof(a)))
    {
    printf("io_check: log socket: %s\n", strerror(errno));
    return 1;
    }
  setenv("CLOONIX_LOG_SOCKET", a.sun_path, 1);
  atexit(at_exit);
  g_port_traf = free_port(&fd1);
  close(fd1);
  msg_mngt_init("io_check", IO_MAX_BUF_LEN);
  /* the loop wants a channel before it starts */
  string_server_unix(g_path[4], str_conn, "io_hold");
  clownix_timeout_add(5, t_go, NULL, NULL, NULL);
  clownix_timeout_add(40, t_refuse, NULL, NULL, NULL);
  clownix_timeout_add(60, t_close, NULL, NULL, NULL);
  clownix_timeout_add(80, t_twice, NULL, NULL, NULL);
  clownix_timeout_add(120, t_end, NULL, NULL, NULL);
  msg_mngt_loop();
  return 1;
}

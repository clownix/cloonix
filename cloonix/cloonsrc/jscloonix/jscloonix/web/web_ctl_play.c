/* ws /play: two header lines name a demo of the share directory, read here
   from disk and run by proxymous; the rest of the frame, the copy of the
   browser, is not used. One header line for a lab instead, apply, dry, test
   or dump: its bytes, in base64, go to the client of the host and to no
   shell. why, two names or addresses: a ping followed. reach: a ping from
   each machine to each.
   Output as text frames, last "[DONE ok=<n> ko=<n>]". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include "web_common.h"
#include "pthexec.h"

/* Must match DEMO_EXEC_SOCK of proxymous/src/demo_exec.h: the socket
   in the proxyshare directory on which proxymous accepts a demo to run. */
#define DEMO_EXEC_SOCK  "proxymous_demo.sock"

#define PLAY_MAX_SCRIPT (1024 * 1024)

#define HOST_RDBUF      8192

static __thread char g_play_dir[512];
static __thread char g_play_name[256];

/* Runner connections of the demos going on, for play_stop_all. */
#define PLAY_MAX_RUN 64
static int g_run_fd[PLAY_MAX_RUN];
static int g_run_stopped[PLAY_MAX_RUN];
static int g_nb_run;
static pthread_mutex_t g_run_mutex = PTHREAD_MUTEX_INITIALIZER;

static void run_add(int fd)
{
  pthread_mutex_lock(&g_run_mutex);
  if (g_nb_run < PLAY_MAX_RUN)
    {
    g_run_fd[g_nb_run] = fd;
    g_run_stopped[g_nb_run++] = 0;
    }
  else
    KERR("WARNING play: more than %d demos, one cannot be stopped",
         PLAY_MAX_RUN);
  pthread_mutex_unlock(&g_run_mutex);
}

/* Returns 1 if play_stop_all stopped it. */
static int run_del(int fd)
{
  int i, stopped = 0;
  pthread_mutex_lock(&g_run_mutex);
  for (i = 0; i < g_nb_run; i++)
    {
    if (g_run_fd[i] == fd)
      {
      stopped = g_run_stopped[i];
      g_nb_run--;
      g_run_fd[i] = g_run_fd[g_nb_run];
      g_run_stopped[i] = g_run_stopped[g_nb_run];
      break;
      }
    }
  pthread_mutex_unlock(&g_run_mutex);
  return stopped;
}

/* Half-close: the runner kills the demo and answers its E line. */
void play_stop_all(void)
{
  int i, nb;
  pthread_mutex_lock(&g_run_mutex);
  for (i = 0; i < g_nb_run; i++)
    {
    shutdown(g_run_fd[i], SHUT_WR);
    g_run_stopped[i] = 1;
    }
  pthread_mutex_unlock(&g_run_mutex);
  for (i = 0; i < 100; i++)
    {
    pthread_mutex_lock(&g_run_mutex);
    nb = g_nb_run;
    pthread_mutex_unlock(&g_run_mutex);
    if (nb == 0)
      return;
    usleep(100000);
    }
  KERR("WARNING play: %d demo(s) still running 10s after the stop", nb);
}

static void play_send(int fd, const char *s)
{
  ws_send_text(fd, s, (int)strlen(s));
}

static void play_send_output_line(int fd, const char *s)
{
  char *tmp;
  int len;
  len = (int) strlen(s);
  tmp = (char *) malloc(len + 2);
  if (!tmp)
    {
    KERR("ERROR play: no memory for a %d byte output line", len);
    ws_send_text(fd, s, len);
    return;
    }
  memcpy(tmp, s, len);
  tmp[len] = '\n';
  tmp[len+1] = 0;
  ws_send_text(fd, tmp, len + 1);
  free(tmp);
}

static int play_first_is_shebang(char *script)
{
  char *nl;
  int len;
  if ((script[0] != '#') || (script[1] != '!'))
    return 0;
  nl = strchr(script, '\n');
  len = nl ? (int) (nl - script) : (int) strlen(script);
  while ((len > 0) && ((script[len-1] == ' ') || (script[len-1] == '\r')))
    len--;
  if (memchr(script, '/', len))
    return 1;
  return 0;
}

static char *play_take_header(char *script, const char *key, char *out, int sz)
{
  int klen = (int) strlen(key);
  char *nl;
  if (strncmp(script, key, klen))
    return script;
  nl = strchr(script, '\n');
  if (!nl)
    return script;
  *nl = 0;
  snprintf(out, sz, "%s", script + klen);
  *nl = '\n';
  return nl + 1;
}

/* a play refused: the reason to the browser and to the syslog */
static void play_ko(int browser_fd, const char *why)
{
  char msg[MAX_PATH_LEN + 256];
  KERR("WARNING play refused: %s", why);
  snprintf(msg, sizeof(msg), "[KO %s]", why);
  play_send(browser_fd, msg);
  play_send(browser_fd, "[DONE ok=0 ko=1]");
}

/* the demo named by the header lines, its bytes from disk, or NULL said */
static char *play_read(int browser_fd, int *len)
{
  char base[MAX_PATH_LEN], path[MAX_PATH_LEN + 256], why[MAX_PATH_LEN + 200];
  struct stat st;
  char *script;
  int fd;
  if (!web_name_ok(g_play_name) ||
      !safe_subdir(g_play_dir, base, sizeof(base)))
    {
    snprintf(why, sizeof(why), "a demo is played by its name in the share "
             "directory, [%.200s] in [%.200s] is not one", g_play_name,
             g_play_dir);
    play_ko(browser_fd, why);
    return NULL;
    }
  snprintf(path, sizeof(path), "%s/%s", base, g_play_name);
  fd = open(path, O_RDONLY);
  if ((fd < 0) || fstat(fd, &st) || !S_ISREG(st.st_mode) ||
      (st.st_size <= 0) || (st.st_size > PLAY_MAX_SCRIPT))
    {
    snprintf(why, sizeof(why), "the demo %s cannot be played: %s", path,
             (fd < 0) ? strerror(errno) : !S_ISREG(st.st_mode) ?
             "not a file" : "empty or over 1 MB");
    if (fd >= 0)
      close(fd);
    play_ko(browser_fd, why);
    return NULL;
    }
  script = (char *) malloc(st.st_size + 1);
  if (!script)
    KOUT("ERROR play: no memory for %ld bytes", (long) st.st_size);
  *len = (int) read(fd, script, st.st_size);
  close(fd);
  if (*len != (int) st.st_size)
    {
    free(script);
    snprintf(why, sizeof(why), "the demo %s came short", path);
    play_ko(browser_fd, why);
    return NULL;
    }
  script[*len] = 0;
  if (!play_first_is_shebang(script))
    {
    free(script);
    snprintf(why, sizeof(why), "%s is not a demo: a demo is a programme and "
             "starts with a shebang, #!/usr/bin/env python3 for a python one",
             g_play_name);
    play_ko(browser_fd, why);
    return NULL;
    }
  return script;
}

/* the script that gives a lab of the browser to the client, or its tests,
   takes one of demos/labs by its name, or follows a ping; NULL if refused,
   the reason said. The letters of each kind hold nothing that ends the line
   or the text of the script. A test that does not hold, a ping lost, exit 1,
   are answers, no failure of the run */
static char *lab_script(int browser_fd, const char *what, const char *arg,
                        int *len)
{
#define LETTERS "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
#define BASE64 LETTERS "+/=\n"
#define SAID " || [ $? = 1 ]"
#define GIVEN(words) \
        "base64 -d <<_END_ | cloonix cli \"$1\" " words "\n", "\n_END_\n"
#define NB_KINDS 9
  static const char *kind[NB_KINDS][4] = {
    { "apply", BASE64, GIVEN("apply - --test") },
    { "apply --only", BASE64, GIVEN("apply - --only --test") },
    { "dry", BASE64, GIVEN("apply - --dry") },
    { "dry --only", BASE64, GIVEN("apply - --only --dry") },
    { "test", BASE64, GIVEN("test /dev/stdin" SAID) },
    { "why", LETTERS "_.:- ", "cloonix cli \"$1\" why ",
      " --lines" SAID "\n" },
    { "take", LETTERS "_", "cloonix cli \"$1\" apply ", " --only --test\n" },
    { "dump", "", "cloonix cli \"$1\" dump lab - > $0.lab && "
                  "base64 -w 3000 $0.lab\nrc=$?; rm -f $0.lab; exit $rc",
                  "\n" },
    { "reach", "", "cloonix cli \"$1\" dump reach", "\n" } };
  char *script;
  int i, sz = (int) strlen(arg) + 256;
  for (i = 0; (i < NB_KINDS) && strcmp(what, kind[i][0]); i++);
  if ((i == NB_KINDS) || arg[strspn(arg, kind[i][1])] ||
      (!strcmp(what, "why") && ((arg[0] == '-') || strstr(arg, " -"))))
    {
    play_ko(browser_fd, "a lab is asked by apply, dry or test in base64, by "
            "take and its name, or by dump, a ping by why and two names, all "
            "of them by reach");
    return NULL;
    }
  script = (char *) malloc(sz);
  if (!script)
    KOUT("ERROR play: no memory for %d bytes", sz);
  *len = snprintf(script, sz, "#!/bin/sh\n%s%s%s", kind[i][2], arg,
                  kind[i][3]);
  snprintf(g_play_name, sizeof(g_play_name), "%s of a lab", kind[i][0]);
  return script;
}

static int host_runner_connect(void)
{
  struct sockaddr_un addr;
  char path[MAX_PATH_LEN];
  int fd;

  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, MAX_PATH_LEN-1, "%s_%s/%s",
           PROXYSHARE_IN, g_net_name, DEMO_EXEC_SOCK);
  if (strlen(path) >= sizeof(addr.sun_path))
    {
    errno = ENAMETOOLONG;
    return -1;
    }
  fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
  if (connect(fd, (struct sockaddr *) &addr, sizeof(addr)))
    {
    close(fd);
    return -1;
    }
  return fd;
}

static void host_play(int browser_fd, char *script, int len)
{
  char buf[HOST_RDBUF], line[HOST_RDBUF], msg[1200], hdr[256];
  char kline[HOST_RDBUF];
  uint8_t *key = NULL;
  uint64_t klen = 0;
  struct pollfd pfd[2];
  int fd, used = 0, code = -1, done = 0, n, i, start, skipping = 0;
  int op, browser_gone = 0, stopped;

  fd = host_runner_connect();
  snprintf(hdr, sizeof(hdr), "RUN %s %d\n", g_net_name, len);
  if ((fd < 0) || util_write_all(fd, hdr, (int) strlen(hdr)) ||
      util_write_all(fd, script, len))
    {
    snprintf(msg, sizeof(msg), "the host runner of proxymous does not take "
             "the demo: %s", strerror(errno));
    if (fd >= 0)
      close(fd);
    play_ko(browser_fd, msg);
    return;
    }

  snprintf(msg, sizeof(msg), ">>> %s %s (on the host, outside the box)",
           g_play_name, g_net_name);
  play_send(browser_fd, msg);
  run_add(fd);

  while (!done)
    {
    pfd[0].fd = fd;
    pfd[0].events = POLLIN;
    pfd[1].fd = browser_fd;
    pfd[1].events = browser_gone ? 0 : POLLIN;
    if (poll(pfd, 2, -1) < 0)
      {
      if (errno == EINTR)
        continue;
      break;
      }
    if ((!browser_gone) && (pfd[1].revents & (POLLIN | POLLHUP | POLLERR)))
      {
      op = ws_read_frame(browser_fd, &key, &klen);
      if ((op < 0) || (op == 0x8))
        {
        browser_gone = 1;
        shutdown(fd, SHUT_WR);
        }
      else if ((op == 0x1) && (key) && (klen < sizeof(kline) - 4))
        {
        snprintf(kline, sizeof(kline), "K %s\n", (char *) key);
        (void) util_write_all(fd, kline, (int) strlen(kline));
        }
      else if (op == 0x9)
        ws_pong(browser_fd, key, klen);
      if (key)
        {
        free(key);
        key = NULL;
        }
      }
    if (!(pfd[0].revents & (POLLIN | POLLHUP | POLLERR)))
      continue;
    if (used >= (int) sizeof(buf))
      {
      KERR("WARNING play: a line of the demo longer than %d, resynchronising",
           (int) sizeof(buf));
      used = 0;
      skipping = 1;
      }
    n = (int) read(fd, buf + used, sizeof(buf) - used);
    if (n <= 0)
      {
      if ((n < 0) && (errno == EINTR))
        continue;
      break;
      }
    used += n;
    start = 0;
    for (i = 0; i < used; i++)
      {
      if (buf[i] != '\n')
        continue;
      buf[i] = 0;
      if (skipping)
        skipping = 0;                    /* the tail of the broken record */
      else if (!strncmp(buf + start, "O ", 2))
        {
        snprintf(line, sizeof(line), "%s", buf + start + 2);
        play_send_output_line(browser_fd, line);
        }
      else if (!strncmp(buf + start, "E ", 2))
        {
        code = atoi(buf + start + 2);
        done = 1;
        }
      start = i + 1;
      }
    if (start > 0)
      {
      if (start < used)
        memmove(buf, buf + start, used - start);
      used -= start;
      }
    }
  stopped = run_del(fd) || browser_gone;
  close(fd);
  if (stopped)
    {
    play_send(browser_fd, "[KO stopped, everything deleted]");
    play_send(browser_fd, "[DONE ok=0 ko=1]");
    }
  else if (code == 0)
    play_send(browser_fd, "[DONE ok=1 ko=0]");
  else if (code < 0)
    play_ko(browser_fd, "the host runner stopped without a result");
  else
    {
    /* the runner said it with the last lines of the demo */
    snprintf(msg, sizeof(msg), "[KO it exited with %d%s]", code,
             (code == 127) ? ": a program it calls is not on the host, "
                             "where it runs" : "");
    play_send(browser_fd, msg);
    play_send(browser_fd, "[DONE ok=0 ko=1]");
    }
}

void handle_play_ws(int browser_fd, const char *full_hdr)
{
  uint8_t *payload = NULL;
  uint64_t plen = 0;
  char *script, *rest, lab[16] = "";
  int op, len;

  if (ws_handshake(browser_fd, full_hdr))
    {
    KERR("ERROR play: websocket handshake failed");
    return;
    }
  ws_bound(browser_fd);
  for (;;)
    {
    op = ws_read_frame(browser_fd, &payload, &plen);
    if ((op < 0) || (op == 0x8))
      {
      if (payload)
        free(payload);
      return;
      }
    if (op == 0x9)
      ws_pong(browser_fd, payload, plen);
    else if (op == 0x1)
      break;
    if (payload)
      {
      free(payload);
      payload = NULL;
      }
    }
  g_play_dir[0] = 0;
  g_play_name[0] = 0;
  rest = payload ? (char *) payload : "";
  rest = play_take_header(rest, "#!cloonix-play-dir ", g_play_dir,
                          sizeof(g_play_dir));
  rest = play_take_header(rest, "#!cloonix-play-name ", g_play_name,
                          sizeof(g_play_name));
  rest = play_take_header(rest, "#!cloonix-play-lab ", lab, sizeof(lab));
  script = lab[0] ? lab_script(browser_fd, lab, rest, &len) :
                    play_read(browser_fd, &len);
  if (payload)
    free(payload);
  if (script)
    {
    host_play(browser_fd, script, len);
    free(script);
    }
}

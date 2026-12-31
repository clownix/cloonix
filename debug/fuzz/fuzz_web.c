/* the gui server: a request of a browser that has the password, its header
   or its body any bytes, the message it makes for the server; a message of
   the server into the json of the canvas; the frames of a websocket. The
   first byte says which. */
/* build: -ICLOONSRC/jscloonix/jscloonix -lutil -lpthread */
#define _GNU_SOURCE
#include <pthread.h>
#define pthread_detach(thread) ((void) (thread))
#define main gui_main
#include "cloonix_gui_server.c"
#undef main

static const char *g_route[] = {"add-vm", "add-cnt", "add-lan", "del-lan",
  "add-tap", "add-nat", "add-phy", "add-a2b", "add-bt", "add-sat", "add-lte",
  "add-nr", "cnf-sat", "cnf-lte", "cnf-map", "position", "note", "poseth",
  "cnf-a2b-profile", "cnf-a2b", "cnf-setting", "add-c2c", "del-node",
  "reboot-vm", "save-vm", "add-edge", "del-edge", "snf", "link",
  "wireshark-start", "topo"};
#define NB_ROUTE (int)(sizeof(g_route) / sizeof(g_route[0]))
#define AUTH "Authorization: Basic bmVtbzpwdw==\r\n"

static void stub_tx(int llid, int len, char *buf)
{
  volatile char c = 0;
  (void) llid;
  for (int i = 0; i < len; i++)
    c ^= buf[i];
}

static int fed(const char *head, const uint8_t *data, size_t size)
{
  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv))
    abort();
  if (head && (write(sv[0], head, strlen(head)) < 0))
    abort();
  if (size && (send(sv[0], data, size, MSG_DONTWAIT) < 0))
    size = 0;
  shutdown(sv[0], SHUT_WR);
  /* what is answered is read by nobody: never more than the socket holds */
  fcntl(sv[1], F_SETFL, O_NONBLOCK);
  close(sv[0]);
  return sv[1];
}

static void request(const char *head, const uint8_t *data, size_t size)
{
  conn_t *c = (conn_t *) malloc(sizeof(conn_t));
  c->fd = fed(head, data, size);
  handle_conn(c);
  job_rx(1, g_job_pipe[0]);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static int init;
  char head[512], *buf;
  if (!init)
    {
    init = 1;
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_net_name, MAX_NAME_LEN, "nemo");
    pthexec_init();
    snprintf(g_auth_user, sizeof(g_auth_user), "nemo");
    snprintf(g_auth_pass, sizeof(g_auth_pass), "pw");
    msg_mngt_init("fuzz", IO_MAX_BUF_LEN);
    doors_io_basic_json_init(stub_tx);
    job_init();
    g_topo_llid = 1;
    }
  if ((size < 2) || (size > 60000))
    return 0;
  switch (data[0] % 4)
    {
    case 0:
      snprintf(head, sizeof(head), "POST /ctl/%s HTTP/1.1\r\n" AUTH
               "Content-Length: %d\r\n\r\n", g_route[data[1] % NB_ROUTE],
               (int) size - 2);
      request(head, data + 2, size - 2);
      break;
    case 1:
      request("GET /files/", data + 1, size - 1);
      request("GET /x HTTP/1.1\r\n" AUTH, data + 1, size - 1);
      break;
    case 2:
      buf = (char *) malloc(size);
      memcpy(buf, data + 1, size - 1);
      buf[size - 1] = 0;
      g_msg_len = 0;
      topo_msg_rx(1, (int) size - 1, buf);
      free(buf);
      break;
    default:
      {
      int fd = fed(NULL, data + 1, size - 1), n = 0;
      uint8_t *pl;
      uint64_t plen;
      while ((n++ < 64) && (ws_read_frame(fd, &pl, &plen) >= 0))
        free(pl);
      close(fd);
      }
    }
  return 0;
}

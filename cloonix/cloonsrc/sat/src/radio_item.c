/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <math.h>
#include <unistd.h>
#include <sys/stat.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "intf_flags.h"
#include "tap_big.h"
#include "radio_beat.h"
#include "pcap_fan.h"
#include "flow_stat.h"
#include "radio_item.h"

static char g_net[MAX_NAME_LEN];
static char g_root[MAX_PATH_LEN];
static char g_name[MAX_NAME_LEN];
static t_tap *g_tap;
static int g_nb_tap;

char *get_item_name(void)
{
  return g_name;
}

static void *not_null(void *p)
{
  if (!p)
    KOUT("ERROR %s %s: out of memory", get_item_kind(), get_item_name());
  return p;
}

int ko(char *why, int len, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(why, len, fmt, ap);
  va_end(ap);
  return -1;
}

void *item_alloc(size_t len)
{
  return not_null(calloc(1, len));
}

void *item_more(void *p, size_t len)
{
  return not_null(realloc(p, len));
}

char *item_dup(const char *text)
{
  return (char *) not_null(strdup(text));
}

char *item_path(const char *fmt)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), fmt, g_root, g_name);
  return path;
}

/* the frames of a tick, kept until their join is written */
static uint8_t g_out[TAP_JOIN_MAX][TAP_FIRST + TAP_FRAME_MAX];
static t_join g_join;
static int g_held, g_in_tick;

static void out_flush(void)
{
  tap_join_flush(&g_join);
  g_held = 0;
}

void item_tx(int side, uint8_t *d, int len)
{
  const char *was;
  uint8_t *f;
  if ((side < 0) || (side >= g_nb_tap))
    KOUT("ERROR %s %s: a frame to side %d", get_item_kind(), get_item_name(),
         side);
  if (len > TAP_FRAME_MAX)
    {
    tap_failed(&(g_tap[side]), EMSGSIZE);
    return;
    }
  was = part("output");
  radio_beat_out();
  if (g_join.tap != &(g_tap[side]))
    out_flush();
  g_join.tap = &(g_tap[side]);
  f = g_out[g_held++] + TAP_FIRST;
  memcpy(f, d, len);
  tap_join_tx(&g_join, NULL, f, len);
  if ((!g_in_tick) || (g_held == TAP_JOIN_MAX))
    out_flush();
  part(was);
}

static int side_of_fd(int fd)
{
  int i;
  for (i = 0; i < g_nb_tap; i++)
    if (g_tap[i].fd == fd)
      return i;
  KOUT("ERROR %s %s: fd %d of no side", get_item_kind(), get_item_name(), fd);
  return -1;
}

static int rx_cb(int llid, int fd)
{
  static uint8_t buf[TAP_FIRST + TAP_BIG_MAX];
  struct virtio_net_hdr h;
  int i, len, side = side_of_fd(fd);
  (void) llid;
  flow_turn();
  for (i = 0; i < TAP_BURST; i++)
    {
    len = tap_rx_big(&(g_tap[side]), &h, buf + TAP_FIRST, TAP_FRAME_MAX);
    if (len == 0)
      break;
    radio_beat_in();
    g_radio_item.rx(side, buf + TAP_FIRST, len);
    }
  flow_step(step_wait);
  return i;
}

static int plug_cb(int llid, int fd)
{
  int i;
  (void) llid;
  for (i = 0; i < g_nb_tap; i++)
    if ((g_tap[i].plug_fd == fd) && tap_plugged(&(g_tap[i])))
      g_radio_item.plugged(i);
  return 1;
}

static void plug_err(int llid, int err, int from)
{
  (void) from;
  KERR("WARNING %s %s: put on a lan, it will not tell its address: llid %d, "
       "%s", get_item_kind(), get_item_name(), llid, strerror(err));
}

/* the longest queue of packets and of a hop, since the last line */
static int g_pq_most, g_dq_most;

static void counts(char *buf, int len)
{
  point_note("queue", "packets", g_pq_most);
  point_note("queue", "hop", g_dq_most);
  g_pq_most = g_dq_most = 0;
  g_radio_item.counts(buf, len);
}

/* a turn with no read */
static void beat(void)
{
  flow_turn();
  flow_step(step_work);
  g_in_tick = 1;
  g_radio_item.tick();
  g_in_tick = 0;
  part("output");
  out_flush();
  part("tick");
  flow_step(step_wait);
}

void rpct_recv_pid_req(int llid, int tid, char *name, int num)
{
  ctrl_link_pid_req(llid, tid, name, num);
}

void rpct_recv_kil_req(int llid, int tid)
{
  (void) llid;
  (void) tid;
  sky_off();
  ctrl_link_stop();
}

void rpct_recv_poldiag_msg(int llid, int tid, char *line)
{
  (void) llid;
  (void) tid;
  KERR("ERROR %s %s: a poldiag it does not know: %.200s", get_item_kind(),
       get_item_name(), line);
}

/* a2b_param_config <llid> <tid> <name> <word> <show | show events |
   settings>; <word>_sky_on <socket>, <word>_sky_off: the capture */
int item_diag(char *line, char *resp, int len)
{
  const char *w = g_radio_item.word;
  char why[MAX_PATH_LEN], name[MAX_NAME_LEN], kind[MAX_NAME_LEN];
  char *name0 = get_item_name(), *sky = line + strlen(w);
  int llid, tid, n = 0, m, ev;
  memset(why, 0, MAX_PATH_LEN);
  if (!strcmp(line, "a2b_suidroot"))
    snprintf(resp, len, "a2b_suidroot_ok %s", name0);
  else if ((sscanf(line, "a2b_param_config %d %d %63s %63s %n", &llid, &tid,
                   name, kind, &n) == 4) && n && (!strcmp(kind, w)))
    {
    ev = g_radio_item.events && (!strcmp(line + n, "show events"));
    if (ev || (!strcmp(line + n, "show")))
      {
      m = snprintf(resp, len, "a2b_param_config_ok %d %d %s ", llid, tid,
                   name);
      if (ev)
        g_radio_item.events(resp + m, len - m);
      else
        g_radio_item.show(resp + m, len - m);
      }
    else if (!g_radio_item.cnf(line + n, why, MAX_PATH_LEN - 1))
      snprintf(resp, len, "a2b_param_config_ok %d %d %s", llid, tid, name);
    else
      {
      KERR("WARNING %s %s: cnf refused, %s", get_item_kind(), name0, why);
      snprintf(resp, len, "a2b_param_config_ko %d %d %s %s", llid, tid, name,
               why);
      }
    }
  else if ((!strncmp(line, w, strlen(w))) && (!strncmp(sky, "_sky_on ", 8)))
    {
    if (sky_on(sky + 8, why, MAX_PATH_LEN - 1))
      {
      KERR("WARNING %s %s: its capture did not start, %s", get_item_kind(),
           name0, why);
      snprintf(resp, len, "%s_sky_ko %s %s", w, name0, why);
      }
    else
      snprintf(resp, len, "%s_sky_ok %s on=1", w, name0);
    }
  else if ((!strncmp(line, w, strlen(w))) && (!strcmp(sky, "_sky_off")))
    {
    sky_off();
    snprintf(resp, len, "%s_sky_ok %s on=0", w, name0);
    }
  else
    {
    KERR("ERROR %s %s: a sigdiag it does not know: %.200s", get_item_kind(),
         name0, line);
    return -1;
    }
  return 0;
}

void rpct_recv_sigdiag_msg(int llid, int tid, char *line)
{
  static char resp[ITEM_RESP_LEN];
  if (llid != ctrl_link_llid())
    KERR("ERROR %s %s: a sigdiag on llid %d, its control link is %d",
         get_item_kind(), get_item_name(), llid, ctrl_link_llid());
  if (g_radio_item.tick)
    radio_beat_in();
  if (!item_diag(line, resp, sizeof(resp)))
    rpct_send_sigdiag_msg(llid, tid, resp);
}

static char *netns(void)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "%s%s_%s", PATH_NAMESPACE, BASE_NAMESPACE,
           g_net);
  return path;
}

void item_gate(int side)
{
  tap_plug_open(&(g_tap[side]), netns());
}

void item_open(char **argv, int nb_tap)
{
  char who[2 * MAX_NAME_LEN];
  int i;
  umask(0000);
  if (!name_is_sane(argv[0]))
    KOUT("ERROR refused net name");
  if (!path_is_sane(argv[1]))
    KOUT("ERROR refused root path");
  if (!name_is_sane(argv[2]))
    KOUT("ERROR refused %s name", get_item_kind());
  for (i = 0; i < nb_tap; i++)
    if (!name_is_sane(argv[3 + i]))
      KOUT("ERROR refused vhost name");
  snprintf(g_net, sizeof(g_net), "%s", argv[0]);
  snprintf(g_root, sizeof(g_root), "%s", argv[1]);
  snprintf(g_name, sizeof(g_name), "%s", argv[2]);
  set_cloonix_name(g_net);
  snprintf(who, sizeof(who), "%s %s", get_item_kind(), g_name);
  g_tap = item_alloc((nb_tap + 1) * sizeof(t_tap));
  g_nb_tap = nb_tap;
  for (i = 0; i < nb_tap; i++)
    tap_open_frames(&(g_tap[i]), netns(), argv[3 + i], who);
  msg_mngt_init((char *) g_radio_item.word, g_radio_item.tap_buf);
  msg_mngt_heartbeat_ms_set(1);
}

void item_serve(const char *path)
{
  char own[MAX_PATH_LEN];
  int i;
  snprintf(own, sizeof(own), "%s", path);
  for (i = 0; i < g_nb_tap; i++)
    {
    tap_watch(&(g_tap[i]), rx_cb);
    if (g_tap[i].plug_fd > 0)
      msg_watch_fd(g_tap[i].plug_fd, plug_cb, plug_err, "plug");
    }
  if (g_radio_item.tick)
    radio_beat_start(beat);
  ctrl_link_init(g_net, get_item_kind(), g_name, type_hop_a2b,
                 item_path("%s/" A2B_DIR "/c%s"));
  ctrl_link_add_path(own);
  if (g_radio_item.listen)
    g_radio_item.listen(own);
  if (msg_mngt_daemon())
    KOUT("ERROR daemon %s", strerror(errno));
  flow_thread(get_item_kind(), -1);
  flow_stat_start(item_path("%s/" A2B_DIR "/%s.stats"),
                  g_radio_item.counts ? counts : NULL);
  cloonix_drop_root();
  cloonix_set_pid(getpid());
  msg_mngt_loop();
}

static t_pcap_fan g_sky;

static t_pcap_fan *sky(void)
{
  char label[2 * MAX_NAME_LEN];
  if (!g_sky.label[0])
    {
    snprintf(label, sizeof(label), "%s %s", get_item_kind(), get_item_name());
    pcap_fan_init(&g_sky, label);
    }
  return &g_sky;
}

int sky_on(char *path, char *why, int len)
{
  return pcap_fan_on(sky(), path, g_radio_item.linktype(), g_radio_item.now(),
                     why, len);
}

void sky_off(void)
{
  pcap_fan_off(&g_sky);
}

int sky_is_on(void)
{
  return g_sky.on;
}

int sky_takes(void)
{
  return pcap_fan_takes(&g_sky);
}

void sky_put(uint8_t *h, int hlen, uint8_t *d, int dlen)
{
  const char *was = part("capture");
  pcap_fan_put(&g_sky, g_radio_item.now(), h, hlen, d, dlen);
  part(was);
}

void sky_flush(void)
{
  pcap_fan_flush(&g_sky);
}

int centi(double db)
{
  if (isnan(db))
    return 0x8000;
  return ((int) lround(fmax(-327, fmin(327, db)) * 100.0)) & 0xFFFF;
}

double lin(double db)
{
  return pow(10.0, db / 10.0);
}

double db_of(double l)
{
  return (l > 0) ? 10.0 * log10(l) : -300.0;
}

t_pk *pk_new(uint8_t *d, int len)
{
  t_pk *pk;
  if ((len < 0) || (len > 65535))
    KOUT("ERROR %s %s: a packet of %d bytes", get_item_kind(),
         get_item_name(), len);
  pk = item_alloc(sizeof(t_pk) + len);
  pk->len = len;
  if (len)
    memcpy(pk->d, d, len);
  return pk;
}

int pq_put(t_pq *q, t_pk *pk)
{
  if (q->nb >= q->max)
    {
    q->drops += 1;
    return -1;
    }
  pk->next = NULL;
  if (q->tail)
    q->tail->next = pk;
  else
    q->head = pk;
  q->tail = pk;
  q->nb += 1;
  if (q->nb > g_pq_most)
    g_pq_most = q->nb;
  q->bytes += pk->len;
  q->arrived_bits += pk->len * 8;
  return 0;
}

t_pk *pq_get(t_pq *q)
{
  t_pk *pk = q->head;
  if (pk)
    {
    q->head = pk->next;
    if (!q->head)
      q->tail = NULL;
    q->nb -= 1;
    q->bytes -= pk->len;
    pk->next = NULL;
    }
  return pk;
}

void pq_flush(t_pq *q)
{
  t_pk *pk;
  while ((pk = pq_get(q)) != NULL)
    free(pk);
}

/* never before the one ahead: the order kept when a delay shrinks */
int dq_put(t_dq *q, void *e, uint64_t due)
{
  t_due *it = (t_due *) e;
  if (q->nb >= DQ_MAX)
    return -1;
  if (due < q->last)
    due = q->last;
  it->due = q->last = due;
  it->next = NULL;
  if (q->tail)
    q->tail->next = it;
  else
    q->head = it;
  q->tail = it;
  q->nb += 1;
  if (q->nb > g_dq_most)
    g_dq_most = q->nb;
  return 0;
}

void *dq_due(t_dq *q, uint64_t now)
{
  t_due *it = q->head;
  if ((!it) || (it->due > now))
    return NULL;
  q->head = it->next;
  if (!q->head)
    q->tail = NULL;
  q->nb -= 1;
  it->next = NULL;
  return it;
}

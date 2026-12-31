/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/un.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <errno.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "doors_rpc.h"
#include "llid_traffic.h"
#include "rx_pktbuf.h"
#include "llid_backdoor.h"
#include "doorways.h"
#include "kvmwifi.h"
#include "kvmbt.h"

enum
{
  ping_no_state = 0,
  ping_ok,
  ping_ko,
};

/* A delete tells suid_power to stop the guest and doorways to forget it, so
   the backdoor may close first; the switch frees a guest whose process died
   once its eths are released, seconds on a loaded host. A close is said
   only of a guest still known this long after it. */
#define BACKDOOR_CLOSE_GRACE_MS 10000

static void action_bvm_connect_backdoor(t_backdoor_vm *bvm);
static t_backdoor_vm *g_llid_backdoor[CLOWNIX_MAX_CHANNELS];
static t_backdoor_vm *g_head;

t_backdoor_vm *llid_backdoor_get_first(void)
{
  return g_head;
}

t_backdoor_vm *llid_backdoor_get_bvm(char *name)
{
  t_backdoor_vm *bvm = g_head;
  while (bvm && (strcmp(bvm->name, name)))
    bvm = bvm->next;
  return bvm;
}

static int linked(t_backdoor_vm *bvm)
{
  return (bvm->backdoor_llid && msg_exist_channel(bvm->backdoor_llid));
}

void llid_backdoor_tx(t_backdoor_vm *bvm, int dido_llid, int type, int val,
                      const void *data, int len)
{
  static char buf[MAX_A2D_LEN];
  char *payload;
  int head = sock_header_get_size();
  if (len > MAX_A2D_LEN - head)
    KOUT("ERROR %s: %d bytes for its agent, %d at most", bvm->name, len,
         MAX_A2D_LEN - head);
  if ((!bvm->cloonix_up_and_running) || (!linked(bvm)))
    return;
  sock_header_set_info(buf, dido_llid, 0, 0, type, val, len, &payload);
  memcpy(payload, data, len);
  watch_tx(bvm->backdoor_llid, head + len, buf);
}

void llid_backdoor_tx_gps_to_agent(char *name, char *txt)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  if (bvm && txt[0])
    llid_backdoor_tx(bvm, 0, header_type_ctrl, header_val_gps, txt,
                     strlen(txt) + 1);
}

static void tell_switch(t_backdoor_vm *bvm, char *evt)
{
  doors_send_event(get_doorways_llid(), 0, bvm->name, evt);
}

static void backdoor_closed(t_backdoor_vm *bvm, char *how)
{
  if (bvm->closed_ms == 0)
    {
    bvm->closed_ms = cloonix_get_msec();
    snprintf(bvm->closed_how, MAX_NAME_LEN, "%s", how);
    }
}

/* its sessions first, their agent told while it can be */
static void link_end(t_backdoor_vm *bvm)
{
  llid_traf_end_of(bvm);
  if (!bvm->backdoor_llid)
    return;
  if (msg_exist_channel(bvm->backdoor_llid))
    msg_delete_channel(bvm->backdoor_llid);
  g_llid_backdoor[bvm->backdoor_llid] = NULL;
  bvm->backdoor_llid = 0;
}

/* A KERR line of the agent, for the syslog of the net: control bytes
   replaced, cut at GUEST_KERR_MAX, KERR_BURST lines per window per guest. */
#define GUEST_KERR_MAX 400
static void guest_kerr(t_backdoor_vm *bvm, int len, char *payload)
{
  char evt[GUEST_KERR_MAX + 128], note[64];
  int i, n = strlen(AGENT_KERR);
  unsigned char c;
  if (!kerr_gate(&(bvm->kerr_gate), note, sizeof(note)))
    return;
  memcpy(evt, AGENT_KERR, n);
  for (i = 0; (i < len) && (i < GUEST_KERR_MAX) && payload[i]; i++)
    {
    c = (unsigned char) payload[i];
    evt[n + i] = ((c < 0x20) || (c == 0x7f)) ? '?' : c;
    }
  if (i == 0)
    evt[n + i++] = '-';
  evt[n + i] = 0;
  strncat(evt, note, sizeof(evt) - strlen(evt) - 1);
  tell_switch(bvm, evt);
}

/* cs between two looks at the agent of a container just started; one is born
   in 20 ms: tried at each beat first */
#define QUICK_BEAT 5
#define QUICK_MS 10000
#define BORN_MS 500

static int quick(t_backdoor_vm *bvm)
{
  return ((bvm->quick_ms) && (bvm->ping_status != ping_ok) &&
          (cloonix_get_msec() - bvm->quick_ms < QUICK_MS));
}

/* one just born, late on a loaded host, answers a ping before the last */
static void rx_ping(t_backdoor_vm *bvm, char *payload)
{
  int id;
  if (sscanf(payload, LAPING, &id) != 1)
    KERR("ERROR %s: a ping answer it cannot read: %.100s", bvm->name,
         payload);
  else if ((id == bvm->ping_id) || quick(bvm))
    {
    if (bvm->ping_status != ping_ok)
      {
      bvm->ping_status = ping_ok;
      bvm->ko_rounds = 0;
      KTRC("%s: the agent answered ping %d, it is alive", bvm->name, id);
      tell_switch(bvm, PING_OK);
      }
    kvmwifi_agent_alive(bvm);
    kvmbt_agent_alive(bvm);
    }
}

static void rx_ctrl(t_backdoor_vm *bvm, int val, char *payload)
{
  char evt[512];
  if (val == header_val_ping)
    rx_ping(bvm, payload);
  else if (val == header_val_gps_from)
    {
    snprintf(evt, sizeof(evt), "%s%.400s", GPS_FROM, payload);
    tell_switch(bvm, evt);
    }
  else
    KERR("ERROR %s: a message of its agent of val %d unknown, dropped",
         bvm->name, val);
}

static void backdoor_frame(void *ctx, t_rx_pktbuf *rp)
{
  t_backdoor_vm *bvm = (t_backdoor_vm *) ctx;
  int type = rp->type, val = rp->val, len = rp->paylen;
  char *payload = rp->payload;
  bvm->ping_agent_rx += 1;
  if (rp->dido_llid || rp->vwifi_cid)
    {
    if (type == header_type_ctrl)
      KERR("ERROR %s: a ctrl message of val %d on byte pipe %d, dropped",
           bvm->name, val, rp->dido_llid);
    else
      llid_traf_tx_to_client(bvm, rp->dido_llid, len, type, val, payload);
    }
  else if (type == header_type_ctrl)
    rx_ctrl(bvm, val, payload);
  else if (type == header_type_wifi_ctrl)
    kvmwifi_rx_ctrl(bvm, val, len, payload);
  else if (type == header_type_wifi_frame)
    kvmwifi_rx_frame(bvm, len, payload);
  else if (type == header_type_bt_ctrl)
    kvmbt_rx_ctrl(bvm, val, len, payload);
  else if (type == header_type_bt_frame)
    kvmbt_rx_frame(bvm, len, payload);
  else if (type == header_type_kerr)
    guest_kerr(bvm, len, payload);
  else
    KERR("ERROR %s sent a frame of type %d that nothing handles", bvm->name,
         type);
}

static void backdoor_desync(void *ctx)
{
  t_backdoor_vm *bvm = (t_backdoor_vm *) ctx;
  bvm->ping_status = ping_ko;
  tell_switch(bvm, PING_KO);
  KERR("ERROR guest %s: backdoor out of sync, ping lost", bvm->name);
  llid_backdoor_cloonix_down_and_not_running(bvm->name);
}

static void timer_del(long long *abeat, int *ref)
{
  if (*abeat)
    clownix_timeout_del(*abeat, *ref, __FILE__, __LINE__);
  *abeat = 0;
  *ref = 0;
}

static void timer_connect(void *data)
{
  t_backdoor_vm *bvm = (t_backdoor_vm *) data;
  bvm->connect_abs_beat_timer = 0;
  bvm->connect_ref_timer = 0;
  action_bvm_connect_backdoor(bvm);
}

/* each second, each 10 s past CONNECT_MANY tries */
#define CONNECT_MANY 120
static void connect_again(t_backdoor_vm *bvm)
{
  int beat = (bvm->connect_count < CONNECT_MANY) ? 100 : 1000;
  if (quick(bvm))
    beat = (cloonix_get_msec() - bvm->quick_ms < BORN_MS) ? 1 : QUICK_BEAT;
  timer_del(&(bvm->connect_abs_beat_timer), &(bvm->connect_ref_timer));
  if ((!quick(bvm)) && (++(bvm->connect_count) == CONNECT_MANY))
    KERR("WARNING %s: nothing listens on its backdoor %s after %d tries",
         bvm->name, bvm->backdoor, CONNECT_MANY);
  clownix_timeout_add(beat, timer_connect, (void *) bvm,
                      &(bvm->connect_abs_beat_timer),
                      &(bvm->connect_ref_timer));
}

/* the agent restarts on the same socket: tried again */
static void link_down(t_backdoor_vm *bvm)
{
  bvm->cloonix_up_and_running = 0;
  kvmwifi_agent_down(bvm);
  kvmbt_agent_down(bvm);
  link_end(bvm);
  bvm->connect_count = 0;
  connect_again(bvm);
}

void llid_backdoor_cloonix_down_and_not_running(char *name)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  if (bvm)
    link_down(bvm);
  else
    KERR("ERROR %s: down and not running, but no guest of that name here",
         name);
}

static void vm_err_cb(int llid, int err, int from)
{
  t_backdoor_vm *bvm = g_llid_backdoor[llid];
  char how[MAX_NAME_LEN];
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (!bvm)
    {
    KERR("WARNING backdoor channel llid %d closed (err=%d from=%d), no vm holds it",
         llid, err, from);
    return;
    }
  if ((err == ECONNRESET) || (err == EPIPE))
    snprintf(how, MAX_NAME_LEN, "reset, data was in flight");
  else
    snprintf(how, MAX_NAME_LEN, "llid %d err=%d from=%d", llid, err, from);
  backdoor_closed(bvm, how);
  link_down(bvm);
}

/* what an agent says, or its end, may come before the server said that it
   runs */
static int vm_rx_cb(int llid, int fd)
{
  char buf[MAX_A2D_LEN];
  t_backdoor_vm *bvm = g_llid_backdoor[llid];
  int len;
  if (!bvm)
    {
    KERR("ERROR data on backdoor llid %d, which has no guest, closed", llid);
    if (msg_exist_channel(llid))
      msg_delete_channel(llid);
    return 0;
    }
  len = read(fd, buf, MAX_A2D_LEN);
  if (len > 0)
    {
    rx_pktbuf_feed(&(bvm->rx_pktbuf), len, buf, bvm, backdoor_frame,
                   backdoor_desync);
    return len;
    }
  if ((len < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    return 0;
  if (len == 0)
    backdoor_closed(bvm, "end of stream");
  else if (errno == ECONNRESET)
    backdoor_closed(bvm, "reset, data was in flight");
  else
    KERR("ERROR %s: reading its backdoor failed: %s", bvm->name,
         strerror(errno));
  link_down(bvm);
  return 0;
}

static void ping_agent(t_backdoor_vm *bvm)
{
  char txt[MAX_NAME_LEN];
  int len;
  if (quick(bvm) || (bvm->last_ping_agent_rx != bvm->ping_agent_rx))
    bvm->fail_ping_agent_rx = 0;
  else
    bvm->fail_ping_agent_rx += 1;
  if (bvm->fail_ping_agent_rx > 30)
    {
    bvm->ko_rounds += 1;
    if (cloonix_get_msec() - bvm->reboot_ms < REBOOT_QUIET_MS)
      KTRC("%s: the agent is silent after the reboot asked for", bvm->name);
    else if (!(bvm->ko_rounds & (bvm->ko_rounds - 1)))
      KERR("WARNING %s: %d pings sent to the agent, none answered, round "
           "%d of its silence (told at 1, 2, 4, 8...)", bvm->name,
           bvm->ping_id, bvm->ko_rounds);
    bvm->fail_ping_agent_rx = 0;
    tell_switch(bvm, PING_KO);
    bvm->ping_status = ping_ko;
    }
  bvm->last_ping_agent_rx = bvm->ping_agent_rx;
  len = snprintf(txt, sizeof(txt), LAPING, ++(bvm->ping_id));
  llid_backdoor_tx(bvm, 0, header_type_ctrl, header_val_ping, txt, len + 1);
}

static void timer_heartbeat(void *data)
{
  t_backdoor_vm *bvm = (t_backdoor_vm *) data;
  if ((bvm->closed_ms) &&
      (cloonix_get_msec() - bvm->closed_ms >= BACKDOOR_CLOSE_GRACE_MS))
    {
    if (cloonix_get_msec() - bvm->reboot_ms < REBOOT_QUIET_MS)
      KTRC("%s: its backdoor closed (%s) after the reboot asked for",
           bvm->name, bvm->closed_how);
    else
      KERR("WARNING %s: its backdoor closed (%s), and %d s later the guest "
           "is neither deleted nor reconnected", bvm->name, bvm->closed_how,
           BACKDOOR_CLOSE_GRACE_MS / 1000);
    bvm->closed_ms = 0;
    }
  if (bvm->cloonix_not_yet_connected)
    {
    bvm->cloonix_not_yet_connected = 0;
    action_bvm_connect_backdoor(bvm);
    }
  else if (bvm->cloonix_up_and_running && linked(bvm))
    ping_agent(bvm);
  clownix_timeout_add(quick(bvm) ? QUICK_BEAT : 50, timer_heartbeat,
                      (void *) bvm, &(bvm->heartbeat_abeat),
                      &(bvm->heartbeat_ref));
}

/* a leg to a guest: 0 it can go, -1 no such guest, -2 not reached, -3 its
   agent does not answer */
int llid_backdoor_ready(char *name, t_backdoor_vm **bvm)
{
  *bvm = llid_backdoor_get_bvm(name);
  if (!(*bvm))
    return -1;
  if (!linked(*bvm))
    return -2;
  return ((*bvm)->ping_status == ping_ok) ? 0 : -3;
}

static int unix_client(char *path)
{
  struct sockaddr_un addr = { .sun_family = AF_UNIX };
  struct stat st;
  int fd;
  if (strlen(path) >= sizeof(addr.sun_path))
    {
    KERR("ERROR %s is too long for a socket, its guest is not reached", path);
    return -1;
    }
  if (stat(path, &st) || (!S_ISSOCK(st.st_mode)))
    return -1;
  strcpy(addr.sun_path, path);
  fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
  if (fd < 0)
    KOUT("ERROR socket(AF_UNIX): %s", strerror(errno));
  if (!connect(fd, (struct sockaddr *) &addr, sizeof(addr)))
    return fd;
  close(fd);
  return -1;
}

static void plug_to_backdoor(t_backdoor_vm *bvm)
{
  char old[MAX_PATH_LEN];
  int len, llid, fd = unix_client(bvm->backdoor);
  if (fd < 0)
    return;
  while ((len = read(fd, old, MAX_PATH_LEN)) > 0)
    KERR("ERROR %s: %d stale bytes on its backdoor, dropped", bvm->name, len);
  llid = msg_watch_fd(fd, vm_rx_cb, vm_err_cb, "cloon");
  if (llid == 0)
    KOUT("ERROR %s: its backdoor cannot be watched", bvm->name);
  if (g_llid_backdoor[llid])
    KOUT("ERROR guest %s: backdoor llid %d taken already", bvm->name, llid);
  g_llid_backdoor[llid] = bvm;
  bvm->backdoor_llid = llid;
  bvm->closed_ms = 0;
  /* half a frame of the connection before is not the start of this one */
  rx_pktbuf_reset(&(bvm->rx_pktbuf));
}

static void action_bvm_connect_backdoor(t_backdoor_vm *bvm)
{
  if (!bvm->backdoor_llid)
    plug_to_backdoor(bvm);
  if (!linked(bvm))
    connect_again(bvm);
  if (linked(bvm) || (!quick(bvm)))
    tell_switch(bvm, linked(bvm) ? BACKDOOR_CONNECTED :
                BACKDOOR_DISCONNECTED);
}

void llid_backdoor_begin_unix(char *name, char *path)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  int i;
  if (bvm)
    return;
  bvm = (t_backdoor_vm *) clownix_malloc(sizeof(t_backdoor_vm), 5);
  memset(bvm, 0, sizeof(t_backdoor_vm));
  /* no peers told yet, see kvmwifi.c */
  for (i = 0; i < MAX_VWIF; i++)
    bvm->wifi_peers_len[i] = -1;
  strncpy(bvm->name, name, MAX_NAME_LEN-1);
  strncpy(bvm->backdoor, path, MAX_PATH_LEN-1);
  if (g_head)
    g_head->prev = bvm;
  bvm->next = g_head;
  g_head = bvm;
  kvmwifi_born(bvm);
  bvm->cloonix_not_yet_connected = 1;
  /* the sock of a cnt_<name> dir */
  if (strstr(path, "/cnt_"))
    bvm->quick_ms = cloonix_get_msec();
  clownix_timeout_add(2, timer_heartbeat, (void *) bvm,
                      &(bvm->heartbeat_abeat), &(bvm->heartbeat_ref));
}

void llid_backdoor_end_unix(char *name)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  if (!bvm)
    return;
  timer_del(&(bvm->connect_abs_beat_timer), &(bvm->connect_ref_timer));
  timer_del(&(bvm->heartbeat_abeat), &(bvm->heartbeat_ref));
  KTRC("%s: its backdoor released", bvm->name);
  kvmwifi_gone(bvm);
  kvmbt_gone(bvm);
  link_end(bvm);
  if (bvm->prev)
    bvm->prev->next = bvm->next;
  else
    g_head = bvm->next;
  if (bvm->next)
    bvm->next->prev = bvm->prev;
  clownix_free(bvm, __FUNCTION__);
}

void llid_backdoor_cloonix_up_vport_and_running(char *name)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  if (!bvm)
    return;
  bvm->cloonix_up_and_running = 1;
  if ((bvm->ping_status != ping_ok) && linked(bvm))
    ping_agent(bvm);
}

void llid_backdoor_reboot_announced(char *name)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  if (bvm)
    bvm->reboot_ms = cloonix_get_msec();
}

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The orders to a cloonix-kvm, lines on its unix socket: "<id> link 0 up",
   answered "<id> ok" or "<id> ko <why>" once done, a save long after others
   sent behind it; "event reset" and "event off" come by themselves. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "util_sock.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "commun_daemon.h"
#include "event_subscriber.h"
#include "kvm_order.h"
#include "wifi_air.h"
#include "qga_dialog.h"
#include "llid_trace.h"
#include "doors_rpc.h"
#include "doorways_mngt.h"
#include "map.h"
#include "msg.h"

#define RX_LEN 4096
/* beats of 100 ms: an order but a save is answered within, or refused */
#define WAIT_BEATS 300
/* 10 ms between two tries to connect, no end but that of the machine */
#define CONNECT_TICKS 1

enum { order_hello = 0, order_link, order_save, order_reset };
static char *g_what[] = { "hello", "link", "save", "reset" };

typedef struct t_wait
{
  int id, what, llid, tid, num, up, beats;
  char path[MAX_PATH_LEN];             /* of a save */
  struct t_wait *next;
} t_wait;

typedef struct t_order
{
  char name[MAX_NAME_LEN];
  int llid, ready, len;
  char rx[RX_LEN];
  t_wait *waits;
  struct t_order *next;
} t_order;

static t_order *g_head;
static int g_id;

static t_order *find(char *name)
{
  t_order *cur = g_head;
  while ((cur) && (strcmp(cur->name, name)))
    cur = cur->next;
  return cur;
}

static t_order *find_llid(int llid)
{
  t_order *cur = g_head;
  while ((cur) && (cur->llid != llid))
    cur = cur->next;
  return cur;
}

static void answer(t_order *o, t_wait *w, char *ko)
{
  char err[MAX_PATH_LEN + MAX_NAME_LEN];
  int waited = (w->llid) && (llid_trace_exists(w->llid));
  t_vm *vm = cfg_get_vm(o->name);
  if (ko)
    {
    snprintf(err, sizeof(err), "%s of %s: %s", g_what[w->what], o->name, ko);
    /* deleted while it starts: its end was asked */
    if ((!waited) && ((!vm) || (vm->vm_poweroff_done)))
      KTRC("%s", err);
    else
      KERR("ERROR %s", err);
    if (waited)
      send_status_ko(w->llid, w->tid, err);
    }
  else if (waited)
    send_status_ok(w->llid, w->tid, "ok");
}

static void order_free(t_order *o, char *why)
{
  t_order **p = &g_head;
  t_wait *w;
  while (*p != o)
    p = &((*p)->next);
  *p = o->next;
  while ((w = o->waits))
    {
    o->waits = w->next;
    /* a save cut short is no image */
    if (w->path[0])
      unlink(w->path);
    answer(o, w, why);
    clownix_free(w, __FUNCTION__);
    }
  if (o->llid)
    llid_trace_free(o->llid, 0, __FUNCTION__);
  clownix_free(o, __FUNCTION__);
}

static void order_send(t_order *o, t_wait *model, char *args)
{
  char line[MAX_PATH_LEN + MAX_NAME_LEN];
  t_wait **p = &(o->waits), *w = clownix_malloc(sizeof(t_wait), 3);
  *w = *model;
  w->id = ++g_id;
  w->beats = 0;
  w->next = NULL;
  while (*p)
    p = &((*p)->next);
  *p = w;
  snprintf(line, sizeof(line), "%d %s%s\n", w->id, g_what[w->what], args);
  watch_tx(o->llid, strlen(line), line);
}

/* its agent, told to doorways that connects to it */
static void agent_declare(t_vm *vm)
{
  if (vm->kvm.vm_config_flags & VM_CONFIG_FLAG_NO_QEMU_GA)
    return;
  qga_agent_not_heard(vm->kvm.name);
  doors_send_del_vm(get_doorways_llid(), 0, vm->kvm.name);
  doors_send_add_vm(get_doorways_llid(), 0, vm->kvm.name,
                    utils_get_qbackdoor_path(vm->kvm.vm_id));
  wifi_air_kvm_radio(vm);
  map_bt_kvm_up(vm->kvm.name);
}

static void hello_back(t_order *o, t_vm *vm)
{
  int i;
  char *ifname;
  o->ready = 1;
  agent_declare(vm);
  for (i = 0; i < vm->kvm.nb_tot_eth; i++)
    {
    ifname = vm->kvm.eth_table[i].vhost_ifname;
    if (msg_send_vhost_up(o->name, i, ifname))
      KERR("ERROR guest %s eth %d %s: vhost up could not be sent to "
           "cloonix-lan", o->name, i, ifname);
    }
}

static void done(t_order *o, t_wait *w)
{
  t_vm *vm = cfg_get_vm(o->name);
  if (!vm)
    answer(o, w, "the kvm is gone meanwhile");
  else if (w->what == order_hello)
    hello_back(o, vm);
  else
    {
    if (w->what == order_link)
      {
      vm->kvm.eth_table[w->num].link_down = !w->up;
      cfg_hysteresis_send_topo_info();
      }
    answer(o, w, NULL);
    }
}

static void line_in(t_order *o, char *line)
{
  t_vm *vm = cfg_get_vm(o->name);
  t_wait **p = &(o->waits), *w;
  int id;
  if (!strcmp(line, "event off"))
    {
    if (vm)
      vm->kvm_off_seen = 1;
    }
  else if (!strcmp(line, "event reset"))
    qga_guest_reset(o->name);
  else
    {
    id = atoi(line);
    while ((*p) && ((*p)->id != id))
      p = &((*p)->next);
    w = *p;
    line += strcspn(line, " ");
    if (!w)
      KERR("ERROR guest %s: an answer to no order: %.100s", o->name, line);
    else
      {
      *p = w->next;
      if (!strcmp(line, " ok"))
        done(o, w);
      else
        answer(o, w, strncmp(line, " ko ", 4) ? line : line + 4);
      clownix_free(w, __FUNCTION__);
      }
    }
}

static int rx_cb(int llid, int fd)
{
  t_order *o = find_llid(llid);
  char *end, line[RX_LEN];
  int len;
  if (!o)
    {
    KERR("ERROR data of a kvm on llid %d: no record", llid);
    return -1;
    }
  len = util_read(o->rx + o->len, RX_LEN - 1 - o->len, fd);
  if (len < 0)
    order_free(o, "its cloonix-kvm is gone");
  else
    {
    o->len += len;
    o->rx[o->len] = 0;
    while ((end = strchr(o->rx, '\n')))
      {
      *end++ = 0;
      strcpy(line, o->rx);
      o->len -= end - o->rx;
      memmove(o->rx, end, o->len + 1);
      line_in(o, line);
      }
    if (o->len == RX_LEN - 1)
      {
      KERR("ERROR guest %s: a line without an end: %.100s", o->name, o->rx);
      o->len = 0;
      }
    }
  return len;
}

static void err_cb(int llid, int err, int from)
{
  t_order *o = find_llid(llid);
  (void) err;
  (void) from;
  if (o)
    order_free(o, "its cloonix-kvm is gone");
}

static void timer_connect(void *data)
{
  char *name = (char *) data;
  t_order *o = find(name);
  t_vm *vm = cfg_get_vm(name);
  t_wait hello;
  int fd;
  if ((!vm) || (!o) || (o->llid) || (vm->vm_poweroff_done))
    {
    if ((o) && (!o->llid))
      order_free(o, "the kvm is gone");
    clownix_free(name, __FUNCTION__);
    }
  else if (util_nonblock_client_socket_unix(
                               utils_get_order_path(vm->kvm.vm_id), &fd))
    clownix_timeout_add(CONNECT_TICKS, timer_connect, data, NULL, NULL);
  else
    {
    o->llid = msg_watch_fd(fd, rx_cb, err_cb, "order");
    if (o->llid == 0)
      KOUT("ERROR order socket of %s: fd %d not watched", name, fd);
    llid_trace_alloc(o->llid);
    vm->order_conn = 1;
    cfg_send_vm_evt_order_conn_ok(name);
    memset(&hello, 0, sizeof(hello));
    order_send(o, &hello, "");
    clownix_free(name, __FUNCTION__);
    }
}

void kvm_order_begin(char *name)
{
  t_order *o = find(name);
  char *pname;
  if (o)
    order_free(o, "its kvm is launched again");
  o = clownix_malloc(sizeof(t_order), 3);
  memset(o, 0, sizeof(t_order));
  strncpy(o->name, name, MAX_NAME_LEN - 1);
  o->next = g_head;
  g_head = o;
  pname = clownix_malloc(MAX_NAME_LEN, 3);
  memset(pname, 0, MAX_NAME_LEN);
  strncpy(pname, name, MAX_NAME_LEN - 1);
  clownix_timeout_add(1, timer_connect, pname, NULL, NULL);
}

int kvm_order_ready(char *name)
{
  t_order *o = find(name);
  return ((o) && (o->ready));
}

void kvm_order_agent_again(char *name)
{
  t_vm *vm = cfg_get_vm(name);
  if ((vm) && (kvm_order_ready(name)))
    agent_declare(vm);
}

static void order(char *name, t_wait *w, char *args)
{
  t_order *o = find(name);
  t_order none;
  if ((o) && (o->llid))
    order_send(o, w, args);
  else
    {
    memset(&none, 0, sizeof(none));
    strncpy(none.name, name, MAX_NAME_LEN - 1);
    answer(&none, w, o ? "its cloonix-kvm does not answer yet" :
                         "the kvm is going away");
    }
}

void kvm_order_reset(char *name, int llid, int tid)
{
  t_wait w = { .what = order_reset, .llid = llid, .tid = tid };
  order(name, &w, "");
}

void kvm_order_save(char *name, char *path, int llid, int tid)
{
  t_wait w = { .what = order_save, .llid = llid, .tid = tid };
  char args[MAX_PATH_LEN + 2];
  snprintf(w.path, sizeof(w.path), "%s", path);
  snprintf(args, sizeof(args), " %s", path);
  order(name, &w, args);
}

void kvm_order_link(char *name, int num, int up, int llid, int tid)
{
  t_wait w = { .what = order_link, .llid = llid, .tid = tid, .num = num,
               .up = up };
  char args[MAX_NAME_LEN];
  snprintf(args, sizeof(args), " %d %s", num, up ? "up" : "down");
  order(name, &w, args);
}

/* An order without an answer is refused; a save has the time it takes, its
   answer comes, or the end of its cloonix-kvm. */
static void timer_waits(void *data)
{
  t_order *o;
  t_wait **p, *w;
  (void) data;
  for (o = g_head; o; o = o->next)
    {
    p = &(o->waits);
    while ((w = *p))
      {
      w->beats += 1;
      if ((w->beats > WAIT_BEATS) && (w->what != order_save))
        {
        *p = w->next;
        answer(o, w, "no answer in 30 s");
        clownix_free(w, __FUNCTION__);
        }
      else
        p = &(w->next);
      }
    }
  clownix_timeout_every(10, timer_waits, NULL);
}

/* in a clone of the server: the machines are not its own */
void kvm_order_init(void)
{
  g_head = NULL;
  clownix_timeout_every(10, timer_waits, NULL);
}

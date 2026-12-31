/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The Bluetooth controller of a kvm, as the switch says: the kvm joined to
   its air, cloonix-bt-air, on a connection of its own (bt_link.h) before
   its agent is asked; each H4 packet relayed both ways. A connection made
   again restarts the controller of the guest, so that its kernel and the
   air start from one reset. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "doors_rpc.h"
#include "bt_link.h"
#include "llid_backdoor.h"
#include "doorways.h"
#include "kvmbt.h"

enum
{
  bt_none = 0,
  bt_asked,
  bt_on,
  bt_refused,
};

#define BT_ASK_MS 3000
#define BT_RETRY_MS 1000

static t_backdoor_vm *bvm_of_link(int llid)
{
  t_backdoor_vm *cur;
  for (cur = llid_backdoor_get_first(); cur; cur = cur->next)
    if (cur->bt_llid == llid)
      return cur;
  return NULL;
}

static void send_agent(t_backdoor_vm *bvm, int val)
{
  if (val == header_val_bt_on)
    bvm->bt_ask_ms = cloonix_get_msec();
  llid_backdoor_tx(bvm, 0, header_type_bt_ctrl, val, "", 1);
}

static void link_close(t_backdoor_vm *bvm)
{
  if (bvm->bt_llid && msg_exist_channel(bvm->bt_llid))
    msg_delete_channel(bvm->bt_llid);
  bvm->bt_llid = 0;
}

static void link_lost(int llid)
{
  t_backdoor_vm *bvm = bvm_of_link(llid);
  if (msg_exist_channel(llid))
    msg_delete_channel(llid);
  if (!bvm)
    return;
  bvm->bt_llid = 0;
  KERR("WARNING kvmbt: %s left the air %s, its controller hears nothing "
       "until the air is back", bvm->name, bvm->bt_air);
}

static void link_err(int llid, int err, int from)
{
  link_lost(llid);
}

static int link_rx(int llid, int fd)
{
  static uint8_t buf[BT_LINK_MAX + 1];
  t_backdoor_vm *bvm = bvm_of_link(llid);
  int i, len;
  for (i = 0; i < 64; i++)
    {
    len = recv(fd, buf, sizeof(buf), MSG_DONTWAIT);
    if ((len < 0) && ((errno == EAGAIN) || (errno == EINTR)))
      break;
    if (len <= 0)
      {
      link_lost(llid);
      break;
      }
    if ((!bvm) || (len < 2) || (len > BT_LINK_MAX) || (buf[0] != BT_LINK_H4))
      KERR("WARNING kvmbt: a message of %d bytes, type %d, from the air %s",
           len, buf[0], bvm ? bvm->bt_air : "of no kvm");
    else if (bvm->bt == bt_on)
      llid_backdoor_tx(bvm, 0, header_type_bt_frame, header_val_none,
                       buf + 1, len - 1);
    }
  return i;
}

/* connected and joined, tried again at most once a second; a controller
   that was on restarted */
static void link_ensure(t_backdoor_vm *bvm)
{
  struct sockaddr_un addr;
  uint8_t join[1 + MAX_NAME_LEN];
  uint64_t now = cloonix_get_msec();
  int fd, len;
  if (bvm->bt_llid || (now - bvm->bt_try_ms < BT_RETRY_MS))
    return;
  bvm->bt_try_ms = now;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  snprintf(addr.sun_path, sizeof(addr.sun_path), BT_LINK_SOCK,
           get_root_work(), bvm->bt_air);
  fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  len = 1 + strlen(bvm->name) + 1;
  join[0] = BT_LINK_JOIN;
  memcpy(join + 1, bvm->name, len - 1);
  if ((fd >= 0) && (!connect(fd, (struct sockaddr *) &addr, sizeof(addr))) &&
      (send(fd, join, len, MSG_DONTWAIT | MSG_NOSIGNAL) == len))
    {
    bvm->bt_llid = msg_watch_fd(fd, link_rx, link_err, "btlink");
    if (bvm->bt_llid > 0)
      {
      if (bvm->bt_fails)
        KERR("WARNING kvmbt: %s on the air %s after %lu failures",
             bvm->name, bvm->bt_air, bvm->bt_fails);
      bvm->bt_fails = 0;
      if (bvm->bt == bt_on)
        {
        send_agent(bvm, header_val_bt_off);
        bvm->bt = bt_asked;
        send_agent(bvm, header_val_bt_on);
        }
      return;
      }
    bvm->bt_llid = 0;
    }
  bvm->bt_fails += 1;
  if (say_due(&(bvm->bt_say)))
    KERR("WARNING kvmbt: %s not on the air %s: %s, %lu failures", bvm->name,
         bvm->bt_air, strerror(errno), bvm->bt_fails);
  if (fd >= 0)
    close(fd);
}

/* KVMBT_ON <air> or KVMBT_OFF of the switch */
void kvmbt_ask(char *name, char *cmd)
{
  t_backdoor_vm *bvm = llid_backdoor_get_bvm(name);
  char air[MAX_NAME_LEN];
  /* not declared yet: the switch asks again at its declaration */
  if (!bvm)
    KTRC("kvmbt: %s is not a guest of doorways yet", name);
  else if (!strcmp(cmd, KVMBT_OFF))
    {
    if (bvm->bt == bt_on)
      send_agent(bvm, header_val_bt_off);
    link_close(bvm);
    bvm->bt = bt_none;
    }
  else if ((sscanf(cmd, KVMBT_ON "%63s", air) != 1) || !name_is_sane(air))
    KERR("WARNING kvmbt: %s: bad request %s", name, cmd);
  else
    {
    if (strcmp(air, bvm->bt_air))
      {
      if (bvm->bt == bt_on)
        send_agent(bvm, header_val_bt_off);
      link_close(bvm);
      memset(bvm->bt_air, 0, MAX_NAME_LEN);
      strncpy(bvm->bt_air, air, MAX_NAME_LEN-1);
      bvm->bt = bt_none;
      }
    if (bvm->bt != bt_on)
      {
      bvm->bt = bt_asked;
      bvm->bt_ask_ms = 0;
      bvm->bt_try_ms = 0;
      link_ensure(bvm);
      }
    }
}

/* on each ping answered: the agent asked again until it says, the air
   joined first */
void kvmbt_agent_alive(t_backdoor_vm *bvm)
{
  if (bvm->bt == bt_none)
    return;
  link_ensure(bvm);
  if ((bvm->bt == bt_asked) && bvm->bt_llid &&
      (cloonix_get_msec() - bvm->bt_ask_ms >= BT_ASK_MS))
    send_agent(bvm, header_val_bt_on);
}

void kvmbt_agent_down(t_backdoor_vm *bvm)
{
  if (bvm->bt == bt_on)
    bvm->bt = bt_asked;
}

void kvmbt_rx_ctrl(t_backdoor_vm *bvm, int val, int len, char *payload)
{
  if (bvm->bt == bt_none)
    {
    if (val != header_val_bt_off)
      KERR("WARNING kvmbt: %s speaks of a controller nothing asked for: "
           "%d %.100s", bvm->name, val, payload);
    }
  else if (val == header_val_bt_on)
    {
    if (bvm->bt != bt_on)
      KTRC("kvmbt: %s on the air %s", bvm->name, bvm->bt_air);
    bvm->bt = bt_on;
    }
  else if (val == header_val_bt_off)
    {
    /* a restarted agent, or its controller closed: asked again */
    if (bvm->bt == bt_on)
      {
      bvm->bt = bt_asked;
      send_agent(bvm, header_val_bt_on);
      }
    }
  else if (val == header_val_bt_ko)
    {
    if (bvm->bt != bt_refused)
      KERR("WARNING kvmbt: %s has no controller: %.100s", bvm->name,
           payload);
    bvm->bt = bt_refused;
    }
  else
    KERR("WARNING kvmbt: %s sent the control %d", bvm->name, val);
}

/* an H4 packet of the kernel of the guest, to the air */
void kvmbt_rx_frame(t_backdoor_vm *bvm, int len, char *payload)
{
  uint8_t buf[BT_LINK_MAX];
  if ((bvm->bt != bt_on) || (len < 2) || (len + 1 > BT_LINK_MAX))
    {
    KERR("WARNING kvmbt: an H4 packet of %d bytes from %s, state %d", len,
         bvm->name, bvm->bt);
    return;
    }
  if (!bvm->bt_llid)
    return;
  buf[0] = BT_LINK_H4;
  memcpy(buf + 1, payload, len);
  if (send(get_fd_with_llid(bvm->bt_llid), buf, len + 1,
           MSG_DONTWAIT | MSG_NOSIGNAL) >= 0)
    return;
  if ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == ENOBUFS))
    {
    bvm->bt_dropped += 1;
    if (say_due(&(bvm->bt_drop_say)))
      KERR("WARNING kvmbt: the air %s is not taking packets of %s, %lu "
           "dropped so far", bvm->bt_air, bvm->name, bvm->bt_dropped);
    }
  else
    {
    KERR("WARNING kvmbt: the link of %s to the air %s: %s", bvm->name,
         bvm->bt_air, strerror(errno));
    link_lost(bvm->bt_llid);
    }
}

void kvmbt_gone(t_backdoor_vm *bvm)
{
  link_close(bvm);
  bvm->bt = bt_none;
}

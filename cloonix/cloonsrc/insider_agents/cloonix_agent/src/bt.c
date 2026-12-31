/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The controller of the kvm on a Bluetooth air: /dev/vhci of hci_vhci,
   opened when the host asks, an hci0 for BlueZ; each H4 packet the kernel
   writes relayed to the host, each of the host written to the kernel. */
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <sys/select.h>

#include "glob_common.h"
#include "commun.h"

#define VHCI "/dev/vhci"
/* the vendor packet of vhci: the type, then HCI_PRIMARY at once */
#define VHCI_VENDOR 0xff
#define BT_H4_MAX 1024

static int g_fd = -1;
static unsigned long g_dropped;

static void tell(int val, char *txt)
{
  char buf[MAX_A2D_LEN];
  int headsize = sock_header_get_size(), len = strlen(txt) + 1;
  memcpy(buf + headsize, txt, len);
  send_to_virtio(0, 0, 0, header_type_bt_ctrl, val, len, buf);
}

/* 0, else -1, its reason in why and in a KERR */
static int vhci_open(char *why, int wlen)
{
  uint8_t vendor[2] = { VHCI_VENDOR, 0x00 };
  if (access(VHCI, F_OK) && system("modprobe hci_vhci >/dev/null 2>&1"))
    {
    snprintf(why, wlen, "modprobe hci_vhci failed in the guest");
    KERR("WARNING bt: no controller: %s", why);
    return -1;
    }
  g_fd = open(VHCI, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (g_fd < 0)
    {
    snprintf(why, wlen, "%s: %s", VHCI, strerror(errno));
    KERR("WARNING bt: no controller: %s", why);
    return -1;
    }
  if (write(g_fd, vendor, sizeof(vendor)) != sizeof(vendor))
    {
    snprintf(why, wlen, "%s refused its controller: %s", VHCI,
             strerror(errno));
    KERR("WARNING bt: no controller: %s", why);
    close(g_fd);
    g_fd = -1;
    return -1;
    }
  return 0;
}

void bt_start(void)
{
  tell(header_val_bt_off, "no controller");
}

void bt_rx_host_ctrl(int val, int len, char *rx)
{
  char why[MAX_ASCII_LEN];
  if (val == header_val_bt_on)
    {
    if ((g_fd < 0) && vhci_open(why, sizeof(why)))
      tell(header_val_bt_ko, why);
    else
      tell(header_val_bt_on, "hci0");
    }
  else if (val == header_val_bt_off)
    {
    /* closed: the kernel removes the hci of the controller */
    if (g_fd >= 0)
      close(g_fd);
    g_fd = -1;
    }
  else
    KERR("WARNING bt: the control %d of the host", val);
}

void bt_rx_host_frame(int len, char *rx)
{
  /* none open: a restarted agent, the host asks again */
  if (g_fd < 0)
    tell(header_val_bt_off, "no controller");
  else if ((len < 2) || (len > BT_H4_MAX))
    KERR("WARNING bt: an H4 packet of %d bytes from the host", len);
  else if (write(g_fd, rx, len) != len)
    {
    /* told at the 1st, 2nd, 4th, 8th... */
    g_dropped += 1;
    if (!(g_dropped & (g_dropped - 1)))
      KERR("WARNING bt: %s refused a packet: %s, %lu so far", VHCI,
           strerror(errno), g_dropped);
    }
}

void bt_events(fd_set *infd)
{
  char buf[MAX_A2D_LEN];
  int i, n, headsize = sock_header_get_size();
  if ((g_fd < 0) || !FD_ISSET(g_fd, infd))
    return;
  for (i = 0; i < 64; i++)
    {
    n = read(g_fd, buf + headsize, BT_H4_MAX);
    if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
      break;
    if (n <= 0)
      {
      KERR("WARNING bt: %s closed: %s", VHCI, n ? strerror(errno) : "eof");
      close(g_fd);
      g_fd = -1;
      tell(header_val_bt_off, "the controller closed");
      break;
      }
    /* the vendor packet of vhci, the index of its hci, stays here */
    if ((uint8_t) buf[headsize] != VHCI_VENDOR)
      send_to_virtio(0, 0, 0, header_type_bt_frame, header_val_none, n, buf);
    }
}

int bt_get_fd(void)
{
  return g_fd;
}

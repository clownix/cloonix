/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* No Bluetooth controller relayed by the agent: a cnt. */
#include <string.h>
#include <sys/select.h>

#include "glob_common.h"
#include "commun.h"

void bt_start(void)
{
}

void bt_rx_host_frame(int len, char *rx)
{
}

void bt_events(fd_set *infd)
{
}

void bt_rx_host_ctrl(int val, int len, char *rx)
{
  char buf[MAX_A2D_LEN];
  int headsize = sock_header_get_size();
  char *txt = "no Bluetooth on this guest";
  if (val != header_val_bt_on)
    return;
  memcpy(buf + headsize, txt, strlen(txt) + 1);
  send_to_virtio(0, 0, 0, header_type_bt_ctrl, header_val_bt_ko,
                 strlen(txt) + 1, buf);
}

int bt_get_fd(void)
{
  return -1;
}

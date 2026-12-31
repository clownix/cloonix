/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* No radio relayed by the agent: a cnt. */
#include <string.h>
#include <sys/select.h>

#include "glob_common.h"
#include "commun.h"

void wifi_start(void)
{
}

void wifi_rx_host_frame(int len, char *rx)
{
}

void wifi_events(fd_set *infd)
{
}

void wifi_rx_host_ctrl(int val, int len, char *rx)
{
  char buf[MAX_A2D_LEN];
  int headsize = sock_header_get_size();
  char *txt = "no wifi radio on this guest";
  memcpy(buf + headsize, txt, strlen(txt) + 1);
  send_to_virtio(0, 0, 0, header_type_wifi_ctrl, header_val_wifi_ko,
                 strlen(txt) + 1, buf);
}

void wifi_beat(void)
{
}

void wifi_flush(void)
{
}

int wifi_looks(void)
{
  return 0;
}

int wifi_get_fd(void)
{
  return -1;
}

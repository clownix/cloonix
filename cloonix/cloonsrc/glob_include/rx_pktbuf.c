/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Frames of the agent pipe reassembled from a byte stream, both ends. */
#include <stdio.h>
#include <string.h>
#include "glob_common.h"
#include "rx_pktbuf.h"

void rx_pktbuf_reset(t_rx_pktbuf *rp)
{
  rp->offset = 0;
  rp->paylen = 0;
  rp->payload = NULL;
  rp->dido_llid = 0;
  rp->vwifi_base = 0;
  rp->vwifi_cid = 0;
}

int rx_fill(char *raw, int want, int *offset, char *buf, int *len)
{
  int nb = want - *offset;
  if (nb > *len)
    nb = *len;
  memcpy(raw + *offset, buf, nb);
  *offset += nb;
  *len -= nb;
  return (*offset == want);
}

int rx_pktbuf_feed(t_rx_pktbuf *rp, int len, char *buf, void *ctx,
                   t_rx_pktbuf_frame on_frame, t_rx_pktbuf_desync on_desync)
{
  int in_head, left = len, headsize = sock_header_get_size();
  while (left)
    {
    in_head = (rp->offset < headsize);
    if (!rx_fill(rp->rawbuf, headsize + (in_head ? 0 : rp->paylen),
                 &(rp->offset), buf + len - left, &left))
      break;
    if (!in_head)
      {
      rp->payload[rp->paylen] = 0;
      on_frame(ctx, rp);
      rx_pktbuf_reset(rp);
      }
    /* a header no sender makes, no magic or a length of 0 or past the
       buffer, is a stream out of step: the peer is told, not obeyed */
    else if (sock_header_get_info(rp->rawbuf, &(rp->dido_llid),
                                  &(rp->vwifi_base), &(rp->vwifi_cid),
                                  &(rp->type), &(rp->val),
                                  &(rp->paylen), &(rp->payload)) ||
             (rp->paylen <= 0) || (rp->paylen > MAX_A2D_LEN - headsize))
      {
      rx_pktbuf_reset(rp);
      on_desync(ctx);
      return -1;
      }
    }
  return 0;
}

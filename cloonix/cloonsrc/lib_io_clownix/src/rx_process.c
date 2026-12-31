/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The messages of a stream: what came and was not yet given is one buffer of
   the channel. A json message is behind a magic and ends with its last brace;
   a message of proxymous is behind its length, 4 bytes. */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "io_clownix.h"
#include "net_bytes.h"
#include "channel.h"
#include "msg_layer.h"

/* the magic, then the first brace */
#define JSON_MAGIC_LEN 8
static const char json_head[JSON_MAGIC_LEN + 1] = "\xCA\xFE\xDE\xCA"
                                                 "\xCA\xFE\xDE\xCA{";

/* where a message begins, its head whole or cut by the end; len for none */
static int json_find(const char *p, int len)
{
  int i;
  for (i = 0; i < len; i++)
    if (!memcmp(p + i, json_head, (len - i < (int) sizeof(json_head)) ?
                                  len - i : (int) sizeof(json_head)))
      break;
  return i;
}

/* the first n bytes of what came, ended by a zero; the rest stays */
static char *rx_take(t_data_channel *dchan, int n)
{
  char *msg = dchan->rx;
  int left = dchan->rx_len - n;
  dchan->rx = NULL;
  dchan->rx_len = 0;
  if (left)
    {
    dchan->rx = (char *) clownix_malloc(left + 1, IOCMLC);
    memcpy(dchan->rx, msg + n, left + 1);
    dchan->rx_len = left;
    }
  msg[n] = 0;
  return msg;
}

static void rx_give(t_data_channel *dchan, int head, int len)
{
  char *msg = rx_take(dchan, head + len);
  dchan->rx_callback(dchan->llid, len, msg + head);
  clownix_free(msg, __FUNCTION__);
}

/* what is before a message goes, said when it does not follow one; 1 when
   its head is whole */
static int json_begun(t_data_channel *dchan, int is_first)
{
  static unsigned long nb_no_magic;
  int at = json_find(dchan->rx, dchan->rx_len), left = dchan->rx_len - at;
  if (at && is_first && (left <= JSON_MAGIC_LEN))
    {
    nb_no_magic += 1;
    if ((nb_no_magic % 100) == 1)
      KERR("ERROR dropping %d bytes with no JSON magic (%lu so far), "
           "keeping %d that may be a magic still arriving: %.60s",
           at, nb_no_magic, left, dchan->rx);
    }
  if (at)
    clownix_free(rx_take(dchan, at), __FUNCTION__);
  return (left > JSON_MAGIC_LEN);
}

/* the length of the json message that begins at p, 0 when its end is not
   there */
static int json_len(const char *p, int len)
{
  int i, depth = 0, in_str = 0;
  for (i = 0; i < len; i++)
    {
    /* the text of a string in one step: p ends with a zero */
    if (in_str)
      i += (int) strcspn(p + i, "\"\\");
    if (in_str && (p[i] == '\\'))
      i += 1;
    else if (p[i] == '"')
      in_str = !in_str;
    else if (in_str)
      continue;
    else if (p[i] == '{')
      depth += 1;
    else if ((p[i] == '}') && (--depth == 0))
      return i + 1;
    }
  return 0;
}

static int string_rx_to_process(t_data_channel *dchan)
{
  int len, is_first = 1;
  while (dchan->llid && dchan->rx && json_begun(dchan, is_first))
    {
    len = json_len(dchan->rx + JSON_MAGIC_LEN, dchan->rx_len - JSON_MAGIC_LEN);
    if ((!len) && (dchan->rx_len - JSON_MAGIC_LEN <= MAX_SIZE_BIGGEST_MSG))
      return 0;
    if (!len)
      {
      KERR("ERROR llid %d: a message with no end after %d bytes, the channel "
           "closed", dchan->llid, dchan->rx_len - JSON_MAGIC_LEN);
      return -1;
      }
    rx_give(dchan, JSON_MAGIC_LEN, len);
    is_first = 0;
    }
  return 0;
}

/* a length no sender gives, 0 or past the bound: the stream cannot be
   trusted further */
static int proxy_sig_rx_to_process(t_data_channel *dchan)
{
  uint32_t len;
  while (dchan->llid && (dchan->rx_len >= PROXY_HEADER_LEN))
    {
    len = get32((uint8_t *) dchan->rx);
    if ((len == 0) || (len > MAX_TOT_LEN_PROXY))
      {
      KERR("ERROR llid %d: a message of %u bytes announced, 1 to %d, the "
           "channel closed", dchan->llid, len, MAX_TOT_LEN_PROXY);
      return -1;
      }
    if (dchan->rx_len < PROXY_HEADER_LEN + (int) len)
      break;
    rx_give(dchan, PROXY_HEADER_LEN, (int) len);
    }
  return 0;
}

void rx_delete(t_data_channel *dchan)
{
  clownix_free(dchan->rx, __FUNCTION__);
  dchan->rx = NULL;
  dchan->rx_len = 0;
}

/* new_rx, of clownix_malloc and ended by a zero, is kept or freed; -1 when the
   stream broke its framing: the caller closes the channel */
int new_rx_to_process(t_data_channel *dchan, int len, char *new_rx)
{
  char *was = dchan->rx;
  if (was)
    {
    dchan->rx = (char *) clownix_malloc(dchan->rx_len + len + 1, IOCMLC);
    memcpy(dchan->rx, was, dchan->rx_len);
    memcpy(dchan->rx + dchan->rx_len, new_rx, len + 1);
    clownix_free(was, __FUNCTION__);
    clownix_free(new_rx, __FUNCTION__);
    }
  else
    dchan->rx = new_rx;
  dchan->rx_len += len;
  if (dchan->decoding_state == rx_type_ascii_start)
    return string_rx_to_process(dchan);
  if (dchan->decoding_state == rx_type_proxy_sig_start)
    return proxy_sig_rx_to_process(dchan);
  KOUT("ERROR llid %d: data in decoding state %d", dchan->llid,
       dchan->decoding_state);
  return 0;
}

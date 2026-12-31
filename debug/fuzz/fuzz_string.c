/* the bytes of a string channel (json behind its magic, bounds) and of a sig
   channel (a 4 byte length, then the message), as rx_process.c decodes them;
   then messages made of these bytes, whatever the pieces they come in, must
   all be given, as they are */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "io_clownix.h"
#include "../../cloonix/cloonsrc/lib_io_clownix/src/msg_layer.h"

/* every byte read, so ASan sees a read past them */
static volatile unsigned int g_sink;

/* a receiver reads what it is given: all of it, as text */
static void stub_rx(int llid, int len, char *buf)
{
  int i;
  (void) llid;
  if ((len <= 0) || (!buf))
    abort();
  for (i = 0; i < len; i++)
    g_sink += (unsigned char) buf[i];
  g_sink += strlen(buf);
}

static char g_sent[1 << 20], g_given[1 << 20];
static int g_nb_given;

static void keep_rx(int llid, int len, char *buf)
{
  (void) llid;
  if (g_nb_given + len > (int) sizeof(g_given))
    abort();
  memcpy(g_given + g_nb_given, buf, len);
  g_nb_given += len;
}

/* messages of 1 to 64 bytes of data between quotes, fed n bytes at a time */
static void all_given(const uint8_t *data, int size, int json, int n)
{
  static char wire[1 << 20];
  static const char magic[] = "\xCA\xFE\xDE\xCA\xCA\xFE\xDE\xCA";
  t_data_channel dchan;
  int i, at = 0, len, sent = 0, w = 0, m;
  char msg[80], *chunk;
  for (; at < size; at += len)
    {
    len = 1 + data[at] % 64;
    if (len > size - at)
      len = size - at;
    memcpy(msg, "{\"", 2);
    for (i = 0; i < len; i++)
      msg[2 + i] = strchr("\"\\", data[at + i]) ? '{' : data[at + i];
    memcpy(msg + 2 + len, "\"}", 2);
    m = len + 4;
    if (w + m + 8 > (int) sizeof(wire))
      break;
    memcpy(wire + w, json ? magic : "\0\0\0", json ? 8 : 3);
    if (!json)
      wire[w + 3] = m;
    w += json ? 8 : 4;
    memcpy(wire + w, msg, m);
    w += m;
    memcpy(g_sent + sent, msg, m);
    sent += m;
    }
  memset(&dchan, 0, sizeof(dchan));
  dchan.llid = 1;
  dchan.rx_callback = keep_rx;
  dchan.decoding_state = json ? rx_type_ascii_start : rx_type_proxy_sig_start;
  g_nb_given = 0;
  for (i = 0; i < w; i += n)
    {
    n = (n > w - i) ? w - i : n;
    chunk = clownix_malloc(n + 1, 1);
    memcpy(chunk, wire + i, n);
    chunk[n] = 0;
    if (new_rx_to_process(&dchan, n, chunk))
      abort();
    }
  if ((g_nb_given != sent) || memcmp(g_given, g_sent, sent))
    abort();
  rx_delete(&dchan);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  t_data_channel dchan;
  int off = 1, n;
  char *chunk;
  if (size < 2)
    return 0;
  all_given(data + 2, size - 2, data[0] & 1, 1 + data[1]);
  memset(&dchan, 0, sizeof(dchan));
  dchan.llid = 1;
  dchan.rx_callback = stub_rx;
  dchan.decoding_state = (data[0] & 1) ? rx_type_proxy_sig_start :
                                         rx_type_ascii_start;
  /* fed in pieces, the second byte the size of each */
  while (off < (int) size)
    {
    n = 1 + data[1] % 64;
    if (off + n > (int) size)
      n = size - off;
    chunk = clownix_malloc(n + 1, 1);
    memcpy(chunk, data + off, n);
    chunk[n] = 0;
    new_rx_to_process(&dchan, n, chunk);
    off += n;
    }
  rx_delete(&dchan);
  return 0;
}

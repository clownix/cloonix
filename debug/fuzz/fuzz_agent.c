/* the frames of the agent pipe, as doorways reads them from a guest and the
   agent from the host: 16 byte header, payload, cut anywhere */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "io_clownix.h"
#include "agent_wire.h"
#include "rx_pktbuf.h"

/* every byte read, so ASan sees a read past them */
static volatile unsigned int g_sink;

static void on_frame(void *ctx, t_rx_pktbuf *rp)
{
  int i;
  (void) ctx;
  if ((rp->paylen <= 0) || (rp->paylen > MAX_A2D_LEN - 16) ||
      (rp->payload != rp->rawbuf + 16))
    abort();
  for (i = 0; i < rp->paylen; i++)
    g_sink += (unsigned char) rp->payload[i];
}

static void on_desync(void *ctx)
{
  (void) ctx;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static t_rx_pktbuf rp;
  int off = 1, n;
  if (size < 2)
    return 0;
  rx_pktbuf_reset(&rp);
  /* fed in reads of the size the first byte says, as a pipe gives them */
  while (off < (int) size)
    {
    n = 1 + data[0] % 200;
    if (off + n > (int) size)
      n = size - off;
    if (rx_pktbuf_feed(&rp, n, (char *) data + off, NULL, on_frame,
                       on_desync))
      rx_pktbuf_reset(&rp);
    off += n;
    }
  return 0;
}

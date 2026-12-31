/* the frames of the doors port, as doorways_sock.c reads them from any
   client: header, hmac, payload, cut anywhere */
#include "../../cloonix/cloonsrc/lib_io_clownix/src/doorways_sock.c"

/* every byte read, so ASan sees a read past them */
static volatile unsigned int g_sink;
static int g_rx_nb;
static void stub_rx(int llid, int tid, int len_bufraw, char *doors_bufraw,
                    int type, int val, int len, char *buf)
{
  int i;
  (void) llid; (void) tid; (void) len_bufraw; (void) doors_bufraw;
  (void) type; (void) val;
  if ((len <= 0) || (len > MAX_DOORWAYS_BUF_LEN))
    abort();
  for (i = 0; i < len; i++)
    g_sink += (unsigned char) buf[i];
  g_rx_nb += 1;
}

static void sign_frames(char *b, int n)
{
  int off = 0, hs = doorways_header_size(), llid, len, type, val, nb, idx;
  char *pay;
  cipher_change_key("nemoclown");
  while (off + hs <= n)
    {
    idx = local_header_get_info(b + off, &llid, &len, &type, &val, &nb, &pay);
    if ((idx < 0) || (len <= 0) || (len > n - off - hs))
      break;
    set_hmac_password(idx, b + off, len, pay);
    off += hs + len;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static t_llid *lid;
  static char buf[4 * MAX_DOORWAYS_BUF_LEN];
  char why[MAX_PATH_LEN];
  int i, cut;
  if (!lid)
    {
    cipher_myinit();
    lid = calloc(1, sizeof(t_llid));
    lid->llid = 1;
    lid->cb_rx = stub_rx;
    strcpy(lid->passwd, "nemoclown");
    }
  if (size > sizeof(buf) || size < 1)
    return 0;
  memcpy(buf, data, size);
  /* the first byte >= 0x80: each frame signed, so that the fuzz goes past
     the hmac to the sequence of the frames */
  if (buf[0] & 0x80)
    sign_frames(buf + 1, size - 1);
  memset(&(lid->rx_pktdoors), 0, sizeof(t_rx_pktdoors));
  /* a first frame, that may ask for the next ones not signed */
  lid->bare = 0;
  lid->born_ms = 1;
  /* the first byte says where the read is cut in two */
  cut = buf[0] % (size);
  for (i = 0; i < 2; i++)
    {
    int off = i ? cut : 1, n = i ? (int) size - cut : cut - 1;
    if (n <= 0)
      continue;
    memset(why, 0, sizeof(why));
    if (rx_doorways(lid, n, buf + off, why))
      break;
    }
  return 0;
}

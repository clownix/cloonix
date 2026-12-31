/* a running sat of 2 gateways and 4 terminals: its settings as a client
   gives them (cnf <sat> ...), and frames of the machines behind it, a few
   ticks after each */
/* build: -ICLOONSRC/sat/src CLOONSRC/sat/src/sat_[!mt]*.c CLOONSRC/sat/src/sat_tab.c CLOONSRC/sat/src/radio_item.c CLOONSRC/glob_include/item_warn.c -Wl,--wrap=item_tx,--wrap=warn_bound */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "io_clownix.h"
#include "sat.h"

/* before those of radio_item.c and item_warn.c */
void __wrap_item_tx(int side, uint8_t *d, int len)
{
  (void) side; (void) d; (void) len;
}

void __wrap_warn_bound(const char *what, int who)
{
  (void) what; (void) who;
}

static uint64_t g_now = 1000000;

static void ticks(int nb)
{
  while (nb--)
    {
    g_now += 1000;
    sat_tick(g_now);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static int init;
  char line[4096], why[MAX_PATH_LEN];
  uint8_t *f;
  size_t len;
  if (!init)
    {
    sat_init(2, 4);
    ticks(3000);
    init = 1;
    }
  if ((size < 1) || (size >= sizeof(line)))
    return 0;
  if (data[0] & 0x80)
    while (size >= 3)
      {
      /* a frame of the machines behind a side */
      len = data[1] | ((data[2] & 7) << 8);
      if (len > size - 3)
        len = size - 3;
      f = calloc(1, len + 14);
      memcpy(f, data + 3, len);
      sat_rx((data[0] & 0x7F) % 6, f, (len < 14) ? 14 : len, g_now);
      free(f);
      ticks(data[2] >> 3);
      data += 3 + len;
      size -= 3 + len;
      }
  else
    {
    memcpy(line, data, size);
    line[size] = 0;
    sat_cnf(line, why, sizeof(why), g_now);
    }
  ticks(4);
  return 0;
}

/* an lte with an en-gnb beside its 3 cells, 2 pdns and 8 phones registered:
   its settings as a client gives them (cnf <lte> ...), and frames of the
   machines behind its phones and its pdns, a few ticks after each */
/* build: -ICLOONSRC/lte/src CLOONSRC/lte/src/lte_[!mt]*.c CLOONSRC/lte/src/lte_mac.c CLOONSRC/lte/src/lte_tab.c CLOONSRC/lte/src/nr_*.c CLOONSRC/lte/src/radio_item.c CLOONSRC/glob_include/item_warn.c -Wl,--wrap=item_tx,--wrap=warn_bound */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "io_clownix.h"
#include "lte.h"
#ifndef GNB
#define GNB 1
#endif
#define PDN 2
#define UE 8

static uint64_t g_now = 1000000;

/* before those of radio_item.c and item_warn.c */
void __wrap_item_tx(int side, uint8_t *d, int len)
{
  volatile uint8_t c = 0;
  (void) side;
  while (len > 0)
    c ^= d[--len];
}

void __wrap_warn_bound(const char *what, int who)
{
  (void) what; (void) who;
}

static void ticks(int nb)
{
  while (nb--)
    {
    g_now += 1000;
    lte_tick(g_now);
    }
}

/* Of a side, to its item: ip with its header made right, ipv6, arp, or all
   of it as it comes. */
static void frame(int side, int kind, const uint8_t *data, int len)
{
  static const uint8_t type[4][2] = { { 8, 0 }, { 0x86, 0xDD }, { 8, 6 } };
  int off = (kind == 3) ? 0 : 14, u = side - PDN + 1, i;
  uint8_t *f = malloc(off + len + 14);
  uint32_t sum = 0, ip;
  memset(f, 0, off + len + 14);
  memcpy(f + off, data, len);
  if (off)
    {
    memcpy(f, (u > 0) ? g_lte.ue[u].mac : g_lte.pdn[side + 1].mac, 6);
    memcpy(f + 6, "\2\0\0\0\0\1", 6);
    memcpy(f + 12, type[kind], 2);
    }
  if ((kind == 0) && (len >= 20))
    {
    ip = (u > 0) ? g_lte.ue[u].ip : g_lte.pdn[side + 1].ip;
    f[14] = 0x45;
    f[16] = len >> 8;
    f[17] = len;
    f[24] = f[25] = 0;
    for (i = 0; i < 4; i++)
      f[((u > 0) ? 26 : 30) + i] = ip >> (24 - 8 * i);
    for (i = 14; i < 34; i += 2)
      sum += (f[i] << 8) | f[i + 1];
    sum = (sum & 0xFFFF) + (sum >> 16);
    sum = ~(sum + (sum >> 16));
    f[24] = sum >> 8;
    f[25] = sum;
    }
  lte_rx(side, f, (off + len < 14) ? 14 : off + len);
  free(f);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static int init;
  char line[4096], why[MAX_PATH_LEN];
  size_t len;
  if (!init)
    {
#if GNB == 0
    g_rat = g_rat_item = &g_rat_nr;
#endif
    lte_init(3, GNB, PDN, UE);
    ticks(3000);
    init = 1;
    }
  if ((size < 1) || (size >= sizeof(line)))
    return 0;
  if (data[0] & 0x80)
    while (size >= 3)
      {
      len = data[1] | ((data[2] & 7) << 8);
      if (len > size - 3)
        len = size - 3;
      if (len > 1500)
        len = 1500;
      frame((data[0] & 0x7F) % (PDN + UE), data[2] >> 6, data + 3, len);
      ticks(1 + ((data[2] >> 3) & 7));
      data += 3 + len;
      size -= 3 + len;
      }
  else
    {
    memcpy(line, data, size);
    line[size] = 0;
    lte_cnf(line, why, sizeof(why), g_now);
    }
  ticks(4);
  return 0;
}

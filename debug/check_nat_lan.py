#!/usr/bin/env python3
"""check_nat_lan - the dhcp of a nat, nat_lan.c compiled with the sanitizers
and asked by machines played here: the first gets 10.117.0.10 at once, the
next one an address of its own once the first is seen there, the place of the
first when it is gone; an address kept from another net is refused, one of the
nat that is free is given back, one taken by hand or declined is given to
nobody; the 100 all given. In ipv6: it has the last word for its own address
only, and is silent for the one a machine has taken, heard or not since. Then
frames of random bytes. No net, no root.

    python3 debug/check_nat_lan.py
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "../cloonix/cloonsrc")
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include "io_clownix.h"
#include "nat_sock.h"
#include "nat.h"

time_t g_now = 1000;
uint8_t g_mac[6] = { 2, 0, 0, 0, 0, 1 };
t_nat_info g_info;
char *get_cloonix_name(void)
{
  return "check";
}
static uint8_t g_sent[2000];
static int g_len, g_arps, g_ko, g_said;

void cloonix_log_forward(const char *line)
{
  g_said += (strstr(line, "the 100 addresses of its dhcp") != NULL);
}

void to_guest(struct virtio_net_hdr *h, uint8_t *f, int len)
{
  (void) h;
  if ((f[12] == 8) && (f[13] == 6))
    g_arps += 1;
  else
    {
    memcpy(g_sent, f, len);
    g_len = len;
    }
}

static void told(int ok, const char *what)
{
  g_ko += !ok;
  printf("%s %s\n", ok ? "ok  " : "KO  ", what);
}

static void frame(uint8_t *f, int len)
{
  static uint8_t *b;
  t_pkt p;
  free(b);
  /* to its byte, for the sanitizer */
  b = malloc(len);
  memcpy(b, f, len);
  if (lan_rx(b, len))
    return;
  memset(&p, 0, sizeof(p));
  p.f = b;
  p.len = len;
  if (pkt_parse(&p))
    return;
  if (p.proto == IPPROTO_ICMPV6)
    lan_icmp6(&p);
  else
    lan_dhcp(&p);
}

/* machine m asks who has fd00::<n>, or the router, n 0; from no address, it
   tries it for itself: the flags of the answer, 0 for none */
static int who_has(int m, int n, int from)
{
  uint8_t f[78] = { 0x33, 0x33, 0xff, 0, 0, n, 2, 0, 0, 0, 0, m, 0x86, 0xdd,
                    0x60, 0, 0, 0, 0, 24, 58, 255 };
  if (from)
    {
    f[22] = 0xfd;
    f[37] = m;
    }
  memcpy(f + 38, "\xff\x02\0\0\0\0\0\0\0\0\0\1\xff", 13);
  f[53] = n;
  f[54] = 135;
  f[62] = 0xfd;
  f[77] = n;
  if (!n)
    memcpy(f + 62, g_gw6.a, 16);
  g_len = 0;
  frame(f, sizeof(f));
  return (g_len > 78) && (g_sent[54] == 136) && (g_sent[5] == m) ?
         g_sent[58] : 0;
}

/* a discover 1 or a request 3 of machine m */
static void ask(int m, int type, const char *want)
{
  uint8_t f[600], *u = f + 34, *q = u + 8, *o = q + 240;
  uint32_t ip = want ? inet_addr(want) : 0;
  int len;
  memset(f, 0, sizeof(f));
  memset(f, 0xff, 6);
  f[6] = 2;
  f[11] = m;
  f[12] = 8;
  f[14] = 0x45;
  f[22] = 64;
  f[23] = 17;
  memset(f + 30, 0xff, 4);
  u[1] = 68;
  u[3] = 67;
  q[0] = q[1] = 1;
  q[2] = 6;
  memcpy(q + 28, f + 6, 6);
  memcpy(q + 236, "\x63\x82\x53\x63", 4);
  *o++ = 53;
  *o++ = 1;
  *o++ = type;
  if (want)
    {
    *o++ = 50;
    *o++ = 4;
    memcpy(o, &ip, 4);
    o += 4;
    }
  *o++ = 255;
  len = o - f;
  f[16] = (len - 14) >> 8;
  f[17] = (len - 14) & 255;
  u[4] = (len - 34) >> 8;
  u[5] = (len - 34) & 255;
  g_len = 0;
  frame(f, len);
}

/* the last byte of its address, -1 a refusal, 0 nothing yet */
static int given(int m)
{
  uint8_t *q = g_sent + 42;
  if ((!g_len) || (q[28 + 5] != m))
    return 0;
  if (q[242] == 6)
    return -1;
  return memcmp(q + 16, "\x0a\x75\x00", 3) ? 0 : q[19];
}

static int full(int m)
{
  int a;
  ask(m, 1, NULL);
  a = given(m);
  ask(m, 3, NULL);
  return (a == given(m)) ? a : 0;
}

/* machine m says it has 10.117.0.<n> */
static void arp(int m, int n)
{
  uint8_t f[60] = { 2, 0, 0, 0, 0, 1, 2, 0, 0, 0, 0, m, 8, 6, 0, 1, 8, 0, 6, 4,
                    0, 2, 2, 0, 0, 0, 0, m, 10, 117, 0, n, 2, 0, 0, 0, 0, 1,
                    10, 117, 0, 1 };
  frame(f, sizeof(f));
}

int main(void)
{
  uint8_t f[600];
  int i, k, n, a;
  setvbuf(stdout, NULL, _IOLBF, 0);
  lan_init();
  told(full(20) == 10, "the first machine: 10.117.0.10 at once");
  told(full(20) == 10, "asked again, the same");
  g_arps = 0;
  ask(21, 1, NULL);
  told((g_len == 0) && (g_arps == 1), "a second one: the first is asked");
  arp(20, 10);
  told(given(21) == 11, "the first is there: 10.117.0.11");
  told(full(21) == 11, "and its request");
  ask(22, 1, NULL);
  ask(22, 1, NULL);
  g_now += 1;
  lan_tick(0);
  told(g_len == 0, "a third one, not answered before 1 s");
  g_now += 1;
  lan_tick(0);
  told(given(22) == 10, "the first has not answered: the third has its place");
  told(full(22) == 10, "and its request");
  ask(20, 3, "10.117.0.10");
  arp(22, 10);
  told(given(20) == -1, "the first is back, its address is taken: refused");
  told(full(20) == 12, "then another");
  ask(23, 3, "192.168.1.5");
  arp(22, 10);
  told(given(23) == -1, "an address of another net: refused");
  ask(24, 3, "10.117.0.40");
  told(given(24) == 40, "a free one it had of this nat: kept");
  ask(24, 4, "10.117.0.40");
  told(full(24) == 0, "one it declines, a silent machine has it: asked again");
  arp(22, 10);
  told(given(24) == 14, "another, and that one is for nobody");
  arp(99, 15);
  for (i = 25, n = 0; i < 28; i++)
    {
    ask(i, 1, NULL);
    arp(22, 10);
    n = n * 100 + given(i);
    }
  told(n == 161718, "10.117.0.15 taken by hand: not given");
  told(full(23) == 13, "the one refused has its own");
  for (i = 100, k = 0; i < 250; i++)
    {
    ask(i, 1, NULL);
    arp(22, 10);
    a = given(i);
    k += (a >= 10) && (a < 110);
    }
  told((k == 150) && g_said, "150 machines more: an address for each, a "
       "warning");
  g_info.addr6[0] = 0xfd;
  g_info.addr6[15] = 200;
  told(who_has(20, 0, 1) == 0xe0, "its router address in ipv6: the last word");
  told(who_has(20, 9, 1) == 0xc0, "one of the /64 of the host: another machine "
       "may still say it is its own");
  told(who_has(21, 9, 0) == 0, "a machine takes that one: let be");
  told(who_has(20, 9, 1) == 0, "asked by another, silent: it is of the lan");
  srand(5);
  for (i = 0; i < 400000; i++)
    {
    ask(rand() & 255, 1 + (rand() & 7), (rand() & 1) ? "10.117.0.99" : NULL);
    n = 1 + rand() % 599;
    for (k = 0; k < n; k++)
      f[k] = rand();
    f[12] = 8;
    f[13] = (rand() & 1) ? 6 : 0;
    if (!(rand() & 3))
      {
      f[12] = 0x86;
      f[13] = 0xdd;
      f[14] = 0x60;
      f[18] = (n - 54) >> 8;
      f[19] = (n - 54) & 255;
      f[20] = (rand() & 1) ? 58 : 17;
      if (f[20] == 58)
        f[54] = 128 + (rand() & 15);
      f[56] = 547 >> 8;
      f[57] = 547 & 255;
      }
    else if (rand() & 1)
      {
      f[14] = 0x45;
      f[23] = 17;
      f[36] = 0;
      f[37] = 67;
      f[16] = (n - 14) >> 8;
      f[17] = (n - 14) & 255;
      if (n > 282)
        memcpy(f + 278, "\x63\x82\x53\x63", 4);
      f[42] = f[43] = 1;
      f[44] = 6;
      }
    if (n > 14)
      frame(f, n);
    if (!(rand() & 63))
      {
      g_now += 1;
      lan_tick(rand() & 1);
      }
    }
  told(1, "400000 frames of random bytes: no fault");
  return g_ko;
}
"""


def main():
    with tempfile.TemporaryDirectory(prefix="nat_lan") as work:
        with open(work + "/main.c", "w") as fd:
            fd.write(MAIN)
        io = SRC + "/lib_io_clownix"
        subprocess.run(
            ["gcc", "-g", "-O1", "-Wall", "-fsanitize=address,undefined",
             "-fno-sanitize=alignment", "-I", SRC + "/glob_include", "-I",
             io + "/include", "-I", SRC + "/nat/src", "-I", SRC +
             "/proxymous/src", "-o", work + "/lan", work + "/main.c",
             SRC + "/nat/src/nat_lan.c", SRC + "/nat/src/nat_pkt.c",
             SRC + "/glob_include/net_bytes.c", "-lpthread"], check=True)
        r = subprocess.run([work + "/lan"], capture_output=True, text=True,
                           timeout=300)
    print(r.stdout, end="")
    if r.returncode:
        print(r.stderr[-3000:])
        sys.exit("KO")
    print("[DONE]")


if __name__ == "__main__":
    main()

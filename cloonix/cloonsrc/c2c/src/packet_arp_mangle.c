/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>

#include "io_clownix.h"
#include "ways.h"
#include "net_bytes.h"
#include "packet_arp_mangle.h"

#define MAC_HEADER 14
#define IP_HEADER 20

static uint8_t g_wif_hwaddr[6];

typedef struct t_association
{
  uint32_t ip;
  uint8_t mac[6];
  struct t_association *next;
} t_association;

/* the threads of both directions learn and read it */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static t_association *head_association;
/* past the bound all are learned again */
#define ASSOCIATIONS_MAX 4096
static int g_nb;

static void associations_clear(void)
{
  t_association *cur;
  thread_say("mac_mangle: %d addresses learnt, the most it keeps, learned "
             "again", g_nb);
  while ((cur = head_association))
    {
    head_association = cur->next;
    free(cur);
    }
  g_nb = 0;
}

static uint8_t *get_association(uint32_t ip)
{
  t_association *cur = head_association;
  while (cur && (cur->ip != ip))
    cur = cur->next;
  return cur ? cur->mac : NULL;
}

static void associate_privates(uint32_t ip, uint8_t *mac)
{
  uint8_t *was = get_association(ip);
  t_association *cur;
  if (was)
    {
    memcpy(was, mac, 6);
    return;
    }
  if (g_nb >= ASSOCIATIONS_MAX)
    associations_clear();
  cur = (t_association *) malloc(sizeof(t_association));
  if (!cur)
    KOUT("ERROR out of memory");
  cur->ip = ip;
  memcpy(cur->mac, mac, 6);
  cur->next = head_association;
  head_association = cur;
  g_nb += 1;
}

static int tst_ip_input(int len, uint8_t *data)
{
  static t_say say;
  int ip_len = get16(data + 2), hdr = (data[0] & 0x0F) * 4;
  if ((hdr < IP_HEADER) || (len <= hdr) || ((data[0] & 0xF0) != 0x40))
    {
    if (say_due(&say))
      thread_say("mac_mangle: bad IP version or header, %d bytes, first byte "
                 "%02X", len, data[0]);
    }
  else if ((ip_len > len) && (ip_len != len + MAC_HEADER) &&
           (ip_len != len + MAC_HEADER - END_FRAME_ADDED_CHECK_LEN))
    {
    if (say_due(&say))
      thread_say("mac_mangle: IP length %d, %d bytes received", ip_len, len);
    }
  else if (!sum_end(0, data, hdr))
    return 0;
  else if (say_due(&say))
    thread_say("mac_mangle: bad IP checksum");
  return -1;
}

/* the sender of an arp is at 22, its ip at 28, the target at 32 and 38 */
static void arp_mangle(int udp2tap, uint8_t *data)
{
  uint8_t *mac;
  if (udp2tap)
    {
    associate_privates(get32(data + 28), data + 22);
    if (!(data[6] & 1))
      memcpy(data + 6, g_wif_hwaddr, 6);
    memcpy(data + 22, g_wif_hwaddr, 6);
    return;
    }
  mac = get_association(get32(data + 38));
  if (!mac)
    return;
  if (!(data[0] & 1))
    memcpy(data, mac, 6);
  memcpy(data + 32, mac, 6);
}

static void ip_mangle(int udp2tap, uint8_t *data)
{
  uint8_t *mac;
  if (udp2tap && !(data[6] & 1))
    {
    associate_privates(get32(data + 26), data + 6);
    memcpy(data + 6, g_wif_hwaddr, 6);
    }
  else if ((!udp2tap) && !memcmp(g_wif_hwaddr, data, 6))
    {
    mac = get_association(get32(data + 30));
    if (mac)
      memcpy(data, mac, 6);
    }
}

void packet_arp_mangle(int udp2tap, int len, uint8_t *data)
{
  static t_say say;
  int type;
  pthread_mutex_lock(&g_lock);
  /* eth 14 + arp 28 */
  if (len < 42)
    {
    if (say_due(&say))
      thread_say("mac_mangle: packet of %d bytes, too short", len);
    }
  else
    {
    type = get16(data + 12);
    if ((type == 0x0806) && ((data[21] == 1) || (data[21] == 2)))
      arp_mangle(udp2tap, data);
    else if ((type == 0x0800) &&
             (!tst_ip_input(len - MAC_HEADER, data + MAC_HEADER)))
      ip_mangle(udp2tap, data);
    }
  pthread_mutex_unlock(&g_lock);
}

void set_arp_mangle_mac_hwaddr(uint8_t *mac)
{
  memcpy(g_wif_hwaddr, mac, 6);
}

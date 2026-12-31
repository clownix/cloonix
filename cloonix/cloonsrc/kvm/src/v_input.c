/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A keyboard, and a mouse that says where it is as a tablet does. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <linux/input.h>
#include <linux/virtio_input.h>
#include "kvm.h"

#define INPUT_QSIZE 64
/* events the guest has given no room for yet */
#define LATE 1024
#define ABS_TOP 32767

typedef struct t_input {
  t_vdev dev;
  uint8_t keys[KEY_CNT / 8], abs, rel[2];
  uint16_t product;
  struct virtio_input_event late[LATE];
  unsigned put, got;
} t_input;

static t_input g_key, g_tab;

/* the codes of a pc keyboard behind 0xE0, those before are as linux has them */
static const struct { uint8_t scan, key; } g_e0[] = {
  { 0x1C, KEY_KPENTER }, { 0x1D, KEY_RIGHTCTRL }, { 0x20, KEY_MUTE },
  { 0x2E, KEY_VOLUMEDOWN }, { 0x30, KEY_VOLUMEUP }, { 0x35, KEY_KPSLASH },
  { 0x37, KEY_SYSRQ }, { 0x38, KEY_RIGHTALT }, { 0x46, KEY_PAUSE },
  { 0x47, KEY_HOME }, { 0x48, KEY_UP }, { 0x49, KEY_PAGEUP },
  { 0x4B, KEY_LEFT }, { 0x4D, KEY_RIGHT }, { 0x4F, KEY_END },
  { 0x50, KEY_DOWN }, { 0x51, KEY_PAGEDOWN }, { 0x52, KEY_INSERT },
  { 0x53, KEY_DELETE }, { 0x5B, KEY_LEFTMETA }, { 0x5C, KEY_RIGHTMETA },
  { 0x5D, KEY_COMPOSE } };

static void bit(uint8_t *b, int n)
{
  b[n / 8] |= 1 << (n % 8);
}

/* the answer of what the driver selected, in its config */
static void selected(t_input *in)
{
  struct virtio_input_config *c = (struct virtio_input_config *) in->dev.cfg;
  uint8_t *b = c->u.bitmap;
  memset(b, 0, 128);
  c->size = 0;
  switch (c->select)
    {
    case VIRTIO_INPUT_CFG_ID_NAME:
      c->size = snprintf(c->u.string, 128, "cloonix %s", in->dev.name);
      break;
    case VIRTIO_INPUT_CFG_ID_DEVIDS:
      c->u.ids.bustype = BUS_VIRTUAL;
      c->u.ids.vendor = 0x0627;
      c->u.ids.product = in->product;
      c->u.ids.version = 1;
      c->size = sizeof(c->u.ids);
      break;
    case VIRTIO_INPUT_CFG_EV_BITS:
      if (c->subsel == EV_KEY)
        {
        memcpy(b, in->keys, sizeof(in->keys));
        c->size = sizeof(in->keys);
        }
      else if ((c->subsel == EV_ABS) && in->abs)
        {
        b[0] = in->abs;
        c->size = 1;
        }
      else if ((c->subsel == EV_REL) && (in->rel[0] || in->rel[1]))
        {
        memcpy(b, in->rel, 2);
        c->size = 2;
        }
      else if ((c->subsel == EV_REP) && (!in->abs))
        c->size = 1;
      break;
    case VIRTIO_INPUT_CFG_ABS_INFO:
      if (in->abs && (c->subsel <= ABS_Y))
        {
        c->u.abs.max = ABS_TOP;
        c->size = sizeof(c->u.abs);
        }
      break;
    }
}

static void cfg_out(t_vdev *dev, uint32_t at, int size, uint8_t *data)
{
  if ((at + size <= 2) && (size <= 2))
    {
    memcpy(dev->cfg + at, data, size);
    selected((t_input *) dev->own);
    }
}

/* what waits, given as the driver has room; its queue locked */
static void pour(t_input *in)
{
  t_vq *q = &in->dev.q[0];
  t_seg s[SEGS_MAX];
  int head, nb;
  do
    {
    while ((in->put != in->got) && ((head = vq_take(q, s, &nb)) >= 0))
      {
      if (s[0].in && (s[0].len >= sizeof(in->late[0])))
        memcpy(s[0].at, &in->late[in->got % LATE], sizeof(in->late[0]));
      vq_give(q, head, sizeof(in->late[0]));
      in->got++;
      }
    } while ((in->put != in->got) && vq_waits(q));
  vq_irq(&in->dev, q);
}

static void event(t_input *in, int type, int code, int value)
{
  t_vq *q = &in->dev.q[0];
  struct virtio_input_event e = { type, code, value };
  pthread_mutex_lock(&q->lock);
  /* a guest without the driver: what is typed is for nobody */
  if (!q->on)
    in->got = in->put;
  else if (in->put - in->got == LATE)
    KERR("WARNING its %s: %d events not read by the guest, one lost",
         in->dev.name, LATE);
  else
    in->late[in->put++ % LATE] = e;
  if (type == EV_SYN)
    pour(in);
  pthread_mutex_unlock(&q->lock);
}

static void room(void *arg)
{
  t_input *in = (t_input *) arg;
  vq_rung(&in->dev.q[0]);
  pthread_mutex_lock(&in->dev.q[0].lock);
  pour(in);
  pthread_mutex_unlock(&in->dev.q[0].lock);
}

/* scan: that of a pc keyboard, 0x80 for those behind 0xE0 */
void input_key(int scan, int down)
{
  unsigned i;
  int key = (scan < 0x80) ? scan : 0;
  for (i = 0; (scan & 0x80) && (i < sizeof(g_e0) / sizeof(g_e0[0])); i++)
    if (g_e0[i].scan == (scan & 0x7F))
      key = g_e0[i].key;
  if ((key == 0) || (!g_key.dev.name))
    return;
  event(&g_key, EV_KEY, key, down);
  event(&g_key, EV_SYN, SYN_REPORT, 0);
}

/* the buttons of vnc: left, middle, right, then the wheel up and down */
void input_mouse(int buttons, int x, int y, int wide, int high)
{
  static const uint16_t btn[3] = { BTN_LEFT, BTN_MIDDLE, BTN_RIGHT };
  static int was;
  int i, now = buttons & ~was, moved = buttons ^ was;
  if (!g_tab.dev.name)
    return;
  event(&g_tab, EV_ABS, ABS_X, (int64_t) x * ABS_TOP / (wide > 1 ? wide - 1 : 1));
  event(&g_tab, EV_ABS, ABS_Y, (int64_t) y * ABS_TOP / (high > 1 ? high - 1 : 1));
  for (i = 0; i < 3; i++)
    if (moved & (1 << i))
      event(&g_tab, EV_KEY, btn[i], (buttons >> i) & 1);
  if (now & 0x18)
    event(&g_tab, EV_REL, REL_WHEEL, (now & 8) ? 1 : -1);
  if (now & 0x60)
    event(&g_tab, EV_REL, REL_HWHEEL, (now & 0x40) ? 1 : -1);
  event(&g_tab, EV_SYN, SYN_REPORT, 0);
  was = buttons;
}

/* the lights of the keyboard: taken, shown nowhere */
static uint32_t light(t_vdev *dev, t_seg *s, int nb)
{
  (void) dev; (void) s; (void) nb;
  return 0;
}

static void lights(void *arg)
{
  t_input *in = (t_input *) arg;
  vq_serve(&in->dev, &in->dev.q[1], light);
}

static void add(t_input *in, const char *name, int product)
{
  in->dev.name = name;
  in->product = product;
  in->dev.type = 18;
  in->dev.nq = 2;
  in->dev.qsize = INPUT_QSIZE;
  in->dev.own = in;
  in->dev.cfg_len = 8 + 128;
  in->dev.cfg_out = cfg_out;
  virtio_add(&in->dev, 0x098000, NEXT_SLOT);
  loop_add(in->dev.q[0].kick, room, in);
  loop_add(in->dev.q[1].kick, lights, in);
}

void input_add(void)
{
  unsigned i;
  for (i = 1; i < 128; i++)
    bit(g_key.keys, i);
  add(&g_key, "keyboard", 1);
  bit(g_tab.keys, BTN_LEFT);
  bit(g_tab.keys, BTN_RIGHT);
  bit(g_tab.keys, BTN_MIDDLE);
  g_tab.abs = (1 << ABS_X) | (1 << ABS_Y);
  bit(g_tab.rel, REL_WHEEL);
  bit(g_tab.rel, REL_HWHEEL);
  add(&g_tab, "tablet", 2);
}

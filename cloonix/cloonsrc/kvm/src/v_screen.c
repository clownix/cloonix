/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The screen: a virtio display of two dimensions, whose driver says what it
   has drawn, shown to the vnc of a web page on a unix socket. The picture
   stays in the memory of the guest, it is read there when it is sent. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <endian.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <linux/virtio_gpu.h>
#include "net_bytes.h"
#include "kvm.h"

#define GPU_QSIZE 64
#define WIDE 1280
#define HIGH 800
#define SIDE_MAX 4096
#define VIEWS_MAX 4
#define PICS_MAX 256
/* their pieces of memory, for all */
#define PARTS_MAX (1 << 18)
#define CMD_MAX (1 << 20)
#define TILE 16
#define MARKS ((SIDE_MAX / TILE) * (SIDE_MAX / TILE) / 8)
/* the longest message of a page */
#define IN_MAX (256 * 1024)

#define ENC_HEXTILE 5
#define ENC_SIZE (-223)
#define ENC_KEYS (-258)
#define ENC_CURSOR 0x574D5664

/* a picture of the guest: its pieces of memory, one after the other */
typedef struct t_pic {
  uint32_t id, wide, high, nb;
  struct { uint8_t *at; uint32_t len; uint64_t from; } *part;
  struct t_pic *next;
} t_pic;

typedef struct t_view {
  int fd, step;                        /* of its greeting */
  int hextile, sizes, keys, cursors;
  int asked, wants_all, new_size, new_keys, new_cursor;
  int rs, gs, bs;                      /* where its colors are */
  uint8_t *in;
  uint32_t in_len;
  uint8_t *out;
  uint64_t out_len, out_at, out_max;
  uint8_t dirty[MARKS];
  int dirt;
  uint32_t *has;                       /* the screen as it was sent */
  uint32_t has_w, has_h;
} t_view;

static t_vdev g_gpu;
static pthread_mutex_t g_mine = PTHREAD_MUTEX_INITIALIZER;
static t_pic *g_pics;
static int g_pics_nb, g_parts_nb;
static uint32_t g_shown;               /* the picture on the screen, 0 none */
static uint32_t g_x, g_y, g_sw = WIDE, g_sh = HIGH;
static t_view g_view[VIEWS_MAX];
static int g_listen, g_wake;
static uint32_t g_cur[64 * 64], g_cur_x, g_cur_y;
static int g_cur_on;
static uint8_t *g_cmd;

static t_pic *pic(uint32_t id)
{
  t_pic *p = g_pics;
  while (p && (p->id != id))
    p = p->next;
  return p;
}

static void pic_bare(t_pic *p)
{
  g_parts_nb -= p->nb;
  free(p->part);
  p->part = NULL;
  p->nb = 0;
}

static void pic_drop(uint32_t id)
{
  t_pic **p = &g_pics, *gone;
  while (*p && ((*p)->id != id))
    p = &(*p)->next;
  gone = *p;
  if (!gone)
    return;
  *p = gone->next;
  g_pics_nb--;
  pic_bare(gone);
  free(gone);
}

/* n pixels of a line of a picture, black where it has no memory */
static void pic_line(t_pic *p, uint32_t x, uint32_t y, uint32_t n, uint32_t *to)
{
  uint64_t off = ((uint64_t) y * p->wide + x) * 4, in;
  uint32_t len = n * 4, lo = 0, hi = p->nb, mid, k;
  uint8_t *out = (uint8_t *) to;
  while (hi - lo > 1)
    {
    mid = (lo + hi) / 2;
    if (p->part[mid].from <= off)
      lo = mid;
    else
      hi = mid;
    }
  for (; len && (lo < p->nb); lo++)
    {
    in = off - p->part[lo].from;
    if (in >= p->part[lo].len)
      break;
    k = p->part[lo].len - in;
    if (k > len)
      k = len;
    memcpy(out, p->part[lo].at + in, k);
    out += k;
    off += k;
    len -= k;
    }
  memset(out, 0, len);
}

/* the tiles a rectangle of the screen touches, to be sent to each page */
static void drawn(int64_t x, int64_t y, int64_t w, int64_t h)
{
  int64_t tx, ty, x2 = x + w, y2 = y + h;
  uint32_t t;
  int i;
  if (x < 0)
    x = 0;
  if (y < 0)
    y = 0;
  if (x2 > g_sw)
    x2 = g_sw;
  if (y2 > g_sh)
    y2 = g_sh;
  if ((x >= x2) || (y >= y2))
    return;
  for (i = 0; i < VIEWS_MAX; i++)
    {
    if (g_view[i].fd < 0)
      continue;
    for (ty = y / TILE; ty <= (y2 - 1) / TILE; ty++)
      for (tx = x / TILE; tx <= (x2 - 1) / TILE; tx++)
        {
        t = ty * (SIDE_MAX / TILE) + tx;
        g_view[i].dirty[t / 8] |= 1 << (t % 8);
        }
    g_view[i].dirt = 1;
    }
}

static void shown(uint32_t id, struct virtio_gpu_rect *r)
{
  uint32_t w = id ? r->width : WIDE, h = id ? r->height : HIGH;
  int i;
  g_shown = id;
  g_x = id ? r->x : 0;
  g_y = id ? r->y : 0;
  if ((w != g_sw) || (h != g_sh))
    for (i = 0; i < VIEWS_MAX; i++)
      g_view[i].new_size = 1;
  g_sw = w;
  g_sh = h;
  drawn(0, 0, w, h);
}

/* its pieces of memory given to a picture */
static int pic_memory(uint8_t *cmd, uint32_t len)
{
  struct virtio_gpu_resource_attach_backing *a = (void *) cmd;
  struct virtio_gpu_mem_entry *e = (void *) (a + 1);
  uint64_t from = 0;
  t_pic *p;
  uint32_t i;
  if ((len < sizeof(*a)) || (!(p = pic(a->resource_id))) || p->part ||
      ((uint64_t) a->nr_entries * sizeof(*e) > len - sizeof(*a)))
    return -1;
  if (a->nr_entries > (uint32_t) (PARTS_MAX - g_parts_nb))
    {
    KERR("WARNING its display: pictures in more than %d pieces of memory",
         PARTS_MAX);
    return -1;
    }
  p->part = calloc(a->nr_entries + 1, sizeof(p->part[0]));
  if (!p->part)
    return -1;
  for (i = 0; i < a->nr_entries; i++)
    {
    p->part[i].at = ram(e[i].addr, e[i].length);
    if (!p->part[i].at)
      {
      pic_bare(p);
      return -1;
      }
    p->part[i].len = e[i].length;
    p->part[i].from = from;
    from += e[i].length;
    p->nb = i + 1;
    g_parts_nb++;
    }
  return 0;
}

static int pic_new(struct virtio_gpu_resource_create_2d *c)
{
  t_pic *p;
  if ((!c->resource_id) || pic(c->resource_id) || (g_pics_nb == PICS_MAX) ||
      (!c->width) || (!c->height) || (c->width > SIDE_MAX) ||
      (c->height > SIDE_MAX))
    return -1;
  p = calloc(1, sizeof(t_pic));
  if (!p)
    return -1;
  p->id = c->resource_id;
  p->wide = c->width;
  p->high = c->height;
  p->next = g_pics;
  g_pics = p;
  g_pics_nb++;
  return 0;
}

/* one command of the driver; the length of the answer */
static uint32_t command(uint8_t *cmd, uint32_t len, uint8_t *answer)
{
  struct virtio_gpu_ctrl_hdr *h = (void *) cmd, *a = (void *) answer;
  struct virtio_gpu_resp_display_info *info = (void *) answer;
  struct virtio_gpu_set_scanout *s = (void *) cmd;
  struct virtio_gpu_resource_flush *f = (void *) cmd;
  struct virtio_gpu_resource_detach_backing *d = (void *) cmd;
  uint32_t n = sizeof(*a);
  t_pic *p;
  int bad = 0;
  memset(answer, 0, sizeof(*info));
  a->type = VIRTIO_GPU_RESP_OK_NODATA;
  switch (h->type)
    {
    case VIRTIO_GPU_CMD_GET_DISPLAY_INFO:
      a->type = VIRTIO_GPU_RESP_OK_DISPLAY_INFO;
      info->pmodes[0].r.width = WIDE;
      info->pmodes[0].r.height = HIGH;
      info->pmodes[0].enabled = 1;
      n = sizeof(*info);
      break;
    case VIRTIO_GPU_CMD_RESOURCE_CREATE_2D:
      bad = (len < sizeof(struct virtio_gpu_resource_create_2d)) ||
            pic_new((void *) cmd);
      break;
    case VIRTIO_GPU_CMD_RESOURCE_UNREF:
      if (d->resource_id == g_shown)
        shown(0, NULL);
      pic_drop(d->resource_id);
      break;
    case VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING:
      bad = pic_memory(cmd, len);
      break;
    case VIRTIO_GPU_CMD_RESOURCE_DETACH_BACKING:
      p = pic(d->resource_id);
      if (p)
        pic_bare(p);
      break;
    case VIRTIO_GPU_CMD_SET_SCANOUT:
      p = pic(s->resource_id);
      if ((len < sizeof(*s)) || s->scanout_id ||
          (s->resource_id && ((!p) || (!s->r.width) || (!s->r.height) ||
           ((uint64_t) s->r.x + s->r.width > p->wide) ||
           ((uint64_t) s->r.y + s->r.height > p->high))))
        bad = 1;
      else
        shown(s->resource_id, &s->r);
      break;
    case VIRTIO_GPU_CMD_RESOURCE_FLUSH:
      if ((len >= sizeof(*f)) && (f->resource_id == g_shown))
        drawn((int64_t) f->r.x - g_x, (int64_t) f->r.y - g_y, f->r.width,
              f->r.height);
      break;
    case VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D:
      break;
    default:
      bad = 1;
    }
  if (bad)
    a->type = VIRTIO_GPU_RESP_ERR_UNSPEC;
  if (h->flags & VIRTIO_GPU_FLAG_FENCE)
    {
    a->flags = VIRTIO_GPU_FLAG_FENCE;
    a->fence_id = h->fence_id;
    a->ctx_id = h->ctx_id;
    }
  return n;
}

/* the pointer the guest does not draw itself */
static void cursor(uint8_t *cmd, uint32_t len)
{
  struct virtio_gpu_update_cursor *c = (void *) cmd;
  t_pic *p;
  int i;
  if ((len < sizeof(*c)) || (c->hdr.type != VIRTIO_GPU_CMD_UPDATE_CURSOR))
    return;
  p = pic(c->resource_id);
  g_cur_on = p && (p->wide == 64) && (p->high == 64);
  if (g_cur_on)
    for (i = 0; i < 64; i++)
      pic_line(p, 0, i, 64, g_cur + 64 * i);
  g_cur_x = (c->hot_x < 64) ? c->hot_x : 0;
  g_cur_y = (c->hot_y < 64) ? c->hot_y : 0;
  for (i = 0; i < VIEWS_MAX; i++)
    g_view[i].new_cursor = 1;
}

/* a command made whole; its length, zeros behind it */
static uint32_t cmd_in(t_seg *s, int nb)
{
  uint32_t len = 0;
  int i;
  if ((!g_cmd) && (!(g_cmd = malloc(CMD_MAX))))
    KOUT("ERROR no memory");
  for (i = 0; i < nb; i++)
    if ((!s[i].in) && (s[i].len <= CMD_MAX - len))
      {
      memcpy(g_cmd + len, s[i].at, s[i].len);
      len += s[i].len;
      }
  if (len < 64)
    memset(g_cmd + len, 0, 64 - len);
  return len;
}

static uint32_t one_command(t_vdev *dev, t_seg *s, int nb)
{
  uint8_t answer[sizeof(struct virtio_gpu_resp_display_info)];
  uint32_t len = cmd_in(s, nb), n = command(g_cmd, len, answer), k, at = 0;
  int i;
  (void) dev;
  for (i = 0; i < nb; i++)
    if (s[i].in && (at < n))
      {
      k = (s[i].len < n - at) ? s[i].len : n - at;
      memcpy(s[i].at, answer + at, k);
      at += k;
      }
  return at;
}

static uint32_t one_cursor(t_vdev *dev, t_seg *s, int nb)
{
  uint32_t len = cmd_in(s, nb);
  (void) dev;
  cursor(g_cmd, len);
  return 0;
}

static void queue(int nb_q)
{
  vq_serve(&g_gpu, &g_gpu.q[nb_q], nb_q ? one_cursor : one_command);
}

static void out(t_view *v, const void *data, uint32_t len)
{
  uint8_t *more;
  if (v->out_len + len > v->out_max)
    {
    more = realloc(v->out, v->out_max + len + (1 << 20));
    if (!more)
      KOUT("ERROR no memory");
    v->out = more;
    v->out_max += len + (1 << 20);
    }
  memcpy(v->out + v->out_len, data, len);
  v->out_len += len;
}

static void out16(t_view *v, uint16_t x) { x = htobe16(x); out(v, &x, 2); }
static void out32(t_view *v, uint32_t x) { x = htobe32(x); out(v, &x, 4); }
static void out8(t_view *v, uint8_t x) { out(v, &x, 1); }

static void rect(t_view *v, int x, int y, int w, int h, int32_t enc)
{
  out16(v, x);
  out16(v, y);
  out16(v, w);
  out16(v, h);
  out32(v, enc);
}

/* A tile: one color, or its rectangles over the color of its corner, or its
   pixels when that is shorter. */
static void tile(t_view *v, uint32_t *px, int w, int h, uint32_t *bg, int *has)
{
  uint8_t sub[6 * 256], done[256];
  int x, y, x2, y2, i, nb = 0, len = 0, raw = w * h * 4;
  uint32_t back = px[0], c;
  memset(done, 0, sizeof(done));
  for (y = 0; y < h; y++)
    for (x = 0; x < w; x++)
      {
      c = px[y * w + x];
      if ((c == back) || done[y * w + x])
        continue;
      for (x2 = x + 1; (x2 < w) && (px[y * w + x2] == c) &&
                       (!done[y * w + x2]); x2++)
        ;
      for (y2 = y + 1; y2 < h; y2++)
        {
        for (i = x; (i < x2) && (px[y2 * w + i] == c); i++)
          ;
        if (i < x2)
          break;
        }
      for (i = y; i < y2; i++)
        memset(done + i * w + x, 1, x2 - x);
      if ((len + 6 + 6 >= raw) || (nb == 255))
        {
        out8(v, 1);
        out(v, px, raw);
        *has = 0;
        return;
        }
      memcpy(sub + len, &c, 4);
      sub[len + 4] = (x << 4) | y;
      sub[len + 5] = ((x2 - x - 1) << 4) | (y2 - y - 1);
      len += 6;
      nb++;
      }
  i = (*has && (*bg == back)) ? 0 : 2;
  out8(v, i | (nb ? 24 : 0));
  if (i)
    out(v, &back, 4);
  if (nb)
    {
    out8(v, nb);
    out(v, sub, len);
    }
  *bg = back;
  *has = 1;
}

/* nb tiles of a row of them, from its pixels in line */
static void strip(t_view *v, uint32_t line[TILE][SIDE_MAX], int tx, int ty,
                  int nb)
{
  static uint32_t px[TILE * TILE];
  uint32_t x = tx * TILE, y = ty * TILE, w = nb * TILE, h = TILE, bg = 0, c;
  uint32_t i, k, tw;
  int has = 0;
  if (x + w > g_sw)
    w = g_sw - x;
  if (y + h > g_sh)
    h = g_sh - y;
  for (i = 0; i < h; i++)
    for (k = x; k < x + w; k++)
      {
      c = line[i][k];
      line[i][k] = (((c >> 16) & 0xFF) << v->rs) |
                   (((c >> 8) & 0xFF) << v->gs) | ((c & 0xFF) << v->bs);
      }
  rect(v, x, y, w, h, v->hextile ? ENC_HEXTILE : 0);
  if (!v->hextile)
    {
    for (i = 0; i < h; i++)
      out(v, line[i] + x, w * 4);
    return;
    }
  for (k = 0; k < w; k += TILE)
    {
    tw = (w - k < TILE) ? w - k : TILE;
    for (i = 0; i < h; i++)
      memcpy(px + i * tw, line[i] + x + k, tw * 4);
    tile(v, px, tw, h, &bg, &has);
    }
}

/* The tiles of a row the guest has drawn, sent when their pixels are not
   those the page has: a cursor that blinks, or a desktop, may draw the
   whole screen again. How many rectangles. */
static int row(t_view *v, t_pic *p, uint32_t ty, int all)
{
  static uint32_t line[TILE][SIDE_MAX];
  uint32_t wide = (g_sw + TILE - 1) / TILE, h = TILE, tx, t, i, x, w;
  int run = 0, nb = 0, change, read = 0;
  if (ty * TILE + h > g_sh)
    h = g_sh - ty * TILE;
  for (tx = 0; tx <= wide; tx++)
    {
    t = ty * (SIDE_MAX / TILE) + tx;
    change = 0;
    if ((tx < wide) && (v->dirty[t / 8] & (1 << (t % 8))))
      {
      v->dirty[t / 8] &= ~(1 << (t % 8));
      for (i = 0; (!read) && (i < h); i++)
        if (p)
          pic_line(p, g_x, g_y + ty * TILE + i, g_sw, line[i]);
        else
          memset(line[i], 0, g_sw * 4);
      read = 1;
      x = tx * TILE;
      w = (g_sw - x < TILE) ? g_sw - x : TILE;
      for (i = 0, change = all; (!change) && (i < h); i++)
        change = memcmp(line[i] + x, v->has + (ty * TILE + i) * g_sw + x,
                        w * 4);
      for (i = 0; change && (i < h); i++)
        memcpy(v->has + (ty * TILE + i) * g_sw + x, line[i] + x, w * 4);
      }
    if (change)
      run++;
    else if (run)
      {
      strip(v, line, tx - run, ty, run);
      nb++;
      run = 0;
      }
    }
  return nb;
}

static void cursor_send(t_view *v)
{
  uint32_t c, i;
  uint8_t rgba[4];
  rect(v, g_cur_x, g_cur_y, 64, 64, ENC_CURSOR);
  out8(v, 1);
  out8(v, 0);
  for (i = 0; i < 64 * 64; i++)
    {
    c = g_cur_on ? g_cur[i] : 0;
    rgba[0] = c >> 16;
    rgba[1] = c >> 8;
    rgba[2] = c;
    rgba[3] = c >> 24;
    out(v, rgba, 4);
    }
}

/* the update a page asked for, when there is something to tell */
static void update(t_view *v)
{
  uint32_t ty, high = (g_sh + TILE - 1) / TILE;
  uint64_t at;
  t_pic *p = pic(g_shown);
  int nb = 0;
  uint16_t n;
  if ((!v->has) || (v->has_w != g_sw) || (v->has_h != g_sh))
    {
    free(v->has);
    v->has = calloc((size_t) g_sw * g_sh, 4);
    if (!v->has)
      KOUT("ERROR no memory");
    v->has_w = g_sw;
    v->has_h = g_sh;
    v->wants_all = 1;
    }
  if ((!v->asked) || (v->out_len) ||
      (!(v->dirt || v->wants_all || v->new_keys || v->new_cursor)))
    return;
  if (v->wants_all)
    memset(v->dirty, 0xFF, sizeof(v->dirty));
  out16(v, 0);
  at = v->out_len;
  out16(v, 0);
  if (v->new_size && v->sizes)
    {
    rect(v, 0, 0, g_sw, g_sh, ENC_SIZE);
    nb++;
    }
  if (v->new_keys && v->keys)
    {
    rect(v, 0, 0, 0, 0, ENC_KEYS);
    nb++;
    }
  if (v->new_cursor && v->cursors)
    {
    cursor_send(v);
    nb++;
    }
  for (ty = 0; ty < high; ty++)
    nb += row(v, p, ty, v->wants_all);
  v->wants_all = v->new_size = v->new_keys = v->new_cursor = v->dirt = 0;
  if (nb == 0)
    {
    v->out_len = 0;
    return;
    }
  n = htobe16(nb);
  memcpy(v->out + at, &n, 2);
  v->asked = 0;
}

static void view_end(t_view *v)
{
  close(v->fd);
  free(v->in);
  free(v->out);
  free(v->has);
  memset(v, 0, sizeof(*v));
  v->fd = -1;
}

static void encodings(t_view *v, uint8_t *p, uint32_t nb)
{
  int32_t e;
  v->hextile = v->sizes = v->keys = v->cursors = 0;
  while (nb--)
    {
    e = get32(p);
    p += 4;
    v->hextile |= (e == ENC_HEXTILE);
    v->sizes |= (e == ENC_SIZE);
    v->keys |= (e == ENC_KEYS);
    v->cursors |= (e == ENC_CURSOR);
    }
  v->new_keys = v->new_cursor = 1;
}

static void greeting(t_view *v)
{
  static const uint8_t format[16] = { 32, 24, 0, 1, 0, 255, 0, 255, 0, 255,
                                      16, 8, 0, 0, 0, 0 };
  out16(v, g_sw);
  out16(v, g_sh);
  out(v, format, 16);
  out32(v, strlen(g_name));
  out(v, g_name, strlen(g_name));
}

/* One message of a page, of those it has sent: its length, 0 when it is not
   whole, -1 when the page is not one of vnc. */
static int64_t message(t_view *v, uint8_t *p, uint32_t len)
{
  if (v->step == 0)
    {
    if (len < 12)
      return 0;
    if (memcmp(p, "RFB 003.00", 10))
      return -1;
    out(v, "\1\1", 2);
    v->step = 1;
    return 12;
    }
  if (v->step < 3)
    {
    if (v->step++ == 1)
      out32(v, 0);
    else
      greeting(v);
    return 1;
    }
  switch (p[0])
    {
    case 0:
      if (len < 20)
        return 0;
      if ((p[4] != 32) || (p[6] != 0) || (get16(p + 8) != 255))
        {
        KERR("WARNING its screen is shown in colors of 32 bits only, %d asked",
             p[4]);
        return -1;
        }
      v->rs = p[14] & 31;
      v->gs = p[15] & 31;
      v->bs = p[16] & 31;
      return 20;
    case 2:
      if ((len < 4) || (len < 4 + 4U * get16(p + 2)))
        return 0;
      encodings(v, p + 4, get16(p + 2));
      return 4 + 4 * get16(p + 2);
    case 3:
      if (len < 10)
        return 0;
      v->asked = 1;
      v->wants_all |= !p[1];
      return 10;
    case 4:
      return (len < 8) ? 0 : 8;
    case 5:
      if (len < 6)
        return 0;
      input_mouse(p[1], get16(p + 2), get16(p + 4), g_sw, g_sh);
      return 6;
    case 6:
      if ((len < 8) || (len < 8 + (uint64_t) get32(p + 4)))
        return ((len >= 8) && (get32(p + 4) > IN_MAX - 8)) ? -1 : 0;
      return 8 + (uint64_t) get32(p + 4);
    case 255:
      if (len < 12)
        return 0;
      if (p[1] == 0)
        input_key(get32(p + 8), get16(p + 2) != 0);
      return 12;
    }
  KERR("WARNING its screen: a page said %d, not known", p[0]);
  return -1;
}

static void view_in(t_view *v)
{
  uint32_t at = 0;
  int64_t k = 1;
  ssize_t n = recv(v->fd, v->in + v->in_len, IN_MAX - v->in_len, MSG_DONTWAIT);
  if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
    return;
  if (n <= 0)
    {
    view_end(v);
    return;
    }
  v->in_len += n;
  while ((k > 0) && (at < v->in_len))
    {
    k = message(v, v->in + at, v->in_len - at);
    if (k > 0)
      at += k;
    }
  if ((k < 0) || ((at == 0) && (v->in_len == IN_MAX)))
    {
    view_end(v);
    return;
    }
  memmove(v->in, v->in + at, v->in_len - at);
  v->in_len -= at;
}

static void view_out(t_view *v)
{
  ssize_t n;
  while (v->out_at < v->out_len)
    {
    n = send(v->fd, v->out + v->out_at, v->out_len - v->out_at,
             MSG_DONTWAIT | MSG_NOSIGNAL);
    if ((n < 0) && (errno == EINTR))
      continue;
    if ((n < 0) && (errno == EAGAIN))
      return;
    if (n <= 0)
      {
      view_end(v);
      return;
      }
    v->out_at += n;
    }
  v->out_at = v->out_len = 0;
}

static void view_new(void)
{
  int i, fd = accept4(g_listen, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  t_view *v;
  if (fd < 0)
    return;
  for (i = 0; (i < VIEWS_MAX) && (g_view[i].fd >= 0); i++)
    ;
  if (i == VIEWS_MAX)
    {
    KERR("WARNING its screen is looked at by %d already", VIEWS_MAX);
    close(fd);
    return;
    }
  v = &g_view[i];
  v->fd = fd;
  v->rs = 16;
  v->gs = 8;
  v->in = malloc(IN_MAX);
  if (!v->in)
    KOUT("ERROR no memory");
  out(v, "RFB 003.008\n", 12);
}

/* A thread of its own: what a page looks at holds nothing else up. */
static void *run(void *arg)
{
  struct pollfd p[4 + VIEWS_MAX];
  int i;
  uint64_t x;
  (void) arg;
  for (;;)
    {
    p[0].fd = g_gpu.q[0].kick;
    p[1].fd = g_gpu.q[1].kick;
    p[2].fd = g_listen;
    p[3].fd = g_wake;
    for (i = 0; i < 4; i++)
      p[i].events = POLLIN;
    for (i = 0; i < VIEWS_MAX; i++)
      {
      p[4 + i].fd = g_view[i].fd;
      p[4 + i].events = POLLIN | (g_view[i].out_len ? POLLOUT : 0);
      p[4 + i].revents = 0;
      }
    if ((poll(p, 4 + VIEWS_MAX, -1) < 0) && (errno != EINTR))
      KOUT("ERROR its screen: %s", strerror(errno));
    pthread_mutex_lock(&g_mine);
    if ((p[3].revents & POLLIN) && (read(g_wake, &x, 8) != 8))
      KERR("WARNING its screen: %s", strerror(errno));
    for (i = 0; i < 2; i++)
      if (p[i].revents & POLLIN)
        queue(i);
    if (p[2].revents & POLLIN)
      view_new();
    for (i = 0; i < VIEWS_MAX; i++)
      {
      if ((g_view[i].fd >= 0) && (g_view[i].fd == p[4 + i].fd) &&
          (p[4 + i].revents & (POLLIN | POLLHUP | POLLERR)))
        view_in(&g_view[i]);
      if ((g_view[i].fd >= 0) && (g_view[i].step == 3))
        update(&g_view[i]);
      if (g_view[i].fd >= 0)
        view_out(&g_view[i]);
      }
    pthread_mutex_unlock(&g_mine);
    }
  return NULL;
}

/* its driver is gone, its pictures with it */
static void screen_stop(t_vdev *dev)
{
  uint64_t one = 1;
  (void) dev;
  pthread_mutex_lock(&g_mine);
  shown(0, NULL);
  while (g_pics)
    pic_drop(g_pics->id);
  g_cur_on = 0;
  pthread_mutex_unlock(&g_mine);
  if (write(g_wake, &one, 8) != 8)
    KERR("WARNING its screen: %s", strerror(errno));
}

void screen_add(char *path)
{
  struct virtio_gpu_config *c = (struct virtio_gpu_config *) g_gpu.cfg;
  int i;
  g_listen = listen_at(path, "screen");
  g_wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  for (i = 0; i < VIEWS_MAX; i++)
    g_view[i].fd = -1;
  g_gpu.name = "display";
  g_gpu.type = 16;
  g_gpu.nq = 2;
  g_gpu.qsize = GPU_QSIZE;
  c->num_scanouts = 1;
  g_gpu.cfg_len = sizeof(*c);
  g_gpu.stop = screen_stop;
  virtio_add(&g_gpu, 0x038000, NEXT_SLOT);
  input_add();
  thread_go("screen", run, NULL);
}

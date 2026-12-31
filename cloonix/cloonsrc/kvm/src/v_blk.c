/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A disk: a queue for each cpu, a thread for each queue. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/uio.h>
#include <linux/virtio_blk.h>
#include "kvm.h"

#define SECTOR 512
#define BLK_QSIZE 256
#define BLK_QUEUES 4
#define BLK_SEGS (BLK_QSIZE - 2)
/* sectors given back in one request: 1 GB */
#define BLK_ZEROS 2097152

typedef struct t_blk {
  t_vdev dev;
  t_image *img;
  int held;                            /* writes that wait for room */
  char serial[VIRTIO_BLK_ID_BYTES + 1];
} t_blk;

typedef struct t_work { t_blk *blk; int q; } t_work;

/* the buffers of a request, between its header and its status; their bytes */
static uint32_t buffers(struct iovec *v, t_seg *s, int nb)
{
  uint32_t len = 0;
  int i;
  for (i = 1; i < nb - 1; i++)
    {
    v[i - 1].iov_base = s[i].at;
    v[i - 1].iov_len = s[i].len;
    len += s[i].len;
    }
  return len;
}

/* a write, or sectors that are zeros, or of no use, from there */
static int write_try(t_blk *b, struct virtio_blk_outhdr *h, t_seg *s, int nb)
{
  struct virtio_blk_discard_write_zeroes z;
  struct iovec v[SEGS_MAX];
  if (h->type == VIRTIO_BLK_T_OUT)
    {
    buffers(v, s, nb);
    return image_io(b->img, 1, h->sector * SECTOR, v, nb - 2);
    }
  if ((nb < 3) || s[1].in || (s[1].len < sizeof(z)))
    {
    errno = EINVAL;
    return -1;
    }
  memcpy(&z, s[1].at, sizeof(z));
  return image_zero(b->img, z.sector * SECTOR,
                    (uint64_t) z.num_sectors * SECTOR,
                    h->type == VIRTIO_BLK_T_WRITE_ZEROES);
}

/* A write the host has no room for waits for it, and the guest with it: tried
   again each second, the queue free meanwhile for a reset of its driver. The
   status of the write, or 1 when its queue is gone. */
static int written(t_blk *b, t_vq *q, struct virtio_blk_outhdr *h, t_seg *s,
                   int nb)
{
  uint16_t last = q->last;
  int bad = write_try(b, h, s, nb);
  if ((!bad) || ((errno != ENOSPC) && (errno != EDQUOT)))
    return bad;
  if (__atomic_add_fetch(&b->held, 1, __ATOMIC_SEQ_CST) == 1)
    KERR("WARNING disk %s: no room left on the host for its writes, the guest "
         "waits: %s", b->serial, strerror(errno));
  while (bad && ((errno == ENOSPC) || (errno == EDQUOT)))
    {
    pthread_mutex_unlock(&q->lock);
    sleep(1);
    pthread_mutex_lock(&q->lock);
    if ((!q->on) || (q->last != last))
      {
      bad = 1;
      break;
      }
    bad = write_try(b, h, s, nb);
    }
  if ((__atomic_sub_fetch(&b->held, 1, __ATOMIC_SEQ_CST) == 0) && (!bad))
    KERR("WARNING disk %s: room again on the host, the guest goes on",
         b->serial);
  return bad;
}

/* one request: what it wrote for the guest, its status byte with it, 0 for
   one that has no answer */
static uint32_t request(t_blk *b, t_vq *q, t_seg *s, int nb)
{
  struct virtio_blk_outhdr h;
  struct iovec v[SEGS_MAX];
  uint32_t len;
  uint8_t *status;
  int bad;
  if ((nb < 2) || s[0].in || (s[0].len < sizeof(h)) || (!s[nb - 1].in) ||
      (s[nb - 1].len < 1))
    {
    KERR("ERROR %s: a request of %d parts not of its form", b->serial, nb);
    return 0;
    }
  memcpy(&h, s[0].at, sizeof(h));
  status = s[nb - 1].at + s[nb - 1].len - 1;
  len = buffers(v, s, nb);
  switch (h.type)
    {
    case VIRTIO_BLK_T_IN:
      bad = image_io(b->img, 0, h.sector * SECTOR, v, nb - 2);
      break;
    case VIRTIO_BLK_T_OUT:
    case VIRTIO_BLK_T_DISCARD:
    case VIRTIO_BLK_T_WRITE_ZEROES:
      bad = written(b, q, &h, s, nb);
      if (bad == 1)
        return 0;
      if (h.type == VIRTIO_BLK_T_OUT)
        q->n.from_guest += len;
      len = 0;
      break;
    case VIRTIO_BLK_T_FLUSH:
      bad = image_flush(b->img);
      len = 0;
      break;
    case VIRTIO_BLK_T_GET_ID:
      bad = (nb < 3) || (s[1].len < VIRTIO_BLK_ID_BYTES);
      if (!bad)
        memcpy(s[1].at, b->serial, VIRTIO_BLK_ID_BYTES);
      break;
    default:
      *status = VIRTIO_BLK_S_UNSUPP;
      return 1;
    }
  if (bad)
    KERR("ERROR disk %s: %s of sector %llu refused: %s", b->serial,
         (h.type == VIRTIO_BLK_T_IN) ? "a read" : "a write",
         (unsigned long long) h.sector, strerror(errno));
  *status = bad ? VIRTIO_BLK_S_IOERR : VIRTIO_BLK_S_OK;
  return len + 1;
}

static void *work(void *arg)
{
  t_work *w = (t_work *) arg;
  t_vq *q = &w->blk->dev.q[w->q];
  t_seg seg[SEGS_MAX];
  uint64_t start;
  uint32_t len;
  uint16_t last;
  int head, nb;
  for (;;)
    {
    if (!vq_rung(q))
      continue;
    start = now_us();
    pthread_mutex_lock(&q->lock);
    do
      {
      while ((head = vq_take(q, seg, &nb)) >= 0)
        {
        last = q->last;
        len = request(w->blk, q, seg, nb);
        /* a reset while it waited: the ring is another one */
        if ((!q->on) || (q->last != last))
          continue;
        vq_give(q, head, len);
        vq_irq(&w->blk->dev, q);
        }
      } while (vq_waits(q));
    pthread_mutex_unlock(&q->lock);
    q->n.busy_us += now_us() - start;
    }
  return NULL;
}

static void go(t_vdev *dev)
{
  (void) dev;
  stats_step(step_disk);
}

void blk_add(t_image *img, int ro, char *serial)
{
  t_blk *b = calloc(1, sizeof(t_blk));
  struct virtio_blk_config *c;
  t_work *w;
  int i;
  if (!b)
    KOUT("ERROR no memory");
  b->img = img;
  snprintf(b->serial, sizeof(b->serial), "%s", serial);
  b->dev.name = b->serial;
  b->dev.type = 2;
  b->dev.qsize = BLK_QSIZE;
  b->dev.nq = (g_cpus < BLK_QUEUES) ? g_cpus : BLK_QUEUES;
  b->dev.offers = (1ULL << VIRTIO_BLK_F_SEG_MAX) |
                  (1ULL << VIRTIO_BLK_F_BLK_SIZE) |
                  (1ULL << VIRTIO_BLK_F_FLUSH) |
                  (1ULL << VIRTIO_BLK_F_TOPOLOGY) |
                  (1ULL << VIRTIO_BLK_F_MQ);
  b->dev.offers |= ro ? (1ULL << VIRTIO_BLK_F_RO) :
                   (1ULL << VIRTIO_BLK_F_DISCARD) |
                   (1ULL << VIRTIO_BLK_F_WRITE_ZEROES);
  c = (struct virtio_blk_config *) b->dev.cfg;
  c->capacity = image_size(img) / SECTOR;
  c->seg_max = BLK_SEGS;
  c->blk_size = SECTOR;
  c->physical_block_exp = 3;
  c->min_io_size = 8;
  c->num_queues = b->dev.nq;
  c->max_discard_sectors = c->max_write_zeroes_sectors = BLK_ZEROS;
  c->max_discard_seg = c->max_write_zeroes_seg = 1;
  c->discard_sector_alignment = image_grain(img) / SECTOR;
  c->write_zeroes_may_unmap = 1;
  b->dev.cfg_len = sizeof(b->dev.cfg);
  b->dev.go = go;
  virtio_add(&b->dev, 0x010000, NEXT_SLOT);
  for (i = 0; i < b->dev.nq; i++)
    {
    w = malloc(sizeof(t_work));
    if (!w)
      KOUT("ERROR no memory");
    w->blk = b;
    w->q = i;
    thread_go("disk", work, w);
    }
}

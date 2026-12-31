/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What all the virtio devices share: their registers, their queues. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <linux/virtio_ring.h>
#include "kvm.h"

#define F_INDIRECT  28
#define F_EVENT_IDX 29
#define F_VERSION_1 32
#define S_DRIVER_OK 4

#define mb() __atomic_thread_fence(__ATOMIC_SEQ_CST)

void virtio_add(t_vdev *dev, uint32_t class_code, int unit)
{
  int i;
  dev->offers |= (1ULL << F_VERSION_1) | (1ULL << F_INDIRECT) |
                 (1ULL << F_EVENT_IDX);
  dev->cfg_vector = 0xFFFF;
  for (i = 0; i < dev->nq; i++)
    {
    pthread_mutex_init(&dev->q[i].lock, NULL);
    dev->q[i].nb = i;
    dev->q[i].name = dev->name;
    dev->q[i].num = dev->qsize;
    dev->q[i].vector = 0xFFFF;
    dev->q[i].kick = eventfd(0, EFD_CLOEXEC);
    if (dev->q[i].kick < 0)
      KOUT("ERROR eventfd: %s", strerror(errno));
    }
  pci_add(dev, class_code, unit);
}

/* the doorbells: a word of a port each, that kvm turns into an eventfd */
static void bells(t_vdev *dev, uint16_t at, int on)
{
  struct kvm_ioeventfd e;
  int i;
  for (i = 0; at && (i < dev->nq); i++)
    {
    memset(&e, 0, sizeof(e));
    e.addr = at + i * 4;
    e.len = 2;
    e.fd = dev->q[i].kick;
    e.flags = KVM_IOEVENTFD_FLAG_PIO | (on ? 0 : KVM_IOEVENTFD_FLAG_DEASSIGN);
    if (ioctl(g_vm, KVM_IOEVENTFD, &e))
      KOUT("ERROR KVM_IOEVENTFD: %s", strerror(errno));
    }
}

void virtio_moved(t_vdev *dev, uint16_t from, uint16_t to)
{
  bells(dev, from, 0);
  bells(dev, to, 1);
}

/* as at its power on */
static void reset(t_vdev *dev)
{
  t_vq *q;
  int i, was = dev->status;
  dev->status = 0;
  dev->takes = 0;
  dev->isr = 0;
  dev->cfg_vector = 0xFFFF;
  dev->sel_offer = dev->sel_take = dev->sel_q = 0;
  for (i = 0; i < dev->nq; i++)
    {
    q = &dev->q[i];
    pthread_mutex_lock(&q->lock);
    q->on = 0;
    q->num = dev->qsize;
    q->vector = 0xFFFF;
    q->desc = q->avail = q->used = 0;
    q->last = q->told = 0;
    q->due = 0;
    pthread_mutex_unlock(&q->lock);
    }
  /* no chain is taken any more */
  if (dev->stop && (was & S_DRIVER_OK))
    dev->stop(dev);
}

/* a queue as its driver has laid it, seen from here */
static void queue_on(t_vdev *dev, int nb)
{
  t_vq *q = &dev->q[nb];
  pthread_mutex_lock(&q->lock);
  q->d = ram(q->desc, 16ULL * q->num);
  q->a = ram(q->avail, 6 + 2ULL * q->num);
  q->u = ram(q->used, 6 + 8ULL * q->num);
  q->event = (dev->takes >> F_EVENT_IDX) & 1;
  q->on = q->d && q->a && q->u && q->num && (!(q->num & (q->num - 1))) &&
          (q->num <= (uint32_t) dev->qsize);
  if (!q->on)
    KERR("ERROR queue %d of %s laid out of the memory", nb, dev->name);
  pthread_mutex_unlock(&q->lock);
}

static void status_set(t_vdev *dev, uint8_t v)
{
  uint64_t one = 1;
  int i, was = dev->status;
  if (v == 0)
    {
    reset(dev);
    return;
    }
  /* features_ok only when all that is taken was offered */
  if ((v & 8) && (dev->takes & ~dev->offers))
    v &= ~8;
  /* a driver leaves by a reset alone */
  dev->status = v | (was & S_DRIVER_OK);
  if ((v & S_DRIVER_OK) && (!(was & S_DRIVER_OK)))
    {
    dev->takes &= dev->offers;
    if (dev->go)
      dev->go(dev);
    /* what was put in a queue before */
    for (i = 0; i < dev->nq; i++)
      if (dev->q[i].on && (write(dev->q[i].kick, &one, 8) != 8))
        KERR("WARNING queue %d of %s: %s", i, dev->name, strerror(errno));
    }
}

static uint32_t common_in(t_vdev *dev, uint32_t at)
{
  t_vq *q = (dev->sel_q < dev->nq) ? &dev->q[dev->sel_q] : NULL;
  switch (at)
    {
    case 0: return dev->sel_offer;
    case 4: return (dev->sel_offer < 2) ? dev->offers >> (32 * dev->sel_offer)
                                        : 0;
    case 8: return dev->sel_take;
    case 12: return (dev->sel_take < 2) ? dev->takes >> (32 * dev->sel_take)
                                        : 0;
    case 16: return dev->cfg_vector;
    case 18: return dev->nq;
    case 20: return dev->status;
    case 21: return dev->gen;
    case 22: return dev->sel_q;
    }
  if (!q)
    return 0;
  switch (at)
    {
    case 24: return q->num;
    case 26: return q->vector;
    case 28: return q->on;
    case 30: return dev->sel_q;
    case 32: return q->desc;
    case 36: return q->desc >> 32;
    case 40: return q->avail;
    case 44: return q->avail >> 32;
    case 48: return q->used;
    case 52: return q->used >> 32;
    }
  return 0;
}

static uint64_t half(uint64_t was, int high, uint32_t v)
{
  return high ? (was & 0xFFFFFFFFULL) | ((uint64_t) v << 32)
              : (was & ~0xFFFFFFFFULL) | v;
}

static void common_out(t_vdev *dev, uint32_t at, uint32_t v)
{
  t_vq *q = (dev->sel_q < dev->nq) ? &dev->q[dev->sel_q] : NULL;
  switch (at)
    {
    case 0: dev->sel_offer = v; return;
    case 8: dev->sel_take = v; return;
    case 12:
      if (dev->sel_take < 2)
        dev->takes = half(dev->takes, dev->sel_take, v);
      return;
    case 16: dev->cfg_vector = (v < VECTORS) ? v : 0xFFFF; return;
    case 20: status_set(dev, v); return;
    case 22: dev->sel_q = v & 0xFFFF; return;
    }
  if (!q)
    return;
  switch (at)
    {
    case 24:
      /* that of a queue at work bounds what is written in its rings */
      pthread_mutex_lock(&q->lock);
      if (!q->on)
        q->num = v & 0xFFFF;
      pthread_mutex_unlock(&q->lock);
      return;
    case 26: q->vector = (v < VECTORS) ? v : 0xFFFF; return;
    case 28:
      if (v == 1)
        queue_on(dev, dev->sel_q);
      return;
    case 32: case 36: q->desc = half(q->desc, at & 4, v); return;
    case 40: case 44: q->avail = half(q->avail, at & 4, v); return;
    case 48: case 52: q->used = half(q->used, at & 4, v); return;
    }
}

void virtio_io(t_vdev *dev, uint32_t at, int out, int size, uint8_t *data)
{
  uint32_t v = 0;
  if (!out)
    memset(data, 0, size);
  if (at < 0x1000)
    {
    /* of 5 to 7 bytes at the end of a page that an access crosses */
    if (size > 4)
      {
      virtio_io(dev, at, out, 4, data);
      virtio_io(dev, at + 4, out, size - 4, data + 4);
      return;
      }
    if (out)
      {
      memcpy(&v, data, size);
      common_out(dev, at, v);
      }
    else
      {
      v = common_in(dev, at);
      memcpy(data, &v, size);
      }
    }
  else if (at < 0x2000)
    {
    if ((!out) && (at == 0x1000))
      data[0] = __atomic_exchange_n(&dev->isr, 0, __ATOMIC_SEQ_CST);
    }
  else if (at < 0x3000)
    {
    at -= 0x2000;
    if (at + size > (uint32_t) dev->cfg_len)
      return;
    if (!out)
      memcpy(data, dev->cfg + at, size);
    else if (dev->cfg_out)
      dev->cfg_out(dev, at, size, data);
    }
}

void virtio_cfg_told(t_vdev *dev)
{
  dev->gen++;
  __atomic_or_fetch(&dev->isr, 2, __ATOMIC_SEQ_CST);
  if (dev->status & S_DRIVER_OK)
    pci_vector(&dev->pci, dev->cfg_vector);
}

/* one buffer of a chain, refused when it is not in the memory */
static int seg_add(t_seg *seg, int *nb, struct vring_desc *d)
{
  uint8_t *at = ram(d->addr, d->len);
  if ((!at) || (*nb == SEGS_MAX))
    return -1;
  seg[*nb].at = at;
  seg[*nb].len = d->len;
  seg[*nb].in = (d->flags & VRING_DESC_F_WRITE) ? 1 : 0;
  *nb += 1;
  return 0;
}

void vq_serve(t_vdev *dev, t_vq *q, t_serve *one)
{
  t_seg s[SEGS_MAX];
  int head, nb;
  vq_rung(q);
  pthread_mutex_lock(&q->lock);
  do
    {
    while ((head = vq_take(q, s, &nb)) >= 0)
      vq_give(q, head, one(dev, s, nb));
    vq_irq(dev, q);
    } while (vq_waits(q));
  pthread_mutex_unlock(&q->lock);
}

uint64_t vq_rung(t_vq *q)
{
  uint64_t v = 0;
  if ((read(q->kick, &v, 8) != 8) && (errno != EAGAIN) && (errno != EINTR))
    KERR("WARNING queue %d of %s: %s", q->nb, q->name, strerror(errno));
  q->n.kicks += v;
  q->n.turns++;
  return v;
}

void virtio_stats(void)
{
  t_vdev *dev;
  t_vq *q;
  char who[64];
  int i, k;
  for (i = 0; (dev = pci_dev(i)); i++)
    for (k = 0; k < dev->nq; k++)
      {
      q = &dev->q[k];
      if (!q->n.chains)
        continue;
      snprintf(who, sizeof(who), "%s_q", dev->name);
      stats_line(who, k);
#define PUT(what) stats_put(#what, q->n.what)
      PUT(kicks);
      PUT(turns);
      PUT(chains);
      PUT(full);
      PUT(irqs);
      PUT(spared);
      PUT(to_guest);
      PUT(from_guest);
      PUT(busy_us);
      }
}

int vq_take(t_vq *q, t_seg *seg, int *nb)
{
  struct vring_desc *t = q->d, d = { 0, 0, 0, 0 };
  uint32_t head, i, num = q->num, seen = 0;
  const char *why = "a chain out of its table, or with no end";
  uint16_t wait;
  if ((!q->on) ||
      (!(wait = __atomic_load_n(&q->a->idx, __ATOMIC_ACQUIRE) - q->last)))
    return -1;
  q->n.full += (wait >= q->num);
  *nb = 0;
  head = i = q->a->ring[q->last & (q->num - 1)];
  for (;;)
    {
    if ((i >= num) || (seen++ > SEGS_MAX))
      break;
    /* read once: a guest may change it meanwhile */
    d = *(volatile struct vring_desc *) &t[i];
    if (d.flags & VRING_DESC_F_INDIRECT)
      {
      t = ram(d.addr, d.len);
      num = d.len / 16;
      i = 0;
      if (!t)
        {
        why = "an indirect table out of the memory";
        break;
        }
      continue;
      }
    if (seg_add(seg, nb, &d))
      {
      why = (*nb == SEGS_MAX) ? "too many buffers" : "a buffer out of the memory";
      break;
      }
    if (!(d.flags & VRING_DESC_F_NEXT))
      {
      q->last++;
      q->n.chains++;
      return head;
      }
    i = d.next;
    }
  KERR("ERROR queue %d of %s stopped, the driver of the guest gave %s: at %u, "
       "head %u, index %u of %u, address %llx of %u bytes, flags %x", q->nb, q->name,
       why, q->last, head, i, num, (unsigned long long) d.addr,
       d.len, d.flags);
  q->on = 0;
  return -1;
}

/* Taken and used in order by one thread each: last is ahead of used by what
   is being done. */
void vq_give(t_vq *q, int head, uint32_t len)
{
  uint16_t at = q->u->idx;
  struct vring_used_elem *e = &q->u->ring[at & (q->num - 1)];
  e->id = head;
  e->len = len;
  q->n.to_guest += len;
  __atomic_store_n(&q->u->idx, (uint16_t) (at + 1), __ATOMIC_RELEASE);
}

int vq_waits(t_vq *q)
{
  if (!q->on)
    return 0;
  if (q->event)
    *(uint16_t *) ((uint8_t *) q->u + 4 + 8 * q->num) = q->last;
  mb();
  return q->last != __atomic_load_n(&q->a->idx, __ATOMIC_ACQUIRE);
}

void vq_irq(t_vdev *dev, t_vq *q)
{
  uint16_t now, was = q->told;
  if (!q->on)
    return;
  now = q->u->idx;
  if (now == was)
    return;
  q->told = now;
  mb();
  if (q->event ? !vring_need_event(q->a->ring[q->num], now, was) :
                 (q->a->flags & VRING_AVAIL_F_NO_INTERRUPT))
    {
    q->n.spared++;
    return;
    }
  q->n.irqs++;
  __atomic_or_fetch(&dev->isr, 1, __ATOMIC_SEQ_CST);
  pci_vector(&dev->pci, q->vector);
}

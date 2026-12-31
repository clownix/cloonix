/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* One pci bus: a host bridge and the virtio devices, their interrupts by
   msi-x. The vector of a device is an eventfd that kvm turns into its
   interrupt; masked, kvm lets go of it and what comes waits in it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include "kvm.h"

/* a slot has 8 functions: unit slot * 8 + function */
#define UNITS 256
#define DEVS 64
#define IO_BASE 0xC000
#define PIN_NB 24
#define ROUTES_MAX (PIN_NB + 16 + DEVS * VECTORS)

/* the configuration of a device */
#define CMD    0x04
#define BAR0   0x10
#define BAR1   0x14
#define CAPS   0x40
#define MSIX   0x84
#define TABLE  0x8000
#define PBA    0x9000

static t_pci *g_unit[UNITS];
static t_pci *g_pci[DEVS];
static int g_nb;
static t_pci g_bridge;
static uint32_t g_addr;
static struct kvm_irq_routing *g_route;
static int g_route_first;              /* those of the pins before */

static void w16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void w32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint16_t r16(uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t r32(uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static void route_pin(int gsi, int chip, int pin)
{
  struct kvm_irq_routing_entry *e = &g_route->entries[g_route->nr++];
  e->gsi = gsi;
  e->type = KVM_IRQ_ROUTING_IRQCHIP;
  e->u.irqchip.irqchip = chip;
  e->u.irqchip.pin = pin;
}

static void routes_send(void)
{
  if (ioctl(g_vm, KVM_SET_GSI_ROUTING, g_route))
    KOUT("ERROR KVM_SET_GSI_ROUTING: %s", strerror(errno));
}

void pci_init(void)
{
  int i;
  g_route = calloc(1, sizeof(*g_route) +
                   ROUTES_MAX * sizeof(struct kvm_irq_routing_entry));
  if (!g_route)
    KOUT("ERROR no memory");
  for (i = 0; i < 16; i++)
    if (i != 2)
      route_pin(i, (i < 8) ? KVM_IRQCHIP_PIC_MASTER : KVM_IRQCHIP_PIC_SLAVE,
                i & 7);
  /* the timer comes on the pin 2, as the acpi tables say */
  for (i = 0; i < PIN_NB; i++)
    if (i != 2)
      route_pin(i, KVM_IRQCHIP_IOAPIC, i ? i : 2);
  g_route_first = g_route->nr;
  routes_send();
  w32(g_bridge.cfg, 0x0C001B36);
  w32(g_bridge.cfg + 8, 0x06000000);
  g_unit[0] = &g_bridge;
}

/* one vector as the guest has set it now */
static void vector_set(t_pci *pci, int v)
{
  struct kvm_irq_routing_entry *e;
  struct kvm_irqfd fd;
  uint16_t ctl = r16(pci->cfg + MSIX + 2);
  uint32_t *t = pci->table[v];
  int gsi = PIN_NB + pci->nb * VECTORS + v, i;
  int on = ((ctl & 0xC000) == 0x8000) && (!(t[3] & 1)) && t[0];
  if (on)
    {
    for (i = g_route_first; i < (int) g_route->nr; i++)
      if ((int) g_route->entries[i].gsi == gsi)
        break;
    e = &g_route->entries[i];
    if ((i == (int) g_route->nr) || (e->u.msi.address_lo != t[0]) ||
        (e->u.msi.address_hi != t[1]) || (e->u.msi.data != t[2]))
      {
      if (i == (int) g_route->nr)
        g_route->nr++;
      e->gsi = gsi;
      e->type = KVM_IRQ_ROUTING_MSI;
      e->u.msi.address_lo = t[0];
      e->u.msi.address_hi = t[1];
      e->u.msi.data = t[2];
      routes_send();
      }
    }
  if (on == pci->vec_on[v])
    return;
  memset(&fd, 0, sizeof(fd));
  fd.fd = pci->vec_irq[v];
  fd.gsi = gsi;
  fd.flags = on ? 0 : KVM_IRQFD_FLAG_DEASSIGN;
  if (ioctl(g_vm, KVM_IRQFD, &fd))
    KOUT("ERROR KVM_IRQFD: %s", strerror(errno));
  pci->vec_on[v] = on;
}

static uint16_t io_at(t_pci *pci)
{
  uint16_t at = r32(pci->cfg + BAR0) & 0xFFC0;
  return ((pci->cfg[CMD] & 1) && (at != 0xFFC0)) ? at : 0;
}

static void cap(uint8_t *c, int next, int len, int type, uint32_t at,
                uint32_t size, int bar)
{
  c[0] = 9;
  c[1] = next;
  c[2] = len;
  c[3] = type;
  c[4] = bar;
  w32(c + 8, at);
  w32(c + 12, size);
}

/* bar 0: the doorbells of the queues, in the ports: the cheapest exit;
   bar 1: all the rest, in the memory */
void pci_add(t_vdev *dev, uint32_t class_code, int unit)
{
  t_pci *pci = &dev->pci;
  uint8_t *c = pci->cfg;
  static int next = 8;
  int i;
  if (unit == NEXT_SLOT)
    {
    unit = next;
    next += 8;
    }
  if ((unit >= UNITS) || g_unit[unit] || (g_nb == DEVS))
    KOUT("ERROR no place on the bus for %s", dev->name);
  g_unit[unit] = pci;
  pci->nb = g_nb;
  g_pci[g_nb++] = pci;
  c[0x0E] = 0x80;
  pci->dev = dev;
  w16(c, 0x1AF4);
  w16(c + 2, 0x1040 + dev->type);
  w16(c + CMD + 2, 0x10);
  w32(c + 8, (class_code << 8) | 1);
  w32(c + BAR0, (IO_BASE + pci->nb * 64) | 1);
  w32(c + BAR1, MMIO_BASE + pci->nb * BAR_LEN);
  w16(c + 0x2C, 0x1AF4);
  w16(c + 0x2E, 0x1100);
  c[0x34] = CAPS;
  cap(c + CAPS, CAPS + 0x10, 16, 1, 0, 0x1000, 1);
  cap(c + CAPS + 0x10, CAPS + 0x20, 16, 3, 0x1000, 0x1000, 1);
  cap(c + CAPS + 0x20, CAPS + 0x30, 16, 4, 0x2000, 0x1000, 1);
  cap(c + CAPS + 0x30, MSIX, 20, 2, 0, 64, 0);
  w32(c + CAPS + 0x30 + 16, 4);
  c[MSIX] = 0x11;
  w16(c + MSIX + 2, VECTORS - 1);
  w32(c + MSIX + 4, TABLE | 1);
  w32(c + MSIX + 8, PBA | 1);
  for (i = 0; i < VECTORS; i++)
    {
    pci->table[i][3] = 1;
    pci->vec_irq[i] = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (pci->vec_irq[i] < 0)
      KOUT("ERROR eventfd: %s", strerror(errno));
    }
}

t_vdev *pci_dev(int i)
{
  return (i < g_nb) ? g_pci[i]->dev : NULL;
}

/* the interrupt v of a device */
void pci_vector(t_pci *pci, int v)
{
  uint64_t one = 1;
  if ((v < 0) || (v >= VECTORS))
    return;
  if ((write(pci->vec_irq[v], &one, 8) != 8) && (errno != EAGAIN))
    KERR("WARNING interrupt %d of %s: %s", v, pci->dev->name,
         strerror(errno));
}

static void conf_write(t_pci *pci, int at, int size, uint32_t v)
{
  uint8_t *c = pci->cfg;
  uint16_t was;
  int i;
  if (!pci->dev)
    return;
  was = io_at(pci);
  if ((at == CMD) && (size >= 2))
    w16(c + CMD, v & 0x0547);
  else if ((at == BAR0) && (size == 4))
    w32(c + BAR0, (v & 0xFFC0) | 1);
  else if ((at == BAR1) && (size == 4))
    w32(c + BAR1, v & ~(BAR_LEN - 1));
  else if ((at == 0x3C) || (at == 0x0C))
    c[at] = v;
  else if (((at == MSIX + 2) && (size == 2)) || ((at == MSIX) && (size == 4)))
    {
    if (size == 4)
      v >>= 16;
    w16(c + MSIX + 2, (v & 0xC000) | (VECTORS - 1));
    for (i = 0; i < VECTORS; i++)
      vector_set(pci, i);
    }
  if (io_at(pci) != was)
    virtio_moved(pci->dev, was, io_at(pci));
}

void pci_conf(int port, int out, int size, uint8_t *data)
{
  t_pci *pci;
  uint32_t v = 0xFFFFFFFF;
  int at;
  if (port < 0xCFC)
    {
    if ((port == 0xCF8) && (size == 4))
      {
      if (out)
        memcpy(&g_addr, data, 4);
      else
        memcpy(data, &g_addr, 4);
      }
    else if (!out)
      memcpy(data, &v, size);
    return;
    }
  at = (g_addr & 0xFC) + (port - 0xCFC);
  pci = ((g_addr >> 31) && (!((g_addr >> 16) & 0xFF))) ?
        g_unit[(g_addr >> 8) & 0xFF] : NULL;
  if ((!pci) || (at + size > 256))
    {
    if (!out)
      memcpy(data, &v, size);
    return;
    }
  if (!out)
    memcpy(data, pci->cfg + at, size);
  else
    {
    v = 0;
    memcpy(&v, data, size);
    conf_write(pci, at, size, v);
    }
}

static void table_io(t_pci *pci, uint32_t at, int out, int size,
                     uint8_t *data)
{
  uint8_t *t = (uint8_t *) pci->table;
  if (at + size > sizeof(pci->table))
    {
    if (!out)
      memset(data, 0, size);
    return;
    }
  if (!out)
    {
    memcpy(data, t + at, size);
    return;
    }
  memcpy(t + at, data, size);
  vector_set(pci, at / 16);
}

void mmio(uint64_t addr, int out, int size, uint8_t *data)
{
  t_pci *pci;
  uint64_t bar;
  uint32_t at;
  int i;
  for (i = 0; i < g_nb; i++)
    {
    pci = g_pci[i];
    if (!(pci->cfg[CMD] & 2))
      continue;
    bar = r32(pci->cfg + BAR1);
    if ((addr < bar) || (addr + size > bar + BAR_LEN))
      continue;
    at = addr - bar;
    if (at < TABLE)
      virtio_io(pci->dev, at, out, size, data);
    else if (at < PBA)
      table_io(pci, at - TABLE, out, size, data);
    else if (!out)
      memset(data, 0, size);
    return;
    }
  if (!out)
    memset(data, 0xFF, size);
}

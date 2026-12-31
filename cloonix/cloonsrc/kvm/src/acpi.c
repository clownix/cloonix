/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The acpi tables: the cpus, the pci bus and its windows, the power off. */
#include <stdio.h>
#include <string.h>
#include <endian.h>
#include "kvm.h"

typedef struct t_out { uint8_t *base; uint32_t len; } t_out;

static void b1(t_out *o, uint8_t v) { o->base[o->len++] = v; }
static void b2(t_out *o, uint16_t v) { b1(o, v); b1(o, v >> 8); }
static void b4(t_out *o, uint32_t v) { b2(o, v); b2(o, v >> 16); }
static void b8(t_out *o, uint64_t v) { b4(o, v); b4(o, v >> 32); }
static void txt(t_out *o, const char *s, int n)
{
  int i;
  for (i = 0; i < n; i++)
    b1(o, *s ? *s++ : ' ');
}

/* a register: in the ports, bits wide */
static void gas(t_out *o, int bits, uint16_t port)
{
  b1(o, 1);
  b1(o, bits);
  b1(o, 0);
  b1(o, 0);
  b8(o, port);
}

static uint32_t head(t_out *o, const char *sig, int rev)
{
  uint32_t at = o->len;
  txt(o, sig, 4);
  b4(o, 0);
  b1(o, rev);
  b1(o, 0);
  txt(o, "CLOON", 6);
  txt(o, "CLOONKVM", 8);
  b4(o, 1);
  txt(o, "CLNX", 4);
  b4(o, 1);
  return at;
}

static uint8_t sum(uint8_t *p, uint32_t len)
{
  uint8_t s = 0;
  while (len--)
    s += *p++;
  return -s;
}

/* its length, its sum; the next one on 16 bytes */
static void tail(t_out *o, uint32_t at)
{
  uint32_t len = htole32(o->len - at);
  memcpy(o->base + at + 4, &len, 4);
  o->base[at + 9] = sum(o->base + at, o->len - at);
  while (o->len & 15)
    b1(o, 0);
}

/* The length of an aml block goes before it: written at its end. */
static void block_end(t_out *o, uint32_t at)
{
  uint32_t len = o->len - at + 2;
  memmove(o->base + at + 2, o->base + at, o->len - at);
  o->base[at] = 0x40 | (len & 15);
  o->base[at + 1] = len >> 4;
  o->len += 2;
}

static void name(t_out *o, const char *s)
{
  b1(o, 0x08);
  txt(o, s, 4);
}

/* a window of the bus: type 1 the ports, 0 the memory, 2 the buses */
static void window16(t_out *o, int type, int flags, uint16_t from, uint16_t to)
{
  b1(o, 0x88);
  b2(o, 13);
  b1(o, type);
  b1(o, 0x0C);
  b1(o, flags);
  b2(o, 0);
  b2(o, from);
  b2(o, to);
  b2(o, 0);
  b2(o, to - from + 1);
}

static void dsdt(t_out *o)
{
  uint32_t scope, dev, buf, crs;
  t_out r;
  uint8_t room[128];
  static const uint8_t s5[] = { 0x12, 0x08, 4, 0x0A, 5, 0x0A, 5, 0, 0 };
  name(o, "_S5_");
  o->base[o->len++] = s5[0];
  b1(o, 0x08);
  b1(o, 4);
  b1(o, 0x0A); b1(o, 5);
  b1(o, 0x0A); b1(o, 5);
  b1(o, 0);
  b1(o, 0);
  /* Scope (\_SB) { Device (PCI0) */
  b1(o, 0x10);
  scope = o->len;
  b1(o, '\\');
  txt(o, "_SB_", 4);
  b1(o, 0x5B);
  b1(o, 0x82);
  dev = o->len;
  txt(o, "PCI0", 4);
  name(o, "_HID");
  b1(o, 0x0C);
  b4(o, 0x030AD041);                   /* PNP0A03 */
  name(o, "_UID");
  b1(o, 0);
  name(o, "_CRS");
  r.base = room;
  r.len = 0;
  window16(&r, 2, 0, 0, 0);
  b1(&r, 0x47); b1(&r, 1); b2(&r, 0xCF8); b2(&r, 0xCF8); b1(&r, 1); b1(&r, 8);
  window16(&r, 1, 3, 0, 0xCF7);
  window16(&r, 1, 3, 0xD00, 0xFFFF);
  b1(&r, 0x87); b2(&r, 23); b1(&r, 0); b1(&r, 0x0C); b1(&r, 1);
  b4(&r, 0); b4(&r, MMIO_BASE); b4(&r, MMIO_END); b4(&r, 0);
  b4(&r, MMIO_END - MMIO_BASE + 1);
  b1(&r, 0x79); b1(&r, 0);
  b1(o, 0x11);
  buf = o->len;
  b1(o, 0x0A);
  b1(o, r.len);
  for (crs = 0; crs < r.len; crs++)
    b1(o, room[crs]);
  block_end(o, buf);
  block_end(o, dev);
  block_end(o, scope);
}

uint64_t acpi_tables(void)
{
  t_out o = { ram(ACPI_AT, 0x10000), 64 };
  uint32_t at_dsdt, at_fadt, at_madt, at_xsdt, i;
  uint8_t *rsdp = o.base;
  t_out r = { rsdp, 0 };
  at_dsdt = head(&o, "DSDT", 2);
  dsdt(&o);
  tail(&o, at_dsdt);
  at_fadt = head(&o, "FACP", 5);
  b4(&o, 0);
  b4(&o, ACPI_AT + at_dsdt);
  b1(&o, 0); b1(&o, 0); b2(&o, 9);     /* its interrupt */
  b4(&o, 0); b1(&o, 0); b1(&o, 0); b1(&o, 0); b1(&o, 0);
  b4(&o, PM_EVT); b4(&o, 0); b4(&o, PM_CNT); b4(&o, 0);
  b4(&o, 0); b4(&o, 0); b4(&o, 0); b4(&o, 0);
  b1(&o, 4); b1(&o, 2); b1(&o, 0); b1(&o, 0);
  b1(&o, 0); b1(&o, 0); b1(&o, 0); b1(&o, 0);
  b2(&o, 0xFFF); b2(&o, 0xFFF); b2(&o, 0); b2(&o, 0);
  b1(&o, 0); b1(&o, 0); b1(&o, 0); b1(&o, 0); b1(&o, 0);
  b2(&o, 0x0024);                      /* no keyboard, no vga, no clock */
  b1(&o, 0);
  /* wbinvd, no fixed button, the reset register */
  b4(&o, 1 | (1 << 4) | (1 << 5) | (1 << 10));
  gas(&o, 8, RESET_PORT);
  b1(&o, 6);
  b2(&o, 0); b1(&o, 0);
  b8(&o, 0);
  b8(&o, ACPI_AT + at_dsdt);
  gas(&o, 32, PM_EVT); gas(&o, 0, 0); gas(&o, 16, PM_CNT); gas(&o, 0, 0);
  gas(&o, 0, 0); gas(&o, 0, 0); gas(&o, 0, 0); gas(&o, 0, 0);
  gas(&o, 0, 0); gas(&o, 0, 0);
  tail(&o, at_fadt);
  at_madt = head(&o, "APIC", 4);
  b4(&o, 0xFEE00000);
  b4(&o, 1);
  for (i = 0; i < (uint32_t) g_cpus; i++)
    {
    b1(&o, 0); b1(&o, 8); b1(&o, i); b1(&o, i); b4(&o, 1);
    }
  b1(&o, 1); b1(&o, 12); b1(&o, 0); b1(&o, 0); b4(&o, 0xFEC00000); b4(&o, 0);
  /* the timer comes on the pin 2 */
  b1(&o, 2); b1(&o, 10); b1(&o, 0); b1(&o, 0); b4(&o, 2); b2(&o, 0);
  b1(&o, 4); b1(&o, 6); b1(&o, 0xFF); b2(&o, 0); b1(&o, 1);
  tail(&o, at_madt);
  at_xsdt = head(&o, "XSDT", 1);
  b8(&o, ACPI_AT + at_fadt);
  b8(&o, ACPI_AT + at_madt);
  tail(&o, at_xsdt);
  txt(&r, "RSD PTR ", 8);
  b1(&r, 0);
  txt(&r, "CLOON", 6);
  b1(&r, 2);
  b4(&r, 0);
  b4(&r, 36);
  b8(&r, ACPI_AT + at_xsdt);
  b4(&r, 0);
  rsdp[8] = sum(rsdp, 20);
  rsdp[32] = sum(rsdp, 36);
  return ACPI_AT;
}

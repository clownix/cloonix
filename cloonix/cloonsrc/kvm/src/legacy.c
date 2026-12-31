/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What a linux still asks to the ports of a pc: a serial line, the power,
   the reset, no clock. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/timerfd.h>
#include "kvm.h"

#define COM1 0x3F8
#define COM1_IRQ 4
#define FIFO 1024
#define OUT_MAX 4096
#define LATE_NS 3000000

static struct {
  uint8_t ier, lcr, mcr, scr, fcr, dll, dlm;
  int thr_told;                        /* the empty transmitter was said */
  uint8_t rx[FIFO];
  unsigned in, out;
  char tx[OUT_MAX];
  int tx_nb;
  int level;
} g_com;
static uint16_t g_pm_enable, g_pm_ctl;
static int g_com_paused, g_com_timer;

void irq_line(int gsi, int level)
{
  struct kvm_irq_level l = { .irq = gsi, .level = level };
  if (ioctl(g_vm, KVM_IRQ_LINE, &l))
    KERR("WARNING irq %d: %s", gsi, strerror(errno));
}

static void com_irq(void)
{
  int level = ((g_com.ier & 1) && (g_com.in != g_com.out)) ||
              ((g_com.ier & 2) && (!g_com.thr_told));
  level = level && (g_com.mcr & 8);
  if (level != g_com.level)
    irq_line(COM1_IRQ, level);
  g_com.level = level;
}

/* What the guest wrote, to the terminal; what a terminal that is not read
   does not take is lost, the guest never waits for it. */
static void com_flush(void)
{
  int n, at = 0;
  while (at < g_com.tx_nb)
    {
    n = write(1, g_com.tx + at, g_com.tx_nb - at);
    if ((n < 0) && (errno == EINTR))
      continue;
    if (n <= 0)
      break;
    at += n;
    }
  g_com.tx_nb = 0;
}

static void serial_input(void *arg);

static uint8_t com_in(int reg)
{
  uint8_t v = 0;
  switch (reg)
    {
    case 0:
      if (g_com.lcr & 0x80)
        return g_com.dll;
      if (g_com.in != g_com.out)
        v = g_com.rx[g_com.out++ % FIFO];
      if (g_com_paused)
        loop_add(0, serial_input, NULL);
      g_com_paused = 0;
      com_irq();
      return v;
    case 1:
      return (g_com.lcr & 0x80) ? g_com.dlm : g_com.ier;
    case 2:
      v = (g_com.fcr & 1) ? 0xC0 : 0;
      if ((g_com.ier & 1) && (g_com.in != g_com.out))
        return v | 4;
      if ((g_com.ier & 2) && (!g_com.thr_told))
        {
        g_com.thr_told = 1;
        com_irq();
        return v | 2;
        }
      return v | 1;
    case 3:
      return g_com.lcr;
    case 4:
      return g_com.mcr;
    case 5:
      return 0x60 | ((g_com.in != g_com.out) ? 1 : 0);
    case 6:
      /* looped back: its own outputs, that is how a driver knows it */
      if (g_com.mcr & 0x10)
        return ((g_com.mcr & 1) << 5) | ((g_com.mcr & 2) << 3) |
               ((g_com.mcr & 12) << 4);
      return 0xB0;
    default:
      return g_com.scr;
    }
}

static void com_out(int reg, uint8_t v)
{
  static const struct itimerspec late = { { 0, 0 }, { 0, LATE_NS } };
  switch (reg)
    {
    case 0:
      if (g_com.lcr & 0x80)
        {
        g_com.dll = v;
        return;
        }
      if (g_com.mcr & 0x10)
        {
        if (g_com.in - g_com.out < FIFO)
          g_com.rx[g_com.in++ % FIFO] = v;
        }
      else
        {
        if (g_com.tx_nb == 0)
          timerfd_settime(g_com_timer, 0, &late, NULL);
        g_com.tx[g_com.tx_nb++] = v;
        if ((g_com.tx_nb == OUT_MAX) || (v == '\n'))
          com_flush();
        }
      g_com.thr_told = 0;
      com_irq();
      return;
    case 1:
      if (g_com.lcr & 0x80)
        {
        g_com.dlm = v;
        return;
        }
      if ((v & 2) && (!(g_com.ier & 2)))
        g_com.thr_told = 0;
      g_com.ier = v & 15;
      com_irq();
      return;
    case 2:
      g_com.fcr = v;
      if (v & 2)
        g_com.out = g_com.in;
      com_irq();
      return;
    case 3:
      g_com.lcr = v;
      return;
    case 4:
      g_com.mcr = v & 0x1F;
      com_irq();
      return;
    case 7:
      g_com.scr = v;
      return;
    }
}

/* in the loop: the keys, as many as the line has room for */
static void serial_input(void *arg)
{
  uint8_t buf[256];
  int i, n, room;
  (void) arg;
  pthread_mutex_lock(&g_dev);
  room = FIFO - (g_com.in - g_com.out);
  if (room > (int) sizeof(buf))
    room = sizeof(buf);
  if (room == 0)
    {
    loop_del(0);
    g_com_paused = 1;
    }
  else
    {
    n = read(0, buf, room);
    if ((n == 0) || ((n < 0) && (errno != EAGAIN) && (errno != EINTR)))
      loop_del(0);
    for (i = 0; i < n; i++)
      g_com.rx[g_com.in++ % FIFO] = buf[i];
    com_irq();
    }
  pthread_mutex_unlock(&g_dev);
}

/* what the serial line kept back is written now */
static void com_late(void *arg)
{
  uint64_t v;
  (void) arg;
  pthread_mutex_lock(&g_dev);
  if (read(g_com_timer, &v, 8) == 8)
    com_flush();
  pthread_mutex_unlock(&g_dev);
}

static uint32_t get(uint8_t *data, int size)
{
  uint32_t v = 0;
  memcpy(&v, data, size);
  return v;
}

void pio(int port, int out, int size, uint8_t *data)
{
  uint32_t v = out ? get(data, size) : 0xFFFFFFFF;
  if ((port >= COM1) && (port < COM1 + 8))
    {
    if (out)
      com_out(port - COM1, v);
    else
      v = com_in(port - COM1);
    }
  else if ((port >= 0xCF8) && (port < 0xD00) &&
           (!((port == RESET_PORT) && (size == 1))))
    {
    pci_conf(port, out, size, data);
    return;
    }
  else if (port == RESET_PORT)
    {
    if (out && (v & 4))
      machine_reset();
    v = 0;
    }
  else if (port == 0x64)
    {
    if (out && (v == 0xFE))
      machine_reset();
    v = 0;
    }
  else if (port == PM_EVT)
    v = 0;
  else if (port == PM_EVT + 2)
    {
    if (out)
      g_pm_enable = v;
    v = g_pm_enable;
    }
  else if (port == PM_CNT)
    {
    if (out)
      {
      g_pm_ctl = v;
      /* asleep, of the kind 5 of our tables: off */
      if ((v & 0x2000) && (((v >> 10) & 7) == 5))
        machine_off();
      }
    v = (g_pm_ctl & ~0x2000) | 1;
    }
  else if (port == 0x71)
    v = 0;
  if (!out)
    memcpy(data, &v, size);
}

void legacy_init(void)
{
  /* a terminal that is not read never stops the guest */
  fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
  fcntl(1, F_SETFL, fcntl(1, F_GETFL) | O_NONBLOCK);
  loop_add(0, serial_input, NULL);
  g_com_timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
  if (g_com_timer < 0)
    KOUT("ERROR timerfd: %s", strerror(errno));
  loop_add(g_com_timer, com_late, NULL);
}

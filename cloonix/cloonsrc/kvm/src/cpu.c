/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The cpus: those of the host as kvm gives them, one socket, a thread each. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include "kvm.h"

#define CPUID_MAX 256
#define MSR_NB 2
/* one exit in so many has its time taken */
#define TIMED 64

/* counted: its exits for a port, for the memory of a device, for a signal, the
   others; the time of those that are timed */
typedef struct t_cpu {
  int id, fd;
  struct kvm_run *run;
  uint64_t io, mmio, intr, other, timed, timed_us;
} t_cpu;

static t_cpu g_cpu[CPUS_MAX];
static int g_bits;                     /* of an apic id */
static int g_deadline;

static struct kvm_cpuid2 *cpuid_host(void)
{
  struct kvm_cpuid2 *c = calloc(1, sizeof(*c) +
                                CPUID_MAX * sizeof(struct kvm_cpuid_entry2));
  if (!c)
    KOUT("ERROR no memory");
  c->nent = CPUID_MAX - 3;
  if (ioctl(g_kvm, KVM_GET_SUPPORTED_CPUID, c))
    KOUT("ERROR KVM_GET_SUPPORTED_CPUID: %s", strerror(errno));
  return c;
}

/* level lv of the topology of cpu id: a core has one thread */
static void topology(struct kvm_cpuid2 *c, int lv, int id)
{
  struct kvm_cpuid_entry2 *e = &c->entries[c->nent++];
  memset(e, 0, sizeof(*e));
  e->function = 0xB;
  e->index = lv;
  e->flags = KVM_CPUID_FLAG_SIGNIFCANT_INDEX;
  e->ecx = lv | ((lv < 2) ? (lv + 1) << 8 : 0);
  e->edx = id;
  if (lv == 0)
    e->ebx = 1;
  if (lv == 1)
    {
    e->eax = g_bits;
    e->ebx = g_cpus;
    }
}

/* What tells of the place of a cpu is that of the host: written again. */
static void cpuid_mine(struct kvm_cpuid2 *c, int id)
{
  struct kvm_cpuid_entry2 *e;
  uint32_t i, k = 0, all = 1 << g_bits, amd = 0;
  for (i = 0; i < c->nent; i++)
    {
    e = &c->entries[i];
    if ((e->function == 0) && ((e->ebx == 0x68747541) || (e->ebx == 0x6f677948)))
      amd = 1;
    }
  for (i = 0; i < c->nent; i++)
    {
    e = &c->entries[i];
    switch (e->function)
      {
      case 1:
        e->ebx = (e->ebx & 0xFF00) | (id << 24) | ((all & 0xFF) << 16);
        e->ecx |= (1U << 31) | (1 << 21) | (g_deadline ? (1 << 24) : 0);
        if (g_cpus > 1)
          e->edx |= 1 << 28;
        break;
      case 4:
        e->eax &= 0x3FFF;
        if (e->eax & 0x1F)
          e->eax |= (((((e->eax >> 5) & 7) >= 3) ? all - 1 : 0) << 14) |
                    ((all - 1) << 26);
        break;
      case 7:
        /* no page tables of 5 levels: over 64 TB only, and each miss of the
           tlb would have one more to read */
        if (e->index == 0)
          e->ecx &= ~(1U << 16);
        break;
      case 0x8000001D:
        e->eax &= 0x3FFF;
        if ((e->eax & 0x1F) && (((e->eax >> 5) & 7) >= 3))
          e->eax |= (all - 1) << 14;
        break;
      case 0x80000008:
        e->ecx = amd ? (g_bits << 12) | (g_cpus - 1) : 0;
        break;
      case 0x8000001E:
        e->eax = id;
        e->ebx = id;
        e->ecx = 0;
        e->edx = 0;
        break;
      case 0x8000001F:                 /* no sev: a linux reads its msr */
      case 0xA:                        /* no counters: see cpu_init() */
        e->eax = e->ebx = e->ecx = e->edx = 0;
        break;
      case 0xB:
      case 0x1F:
        continue;
      }
    if (k != i)
      c->entries[k] = *e;
    k++;
    }
  c->nent = k;
  for (i = 0; i < 3; i++)
    topology(c, i, id);
}

static void lapic_lines(int fd)
{
  struct kvm_lapic_state s;
  if (ioctl(fd, KVM_GET_LAPIC, &s))
    KOUT("ERROR KVM_GET_LAPIC: %s", strerror(errno));
  /* the pic on the line 0, the nmi on the line 1 */
  *(uint32_t *) (s.regs + 0x350) = 0x700;
  *(uint32_t *) (s.regs + 0x360) = 0x400;
  if (ioctl(fd, KVM_SET_LAPIC, &s))
    KOUT("ERROR KVM_SET_LAPIC: %s", strerror(errno));
}

static void msrs(int fd)
{
  struct {
    struct kvm_msrs m;
    struct kvm_msr_entry e[MSR_NB];
  } a;
  int nb;
  memset(&a, 0, sizeof(a));
  a.m.nmsrs = MSR_NB;
  /* fast strings; the whole memory write back */
  a.e[0].index = 0x1A0;
  a.e[0].data = 0x1801;
  a.e[1].index = 0x2FF;
  a.e[1].data = 0x806;
  nb = ioctl(fd, KVM_SET_MSRS, &a);
  if (nb != MSR_NB)
    KERR("WARNING msr %x not set: %s", a.e[nb < 0 ? 0 : nb].index,
         strerror(errno));
}

void cpu_init(void)
{
  struct kvm_enable_cap cap;
  struct kvm_cpuid2 *host, *c;
  size_t len;
  int i, run_len;
  while ((1 << g_bits) < g_cpus)
    g_bits++;
  /* without the performance counters: each switch to a cpu of a guest that
     has them saves and restores them */
  memset(&cap, 0, sizeof(cap));
  cap.cap = KVM_CAP_PMU_CAPABILITY;
  cap.args[0] = KVM_PMU_CAP_DISABLE;
  ioctl(g_vm, KVM_ENABLE_CAP, &cap);
  g_deadline = ioctl(g_kvm, KVM_CHECK_EXTENSION, KVM_CAP_TSC_DEADLINE_TIMER);
  run_len = ioctl(g_kvm, KVM_GET_VCPU_MMAP_SIZE, 0);
  if (run_len < (int) sizeof(struct kvm_run))
    KOUT("ERROR KVM_GET_VCPU_MMAP_SIZE: %s", strerror(errno));
  host = cpuid_host();
  len = sizeof(*c) + CPUID_MAX * sizeof(struct kvm_cpuid_entry2);
  c = malloc(len);
  if (!c)
    KOUT("ERROR no memory");
  for (i = 0; i < g_cpus; i++)
    {
    g_cpu[i].id = i;
    g_cpu[i].fd = ioctl(g_vm, KVM_CREATE_VCPU, i);
    if (g_cpu[i].fd < 0)
      KOUT("ERROR cpu %d of %d: %s", i, g_cpus, strerror(errno));
    fcntl(g_cpu[i].fd, F_SETFD, FD_CLOEXEC);
    g_cpu[i].run = mmap(NULL, run_len, PROT_READ | PROT_WRITE, MAP_SHARED,
                        g_cpu[i].fd, 0);
    if (g_cpu[i].run == MAP_FAILED)
      KOUT("ERROR cpu %d: %s", i, strerror(errno));
    memcpy(c, host, len);
    cpuid_mine(c, i);
    if (ioctl(g_cpu[i].fd, KVM_SET_CPUID2, c))
      KOUT("ERROR KVM_SET_CPUID2 cpu %d: %s", i, strerror(errno));
    msrs(g_cpu[i].fd);
    lapic_lines(g_cpu[i].fd);
    }
  free(host);
  free(c);
}

/* where a cpu was; one of amd is reset by a triple fault */
static char *cpu_at(t_cpu *cpu, char *txt, int len)
{
  struct kvm_regs r;
  struct kvm_sregs s;
  memset(&r, 0, sizeof(r));
  memset(&s, 0, sizeof(s));
  ioctl(cpu->fd, KVM_GET_REGS, &r);
  ioctl(cpu->fd, KVM_GET_SREGS, &s);
  snprintf(txt, len, "rip 0x%llx rsp 0x%llx cr0 0x%llx cr3 0x%llx cr4 0x%llx "
           "efer 0x%llx", (unsigned long long) r.rip,
           (unsigned long long) r.rsp, (unsigned long long) s.cr0,
           (unsigned long long) s.cr3, (unsigned long long) s.cr4,
           (unsigned long long) s.efer);
  return txt;
}

static void cpu_lost(t_cpu *cpu, const char *why)
{
  char at[200];
  KERR("ERROR cpu %d: %s, exit %u code 0x%llx, %s", cpu->id, why,
       cpu->run->exit_reason,
       (unsigned long long) cpu->run->hw.hardware_exit_reason,
       cpu_at(cpu, at, sizeof(at)));
  kvm_exit(255);
}

void cpu_stats(void)
{
  int i;
  for (i = 0; i < g_cpus; i++)
    {
    stats_line("cpu", i);
#define PUT(what) stats_put(#what, g_cpu[i].what)
    PUT(io);
    PUT(mmio);
    PUT(intr);
    PUT(other);
    PUT(timed);
    PUT(timed_us);
    }
}

static void *cpu_run(void *arg)
{
  t_cpu *cpu = (t_cpu *) arg;
  struct kvm_run *run = cpu->run;
  uint8_t *data;
  char why[200] = "";
  uint32_t i;
  uint64_t nb = 0, start = 0;
  int n;
  for (;;)
    {
    if (ioctl(cpu->fd, KVM_RUN, 0) && (errno != EINTR) && (errno != EAGAIN))
      cpu_lost(cpu, strerror(errno));
    if (nb++ % TIMED == 0)
      {
      stats_step(step_run);
      start = now_us();
      }
    switch (run->exit_reason)
      {
      case KVM_EXIT_IO:
        cpu->io++;
        data = (uint8_t *) run + run->io.data_offset;
        pthread_mutex_lock(&g_dev);
        for (i = 0; i < run->io.count; i++, data += run->io.size)
          pio(run->io.port, run->io.direction == KVM_EXIT_IO_OUT,
              run->io.size, data);
        pthread_mutex_unlock(&g_dev);
        break;
      case KVM_EXIT_MMIO:
        cpu->mmio++;
        pthread_mutex_lock(&g_dev);
        mmio(run->mmio.phys_addr, run->mmio.is_write, run->mmio.len,
             run->mmio.data);
        pthread_mutex_unlock(&g_dev);
        break;
      case KVM_EXIT_INTR:
        cpu->intr++;
        break;
      case KVM_EXIT_UNKNOWN:
        cpu->other++;
        break;
      case KVM_EXIT_SHUTDOWN:
        KERR("ERROR cpu %d: a triple fault, the machine starts again: %s",
             cpu->id, cpu_at(cpu, why, sizeof(why)));
        pthread_mutex_lock(&g_dev);
        machine_reset();
      case KVM_EXIT_SYSTEM_EVENT:
        pthread_mutex_lock(&g_dev);
        if (run->system_event.type == KVM_SYSTEM_EVENT_SHUTDOWN)
          machine_off();
        machine_reset();
      case KVM_EXIT_FAIL_ENTRY:
        cpu_lost(cpu, "refused by the processor");
        break;
      case KVM_EXIT_INTERNAL_ERROR:
        for (i = n = 0; (i < run->internal.ndata) && (i < 8); i++)
          n += snprintf(why + n, sizeof(why) - n, " %llx",
                        (unsigned long long) run->internal.data[i]);
        KERR("ERROR cpu %d: an internal error of kvm, %u:%s", cpu->id,
             run->internal.suberror, why);
        cpu_lost(cpu, "not managed by kvm");
        break;
      default:
        cpu_lost(cpu, "stopped");
      }
    run->exit_reason = KVM_EXIT_INTR;
    if (start)
      {
      cpu->timed++;
      cpu->timed_us += now_us() - start;
      start = 0;
      }
    }
  return NULL;
}

static void flat(struct kvm_segment *s, int code)
{
  memset(s, 0, sizeof(*s));
  s->limit = 0xFFFFFFFF;
  s->selector = code ? 0x10 : 0x18;
  s->type = code ? 11 : 3;
  s->present = 1;
  s->s = 1;
  s->g = 1;
  s->l = code;
  s->db = !code;
}

/* The first cpu enters the kernel in 64 bits, as the boot protocol asks. */
static void cpu_entry(int fd, uint64_t entry, uint64_t params, uint64_t cr3)
{
  static const uint64_t gdt[4] = { 0, 0, 0x00AF9B000000FFFFULL,
                                   0x00CF93000000FFFFULL };
  struct kvm_sregs s;
  struct kvm_regs r;
  struct kvm_fpu f;
  memcpy(ram(0x500, sizeof(gdt)), gdt, sizeof(gdt));
  if (ioctl(fd, KVM_GET_SREGS, &s))
    KOUT("ERROR KVM_GET_SREGS: %s", strerror(errno));
  flat(&s.cs, 1);
  flat(&s.ds, 0);
  s.es = s.fs = s.gs = s.ss = s.ds;
  memset(&s.tr, 0, sizeof(s.tr));
  s.tr.limit = 0xFFFF;
  s.tr.type = 11;
  s.tr.present = 1;
  s.gdt.base = 0x500;
  s.gdt.limit = sizeof(gdt) - 1;
  s.idt.base = 0;
  s.idt.limit = 0;
  s.cr0 = 0x80000011;
  s.cr3 = cr3;
  s.cr4 = 0x20;
  s.efer = 0x500;
  if (ioctl(fd, KVM_SET_SREGS, &s))
    KOUT("ERROR KVM_SET_SREGS: %s", strerror(errno));
  memset(&r, 0, sizeof(r));
  r.rip = entry;
  r.rsi = params;
  r.rsp = 0x6FF0;
  r.rflags = 2;
  if (ioctl(fd, KVM_SET_REGS, &r))
    KOUT("ERROR KVM_SET_REGS: %s", strerror(errno));
  memset(&f, 0, sizeof(f));
  f.fcw = 0x37F;
  f.mxcsr = 0x1F80;
  if (ioctl(fd, KVM_SET_FPU, &f))
    KOUT("ERROR KVM_SET_FPU: %s", strerror(errno));
}

void cpus_go(uint64_t entry, uint64_t params, uint64_t cr3)
{
  char name[16];
  int i;
  cpu_entry(g_cpu[0].fd, entry, params, cr3);
  for (i = 0; i < g_cpus; i++)
    {
    snprintf(name, sizeof(name), "cpu%d", i);
    thread_go(name, cpu_run, &g_cpu[i]);
    }
}

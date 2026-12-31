/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The system calls refused to all that runs in a box. The others are left:
   its root mounts, makes namespaces, runs a whole cloonix. */
#define _GNU_SOURCE
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>

#include "box.h"

#define NB(t) ((int) (sizeof(t) / sizeof(t[0])))
#define NONE -1
#define X32_BIT 0x40000000

/* the number of 64 bits, that of 32 bits, the answer */
static const struct { int nr, nr32, err; } g_refused[] = {
  /* a right on the host, which no box has: not up to the code behind it */
  {SYS_init_module, 128, EPERM}, {SYS_finit_module, 350, EPERM},
  {SYS_delete_module, 129, EPERM}, {SYS_kexec_load, 283, EPERM},
  {SYS_kexec_file_load, NONE, EPERM}, {SYS_iopl, 110, EPERM},
  {SYS_ioperm, 101, EPERM}, {SYS_swapon, 87, EPERM}, {SYS_swapoff, 115, EPERM},
  {SYS_settimeofday, 79, EPERM}, {SYS_clock_settime, 264, EPERM},
  {NONE, 404, EPERM}, {NONE, 25, EPERM}, {SYS_acct, 51, EPERM},
  /* quotactl_fd, a number the libc of alpine has no name for */
  {SYS_quotactl, 131, EPERM}, {443, 443, EPERM},
  {SYS_open_by_handle_at, 342, EPERM},
  /* the log of the host */
  {SYS_syslog, 103, EPERM},
  /* tools of the ways out, a program does without */
  {SYS_userfaultfd, 374, EPERM}, {SYS_perf_event_open, 336, EPERM},
  {SYS_io_uring_setup, 425, EPERM}, {SYS_io_uring_enter, 426, EPERM},
  {SYS_io_uring_register, 427, EPERM},
  /* the keys of the user out of the box, and their quota, are in reach */
  {SYS_add_key, 286, ENOSYS}, {SYS_request_key, 287, ENOSYS},
  {SYS_keyctl, 288, ENOSYS} };

/* No network namespace, the host would load a module for them; ALG and VSOCK
   reach the host. A 32 bit program has socketcall() too, whose words cannot
   be read here. */
static const unsigned char g_families[] = {
  AF_AX25, AF_APPLETALK, AF_NETROM, AF_ATMPVC, AF_X25, AF_ROSE, AF_DECnet,
  AF_ATMSVC, AF_RDS, AF_LLC, AF_BLUETOOTH, AF_RXRPC, AF_ISDN, AF_PHONET,
  AF_CAIF, AF_ALG, AF_NFC, AF_VSOCK, AF_QIPCRTR };

static struct sock_filter g_prog[4 * NB(g_refused) + 4 * NB(g_families) + 20];
static int g_nb;

static void op(int code, unsigned k, int jt, int jf)
{
  g_prog[g_nb++] = (struct sock_filter) BPF_JUMP(code, k, jt, jf);
}

static void load(int at) { op(BPF_LD | BPF_W | BPF_ABS, at, 0, 0); }
static void ends(unsigned how) { op(BPF_RET | BPF_K, how, 0, 0); }

static void refused(int v, int err)
{
  op(BPF_JMP | BPF_JEQ | BPF_K, v, 0, 1);
  ends(SECCOMP_RET_ERRNO | err);
}

static void calls_of(int is_32, int nr_socket)
{
  int i, nr;
  for (i = 0; i < NB(g_refused); i++)
    if ((nr = is_32 ? g_refused[i].nr32 : g_refused[i].nr) != NONE)
      refused(nr, g_refused[i].err);
  op(BPF_JMP | BPF_JEQ | BPF_K, nr_socket, 0, 1 + 2 * NB(g_families));
  load(offsetof(struct seccomp_data, args));
  for (i = 0; i < NB(g_families); i++)
    refused(g_families[i], EAFNOSUPPORT);
  ends(SECCOMP_RET_ALLOW);
}

/* no_new_privs is set. That flag: a linux before 5.16 slows the cpu of who has
   a filter. */
void box_calls(void)
{
  struct sock_fprog f = { .filter = g_prog };
  int is_64;
  load(offsetof(struct seccomp_data, arch));
  is_64 = g_nb;
  op(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 0, 0);
  load(offsetof(struct seccomp_data, nr));
  /* x32; a tracer skips a call by the number -1 */
  op(BPF_JMP | BPF_JGE | BPF_K, X32_BIT, 0, 2);
  op(BPF_JMP | BPF_JEQ | BPF_K, -1, 1, 0);
  ends(SECCOMP_RET_ERRNO | ENOSYS);
  calls_of(0, SYS_socket);
  g_prog[is_64].jf = g_nb - is_64 - 1;
  load(offsetof(struct seccomp_data, nr));
  calls_of(1, 359);
  f.len = g_nb;
  if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER,
              SECCOMP_FILTER_FLAG_SPEC_ALLOW, &f))
    box_warn("no system call is refused to the box, this linux has no filter "
             "of them: %s", strerror(errno));
}

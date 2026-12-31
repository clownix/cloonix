/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What is left to the program once its files are open, before it looks in the
   disk for what its guest wrote: no file of the user to read, none to write
   but a new one, for a save; no socket but those it has, no other process. A
   reset, the same program again, is still in it. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <libgen.h>
#include <sched.h>
#include <signal.h>
#include <time.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include "kvm.h"

#define TOLD_MAX 20
#define PROG_MAX 512
#define VHOST 0xAF
/* the libc of alpine adds it to each open */
#define LARGEFILE 0100000

/* allowed whatever their words: those of the flows first, those of the start
   of a program after a reset last. The two libc, glibc and musl, do not take
   the same ones for the same function. */
static const short g_calls[] = {
  SYS_futex, SYS_read, SYS_write, SYS_epoll_wait, SYS_epoll_pwait, SYS_poll,
  SYS_preadv, SYS_pwritev, SYS_pread64, SYS_pwrite64, SYS_readv, SYS_writev,
  SYS_recvfrom, SYS_sendto, SYS_timerfd_settime, SYS_epoll_ctl, SYS_clock_gettime,
  SYS_gettimeofday, SYS_time, SYS_getrandom, SYS_fdatasync, SYS_fsync,
  SYS_fallocate, SYS_ftruncate, SYS_lseek, SYS_accept4, SYS_clock_nanosleep,
  SYS_nanosleep, SYS_restart_syscall, SYS_sched_yield, SYS_madvise, SYS_mmap,
  SYS_munmap, SYS_mremap, SYS_mprotect, SYS_brk, SYS_close, SYS_linkat,
  SYS_exit, SYS_exit_group, SYS_rt_sigaction, SYS_rt_sigprocmask,
  SYS_rt_sigreturn, SYS_gettid, SYS_getpid, SYS_execve, SYS_access,
  SYS_faccessat, SYS_faccessat2, SYS_arch_prctl, SYS_epoll_create1,
  SYS_eventfd2, SYS_flock, SYS_fstat, SYS_getcwd, SYS_getegid, SYS_geteuid,
  SYS_getgid, SYS_getppid, SYS_getuid, SYS_newfstatat,
  SYS_readlink, SYS_readlinkat, SYS_rseq, SYS_sched_getaffinity,
  SYS_set_robust_list, SYS_set_tid_address, SYS_stat, SYS_statx, SYS_sysinfo,
  SYS_timerfd_create, SYS_uname, SYS_sigaltstack, SYS_membarrier };

static struct sock_filter g_prog[PROG_MAX];
static int g_nb;

static void op(int code, uint32_t k, int jt, int jf)
{
  if (g_nb == PROG_MAX)
    KOUT("ERROR a filter of more than %d", PROG_MAX);
  g_prog[g_nb++] = (struct sock_filter) BPF_JUMP(code, k, jt, jf);
}

static void load(uint32_t at) { op(BPF_LD | BPF_W | BPF_ABS, at, 0, 0); }
static void ends(uint32_t how) { op(BPF_RET | BPF_K, how, 0, 0); }

static void allowed(uint32_t v)
{
  op(BPF_JMP | BPF_JEQ | BPF_K, v, 0, 1);
  ends(SECCOMP_RET_ALLOW);
}

/* the call nr when its word arg, shifted then masked, is one of the nb of v */
static void allowed_with(int nr, int arg, int shift, uint32_t mask,
                         const uint32_t *v, int nb)
{
  int i;
  op(BPF_JMP | BPF_JEQ | BPF_K, nr, 0, 4 + 2 * nb);
  load(offsetof(struct seccomp_data, args) + 8 * arg);
  op(BPF_ALU | BPF_RSH | BPF_K, shift, 0, 0);
  op(BPF_ALU | BPF_AND | BPF_K, mask, 0, 0);
  for (i = 0; i < nb; i++)
    allowed(v[i]);
  ends(SECCOMP_RET_TRAP);
}

/* A call refused: told, the first ones, an error for who made it, and the
   machine goes on. No lock taken: it may be in the middle of a KERR. */
static void refused(int sig, siginfo_t *s, void *context)
{
  static int told;
  greg_t *r = ((ucontext_t *) context)->uc_mcontext.gregs;
  const char *net = getenv("CLOONIX_NET");
  char txt[256];
  int err = errno;
  (void) sig;
  if (__atomic_add_fetch(&told, 1, __ATOMIC_SEQ_CST) <= TOLD_MAX)
    {
    snprintf(txt, sizeof(txt), "KERR: %s jail.c:refused line:%d ERROR %s: the "
             "system call %d (%lld %lld %lld) is refused to its cloonix-kvm",
             net ? net : "-", __LINE__, g_name, s->si_syscall, r[REG_RDI],
             r[REG_RSI], r[REG_RDX]);
    log_line(txt);
    }
  r[REG_RAX] = -EPERM;
  errno = err;
}

void jail_told(void)
{
  struct sigaction a;
  memset(&a, 0, sizeof(a));
  a.sa_sigaction = refused;
  a.sa_flags = SA_SIGINFO | SA_NODEFER;
  sigaction(SIGSYS, &a, NULL);
}

static void readable(int set, const char *path, uint64_t how)
{
  struct landlock_path_beneath_attr p = { how, open(path, O_PATH | O_CLOEXEC) };
  if (p.parent_fd < 0)
    return;
  if (syscall(SYS_landlock_add_rule, set, LANDLOCK_RULE_PATH_BENEATH, &p, 0))
    KERR("WARNING landlock, %s: %s", path, strerror(errno));
  close(p.parent_fd);
}

/* The files that can be opened to be read: those of the system, this program
   and its libraries. A linux without landlock has the filter alone. */
static void files_left(void)
{
  static const char *dir[] = { "/usr", "/lib", "/lib64", "/etc" };
  const uint64_t file = LANDLOCK_ACCESS_FS_READ_FILE;
  struct landlock_ruleset_attr r = { .handled_access_fs = file |
                                     LANDLOCK_ACCESS_FS_READ_DIR };
  Dl_info libc;
  char at[1024];
  unsigned i;
  int set = syscall(SYS_landlock_create_ruleset, &r,
                    sizeof(r.handled_access_fs), 0);
  if (set < 0)
    return;
  for (i = 0; i < sizeof(dir) / sizeof(dir[0]); i++)
    readable(set, dir[i], r.handled_access_fs);
  readable(set, "/proc/self/exe", file);
  if (dladdr(stdout, &libc) && libc.dli_fname)
    {
    snprintf(at, sizeof(at), "%s", libc.dli_fname);
    readable(set, dirname(at), file);
    }
  if (syscall(SYS_landlock_restrict_self, set, 0))
    KERR("WARNING landlock: %s", strerror(errno));
  close(set);
}

static void calls_left(void)
{
  static const uint32_t io[] = { KVMIO, VHOST, 'T' }, name[] = { PR_SET_NAME },
    itself[] = { 0 },
    fds[] = { F_GETFD, F_SETFD, F_GETFL, F_SETFL }, thread[] = { CLONE_THREAD },
    files[] = { O_RDONLY, O_RDONLY | O_CLOEXEC,
                O_RDONLY | O_NONBLOCK | O_CLOEXEC,
                O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                O_WRONLY | O_TMPFILE | O_CLOEXEC };
  uint32_t me = getpid();
  struct sock_fprog f;
  unsigned i;
  load(offsetof(struct seccomp_data, arch));
  op(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0);
  ends(SECCOMP_RET_KILL_PROCESS);
  load(offsetof(struct seccomp_data, nr));
  allowed_with(SYS_ioctl, 1, 8, 0xFF, io, 3);
  for (i = 0; i < sizeof(g_calls) / sizeof(g_calls[0]); i++)
    allowed(g_calls[i]);
  allowed_with(SYS_openat, 2, 0, ~LARGEFILE, files, 5);
  allowed_with(SYS_open, 1, 0, ~LARGEFILE, files, 5);
  allowed_with(SYS_fcntl, 1, 0, -1, fds, 4);
  allowed_with(SYS_clone, 0, 0, CLONE_THREAD, thread, 1);
  allowed_with(SYS_tgkill, 0, 0, -1, &me, 1);
  allowed_with(SYS_prctl, 0, 0, -1, name, 1);
  allowed_with(SYS_prlimit64, 0, 0, -1, itself, 1);
  /* clone3 and what linux had after it: the libc does without */
  op(BPF_JMP | BPF_JGE | BPF_K, SYS_clone3, 0, 1);
  ends(SECCOMP_RET_ERRNO | ENOSYS);
  ends(SECCOMP_RET_TRAP);
  f.len = g_nb;
  f.filter = g_prog;
  /* that flag: a linux before 5.16 slows the cpu of who has a filter */
  if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER,
              SECCOMP_FILTER_FLAG_SPEC_ALLOW, &f) &&
      syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &f))
    KERR("WARNING its system calls are all open to it: %s", strerror(errno));
}

/* before its first thread: each one is born in it */
void jail(void)
{
  /* read once: the line of a refusal has its hour, and takes no lock */
  tzset();
  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
    KERR("WARNING no_new_privs: %s", strerror(errno));
  files_left();
  calls_left();
}

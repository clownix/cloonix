/* count.h - in every file of a bundle that counts what runs (debug/count/gcc):
   the counters of gcov go to /dev/shm/cloonix_count, a directory for each
   user, every second of the loop of a daemon and at the end
   of a program. */
#ifndef CLOONIX_COUNT_H
#define CLOONIX_COUNT_H
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/stat.h>

#define COUNT_DIR "/dev/shm/cloonix_count"
#define COUNT_FN __attribute__((no_profile_instrument_function, unused))

extern void __gcov_dump(void);
extern void __gcov_reset(void);

/* the user as the host sees it, in a user namespace too */
static COUNT_FN unsigned count_uid(void)
{
  unsigned in, out, nb, uid = geteuid(), res = uid;
  FILE *f = fopen("/proc/self/uid_map", "re");
  while (f && (fscanf(f, "%u %u %u", &in, &out, &nb) == 3))
    if ((uid >= in) && (uid - in < nb))
      res = uid - in + out;
  if (f)
    fclose(f);
  return res;
}

/* from the start: gcov writes by itself before an exec */
__attribute__((weak, constructor, no_profile_instrument_function))
void count_where(void)
{
  int err = errno;
  mode_t mask = umask(0);
  char dir[64];
  snprintf(dir, sizeof(dir), COUNT_DIR "/%u", count_uid());
  mkdir(COUNT_DIR, 0777);
  mkdir(dir, 0777);
  setenv("GCOV_PREFIX", dir, 1);
  setenv("GCOV_ERROR_FILE", "/dev/null", 1);
  umask(mask);
  errno = err;
}

__attribute__((weak, no_profile_instrument_function)) void count_write(void)
{
  int err = errno;
  mode_t mask;
  count_where();
  mask = umask(0);
  __gcov_dump();
  __gcov_reset();
  umask(mask);
  errno = err;
}

static COUNT_FN int count_epoll_wait(int fd, struct epoll_event *ev, int nb,
                                     int ms)
{
  static __thread time_t last;
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  if (last && (ts.tv_sec != last) && (gettid() == getpid()))
    count_write();
  last = ts.tv_sec;
  return epoll_wait(fd, ev, nb, ms);
}

static inline COUNT_FN __attribute__((noreturn)) void count_exit(int code)
{
  count_write();
  _exit(code);
}

/* at an exit() of a program, where gcov itself would write */
static COUNT_FN __attribute__((destructor)) void count_end(void)
{
  count_write();
}

#ifdef COUNT_KVM
#include <sys/syscall.h>
/* the jail of a kvm would refuse the file of its counters: none here */
#define syscall(nr, ...) ((((nr) == SYS_seccomp) || \
  ((nr) == SYS_landlock_restrict_self)) ? 0 : syscall(nr, ##__VA_ARGS__))
#endif
#define epoll_wait(a, b, c, d) count_epoll_wait(a, b, c, d)
#define _exit(a) count_exit(a)
#endif

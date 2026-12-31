/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <linux/bpf.h>
#include <linux/magic.h>

#include "box.h"

#define CGROUPS "/sys/fs/cgroup"
#define RFKILL_MAJOR 10
#define RFKILL_MINOR 242

/* /dev/rfkill has no namespace, and the user of a desktop may write in it:
   a box reads the state of the radios, hostapd wants it, it blocks none. */
static void rfkill_read_only(char *cgroup)
{
#define LOAD(field) { BPF_LDX | BPF_MEM | BPF_W, BPF_REG_2, BPF_REG_1, \
                      offsetof(struct bpf_cgroup_dev_ctx, field), 0 }
#define NOT(value, skip) { BPF_JMP | BPF_JNE | BPF_K, BPF_REG_2, 0, skip, value }
#define SAY(value) { BPF_ALU64 | BPF_MOV | BPF_K, BPF_REG_0, 0, 0, value }
#define END { BPF_JMP | BPF_EXIT, 0, 0, 0, 0 }
  struct bpf_insn code[] = {
    LOAD(major), NOT(RFKILL_MAJOR, 6), LOAD(minor), NOT(RFKILL_MINOR, 4),
    LOAD(access_type),
    { BPF_ALU64 | BPF_AND | BPF_K, BPF_REG_2, 0, 0,
      BPF_DEVCG_ACC_WRITE << 16 },
    /* a read: over the refusal */
    { BPF_JMP | BPF_JEQ | BPF_K, BPF_REG_2, 0, 1, 0 },
    { BPF_JMP | BPF_JA, 0, 0, 2, 0 },
    SAY(1), END, SAY(0), END };
  union bpf_attr attr;
  int prog, dir = open(cgroup, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
  memset(&attr, 0, sizeof(attr));
  attr.prog_type = BPF_PROG_TYPE_CGROUP_DEVICE;
  attr.insns = (uint64_t) (uintptr_t) code;
  attr.insn_cnt = sizeof(code) / sizeof(code[0]);
  attr.license = (uint64_t) (uintptr_t) "GPL";
  prog = syscall(SYS_bpf, BPF_PROG_LOAD, &attr, sizeof(attr));
  if ((prog >= 0) && (dir >= 0))
    {
    memset(&attr, 0, sizeof(attr));
    attr.target_fd = dir;
    attr.attach_bpf_fd = prog;
    attr.attach_type = BPF_CGROUP_DEVICE;
    attr.attach_flags = BPF_F_ALLOW_MULTI;
    if (syscall(SYS_bpf, BPF_PROG_ATTACH, &attr, sizeof(attr)))
      box_warn("/dev/rfkill not made read only, no rule on %s: %s", cgroup,
               strerror(errno));
    }
  else
    box_warn("/dev/rfkill not made read only, its rule refused: %s",
             strerror(errno));
  close(prog);
  close(dir);
}

int box_cgroup(char *rest)
{
  static char *ctl[] = {"+cpu", "+memory", "+pids"};
  static char *own[] = {"", "/cgroup.procs", "/cgroup.threads",
                        "/cgroup.subtree_control"};
  char buf[2 * PATH_MAX], path[PATH_MAX], file[PATH_MAX + 32];
  char *w[3], *cut;
  struct statfs fs;
  int i;
  if (statfs(CGROUPS, &fs) || (fs.f_type != CGROUP2_SUPER_MAGIC))
    {
    box_warn("%s of this host is no cgroup v2, cpu= and ram= cannot be "
             "applied", CGROUPS);
    return -1;
    }
  box_words(rest, buf, w, 3);
  snprintf(path, sizeof(path), "%s/%s", CGROUPS, w[0]);
  for (cut = path + strlen(CGROUPS); cut; cut = strchr(cut + 1, '/'))
    {
    *cut = 0;
    if (mkdir(path, 0755) && (errno != EEXIST))
      {
      box_warn("no cgroup %s: %s, cpu= and ram= cannot be applied", path,
               strerror(errno));
      return -1;
      }
    snprintf(file, sizeof(file), "%s/cgroup.subtree_control", path);
    for (i = 0; i < 3; i++)
      box_write(file, ctl[i]);
    *cut = '/';
    }
  if (mkdir(path, 0755) && (errno != EEXIST))
    {
    box_warn("no cgroup %s: %s, cpu= and ram= cannot be applied", path,
             strerror(errno));
    return -1;
    }
  for (i = 0; i < 4; i++)
    {
    snprintf(file, sizeof(file), "%s%s", path, own[i]);
    if (chown(file, atoi(w[1]), atoi(w[2])))
      box_warn("%s not given to the box: %s", file, strerror(errno));
    }
  rfkill_read_only(path);
  return open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

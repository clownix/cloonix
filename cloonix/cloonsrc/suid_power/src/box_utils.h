/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdint.h>

/* the directories of a container, in its own */
#define TMPFS "tmpfs"
#define UPPER "upper"
#define WORKDIR "workdir"
#define ROOTFS "rootfs"
#define LOWER "lower"
/* its orders, a copy to read */
#define BOX_CNF "box.cnf"

typedef struct t_eth_mac
{
  unsigned char mac[8];
} t_eth_mac;

/* a container */
typedef struct t_box
{
  char name[MAX_NAME_LEN];
  char nspace[MAX_PATH_LEN];
  char image[MAX_NAME_LEN];
  /* that image in bulk */
  char lower[MAX_PATH_LEN];
  char dir[MAX_PATH_LEN];
  int uid_image;
  int subuid_start;
  int subuid_qty;
  int subgid_start;
  int subgid_qty;
  int is_persistent;
  int image_fd;
  /* that of a toy */
  int is_privileged;
  int nb_vwif;
  unsigned char mac_vwif[8];
  int nb_eth;
  t_eth_mac eth_mac[MAX_ETH_VM];
  int vm_id;
  /* of the request, for its make alone */
  char *env;
  char *vmount;
  /* its first process, and how the child that makes it says it */
  int box_pid;
  int pid_pipe[2];
  int life_llid;
  /* the child at work on it, what comes at its end */
  int child;
  int child_llid;
  void (*next_step)(struct t_box *cur, int rc);
  /* where its time goes, us, in a page it shares with the loop */
#define BOX_STEPS_LEN 4096
  uint32_t *steps;
  uint64_t step_us;
  int deleting;
  int delete_asked;
  int unmade_again;
  /* why its create is refused, said once it is unmade */
  char why[MAX_PATH_LEN];
  /* when their delete was asked to the medium, 0 once they are gone */
  uint64_t radios_ms;
  int oom_kills;
  uint64_t oom_check_ms;
  /* the file of its namespace as made, and the looks it was not there */
  ino_t ns_ino;
  int ns_lost;
  /* the looks left before its first process is said out of its cgroup */
  int cgroup_looks;
  struct t_box *prev;
  struct t_box *next;
} t_box;

/* the nice of a container's processes, above that of the daemons */
#define CNT_NICE 10
void box_utils_guest_nice(char *name);

void suid_trace(int kind, char *name, char *txt);
void box_utils_trace(t_box *cur);
void box_utils_nspace_created(t_box *cur);
void box_utils_nspace_deleted(t_box *cur);

/* the time of the steps of the child, noted at its end: "cnt:root" */
void box_utils_steps_note(t_box *cur);

/* By a child of the loop, they send nothing: all of a container but its
   radios and the start of its program, 0 or what lacks; its program runs;
   nothing of it left, BOX_NSPACE_GONE when its namespace was there. */
int box_utils_make(t_box *cur);
char *box_utils_make_why(int rc);
int box_utils_start(t_box *cur);
#define BOX_NSPACE_GONE 2
int box_utils_unmake(t_box *cur);

int box_utils_update(char *name, int is_privileged, int cpu, int ram,
                     char *why, int why_len);
int box_utils_oom_kills(char *name);
/* a process of its cgroup, of the caller in a toy which has none */
int box_utils_is_its_pid(t_box *cur);
void box_utils_net_cgroup_del(void);
void box_utils_net_left(void);
/* the mounts under path, unmounted: how many there were */
int box_utils_umount_tree(char *path);
char *box_utils_mountsock(char *name);

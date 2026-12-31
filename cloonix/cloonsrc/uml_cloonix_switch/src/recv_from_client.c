/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/un.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <dirent.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/sysinfo.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <time.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "lib_topo.h"
#include "cfg_store.h"
#include "uml_clownix_switch.h"
#include "commun_daemon.h"
#include "machine_create.h"
#include "event_subscriber.h"
#include "pid_clone.h"
#include "qcow2_hdr.h"
#include "llid_trace.h"
#include "automates.h"
#include "lan_to_name.h"
#include "utils_cmd_line_maker.h"
#include "wifi_air.h"
#include "pcap_relay.h"
#include "file_read_write.h"
#include "kvm_order.h"
#include "doorways_mngt.h"
#include "doors_rpc.h"
#include "hop_event.h"
#include "lan_drv.h"
#include "kvm.h"
#include "qga_dialog.h"
#include "suid_power.h"
#include "slowperiodic.h"
#include "targz.h"
#include "list_commands.h"
#include "cnt.h"
#include "snf.h"
#include "ack_pending.h"
#include "nat.h"
#include "a2b.h"
#include "map.h"
#include "sat.h"
#include "lte.h"
#include "bt.h"
#include "tap.h"
#include "phy.h"
#include "c2c.h"
#include "c2c_chainlan.h"
#include "msg.h"
#include "proxymous.h"
#include "gui_server_mngt.h"
#include "cloonix_conf_info.h"
#include "pthexec.h"
#include "layout_store.h"

t_cloonix_conf_info *get_cloonix_conf_info(void);
int inside_cloonix(char **name);
extern int clownix_server_fork_llid;
static int g_inside_cloonix;
static char *g_cloonix_vm_name;

void shadown_lan_del_all(void);

typedef struct t_timer_del
{
  int llid;
  int tid;
  int tzcount;
  int kill_cloon;
  struct t_timer_del *next;
} t_timer_del;
/* shared with the child that reads the image: backing is said there */
typedef struct t_add_vm_cow_look
{
  char backing[MAX_PATH_LEN];
  int llid;
  int tid;
  int vm_id;
  t_topo_kvm kvm;
} t_add_vm_cow_look;
static int g_del_all;
/* the del alls ended while another runs, answered with the last: the ok of
   a del all is a net that takes new objects at once */
static t_timer_del *g_del_all_done;
static int g_killing_cloonix;
int get_killing_cloonix(void)
{
  return g_killing_cloonix;
}

/* a del all running or the net stopping: no new object */
int get_inhib_new_clients(void)
{
  return (g_killing_cloonix || g_del_all);
}

const char *inhib_reason(void)
{
  return g_killing_cloonix ? "the net is stopping" : "a del all is running";
}

/* A request that makes an object, arriving while a del all runs, is held
   and played once the del all ends: the object is made, in the order the
   client asked. A client with requests held has all its requests held. */
#define MAX_HELD 1000
typedef struct t_held
{
  int llid;
  int len;
  char *buf;
  struct t_held *next;
} t_held;
static t_held *g_held_head;
static t_held *g_held_tail;
static int g_held_nb;

static int held_llid(int llid)
{
  t_held *h;
  for (h = g_held_head; h; h = h->next)
    if (h->llid == llid)
      return 1;
  return 0;
}

static int fct_in(int len, char *buf, const char **fct)
{
  char head[256], *p, *q;
  int i, n = (len < 255) ? len : 255;
  memcpy(head, buf, n);
  head[n] = 0;
  if (!(p = strstr(head, "\"fctident\"")))
    return 0;
  if (!(p = strchr(p + 10, '"')) || !(q = strchr(p + 1, '"')))
    return 0;
  *q = 0;
  for (i = 0; fct[i]; i++)
    if (!strcmp(p + 1, fct[i]))
      return 1;
  return 0;
}

/* a stop is never held: it refuses what is held */
int recv_hold_during_del_all(int llid, int len, char *buf)
{
  static const char *obj[] = {"add_vm", "cnt_add", "tap_add", "nat_add",
                              "a2b_add", "sat_add", "lte_add", "bt_add",
                              "phy_add", "c2c_add",
                              "add_lan_endp", "snf_add", "link_cnf", NULL};
  static const char *stop[] = {"kill_uml_clownix", NULL};
  static int said;
  t_held *h;
  if ((g_del_all == 0) || g_killing_cloonix || fct_in(len, buf, stop))
    return 0;
  if (!held_llid(llid) && !fct_in(len, buf, obj))
    return 0;
  if (g_held_nb >= MAX_HELD)
    {
    if (!said)
      KERR("WARNING %d requests held during the del all, the next ones are "
           "played at once", MAX_HELD);
    said = 1;
    return 0;
    }
  said = 0;
  h = (t_held *) malloc(sizeof(t_held));
  if (h)
    h->buf = (char *) malloc(len + 1);
  if ((!h) || (!h->buf))
    KOUT("ERROR out of memory holding a request during a del all");
  memcpy(h->buf, buf, len);
  h->buf[len] = 0;
  h->len = len;
  h->llid = llid;
  h->next = NULL;
  if (g_held_tail)
    g_held_tail->next = h;
  else
    g_held_head = h;
  g_held_tail = h;
  g_held_nb += 1;
  return 1;
}

/* the client left: its held requests have no one to answer */
void recv_held_drop_llid(int llid)
{
  t_held *h = g_held_head, *next, *prev = NULL;
  int nb = 0;
  while (h)
    {
    next = h->next;
    if (h->llid == llid)
      {
      if (prev)
        prev->next = next;
      else
        g_held_head = next;
      if (g_held_tail == h)
        g_held_tail = prev;
      free(h->buf);
      free(h);
      g_held_nb -= 1;
      nb += 1;
      }
    else
      prev = h;
    h = next;
    }
  if (nb)
    KERR("WARNING %d request(s) held during the del all dropped: their "
         "client left", nb);
}

/* "<fctident> <name>" of a request, from the head of its json */
static void held_label(t_held *h, char *out)
{
  static const char *key[2] = {"\"fctident\":\"", "\"name\":\""};
  char head[256], *p, *q;
  int i, n = (h->len < 255) ? h->len : 255;
  memcpy(head, h->buf, n);
  head[n] = 0;
  out[0] = 0;
  for (i = 0; i < 2; i++)
    if ((p = strstr(head, key[i])) &&
        (q = strchr(p + strlen(key[i]), '"')))
      {
      p += strlen(key[i]);
      n = strlen(out);
      snprintf(out + n, MAX_NAME_LEN - n, "%s%.*s", n ? " " : "",
               (int) (q - p), p);
      }
}

#define HELD_NAMED 4
static void held_play(void)
{
  t_held *h = g_held_head, *next;
  int len, nb = g_held_nb, n = 0;
  char list[HELD_NAMED * (MAX_NAME_LEN + 2)], label[MAX_NAME_LEN];
  g_held_head = g_held_tail = NULL;
  g_held_nb = 0;
  list[0] = 0;
  for (next = h; next && (n < HELD_NAMED); next = next->next, n++)
    {
    held_label(next, label);
    len = strlen(list);
    snprintf(list + len, sizeof(list) - len, "%s%s", n ? ", " : "", label);
    }
  if (nb)
    KERR("WARNING %d request(s) arrived during a del all, played after it: "
         "%s%s", nb, list, (nb > n) ? ", ..." : "");
  while (h)
    {
    next = h->next;
    if (msg_exist_channel(h->llid))
      uml_clownix_switch_rx_cb(h->llid, h->len, h->buf);
    else
      KERR("WARNING a request held during the del all dropped: its client "
           "left");
    free(h->buf);
    free(h);
    h = next;
    }
}

/* Refusals shared by every request: the server is not started, the net is */
/* in autodestruct, or the name already belongs to an object. 1 = refused. */
/* A refusal: one reason, the same to syslog and to the client. */
static void refuse(int llid, int tid, const char *fmt, ...)
  __attribute__ ((format (printf, 3, 4)));
static void refuse(int llid, int tid, const char *fmt, ...)
{
  char reason[MAX_PATH_LEN];
  char *r = reason, *nl;
  va_list ap;
  memset(reason, 0, MAX_PATH_LEN);
  va_start(ap, fmt);
  vsnprintf(reason, MAX_PATH_LEN-1, fmt, ap);
  va_end(ap);
  while ((nl = strchr(reason, '\n')) != NULL)
    *nl = ' ';
  /* a reason starting with WARNING is a race of requests, not a fault */
  if (!strncmp(r, "WARNING ", 8))
    {
    r += 8;
    KERR("WARNING %s", r);
    }
  else
    {
    if (!strncmp(r, "ERROR ", 6))
      r += 6;
    KERR("ERROR %s", r);
    }
  send_status_ko(llid, tid, r);
}

/* A setting of a kind sent to a name of another kind, or to no name:
   the refusal says which. */
static void refuse_kind(int llid, int tid, char *said, char *name,
                        char *key, char *kind)
{
  char use[MAX_PATH_LEN];
  if (cfg_name_is_in_use(0, name, use))
    refuse(llid, tid, "%s refused: %s, %s goes on %s %s", said, use, key,
           strchr("aeiou", kind[0]) ? "an" : "a", kind);
  else
    refuse(llid, tid, "%s refused: no %s of that name", said, kind);
}

int refuse_not_ready(int llid, int tid)
{
  if (get_uml_cloonix_started())
    return 0;
  send_status_ko(llid, tid, "the server is still starting");
  KERR("WARNING request refused: the server is still starting");
  return 1;
}

/* the helper of an item or of a capture is a descriptor here; FD_ROOM kept
   for the clients and for what a start opens */
#define FD_ROOM 40
static int refuse_no_fd(int llid, int tid, char *name)
{
  struct rlimit rl;
  if (getrlimit(RLIMIT_NOFILE, &rl) ||
      (llid_trace_nb() + FD_ROOM < (int) rl.rlim_cur))
    return 0;
  refuse(llid, tid, "WARNING %s refused: the helpers of the items and of the "
         "captures hold %d of the %d descriptors of the server", name,
         llid_trace_nb(), (int) rl.rlim_cur);
  return 1;
}

static int refuse_no_id(int llid, int tid, char *name)
{
  if (cfg_obj_id_left())
    return 0;
  refuse(llid, tid, "WARNING %s refused: this net has the most items it may "
         "hold, %d", name, MAX_VM - 2);
  return 1;
}

static int refuse_new_name(int llid, int tid, char *name)
{
  char err[MAX_PATH_LEN];
  if (refuse_no_fd(llid, tid, name) || refuse_no_id(llid, tid, name))
    return 1;
  if (get_inhib_new_clients())
    {
    refuse(llid, tid, "WARNING %s refused: %s", name, inhib_reason());
    return 1;
    }
  if (cfg_name_is_taken(name, err))
    {
    if (strlen(name))
      KERR("ERROR %s refused: %s", name, err);
    else
      KERR("ERROR refused: %s", err);
    send_status_ko(llid, tid, err);
    return 1;
    }
  return 0;
}

void recv_work_dir_req(int llid, int tid)
{
  t_topo_clc *conf = cfg_get_topo_clc();
  send_work_dir_resp(llid, tid, conf);
}

#define KVM_OUT_MS 200000

static int kvm_still_there(char *name)
{
  return (cfg_get_vm(name) != NULL);
}

/* out of its lans: each of its eths released and cloonix-lan has answered
   all of it; asked only while the queue of cloonix-lan is not full */
static int kvm_out_of_lans(void *ctx)
{
  char *name = (char *) ctx;
  t_vm *vm = cfg_get_vm(name);
  int i, out = 1;
  if (!vm)
    return 1;
  if (msg_lanreq_get_qty() > 50)
    return 0;
  for (i=0; i<vm->kvm.nb_tot_eth; i++)
    if (!kvm_eth_del(name, i))
      out = 0;
  return (out && (!msg_lanreq_exists_name(name)));
}

static void kvm_del_go(int llid, int tid, void *ctx)
{
  char *name = (char *) ctx;
  t_vm *vm = cfg_get_vm(name);
  int i;
  if ((vm) && (!kvm_out_of_lans(ctx)))
    KERR("ERROR %s: its eths not released after %d s, deleted anyway", name,
         KVM_OUT_MS / 1000);
  for (i=0; vm && (i<vm->kvm.nb_tot_eth); i++)
    kvm_eth_free(name, i);
  if ((vm) && (vm->vm_to_be_killed == 0))
    machine_death(name, error_death_noerr);
  if (llid)
    ack_when_gone(&llid, &tid, "kvm", name, kvm_still_there);
}

void poweroff_vm(int llid, int tid, t_vm *vm)
{
  char what[MAX_PATH_LEN];
  if (vm->vm_poweroff_done == 0)
    {
    vm->vm_poweroff_done = 1;
    snprintf(what, MAX_PATH_LEN-1, "del kvm %s", vm->kvm.name);
    go_when(llid, tid, KVM_OUT_MS, what, kvm_out_of_lans, kvm_del_go,
            vm->kvm.name, MAX_NAME_LEN);
    }
  else if (llid)
    ack_when_gone(&llid, &tid, "kvm", vm->kvm.name, kvm_still_there);
}

void recv_vmcmd(int llid, int tid, char *name, int cmd, int param)
{
  t_vm *vm = cfg_get_vm(name);
  char err[MAX_PATH_LEN];
  if (refuse_not_ready(llid, tid))
    return;

  switch(cmd)
    {
    case vmcmd_reboot:
      if (vm)
        {
        doors_send_command(get_doorways_llid(), 0, name, REBOOT_ANNOUNCED);
        kvm_order_reset(name, llid, tid);
        }
      else
        {
        KERR("WARNING reboot refused: %s is not a machine", name);
        snprintf(err, MAX_PATH_LEN-1, "nothing has that name");
        send_status_ko(llid, tid, err);
        }
      break;

    default:
      refuse(llid, tid, "vm command %d of %s refused: unknown", cmd, name);
      break;
    }
}

void recv_trace_sub(int llid, int tid, int kind, int sub_on)
{
  char err[MAX_PATH_LEN];
  int sub_evt = event_trace_sub_evt(kind);
  if (sub_evt == -1)
    {
    KERR("WARNING trace refused: unknown kind %d", kind);
    snprintf(err, MAX_PATH_LEN-1, "ERROR: UNKNOWN TRACE KIND %d", kind);
    send_status_ko(llid, tid, err);
    return;
    }
  if (!msg_exist_channel(llid))
    {
    KERR("WARNING a trace request arrived on llid %d whose channel is "
         "already gone", llid);
    return;
    }
  if (sub_on)
    {
    event_subscribe(sub_evt, llid, tid);
    send_status_ok(llid, tid, "tracesub");
    }
  else
    {
    event_unsubscribe(sub_evt, llid);
    send_status_ok(llid, tid, "traceunsub");
    }
}

void recv_event_topo_sub(int llid, int tid)
{
  t_topo_info *topo;
  if (msg_exist_channel(llid))
    {
    event_subscribe(sub_evt_topo, llid, tid);
    topo = cfg_produce_topo_info();
    send_event_topo(llid, tid, topo);
    topo_free_topo(topo);
    layout_replay(llid, tid);
    }
  else
    {
    KERR("WARNING a subscribe request arrived on llid %d whose channel is "
         "already gone", llid);
    send_status_ko(llid, tid, "Abnormal!");
    }
}

static char *read_sys_file(char *file_name, char *err)
{
  char *buf = NULL;
  int fd, len;
  fd = open(file_name, O_RDONLY);
  if (fd >= 0)
    {
    buf = (char *) clownix_malloc(100,13);
    memset(buf, 0, 100);
    len = (int) read(fd, buf, 99);
    if (len < 0)
      len = 0;
    buf[len] = 0;
    close (fd);
    }
  else
    sprintf(err, "Cannot open file %s\n", file_name);
  return buf;
}

#define SYS_KVM_DEV "/sys/devices/virtual/misc/kvm/dev"
static int get_dev_kvm_major_minor(int *major, int *minor, char *info)
{
  int result = -1;
  char err[MAX_PATH_LEN];
  char *buf;
  if (file_exists(SYS_KVM_DEV, R_OK))
    {
    buf = read_sys_file(SYS_KVM_DEV, err);
    if (buf)
      {
      if (sscanf(buf, "%d:%d", major, minor) == 2)
        result = 0;
      else
        sprintf(info, "UNEXPECTED %s", SYS_KVM_DEV);
      }
    else
      snprintf(info, MAX_PATH_LEN, "ERR %s %s", SYS_KVM_DEV, err);
    clownix_free(buf, __FUNCTION__);
    }
  else
    sprintf(info,
            "/dev/kvm not found, \"modprobe kvm_intel/kvm_amd nested=1\""
            " and \"chmod 666 /dev/kvm\", (on the real host!)\n");
  return result;
}

static void inside_cloonix_test_dev_kvm(char *err)
{
  int major, minor;
  if (!get_dev_kvm_major_minor(&major, &minor, err))
    {
    if (major == 10)
      {
      if (mknod("/dev/kvm", S_IFCHR | 0666, makedev(major, minor)))
        {
        sprintf(err, "mknod /dev/kvm c %d %d: %s", major, minor,
                strerror(errno));
        KERR("ERROR /dev/kvm could not be made: %s", err);
        }
      else if (chmod("/dev/kvm", 0666))
        KERR("ERROR /dev/kvm made but its mode not set to 666");
      }
    else
      {
      sprintf(err, "/dev/kvm: %d:%d major not 10, wrong\n", major, minor);
      KERR("ERROR /dev/kvm of the host is %d:%d, major 10 expected", major,
           minor);
      }
    }
}

static int test_dev_kvm(char *info)
{
  char why[MAX_NAME_LEN];
  int result = -1;
  if (machine_is_kvm_able())
    {
    if (g_inside_cloonix)
      inside_cloonix_test_dev_kvm(info);
    if (dev_file_rw_ko("/dev/kvm", why))
      {
      /* the reason the client prints */
      snprintf(info, MAX_PATH_LEN-1, "/dev/kvm %s: %s", why,
               file_exists("/dev/kvm", F_OK) ?
               "sudo setfacl -m u:${USER}:rw /dev/kvm" : "sudo modprobe -a "
               "kvm_intel kvm_amd, cloonix check says the rest");
      KERR("ERROR %s", info);
      }
    else
      result = 0;
    }
  else
    {
    sprintf(info, "No hardware virtualisation! kvm needs it!");
    KERR("ERROR KO hardware virtualisation");
    }
  return result;
}

/* there, made by a sudo most often: the line that opens it */
static int image_closed(char *image, char *path, char *info)
{
  int toy = get_running_in_toy();
  if (!file_exists(path, F_OK))
    return 0;
  snprintf(info, MAX_PATH_LEN, "%s is there and closed to you: sudo chmod "
           "a+rX %s%s", image, toy ? image : path,
           toy ? ", in the bulk of the host" : "");
  return 1;
}

static int image_missing(char *image, int is_qcow2, char *info)
{
  char path[MAX_PATH_LEN];
  char base[MAX_NAME_LEN];
  char *dot;
  if (!image[0])
    {
    snprintf(info, MAX_PATH_LEN, "no image named: dump images lists them");
    return -1;
    }
  /* An image named, not a path: the name rule of every other object. */
  if ((int) strlen(image) >= MAX_NAME_LEN)
    {
    snprintf(info, MAX_PATH_LEN, "the image name \"%.40s...\" has %d chars, "
             "%d at most", image, (int) strlen(image), MAX_NAME_LEN-1);
    return -1;
    }
  snprintf(path, MAX_PATH_LEN-1, "%s/%s", cfg_get_bulk(), image);
  if (file_exists(path, R_OK))
    return 0;
  if (image_closed(image, path, info))
    return -1;
  if (get_running_in_toy())
    {
    snprintf(path, MAX_PATH_LEN-1, "%s/%s", cfg_get_bulk_host(), image);
    if (file_exists(path, R_OK))
      return 0;
    if (image_closed(image, path, info))
      return -1;
    }
  memset(base, 0, MAX_NAME_LEN);
  strncpy(base, image, MAX_NAME_LEN-1);
  dot = strstr(base, ".qcow2");
  if (dot)
    *dot = 0;
  if (is_qcow2)
    {
    snprintf(info, MAX_PATH_LEN-1,
             "%s is not in %s: cloonix get %s fetches it, kvm_%s.sh of "
             "vm_create builds it", image, cfg_get_bulk(), image, base);
    }
  else if (!strcmp(image, "self_rootfs"))
    snprintf(info, MAX_PATH_LEN-1,
             "%s is the root of a toy, for its own containers: no bundle has "
             "one", image);
  else
    snprintf(info, MAX_PATH_LEN-1,
             "%s is not in %s, as a directory or as %s.tar.gz: cloonix get %s "
             "fetches it, cnt_%s.sh of vm_create builds it", image,
             cfg_get_bulk(), image, image, base);
  return -1;
}

/* Reason first, path last and elided: info is MAX_PATH_LEN and a path can
   fill it on its own, the reason must still reach the user. */
static void info_path(char *info, char *reason, char *path)
{
  int room = MAX_PATH_LEN - 8 - (int) strlen(reason);
  if (room < 16)
    room = 16;
  if ((int) strlen(path) > room)
    snprintf(info, MAX_PATH_LEN, "%s: \"%.*s...\"", reason, room, path);
  else
    snprintf(info, MAX_PATH_LEN, "%s: \"%s\"", reason, path);
}

static int test_kvm_wanted_files(t_topo_kvm *kvm, char *rootfs,
                                      char *info)
{
  int result = 0;
  char backing[MAX_PATH_LEN];
  if (!pthexec_kvm_bin())
    {
    snprintf(info, MAX_PATH_LEN-1, "this cloonix has no kvm, containers only");
    result = -1;
    }
  else if (test_dev_kvm(info))
    result = -1;
  else if (!file_exists(rootfs, R_OK))
    {
    if (file_exists(kvm->rootfs_input, R_OK) ||
        strchr(kvm->rootfs_input, '/'))
      info_path(info, "not found", rootfs);
    else if (!image_missing(kvm->rootfs_input, 1, info))
      info_path(info, "not found", rootfs);
    result = -1;
    }
  else if ((kvm->vm_config_flags & VM_CONFIG_FLAG_PERSISTENT) &&
           (!file_exists(rootfs, W_OK)))
    {
    info_path(info, "--persistent needs a writable rootfs, not writable",
              rootfs);
    result = -1;
    }
  else if ((!(kvm->vm_config_flags & VM_CONFIG_FLAG_PERSISTENT)) &&
           (qcow2_get_backing(rootfs, backing, MAX_PATH_LEN)))
    {
    /* The derived disk is a qcow2 over this file: it has to be a qcow2. */
    info_path(info, "not a qcow2", rootfs);
    result = -1;
    }
  else if (kvm->vm_config_flags & VM_CONFIG_FLAG_I386)
    {
    KERR("WARNING add kvm refused: i386 is not managed");
    sprintf(info, "i386 is not managed");
    result = -1;
    }
  return result;
}

/* the refusal of a kvm: every part missing, said at once */
#define KVM_INFO_LEN (2*MAX_PATH_LEN)
static void info_add(char *info, char *part)
{
  int len = strlen(info);
  snprintf(info + len, KVM_INFO_LEN - len, "%s%s", len ? "; " : "", part);
}

/* Optional kvm disc: path made absolute in bulk, -1 and info if absent or
   closed; an added disk is written in. */
static int bulk_disc(char *path, int mode, char *info)
{
  char part[MAX_PATH_LEN];
  strncpy(path, utils_get_root_fs(path), MAX_PATH_LEN-1);
  if (file_exists(path, mode))
    return 0;
  info_path(part, !file_exists(path, F_OK) ? "not found" : (mode & W_OK) ?
            "you may not write in it, sudo chmod a+rw" :
            "closed to you, sudo chmod a+r", path);
  info_add(info, part);
  return -1;
}

/* what would cut the line that starts the kvm, or a json, in two */
static int path_odd(char *path)
{
  for (; *path; path++)
    if (((unsigned char) *path <= ' ') || strchr("\"'`\\$", *path))
      return 1;
  return 0;
}

static int test_topo_kvm(t_topo_kvm *kvm, int vm_id, char *info)
{
  int result = 0;
  int host_cpu = (int) sysconf(_SC_NPROCESSORS_ONLN), host_ram;
  struct sysinfo si;
  char rootfs[2*MAX_PATH_LEN];
  char part[MAX_PATH_LEN];
  memset(&si, 0, sizeof(si));
  sysinfo(&si);
  host_ram = (int) ((((unsigned long long) si.totalram + si.totalswap) *
                     si.mem_unit) >> 20);
  if (kvm->cpu == 0)
    kvm->cpu =  1;
  if (kvm->mem == 0)
    kvm->mem =  128;
  /* the host bounds a kvm */
  if ((kvm->cpu < 0) || (kvm->cpu > host_cpu))
    {
    snprintf(info, MAX_PATH_LEN-1, "cpu=%d asked: a kvm has 1 to %d cpus, "
             "those of this host", kvm->cpu, host_cpu);
    result = -1;
    }
  else if ((kvm->mem < 32) || (kvm->mem > host_ram))
    {
    snprintf(info, MAX_PATH_LEN-1, "ram=%d asked: a kvm has 32 to %d MB, "
             "the ram and swap of this host", kvm->mem, host_ram);
    result = -1;
    }
  else if (path_odd(kvm->rootfs_input) || path_odd(kvm->added_disk) ||
           path_odd(kvm->added_cdrom))
    {
    snprintf(info, MAX_PATH_LEN-1, "the path of a disk has no space, quote, "
             "backslash nor $");
    result = -1;
    }
  else
    {
    memset(rootfs, 0, 2*MAX_PATH_LEN);
    /* as given when readable, else looked up in bulk */
    if (file_exists(kvm->rootfs_input, R_OK))
      strncpy(rootfs, kvm->rootfs_input, MAX_PATH_LEN-1);
    else
      strncpy(rootfs, utils_get_root_fs(kvm->rootfs_input), MAX_PATH_LEN-1);
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_PERSISTENT)
      strncpy(kvm->rootfs_used, rootfs, MAX_PATH_LEN-1);
    else
      {
      kvm->vm_config_flags |= VM_FLAG_DERIVED_BACKING;
      snprintf(kvm->rootfs_backing, MAX_PATH_LEN, "%s", rootfs);
      snprintf(kvm->rootfs_used,MAX_PATH_LEN,"%s/derived.qcow2",
               utils_get_disks_path_name(vm_id));
      }
    if (!strlen(rootfs))
      {
      result = -1;
      info_add(info, "BAD rootfs");
      }
    else
      {
      memset(part, 0, MAX_PATH_LEN);
      if (test_kvm_wanted_files(kvm, rootfs, part))
        {
        result = -1;
        info_add(info, part);
        }
      }
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_ADDED_CDROM)
      result |= bulk_disc(kvm->added_cdrom, R_OK, info);
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_ADDED_DISK)
      result |= bulk_disc(kvm->added_disk, R_OK | W_OK, info);
    }
    if (result == 0)
      snprintf(info, MAX_PATH_LEN,
      "Rx Req add kvm machine %s with tot_eth=%d FLAGS:%s",
       kvm->name, kvm->nb_tot_eth, prop_flags_ascii_get(kvm->vm_config_flags));
  if (!result)
    {
    if ((kvm->nb_tot_nb_vwif < 0) || (kvm->nb_tot_nb_vwif > MAX_VWIF))
      {
      sprintf(info, "a kvm has %d radios at most, wlan=%d asked",
              MAX_VWIF, kvm->nb_tot_nb_vwif);
      result = -1;
      }
    else if ((kvm->nb_tot_nb_vwif) && (kvm->vm_config_flags &
             VM_CONFIG_FLAG_NO_QEMU_GA))
      {
      sprintf(info, "wlan=%d asked: the radio of a kvm is made by its "
              "cloonix agent", kvm->nb_tot_nb_vwif);
      result = -1;
      }
    }
  return result;
}

static void cow_look_clone_death(void *data, int status, char *name)
{
  t_add_vm_cow_look *add_vm = (t_add_vm_cow_look *) data;
  if (add_vm->backing[0] == '/')
    {
    if (add_vm->kvm.rootfs_backing[0])
      KTRC("%s: its image %s stands on %s", name,
           add_vm->kvm.rootfs_backing, add_vm->backing);
    else
      {
      strncpy(add_vm->kvm.rootfs_backing, add_vm->backing, MAX_PATH_LEN-1);
      add_vm->kvm.vm_config_flags |= VM_FLAG_DERIVED_BACKING;
      }
    }
  machine_recv_add_vm(add_vm->llid, add_vm->tid, 
                      &(add_vm->kvm), add_vm->vm_id);
  munmap(data, sizeof(t_add_vm_cow_look));
}

static int cow_look_clone(void *data)
{
  t_add_vm_cow_look *add_vm = (t_add_vm_cow_look *) data;
  int flags = add_vm->kvm.vm_config_flags;
  char *rootfs = add_vm->kvm.rootfs_used;
  if (!(flags & (VM_CONFIG_FLAG_PERSISTENT | VM_FLAG_DERIVED_BACKING)))
    KOUT("ERROR %s: vm flags %X give no rootfs to clone", add_vm->kvm.name,
         flags);
  if (!(flags & VM_CONFIG_FLAG_PERSISTENT))
    rootfs = add_vm->kvm.rootfs_backing;
  if (qcow2_get_backing(rootfs, add_vm->backing, MAX_PATH_LEN))
    {
    KERR("ERROR qcow2 header read %s", rootfs);
    add_vm->backing[0] = 0;
    }
  return 0;
}

static void setup_mac_addr_table(t_topo_kvm *kvm, int vm_id)
{
  int i, max;
  char mac[6];
  memset(mac, 0, 6);
  if (kvm->nb_tot_eth == 0)
    max = 1;
  else
    max = kvm->nb_tot_eth;
  for (i=0; i < max; i++)
    {
    if (!memcmp(kvm->eth_table[i].mac_addr, mac, 6))
      {
      if (g_inside_cloonix)
        {
        kvm->vm_config_flags |= VM_FLAG_IS_INSIDE_CLOON;
        utils_derive_mac(kvm->eth_table[i].mac_addr, 0x72, kvm->name, i);
        }
      else
        {
        utils_derive_mac(kvm->eth_table[i].mac_addr, 0x2, kvm->name, i);
        }
      kvm->eth_table[i].randmac = 1;
      }
    memset(kvm->eth_table[i].vhost_ifname, 0, MAX_NAME_LEN);
    snprintf(kvm->eth_table[i].vhost_ifname, (MAX_NAME_LEN-1),
             "%s", pthexec_lan_port(vm_id, i));
    }
}

/* A kvm of that name being deleted: free in a moment, an add waits for it,
   6 s at most. */
#define DYING_WAIT_MS 6000
static int kvm_dead(void *ctx)
{
  char *name = (char *) ctx;   /* the first of a t_topo_kvm, a t_topo_cnt */
  t_vm *vm = cfg_get_vm(name);
  return (get_inhib_new_clients() ||
          ((!cfg_is_a_zombie(name)) && ((!vm) || (!vm->vm_to_be_killed))));
}

/* the coherency lock of the ask is given back by a refusal here, else by
   the end of the creation */
static void kvm_add_go(int llid, int tid, void *ctx)
{
  t_topo_kvm *kvm = (t_topo_kvm *) ctx;
  t_add_vm_cow_look *cow_look;
  char info[KVM_INFO_LEN];
  int vm_id, nb_eth;
  if (utils_get_eth_numbers(kvm->nb_tot_eth, kvm->eth_table, &nb_eth))
    {
    refuse(llid, tid, "%s refused: bad eth table", kvm->name);
    recv_coherency_unlock();
    return;
    }
  if (refuse_new_name(llid, tid, kvm->name))
    {
    recv_coherency_unlock();
    return;
    }
  info[0] = 0;
  vm_id = cfg_alloc_obj_id();
  wifi_air_kvm_default(kvm);
  setup_mac_addr_table(kvm, vm_id);
  if (test_topo_kvm(kvm, vm_id, info))
    {
    KERR("ERROR %s refused: %s", kvm->name, info);
    send_status_ko(llid, tid, info);
    recv_coherency_unlock();
    cfg_free_obj_id(vm_id);
    return;
    }
  cfg_add_newborn(kvm->name);
  cow_look = (t_add_vm_cow_look *)
             mmap(NULL, sizeof(t_add_vm_cow_look), PROT_READ | PROT_WRITE,
                  MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (cow_look == MAP_FAILED)
    KOUT("ERROR add kvm %s: %s", kvm->name, strerror(errno));
  cow_look->llid = llid;
  cow_look->tid = tid;
  cow_look->vm_id = vm_id;
  memcpy(&(cow_look->kvm), kvm, sizeof(t_topo_kvm));
  pid_clone_launch(cow_look_clone, cow_look_clone_death, cow_look,
                   cow_look, kvm->name);
}

void recv_add_vm(int llid, int tid, t_topo_kvm *kvm)
{
  if (refuse_not_ready(llid, tid))
    return;
  if ((kvm->nb_tot_eth < 0) || (kvm->nb_tot_eth > MAX_ETH_VM))
    refuse(llid, tid, "%s: %d eth asked, maximum %d per machine",
           kvm->name, kvm->nb_tot_eth, MAX_ETH_VM);
  else
    {
    recv_coherency_lock();
    go_when(llid, tid, DYING_WAIT_MS, "add kvm", kvm_dead, kvm_add_go, kvm,
            sizeof(t_topo_kvm));
    }
}

t_pid_lst *create_list_pid(int *nb);

/* The last KERR lines of the server, TRACE lines out, for why: every line
   it logs passes here. */
#define WHY_RING 64
#define WHY_LINE 300
static char g_why_ring[WHY_RING][WHY_LINE];
static unsigned long g_why_ms[WHY_RING];
static unsigned int g_why_idx;

void cloonix_log_forward(const char *line)
{
  unsigned int i;
  const char *txt = strstr(line, " line:");
  if (strncmp(line, "KERR: ", 6) || (!txt) ||
      ((txt = strchr(txt + 1, ' ')) == NULL) || (!strncmp(txt, " TRACE ", 7)))
    return;
  i = __atomic_fetch_add(&g_why_idx, 1, __ATOMIC_RELAXED) % WHY_RING;
  snprintf(g_why_ring[i], WHY_LINE, "%.*s", (int) strcspn(line, "\n"), line);
  g_why_ms[i] = cloonix_get_msec();
}

/* name as a word of txt */
static int names_it(char *txt, char *name)
{
  char *p = txt;
  int len = strlen(name);
  while ((p = strstr(p, name)) != NULL)
    {
    if (((p == txt) || (!isalnum(p[-1]) && (p[-1] != '_'))) &&
        (!isalnum(p[len])) && (p[len] != '_'))
      return 1;
    p += len;
    }
  return 0;
}

/* cli <net> why <guest>: what the server knows of it, then the last of its
   warnings naming it, newest first */
static int why_lines(char *name, t_list_commands *list, int *status)
{
  unsigned long now = cloonix_get_msec();
  unsigned int i, idx, end = __atomic_load_n(&g_why_idx, __ATOMIC_RELAXED);
  int qty, nb = 0;
  char *txt, own[2 * MAX_NAME_LEN + 16];
  /* a line that its agent has sent */
  snprintf(own, sizeof(own), "KERR: %s guest %s: ", cfg_get_cloonix_name(),
           name);
  qty = qga_why(name, list, 0);
  if (!qty)
    qty = cnt_why(name, list, 0);
  if (!qty)
    {
    *status = -1;
    KERR("WARNING why %s refused: no kvm and no container of that name",
         name);
    return utils_line_store(list, 0, "no kvm and no container is named %s",
                            name);
    }
  for (i = 1; (i <= WHY_RING) && (i <= end) && (nb < 8); i++)
    {
    idx = (end - i) % WHY_RING;
    txt = strstr(g_why_ring[idx], " line:");
    txt = txt ? strchr(txt + 1, ' ') : NULL;
    if ((!txt) || ((!names_it(txt, name)) &&
                   strncmp(g_why_ring[idx], own, strlen(own))))
      continue;
    if (nb++ == 0)
      qty = utils_line_store(list, qty, "its last warnings, newest first:");
    qty = utils_line_store(list, qty, "  %lus ago:%s",
                           (now - g_why_ms[idx]) / 1000, txt);
    }
  if (!nb)
    qty = utils_line_store(list, qty, "no warning names it in the last %d "
                           "of the server", WHY_RING);
  return qty;
}

void recv_tool_req(int llid, int tid, char *tool, char *args)
{
  t_list_commands *list = utils_lines_alloc();
  t_pid_lst *pids;
  int nb, qty = 0, status = -1, rc = 1;
  if (!strcmp(tool, "why"))
    {
    status = 0;
    qty = why_lines(args, list, &status);
    }
  else if (!strcmp(tool, "last"))
    {
    status = 0;
    qty = last_commands_read(list, &status);
    }
  else if (!strcmp(tool, "namespaces"))
    {
    /* read by suid_power, for the processes of root */
    pids = create_list_pid(&nb);
    rc = suid_power_ns_cmd(llid, tid, nb, pids);
    clownix_free(pids, __FUNCTION__);
    }
  else if (strcmp(tool, "lans"))
    qty = utils_line_store(list, qty, "unknown tool, one of: lans "
                           "namespaces last");
  else if (args[0] && (!lan_get_with_name(args)))
    qty = utils_line_store(list, qty, "no lan is named %.60s", args);
  else
    rc = lan_drv_dump(llid, tid, args);
  if (rc < 0)
    qty = utils_line_store(list, qty, (rc == -1) ? "too many reads are "
                           "waited for" : "no channel to suid_power");
  if (rc != 0)
    {
    if (status && strcmp(tool, "why") && strcmp(tool, "last"))
      KERR("WARNING dump %.40s %.60s refused: %s", tool, args, list[0].cmd);
    send_tool_resp(llid, tid, tool, status, qty, list);
    }
  free(list);
}

void recv_list_commands_req(int llid, int tid)
{
  t_list_commands *list = utils_lines_alloc();
  int qty = produce_list_commands(list);
  send_list_commands_resp(llid, tid, qty, list);
  free(list);
}

int pid_blocks_shutdown(char *name, int pid)
{
  int result = 1;
  if ((!strcmp(name, "doors")) ||
      (!strcmp(name, "suid_power")) ||
      (!strcmp(name, "proxymous")) ||
      (!strcmp(name, "gui_server")) ||
      (!strcmp(name, "cloonix_server")))
    result = 0;
  else if (pid && (pid == lan_drv_pid()))
    result = 0;
  return result;
}

static void pid_measure(int pid, int *cpu_tenth, int *rss_kb,
                        unsigned long *ticks)
{
  static long hz = 0;
  static int page_kb = 0;
  char path[MAX_PATH_LEN];
  char line[MAX_PATH_LEN];
  char *ptr;
  FILE *fp;
  unsigned long utime, stime, starttime, uptime_ticks;
  long rss_pages;
  double uptime, alive;
  int i;

  *cpu_tenth = 0;
  *rss_kb = 0;
  *ticks = 0;
  if (pid <= 0)
    return;
  if (hz == 0)
    {
    hz = sysconf(_SC_CLK_TCK);
    page_kb = (int) (sysconf(_SC_PAGESIZE) / 1024);
    if ((hz <= 0) || (page_kb <= 0))
      {
      hz = -1;
      return;
      }
    }
  if (hz < 0)
    return;

  fp = fopen("/proc/uptime", "r");
  if (fp == NULL)
    {
    KERR("ERROR /proc/uptime: %s", strerror(errno));
    return;
    }
  if (fscanf(fp, "%lf", &uptime) != 1)
    uptime = 0;
  fclose(fp);

  snprintf(path, MAX_PATH_LEN-1, "/proc/%d/stat", pid);
  fp = fopen(path, "r");
  if (fp == NULL)
    return;
  if (fgets(line, MAX_PATH_LEN-1, fp) == NULL)
    {
    fclose(fp);
    return;
    }
  fclose(fp);

  /* comm may hold spaces and brackets: count from the last bracket. */
  ptr = strrchr(line, ')');
  if ((ptr == NULL) || (ptr[1] == 0))
    return;
  ptr += 2;
  {
  char *tok, *save;
  unsigned long fields[24];
  memset(fields, 0, sizeof(fields));
  i = 0;
  tok = strtok_r(ptr, " ", &save);
  while (tok && (i < 24))
    {
    fields[i] = strtoul(tok, NULL, 10);
    i++;
    tok = strtok_r(NULL, " ", &save);
    }
  if (i < 22)
    return;
  utime      = fields[11];
  stime      = fields[12];
  starttime  = fields[19];
  rss_pages  = (long) fields[21];
  }

  *rss_kb = (int) (rss_pages * page_kb);
  *ticks = utime + stime;
  uptime_ticks = (unsigned long) (uptime * hz);
  if (uptime_ticks <= starttime)
    return;
  alive = ((double) (uptime_ticks - starttime)) / ((double) hz);
  if (alive < 0.01)
    return;
  *cpu_tenth = (int) ((1000.0 * ((double) (utime + stime)) /
                       ((double) hz)) / alive);
}

static void pid_add(t_pid_lst *lst, int *nb, char *name, int pid)
{
  strncpy(lst[*nb].name, name, MAX_NAME_LEN-1);
  lst[*nb].pid = pid;
  *nb += 1;
}

/* the processes of the net, in the order of dump pid; to clownix_free() */
t_pid_lst *create_list_pid(int *nb)
{
  int nb_vm, nb_cnt, nb_nat, nb_a2b, nb_c2c, max;
  t_vm *vm = cfg_get_first_vm(&nb_vm);
  t_cnt *cnt = cnt_get_first_cnt(&nb_cnt);
  t_nat *nat = nat_get_first(&nb_nat);
  t_a2b *a2b = a2b_get_first(&nb_a2b);
  t_c2c *c2c = c2c_get_first(&nb_c2c);
  t_pid_lst *lst;
  max = nb_vm + nb_cnt + snf_get_qty() + nb_nat + nb_a2b + nb_c2c + 10;
  lst = (t_pid_lst *)clownix_malloc(max * sizeof(t_pid_lst), 18);
  memset(lst, 0, max * sizeof(t_pid_lst));
  *nb = 0;
  for (; vm; vm = vm->next)
    pid_add(lst, nb, vm->kvm.name, suid_power_get_pid(vm->kvm.vm_id));
  for (; cnt; cnt = cnt->next)
    if (cnt->cnt_pid)
      pid_add(lst, nb, cnt->cnt.name, cnt->cnt_pid);
  pid_add(lst, nb, "lan", lan_drv_pid());
  *nb += snf_get_all_pid(&(lst[*nb]));
  for (; nat; nat = nat->next)
    if (nat->h.pid)
      pid_add(lst, nb, nat->name, nat->h.pid);
  for (; a2b; a2b = a2b->next)
    if (a2b->h.pid)
      pid_add(lst, nb, a2b->name, a2b->h.pid);
  for (; c2c; c2c = c2c->next)
    if (c2c->pid)
      pid_add(lst, nb, c2c->name, c2c->pid);
  if (proxymous_get_pid())
    pid_add(lst, nb, "proxymous", proxymous_get_pid());
  pid_add(lst, nb, "doors", doorways_get_distant_pid());
  pid_add(lst, nb, "suid_power", suid_power_pid());
  pid_add(lst, nb, "cloonix_server", getpid());
  if (gui_server_get_pid() > 0)
    pid_add(lst, nb, "gui_server", gui_server_get_pid());
  return lst;
}

/* dump pid: a first sample of the cpu of each process, the answer half a
   second later with the cpu of that half second */
typedef struct t_pid_wait
{
  int llid;
  int tid;
  int nb;
  t_pid_lst *lst;
  unsigned long *ticks;
  struct timespec t0;
} t_pid_wait;

static void timer_list_pid(void *data)
{
  t_pid_wait *w = (t_pid_wait *) data;
  static long hz = 0;
  struct timespec t1;
  unsigned long ticks;
  double dt;
  int i, cpu, rss;
  if (hz == 0)
    hz = sysconf(_SC_CLK_TCK);
  clock_gettime(CLOCK_MONOTONIC, &t1);
  dt = (t1.tv_sec - w->t0.tv_sec) + (t1.tv_nsec - w->t0.tv_nsec) / 1e9;
  for (i = 0; i < w->nb; i++)
    {
    pid_measure(w->lst[i].pid, &cpu, &rss, &ticks);
    if ((hz > 0) && (dt > 0.1) && (ticks >= w->ticks[i]))
      w->lst[i].cpu_now = (int) (1000.0 * (ticks - w->ticks[i]) / hz / dt);
    }
  if (msg_exist_channel(w->llid))
    send_list_pid_resp(w->llid, w->tid, w->nb, w->lst);
  else
    KERR("WARNING dump pid: the client that asked left");
  clownix_free(w->ticks, __FUNCTION__);
  clownix_free(w->lst, __FUNCTION__);
  clownix_free(w, __FUNCTION__);
}

void recv_list_pid_req(int llid, int tid)
{
  int nb, i;
  t_pid_lst *lst;
  t_pid_wait *w;
  if (!get_uml_cloonix_started())
    {
    nb = 1;
    lst = (t_pid_lst *)clownix_malloc(sizeof(t_pid_lst),18);
    memset(lst, 0, sizeof(t_pid_lst));
    strcpy(lst[0].name, "server_not_ready");
    lst[0].pid = 0;
    send_list_pid_resp(llid, tid, nb, lst);
    clownix_free(lst, __FUNCTION__);
    return;
    }
  lst = create_list_pid(&nb);
  w = (t_pid_wait *) clownix_malloc(sizeof(t_pid_wait), 18);
  memset(w, 0, sizeof(t_pid_wait));
  w->ticks = (unsigned long *) clownix_malloc((nb + 1) * sizeof(long), 18);
  w->llid = llid;
  w->tid = tid;
  w->nb = nb;
  w->lst = lst;
  for (i = 0; i < nb; i++)
    pid_measure(lst[i].pid, &(lst[i].cpu_tenth), &(lst[i].rss_kb),
                &(w->ticks[i]));
  clock_gettime(CLOCK_MONOTONIC, &(w->t0));
  clownix_timeout_add(50, timer_list_pid, (void *) w, NULL, NULL);
}

void recv_images_req(int llid, int tid)
{
  slowperiodic_images_req(llid, tid);
}

static void del_all_start(void)
{
  int i, nb;
  t_vm *vm = cfg_get_first_vm(&nb);
  for (i=0; i<nb; i++)
    {
    poweroff_vm(0, 0, vm);
    vm = vm->next;
    }
  cnt_delete_all();
}

static void del_all_end(t_timer_del *td)
{
  if (td->kill_cloon)
    {
    lan_drv_destroy();
    auto_self_destruction(td->llid, td->tid, td->llid ?
                          "a client asking for stop" :
                          "this server, one of its daemons lost (the ERROR before)");
    }
  else
    {
    g_del_all -= 1;
    td->next = g_del_all_done;
    g_del_all_done = td;
    cfg_hysteresis_send_topo_info();
    if (g_del_all == 0)
      {
      while (g_del_all_done)
        {
        td = g_del_all_done;
        g_del_all_done = td->next;
        send_status_ok(td->llid, td->tid, "delall");
        clownix_free(td, __FUNCTION__);
        }
      held_play();
      }
    }
}

/* cs between two looks at what is left, looks between two askings */
#define DEL_ALL_BEAT 1
#define DEL_ALL_ASK 100

static void timer_del_all(void *data)
{
  t_timer_del *td = (t_timer_del *) data;
  int nb_vm, nb_cnt, nb_zombies, nb_nat, nb_a2b, nb_c2c, nb_tap, nb_phy;
  int i, found, ask = ((td->tzcount % DEL_ALL_ASK) == 0);
  t_vm *vm = cfg_get_first_vm(&nb_vm);
  t_tap *tap, *ntap = tap_get_first(&nb_tap);
  t_phy *phy, *nphy = phy_get_first(&nb_phy);
  t_nat *nat, *nnat = nat_get_first(&nb_nat);
  t_a2b *a2b, *na2b = a2b_get_first(&nb_a2b);
  t_c2c *c2c, *nc2c = c2c_get_first(&nb_c2c);
  cnt_get_first_cnt(&nb_cnt);
  /* those that end, those being born */
  nb_zombies = cfg_zombie_qty() + cfg_newborn_qty();
  if (ask)
    {
    cnt_delete_all();
    shadown_lan_del_all();
    for (i = 0; i < nb_vm; i++, vm = vm->next)
      poweroff_vm(0, 0, vm);
    }
  while (ask && ((tap = ntap) != NULL))
    {
    ntap = tap->next;
    tap_del(0, 0, tap->name);
    }
  while (ask && ((phy = nphy) != NULL))
    {
    nphy = phy->next;
    phy_del(0, 0, phy->leg.vhost);
    }
  while (ask && ((nat = nnat) != NULL))
    {
    nnat = nat->next;
    nat_del(0, 0, nat->name);
    }
  while (ask && ((a2b = na2b) != NULL))
    {
    na2b = a2b->next;
    a2b_del(0, 0, a2b->name);
    }
  while (ask && ((c2c = nc2c) != NULL))
    {
    nc2c = c2c->next;
    c2c_del(0, 7777, c2c->name);
    }
  found = nb_vm + nb_cnt + nb_zombies + nb_tap + nb_phy + nb_nat + nb_a2b +
          nb_c2c + (td->kill_cloon ? 0 : msg_lanreq_get_qty());
  if (found)
    {
    td->tzcount += 1;
    if (td->tzcount == 300 * DEL_ALL_ASK)
      KERR("WARNING delete all: after 300 s, %d kvm, %d cnt, %d zombies still "
           "there", nb_vm, nb_cnt, nb_zombies);
    if (td->tzcount > 500 * DEL_ALL_ASK)
      {
      KERR("ERROR delete all: after 500 s, %d kvm, %d cnt, %d zombies still "
           "there, given up", nb_vm, nb_cnt, nb_zombies);
      del_all_end(td);
      }
    else
      clownix_timeout_add(DEL_ALL_BEAT, timer_del_all, (void *) td, NULL,
                          NULL);
    }
  else
    del_all_end(td);
}

void recv_del_all(int llid, int tid)
{
  t_timer_del *td;
  if (!g_del_all)
    last_commands_keep();
  g_del_all += 1;
  del_all_start();
  layout_del_all();
  map_del_all();
  targz_forget(NULL);
  td = (t_timer_del *) clownix_malloc(sizeof(t_timer_del), 3);
  memset(td, 0, sizeof(t_timer_del));
  td->llid = llid;
  td->tid = tid;
  timer_del_all(td);
}

void recv_kill_uml_clownix(int llid, int tid)
{ 
  t_timer_del *td;
  if (g_killing_cloonix)
    {
    auto_self_destruction_wait(llid, tid);
    return;
    }
  last_commands_stop(g_del_all);
  del_all_start();
  td = (t_timer_del *) clownix_malloc(sizeof(t_timer_del), 3);
  memset(td, 0, sizeof(t_timer_del));
  td->llid = llid;
  td->tid = tid;
  td->kill_cloon = 1;
  g_killing_cloonix = 1;
  held_play();
  timer_del_all(td);
}

void recv_topo_small_event_sub(int llid, int tid)
{
  int i, nb;
  t_vm *cur;
  if (refuse_not_ready(llid, tid))
    return;

  if (msg_exist_channel(llid))
    {
    event_subscribe(topo_small_event, llid, tid);
    send_status_ok(llid, tid, "vmpollsub");
    cur = cfg_get_first_vm(&nb);
    for (i=0; i<nb; i++)
      {
      if (!cur)
        KOUT("ERROR the vm list ends at %d of %d", i, nb);

      if (cur->order_conn == 1)
        send_topo_small_event(llid, tid, cur->kvm.name, 
                              NULL, NULL, vm_evt_order_conn_ok);
      else
        send_topo_small_event(llid, tid, cur->kvm.name,
                              NULL, NULL, vm_evt_order_conn_ko);

      if (cur->kvm.vm_config_flags & VM_FLAG_CLOONIX_AGENT_PING_OK)
        send_topo_small_event(llid, tid, cur->kvm.name,
                              NULL, NULL, vm_evt_cloonix_ga_ping_ok);
      else
        send_topo_small_event(llid, tid, cur->kvm.name,
                              NULL, NULL, vm_evt_cloonix_ga_ping_ko);

      cur = cur->next;
      }
    if (cur)
      KOUT("ERROR the vm list goes on after its %d vms", nb);
    }
  else
    {
    KERR("WARNING a subscribe request arrived on llid %d whose channel is "
         "already gone", llid);
    send_status_ko(llid, tid, "Abnormal!");
    }
}

/* a kvm whose image is looked at yet: a moment, then its record is there */
#define BORN_WAIT_MS 10000
static int kvm_born(void *ctx)
{
  return (!cfg_is_a_newborn((char *) ctx));
}

static void kvm_born_go(int llid, int tid, void *ctx)
{
  recv_del_name(llid, tid, (char *) ctx);
}

void recv_del_name(int llid, int tid, char *name)
{
  int nb_eth;
  char born[MAX_NAME_LEN];
  t_vm *vm = cfg_get_vm(name);
  if (refuse_not_ready(llid, tid))
    return;

  if (cfg_is_a_newborn(name))
    {
    snprintf(born, sizeof(born), "%s", name);
    go_when(llid, tid, BORN_WAIT_MS, "del kvm", kvm_born, kvm_born_go, born,
            sizeof(born));
    }
  else if (vm)
    {
    poweroff_vm(llid, tid, vm);
    }
  else if (cnt_name_exists(name, &nb_eth))
    {
    cnt_delete(llid, tid, name);
    }
  else if (tap_exists(name))
    {
    tap_del(llid, tid, name);
    }
  else if (phy_exists_vhost(name))
    {
    phy_del(llid, tid, name);
    }
  else if (a2b_exists(name))
    {
    a2b_del(llid, tid, name);
    }
  else if (nat_exists(name))
    {
    nat_del(llid, tid, name);
    }
  else if (c2c_exists(name))
    {
    c2c_del(llid, tid, name);
    }
  else if (targz_forget(name))
    {
    send_status_ok(llid, tid, "OK");
    }
  else if (lan_get_with_name(name))
    {
    KERR("ERROR del refused: %s is a lan, it goes away with the unplug of "
         "its last cable", name);
    send_status_ko(llid, tid, "a lan goes away with the unplug of its last "
                   "cable");
    }
  else if (wifi_air_in_use(name))
    {
    KERR("ERROR del refused: %s is an air, it goes away with the unplug of "
         "its last radio", name);
    send_status_ko(llid, tid, "an air goes away with the unplug of its last "
                   "radio");
    }
  else
    {
    KERR("ERROR del refused: nothing named %s is a kvm, cnt, tap, phy, nat, "
         "a2b, sat, lte, nr, bt or c2c in this config", name);
    send_status_ko(llid, tid, "nothing has that name");
    }
}

/* a name with no / goes in bulk, as the image of an add comes from it */
void recv_sav_vm(int llid, int tid, char *name, char *file)
{
  t_vm   *vm = cfg_get_vm(name);
  char path[2*MAX_PATH_LEN], *dir_path;
  if (refuse_not_ready(llid, tid))
    return;
  if (strchr(file, '/'))
    snprintf(path, sizeof(path), "%s", file);
  else
    snprintf(path, sizeof(path), "%s/%s", cfg_get_bulk(), file);
  dir_path = mydirname(path);
  if ((!file[0]) || (path[0] != '/') || (strlen(path) >= MAX_PATH_LEN))
    refuse(llid, tid, "save of %s refused: a name, for %s, or a path that "
           "begins with /", name, cfg_get_bulk());
  else if (!vm)
    {
    char use[MAX_PATH_LEN];
    if (cfg_name_is_in_use(0, name, use))
      {
      KERR("WARNING save refused: %s, save writes the disk of a kvm", use);
      send_status_ko(llid, tid, "save writes the disk of a kvm");
      }
    else
      {
      KERR("WARNING save refused: no machine named %s", name);
      send_status_ko(llid, tid, "no kvm and no container has that name");
      }
    }
  else if (file_exists(path, R_OK))
    {
    KERR("WARNING save of %s refused: %s exists already", name, path);
    send_status_ko(llid, tid, "that file exists already");
    }
  else if (!file_exists(dir_path, W_OK))
    {
    KERR("WARNING save of %s refused: %s is not a writable directory",
         name, dir_path);
    send_status_ko(llid, tid, "its directory is not there, or not writable");
    }
  else
    {
    kvm_order_save(name, path, llid, tid);
    }
}

static int nat_ports_are_sane(char *ports)
{
  char tmp[NAT_PORTS_LEN];
  char *tok, *sav;
  int nb = 0, host, guest;
  char proto[MAX_NAME_LEN], addr[MAX_NAME_LEN];
  if ((ports == NULL) || (strlen(ports) == 0) || (!strcmp(ports, "none")))
    return 1;
  if (snprintf(tmp, NAT_PORTS_LEN, "%s", ports) >= NAT_PORTS_LEN)
    return 0;
  tok = strtok_r(tmp, ",", &sav);
  while (tok)
    {
    if (nat_publish_parse(tok, proto, addr, &host, &guest))
      return 0;
    nb += 1;
    if (nb > MAX_NAT_PUBLISHED)
      return 0;
    tok = strtok_r(NULL, ",", &sav);
    }
  return 1;
}

void recv_nat_add(int llid, int tid, char *name, char *ports)
{
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  if (!nat_ports_are_sane(ports))
    {
    refuse(llid, tid, "nat %s refused: bad published ports %.150s", name,
           ports);
    }
  else
    nat_add(llid, tid, name, ports);
}

void recv_a2b_add(int llid, int tid, char *name)
{
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  a2b_add(llid, tid, name);
}

void recv_sat_add(int llid, int tid, char *name, int gw, int st)
{
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  sat_add(llid, tid, name, gw, st);
}

void recv_lte_add(int llid, int tid, char *name, int enb, int pdn, int ue,
                  int nr, int gnb)
{
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  lte_add(llid, tid, name, enb, pdn, ue, nr, gnb);
}

void recv_bt_add(int llid, int tid, char *name)
{
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  bt_add(llid, tid, name);
}

void recv_c2c_add(int llid, int tid, char *name, uint32_t loc_udp_ip,
                  char *dist, uint32_t dist_ip, uint16_t dist_port,
                  char *dist_passwd, uint32_t dist_udp_ip,
                  uint16_t c2c_udp_port_low)
{
  t_cloonix_conf_info *conf = get_cloonix_conf_info();
  int nb;
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  if (!name_is_sane(dist))
    {
    refuse(llid, tid, "c2c %s refused: bad name %s of its peer net", name,
           dist);
    return;
    }
  c2c_get_first(&nb);
  if (nb >= MAX_C2C)
    {
    refuse(llid, tid, "c2c %s refused: a net serves %d c2c at a time", name,
           MAX_C2C);
    return;
    }
  if (conf->c2c_udp_port_low != c2c_udp_port_low)
    KERR("ERROR c2c %s: c2c_udp_port_low %hu here, %hu asked", name,
         conf->c2c_udp_port_low, c2c_udp_port_low);
  c2c_add(llid, tid, name, loc_udp_ip, dist, dist_ip, dist_port,
              dist_passwd, dist_udp_ip, c2c_udp_port_low);
}

static void pcap_trace_arrival(char *what, int llid, int tid,
                               char *name, int num)
{
  KTRC("%s from llid %d tid %d for %s %d, the relay of %s/%s_%d_pcap_sock",
       what, llid, tid, name, num, utils_get_snf_pcap_dir(), name, num);
}

void recv_pcap_open(int llid, int tid, char *name, int num,
                    char *filter, int batch)
{
  pcap_trace_arrival("pcap_open", llid, tid, name, num);
  if (wifi_air_num(name, num) < 0)
    {
    refuse(llid, tid, "%s has no%s", name, wifi_air_iface(name, num));
    }
  else
    pcap_relay_open(llid, tid, name, wifi_air_num(name, num), filter, batch);
}

void recv_pcap_close(int llid, int tid, char *name, int num)
{
  pcap_trace_arrival("pcap_close", llid, tid, name, num);
  pcap_relay_close(llid, tid, name, num);
}

typedef struct t_snf_ctx
{
  char name[MAX_NAME_LEN];
  int num;
  int val;
} t_snf_ctx;

/* on: its capture served; off: its snf ended */
static int snf_state_test(void *ctx, char *err)
{
  t_snf_ctx *c = (t_snf_ctx *) ctx;
  int state = snf_state(c->name, c->num);
  if (c->val ? (state == 2) : (state == 0))
    return 1;
  if ((!snf_wanted(c->name, c->num)) != (!c->val))
    {
    snprintf(err, MAX_PATH_LEN-1, "%s%s %s", c->name,
             wifi_air_iface(c->name, c->num), c->val ? "deleted or switched "
             "off before its capture was up" : "switched on meanwhile");
    return -2;
    }
  snf_state_explain(c->name, c->num, err);
  return 0;
}

static void ack_snf(int llid, int tid, char *name, int num, int val)
{
  t_snf_ctx *c = (t_snf_ctx *) malloc(sizeof(t_snf_ctx));
  char what[MAX_PATH_LEN];
  if (!c)
    KOUT("ERROR cnf %s sniff=: out of memory", name);
  memset(c, 0, sizeof(t_snf_ctx));
  strncpy(c->name, name, MAX_NAME_LEN-1);
  c->num = num;
  c->val = val;
  snprintf(what, MAX_PATH_LEN-1, "cnf %s%s sniff=%s", name,
           wifi_air_iface(name, num), val ? "on" : "off");
  ack_pending(llid, tid, 20000, what, snf_state_test, c);
}

/* A sniff= or a link= on an eth not up yet, a guest just added: played once
   it is, a ko after a minute. */
#define ETH_WAIT_MS 60000
typedef void (*t_eth_again)(int llid, int tid, char *name, int wire_num,
                            int val);
typedef struct t_eth_wait
{
  char name[MAX_NAME_LEN];
  int wire_num;
  int num;
  int val;
  char *what;
  t_eth_again again;
} t_eth_wait;

static int eth_up(char *name, int num)
{
  t_vm *vm = cfg_get_vm(name);
  t_cnt *cnt = find_cnt(name);
  if (vm)
    return ((num < 0) || (num >= vm->kvm.nb_tot_eth) ||
            kvm_vhost_up(name, num, 0));
  if (cnt)
    return ((num < 0) || (num >= cnt->cnt.nb_tot_eth) ||
            cnt_vhost_up(name, num, 0));
  return 1;
}

static int eth_wait_ready(void *ctx)
{
  t_eth_wait *w = (t_eth_wait *) ctx;
  return eth_up(w->name, w->num);
}

static void eth_wait_go(int llid, int tid, void *ctx)
{
  t_eth_wait *w = (t_eth_wait *) ctx;
  if (eth_wait_ready(ctx))
    w->again(llid, tid, w->name, w->wire_num, w->val);
  else
    refuse(llid, tid, "%s %s%s refused: the eth is not up after %d s",
           w->what, w->name, wifi_air_iface(w->name, w->num),
           ETH_WAIT_MS / 1000);
}

static void eth_wait(int llid, int tid, char *name, int wire_num, int num,
                     int val, char *what, t_eth_again again)
{
  t_eth_wait w = {"", wire_num, num, val, what, again};
  strncpy(w.name, name, MAX_NAME_LEN-1);
  go_when(llid, tid, ETH_WAIT_MS, what, eth_wait_ready, eth_wait_go,
          &w, sizeof(w));
}

/* why the item has no interface num to capture */
static void snf_no_itf(char *name, int num, char *err)
{
  t_vm *vm = cfg_get_vm(name);
  t_cnt *cnt = find_cnt(name);
  t_a2b *a2b = a2b_exists(name);
  char *one = NULL;
  if (nat_exists(name))
    one = "nat";
  else if (tap_exists(name))
    one = "tap";
  else if (phy_exists_vhost(name))
    one = "phy";
  else if (c2c_exists(name))
    one = "c2c";
  if (one)
    snprintf(err, MAX_PATH_LEN-1, "a %s has one interface", one);
  else if (vm || cnt)
    snprintf(err, MAX_PATH_LEN-1, "%s has no eth%d, %d eth in all", name,
             num, vm ? vm->kvm.nb_tot_eth : cnt->cnt.nb_tot_eth);
  else if (!a2b)
    snprintf(err, MAX_PATH_LEN-1, "nothing named %s is a kvm, cnt, tap, phy, "
             "nat, a2b, sat, lte, nr, bt, c2c or air", name);
  else if (a2b->sat)
    snprintf(err, MAX_PATH_LEN-1, "a sat has the sides gw<k> and st<k> it "
             "was made with");
  else if (a2b->lte)
    snprintf(err, MAX_PATH_LEN-1, "%s and ue<k> it was made with",
             a2b->lte->nr ? "an nr has the sides dn<k>" :
             "an lte has the sides pdn<k>");
  else if (a2b->bt)
    snprintf(err, MAX_PATH_LEN-1, "a bt is captured whole, sniff <bt>");
  else
    snprintf(err, MAX_PATH_LEN-1, "an a2b has sides A and B");
}

void recv_snf_add(int llid, int tid, char *name, int wire_num, int val)
{
  t_vm *vm = cfg_get_vm(name);
  t_a2b *a2b = a2b_exists(name);
  char err[MAX_PATH_LEN];
  int nb_eth, idx, num;
  if (refuse_not_ready(llid, tid) || (val && refuse_no_fd(llid, tid, name)))
    return;
  /* no interface named (-1) is the item itself: the sky of a sat, the
     air of an lte, an nr or a bt, else its first interface */
  if (a2b && (a2b->sat || a2b->lte || a2b->bt) &&
      ((wire_num == -1) || (wire_num == ITEM_SKY_NUM)))
    {
    if (get_inhib_new_clients())
      refuse(llid, tid, "WARNING snf %s refused: %s", name, inhib_reason());
    else
      item_sky(llid, tid, name, val);
    return;
    }
  if (wire_num == -1)
    wire_num = 0;
  num = wifi_air_num(name, wire_num);
  if ((num >= 0) && (!eth_up(name, num)))
    {
    eth_wait(llid, tid, name, wire_num, num, val, "snf", recv_snf_add);
    return;
    }
  if (get_inhib_new_clients())
    refuse(llid, tid, "WARNING snf %s refused: %s", name, inhib_reason());
  else if (vm ? vm->vm_poweroff_done :
           (cnt_name_exists(name, &nb_eth) && cnt_is_going(name)))
    refuse(llid, tid, "WARNING snf %s %d refused: %s is being deleted", name,
           num, name);
  else if (num < 0)
    refuse(llid, tid, "snf %s%s refused: %s has no%s", name,
           wifi_air_iface(name, wire_num), name,
           wifi_air_iface(name, wire_num));
  else if (wifi_air_in_use(name))
    wifi_air_snf(llid, tid, name, val);
  else if (wifi_air_wlan(name, num, &idx))
    refuse(llid, tid, "snf %s wlan%d refused: a wlan is captured with its "
           "air, sniff <air>", name, idx);
  else if (snf_set(name, num, val))
    {
    snf_no_itf(name, num, err);
    refuse(llid, tid, "WARNING cnf %s%s sniff=%s refused: %s", name,
           wifi_air_iface(name, num), val ? "on" : "off", err);
    }
  else
    {
    ack_snf(llid, tid, name, num, val);
    cfg_hysteresis_send_topo_info();
    }
}

/* cnf <name> eth<i> link=down|up: the cable of an eth of a cnt or a kvm
   cut or mended; the guest loses its carrier, nothing crosses. The ok when
   it is done: cloonix-lan for a cnt, cloonix-kvm for a kvm. */
void recv_link_cnf(int llid, int tid, char *name, int num, int up)
{
  t_vm *vm = cfg_get_vm(name);
  t_cnt *cnt = find_cnt(name);
  t_eth_table *eth;
  char said[MAX_PATH_LEN];
  int nb;
  if (refuse_not_ready(llid, tid))
    return;
  memset(said, 0, MAX_PATH_LEN);
  snprintf(said, MAX_PATH_LEN-1, "cnf %s eth%d link=%s", name, num,
           up == 1 ? "up" : (up == 0 ? "down" : "?"));
  nb = vm ? vm->kvm.nb_tot_eth : (cnt ? cnt->cnt.nb_tot_eth : 0);
  eth = vm ? vm->kvm.eth_table : (cnt ? cnt->cnt.eth_table : NULL);
  if ((up != 0) && (up != 1))
    refuse(llid, tid, "%s refused: link=down or link=up", said);
  else if (get_inhib_new_clients())
    refuse(llid, tid, "WARNING %s refused: %s", said, inhib_reason());
  else if (!eth)
    refuse_kind(llid, tid, said, name, "link=", "cnt or kvm");
  else if ((num < 0) || (num >= nb))
    refuse(llid, tid, "WARNING %s refused: %s has no eth%d, %d eth in all",
           said, name, num, nb);
  else if (vm ? vm->vm_poweroff_done : cnt_is_going(name))
    refuse(llid, tid, "WARNING %s refused: %s is being deleted", said, name);
  else if (!eth_up(name, num))
    eth_wait(llid, tid, name, num, num, up, "link", recv_link_cnf);
  else if (eth[num].link_down == !up)
    send_status_ok(llid, tid, up ? "ok, its cable is whole already" :
                                   "ok, its cable is cut already");
  else if (vm)
    kvm_order_link(name, num, up, llid, tid);
  else
    msg_eth_link(llid, tid, name, num, eth[num].vhost_ifname, up);
}

void recv_phy_add(int llid, int tid, char *name, int type)
{
  char why[MAX_PATH_LEN];
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  if (phy_unfit(name, (type == endp_type_phyas) ||
                          (type == endp_type_phyav), why))
    refuse(llid, tid, "phy %s refused: %s", name, why);
  else
    phy_add(llid, tid, name, type);
}

void recv_tap_add(int llid, int tid, char *name)
{
  if (refuse_not_ready(llid, tid) || refuse_new_name(llid, tid, name))
    return;
  /* The tap is an interface of the host: IFNAMSIZ-1 chars. */
  if (strlen(name) > 15)
    {
    KERR_KO(&llid, &tid, "tap %s: a host interface name has 15 chars at most",
            name);
    return;
    }
  tap_add(llid, tid, name);
}

void recv_c2c_cnf(int llid, int tid, char *name, char *cmd)
{
  uint8_t mac[6];
  char use[MAX_PATH_LEN], more;
  if (refuse_not_ready(llid, tid))
    return;

  if (strncmp("mac_mangle=", cmd, strlen("mac_mangle=")))
    refuse(llid, tid, "cnf %s %s refused: mac_mangle=<mac> is the one known",
           name, cmd);
  else if (sscanf(cmd, "mac_mangle=%02hhX:%02hhX:%02hhX:%02hhX:%02hhX:%02hhX%c",
                  &(mac[0]), &(mac[1]), &(mac[2]),
                  &(mac[3]), &(mac[4]), &(mac[5]), &more) != 6)
    refuse(llid, tid, "cnf %s %s refused: not six hex bytes", name, cmd);
  else if (!c2c_exists(name))
    {
    snprintf(use, MAX_PATH_LEN, "cnf %s %s", name, cmd);
    refuse_kind(llid, tid, use, name, "mac_mangle=", "c2c");
    }
  else if (c2c_mac_mangle(name, mac))
    {
    send_status_ko(llid, tid, name);
    }
  else
    send_status_ok(llid, tid, "OK");
}

void recv_nat_cnf(int llid, int tid, char *name, char *cmd)
{
  int nb_eth;
  char *ptr;
  char said[MAX_PATH_LEN];
  if (refuse_not_ready(llid, tid))
    return;
  /* the words typed: whatip= comes from dump ip */
  if (!strncmp("whatip=", cmd, strlen("whatip=")))
    snprintf(said, MAX_PATH_LEN, "dump ip %s %s", name,
             cmd + strlen("whatip="));
  else
    snprintf(said, MAX_PATH_LEN, "cnf %s %s", name, cmd);
  if (!nat_exists(name))
    refuse_kind(llid, tid, said, name, strncmp("whatip=", cmd, 7) ?
                "publish=" : "dump ip", "nat");
  else if (!strncmp("publish=", cmd, strlen("publish=")))
    {
    ptr = &(cmd[strlen("publish=")]);
    if (!nat_ports_are_sane(ptr))
      refuse(llid, tid, "%.150s refused: bad published ports", said);
    else if (nat_publish(llid, tid, name, ptr))
      refuse(llid, tid, "%.150s refused: the nat did not take it", said);
    }
  else if (strncmp("whatip=", cmd, strlen("whatip=")))
    refuse(llid, tid, "%s refused: a nat takes publish=", said);
  else
    {
    ptr = &(cmd[strlen("whatip=")]);
    if (!ptr[0])
      refuse(llid, tid, "%s refused: dump ip wants a machine name", said);
    else
      {
      /* the nat knows the macs of every kvm and cnt */
      if ((!cfg_get_vm(ptr)) && (!cnt_name_exists(ptr, &nb_eth)))
        refuse(llid, tid, "%s refused: no kvm or cnt %s", said, ptr);
      else if (nat_whatip(llid, tid, name, ptr))
        refuse(llid, tid, "%.150s refused: the nat did not take it", said);
      }
    }
}

void recv_cnt_cnf(int llid, int tid, char *name, char *cmd)
{
  char err[MAX_PATH_LEN];
  int nb_eth;
  if (refuse_not_ready(llid, tid))
    return;
  if (!cnt_name_exists(name, &nb_eth))
    {
    snprintf(err, MAX_PATH_LEN, "cnf %s %s", name, cmd);
    refuse_kind(llid, tid, err, name, "cpu=|ram=", "cnt");
    }
  else if (cnt_limit(llid, tid, name, cmd, err))
    refuse(llid, tid, "%s", err);
}

/* The setting as the cli words it: dir=0 cmd=delay val=1 is A2B delay=1,
   a profile by its name. */
static char *a2b_cnf_words(char *cmd)
{
  static char words[MAX_PATH_LEN];
  char word[MAX_NAME_LEN], val[MAX_NAME_LEN], *name;
  int dir, n = 0;
  memset(words, 0, MAX_PATH_LEN);
  if (sscanf(cmd, "dir=%d cmd=%63s val=%63s", &dir, word, val) == 3)
    snprintf(words, MAX_PATH_LEN-1, "%s %s=%s", dir ? "B2A" : "A2B",
             word, val);
  else if ((name = a2b_profile_name(cmd, &dir)) != NULL)
    snprintf(words, MAX_PATH_LEN-1, "%s profile=%s", dir ? "B2A" : "A2B",
             name);
  else if ((sscanf(cmd, "dir=%d %n", &dir, &n) == 1) && n)
    snprintf(words, MAX_PATH_LEN-1, "%s %s", dir ? "B2A" : "A2B", cmd + n);
  else
    strncpy(words, cmd, MAX_PATH_LEN-1);
  return words;
}

void recv_a2b_cnf(int llid, int tid, char *name, char *cmd)
{
  char said[MAX_PATH_LEN];
  t_a2b *a2b = a2b_exists(name);
  if (refuse_not_ready(llid, tid))
    return;

  if (!a2b)
    {
    snprintf(said, MAX_PATH_LEN, "cnf %s %s", name, a2b_cnf_words(cmd));
    refuse_kind(llid, tid, said, name, "A2B|B2A", "a2b");
    }
  else if (a2b->sat || a2b->lte || a2b->bt)
    refuse(llid, tid, "cnf %s %s refused: a %s, A2B and B2A are of an a2b",
           name, a2b_cnf_words(cmd), a2b_kind(a2b));
  else if (!helper_up(&(a2b->h)))
    refuse(llid, tid, "WARNING cnf %s %s refused: the a2b is starting or "
           "stopping", name, a2b_cnf_words(cmd));
  else if (a2b_param_config(llid, tid, name, cmd))
    refuse(llid, tid, "cnf %s %s refused: bad parameter", name,
           a2b_cnf_words(cmd));
}

/* a cnf of a sat, of an lte, an nr or a bt, the item of that name
   deciding which, a refusal in the words of the cnf, without a file text */
static void item_cnf_ack(int llid, int tid, char *name, char *cmd)
{
  char why[MAX_PATH_LEN];
  if (refuse_not_ready(llid, tid))
    return;
  memset(why, 0, MAX_PATH_LEN);
  /* show of an air */
  if ((!a2b_exists(name)) && map_is_air(name))
    {
    if (map_cnf(llid, tid, name, cmd, why))
      refuse(llid, tid, "cnf %s %s refused: %s", name, cmd, why);
    }
  /* an ue at a machine of the map */
  else if (map_lte_is_at(cmd))
    {
    if (map_lte_cnf(llid, tid, name, cmd, why))
      refuse(llid, tid, "cnf %s %s refused: %s", name, cmd, why);
    }
  else
    {
    map_lte_hand(name, cmd);
    if (item_cnf(llid, tid, name, cmd, why))
      refuse(llid, tid, "cnf %s %.*s refused: %s", name,
             (int) strcspn(cmd, "\n"), cmd, why);
    }
}

void recv_sat_cnf(int llid, int tid, char *name, char *cmd)
{
  item_cnf_ack(llid, tid, name, cmd);
}

void recv_lte_cnf(int llid, int tid, char *name, char *cmd)
{
  item_cnf_ack(llid, tid, name, cmd);
}

/* a place on the map of a machine, the settings of an air, or with no
   name the map shown */
void recv_map_cnf(int llid, int tid, char *name, char *cmd)
{
  char why[MAX_PATH_LEN];
  if (refuse_not_ready(llid, tid))
    return;
  /* env= of a bt: the air of its helper */
  if (a2b_exists(name) && a2b_exists(name)->bt)
    item_cnf_ack(llid, tid, name, cmd);
  else if (map_cnf(llid, tid, name, cmd, why))
    refuse(llid, tid, "cnf %s %s%.*s refused: %s", name[0] ? name : "map",
           (name[0] && (!map_is_air(name)) && strncmp(cmd, "bt=", 3)) ?
           "map " : "", (int) strcspn(cmd, "\n"), cmd, why);
}

void recv_lan_cnf(int llid, int tid, char *name, char *cmd)
{
  char said[MAX_PATH_LEN];
  char word[MAX_NAME_LEN];
  int val = -1;

  if (refuse_not_ready(llid, tid))
    return;

  memset(word, 0, MAX_NAME_LEN);
  /* rstp=on from a client or a script of before */
  if ((sscanf(cmd, "stp=%63s", word) == 1) ||
      (sscanf(cmd, "rstp=%63s", word) == 1))
    {
    if (!strcmp(word, "on"))
      val = 1;
    else if (!strcmp(word, "off"))
      val = 0;
    }

  if (!lan_get_with_name(name))
    {
    snprintf(said, MAX_PATH_LEN, "cnf %s %s", name, cmd);
    if (shadown_lan_named(name))
      refuse(llid, tid, "WARNING %s refused: the c2c of this lan is not up yet",
             said);
    else
      refuse_kind(llid, tid, said, name, "stp=", "lan");
    }
  else if (val == -1)
    {
    refuse(llid, tid, "cnf %s %s refused: a lan takes stp=on, stp=off",
           name, cmd);
    }
  else
    msg_lan_stp(llid, tid, name, val);
}

void recv_c2c_peer_create(int llid, int tid, char *name,
                          int is_ack, char *dist, char *loc)
{
  t_cloonix_conf_info *conf = get_cloonix_conf_info();
  char err[MAX_PATH_LEN];
  t_c2c *c2c;
  int res;
  if (is_ack == 0)
    {
    if (get_inhib_new_clients())
      KERR("WARNING c2c %s: the peer create of %s refused: %s", name, dist,
           inhib_reason());
    else if (!name_is_sane(dist))
      KERR("ERROR c2c %s: a peer create of a net of bad name %s refused",
           name, dist);
    else
      {
      res = cfg_name_is_in_use(0, name, err);
      if (res == 0)
        c2c_peer_add(llid, tid, name, dist, loc, conf->c2c_udp_port_low);
      else if (res != 2)
        KERR("ERROR c2c %s: the peer create of %s refused: %s",
             name, dist, err);
      }
    }
  else
    {
    c2c = c2c_exists(name);
    if (c2c)
      c2c_peer_add_ack(llid, tid, name, dist, loc, is_ack);
    else
      KERR("WARNING c2c %s: the ack of %s came for a c2c gone here, ignored",
           name, dist);
    }
}

void recv_c2c_peer_conf(int llid, int tid, char *name,
                        int status, char *dist, char *loc,
                        uint32_t dist_udp_ip,   uint32_t loc_udp_ip,
                        uint16_t dist_udp_port, uint16_t loc_udp_port)
{
  c2c_peer_conf(llid, tid, name, status, dist, loc, dist_udp_ip,
                    loc_udp_ip, dist_udp_port, loc_udp_port);
}

void recv_c2c_peer_ping(int llid, int tid, char *name, int status_peer_ping)
{
  c2c_peer_ping(llid, tid, name, status_peer_ping);
}

static int has_ctrl(char *txt)
{
  for (; *txt; txt++)
    if (((unsigned char) *txt < 0x20) || (*txt == 0x7f))
      return 1;
  return 0;
}

/* What box would leave out with nothing said: a word that is no variable;
   a line break would be an order of its own. */
static int env_wrong(t_topo_cnt *cnt, char *err)
{
  char copy[MAX_PATH_LEN], *tok, *save;
  if (has_ctrl(cnt->startup_env) || has_ctrl(cnt->vmount))
    {
    snprintf(err, MAX_PATH_LEN-1, "startup_env= and vmount= are one line of "
             "printable text");
    return 1;
    }
  snprintf(copy, MAX_PATH_LEN, "%s", cnt->startup_env);
  for (tok = strtok_r(copy, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    if ((tok[0] == '=') || (!strchr(tok, '=')))
      {
      snprintf(err, MAX_PATH_LEN-1, "startup_env %.200s: VAR=value wanted, a "
               "value has no space", tok);
      return 1;
      }
  return 0;
}

/* Every source of "<src>:<dst> <src>:<dst>" must be a directory the server */
/* sees; box would fail on it later with nothing said. */
static int vmount_missing(char *vmount, char *err)
{
  char copy[MAX_SIZE_VMOUNT], src[MAX_PATH_LEN];
  char *tok, *save, *sep;
  struct stat sb;
  if (vmount[0] == 0)
    return 0;
  strncpy(copy, vmount, MAX_SIZE_VMOUNT-1);
  copy[MAX_SIZE_VMOUNT-1] = 0;
  for (tok = strtok_r(copy, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    {
    sep = strchr(tok, ':');
    if ((sep == NULL) || (!sep[1]))
      {
      snprintf(err, MAX_PATH_LEN-1, "vmount %s: <dir>:<guest path> wanted",
               tok);
      return 1;
      }
    if (sep - tok >= MAX_PATH_LEN)
      {
      snprintf(err, MAX_PATH_LEN-1, "vmount %.40s...: its path has %d chars, "
               "%d at most", tok, (int) (sep - tok), MAX_PATH_LEN-1);
      return 1;
      }
    memset(src, 0, MAX_PATH_LEN);
    strncpy(src, tok, sep - tok);
    if ((stat(src, &sb)) || (!S_ISDIR(sb.st_mode)))
      {
      snprintf(err, MAX_PATH_LEN-1, "vmount %s: not a directory the server "
               "sees%s", src, get_running_in_toy() ?
               " (a toy sees the host bulk as /root/bulk_host and nothing "
               "else of the host)" : "");
      return 1;
      }
    }
  return 0;
}

static void cnt_add_go(int llid, int tid, void *ctx)
{
  static const char no_mac[6];
  t_topo_cnt *cnt = (t_topo_cnt *) ctx;
  char err[MAX_PATH_LEN];
  int i, vm_id, max, targz = 0;

  if (!llid)
    KTRC("%s: its client left while the add waited", cnt->name);
  else if (get_inhib_new_clients())
    refuse(llid, tid, "WARNING %s refused: %s", cnt->name, inhib_reason());
  else if (cfg_name_is_taken(cnt->name, err))
    {
    if (strlen(cnt->name))
      KERR("ERROR %s refused: %s", cnt->name, err);
    else
      KERR("ERROR refused: %s", err);
    send_status_ko(llid, tid, err);
    }
  else if ((cnt->nb_tot_nb_vwif < 0) || (cnt->nb_tot_nb_vwif > MAX_VWIF))
    refuse(llid, tid, "%s: %d radios asked, maximum %d per container",
           cnt->name, cnt->nb_tot_nb_vwif, MAX_VWIF);
  else if ((cnt->nb_tot_eth < 0) || (cnt->nb_tot_eth > MAX_ETH_VM))
    refuse(llid, tid, "%s: %d eth asked, maximum %d per machine",
           cnt->name, cnt->nb_tot_eth, MAX_ETH_VM);
  else if (strchr(cnt->image, '/'))
    refuse(llid, tid, "%s refused: %.100s is a path, a container image is "
           "a name in %s", cnt->name, cnt->image, cfg_get_bulk());
  else if (env_wrong(cnt, err) || vmount_missing(cnt->vmount, err) ||
           ((targz = targz_resolve(llid, tid, cnt, err)) < 0) ||
           ((targz == 0) && image_missing(cnt->image, 0, err)))
    {
    KERR("ERROR %s refused: %s", cnt->name, err);
    send_status_ko(llid, tid, err);
    }
  else if (targz > 0)
    {
    /* Parked until the tar.gz is extracted; targz.c calls back here. */
    }
  else if (!refuse_no_id(llid, tid, cnt->name))
    {
    vm_id = cfg_alloc_obj_id();
    max = cnt->nb_tot_eth ? cnt->nb_tot_eth : 1;
    for (i=0; i < max; i++)
      {
      if (!memcmp(cnt->eth_table[i].mac_addr, no_mac, 6))
        {
        utils_derive_mac(cnt->eth_table[i].mac_addr, 0x2, cnt->name, i);
        cnt->eth_table[i].randmac = 1;
        }
      }
    if (cnt_create(llid, tid, vm_id, cnt, err))
      {
      KERR("ERROR %s", err);
      cfg_free_obj_id(vm_id);
      send_status_ko(llid, tid, err);
      }
    /* its ok or its ko comes from box.c, from cnt_timer_beat when suid_power
       never answers */
    }
}

void recv_cnt_add(int llid, int tid, t_topo_cnt *cnt)
{
  if (!refuse_not_ready(llid, tid))
    go_when(llid, tid, DYING_WAIT_MS, "add cnt", kvm_dead, cnt_add_go, cnt,
            sizeof(t_topo_cnt));
}

void recv_sync_wireshark_req(int llid, int tid, char *name, int num, int cmd)
{
  pcap_relay_web(llid, tid, name, num);
}

void recv_init(void)
{
  g_killing_cloonix = 0;
  g_inside_cloonix = inside_cloonix(&g_cloonix_vm_name);
  g_del_all = 0;
}

void recv_item_pos(int llid, int tid, char *name, int x, int y)
{
  if (refuse_not_ready(llid, tid))
    return;
  if (!name_is_sane(name))
    {
    KERR("WARNING request refused: bad name %s", name);
    send_status_ko(llid, tid, "Bad name");
    }
  else if (!layout_set_pos(name, x, y))
    send_status_ko(llid, tid, "Layout table full");
  else
    send_status_ok(llid, tid, "ok");
}

/* A note on an item: printable, MAX_NOTE_LEN-1 bytes at most; "" removes
   it. */
void recv_item_note(int llid, int tid, char *name, char *txt)
{
  char info[MAX_PATH_LEN];
  char use[MAX_PATH_LEN];
  if (refuse_not_ready(llid, tid))
    return;
  if ((!name_is_sane(name)) || (!cfg_name_fits(name)))
    {
    KERR("WARNING request refused: bad name %s", name);
    send_status_ko(llid, tid, "Bad name");
    }
  else if ((!strcmp(name, "bulk")) || (!strcmp(name, "cloonix")) ||
           (!strcmp(name, "lan")) || (!strcmp(name, "all")) ||
           (!cfg_name_is_in_use(0, name, use)))
    {
    KERR("WARNING note refused: %s does not exist", name);
    snprintf(info, sizeof(info), "%s does not exist", name);
    send_status_ko(llid, tid, info);
    }
  else if (has_ctrl(txt))
    {
    KERR("WARNING note on %s refused: a control character", name);
    send_status_ko(llid, tid, "a note is one line of printable text");
    }
  else if (strlen(txt) > MAX_NOTE_LEN-1)
    {
    KERR("WARNING note on %s refused: %d bytes", name, (int) strlen(txt));
    snprintf(info, sizeof(info), "a note holds %d bytes at most, this one "
             "has %d", MAX_NOTE_LEN-1, (int) strlen(txt));
    send_status_ko(llid, tid, info);
    }
  else if (!layout_set_note(name, txt))
    send_status_ko(llid, tid, "Layout table full");
  else
    send_status_ok(llid, tid, "ok");
}

void recv_item_poseth(int llid, int tid, char *name, int wire_num, int deg)
{
  int num = wifi_air_num(name, wire_num);
  if (refuse_not_ready(llid, tid))
    return;
  if (!name_is_sane(name))
    {
    KERR("WARNING request refused: bad name %s", name);
    send_status_ko(llid, tid, "Bad name");
    }
  else if (num < 0)
    {
    refuse(llid, tid, "%s has no%s", name, wifi_air_iface(name, wire_num));
    }
  else if (num >= MAX_ETH_VM)
    {
    refuse(llid, tid, "eth%d is not between 0 and %d", num, MAX_ETH_VM-1);
    }
  else if (!layout_set_eth(name, num, deg))
    refuse(llid, tid, "the layout table is full");
  else
    send_status_ok(llid, tid, "ok");
}


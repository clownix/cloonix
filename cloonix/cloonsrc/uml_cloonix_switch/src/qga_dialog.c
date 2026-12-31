/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <openssl/evp.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "util_sock.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "utils_cmd_line_maker.h"
#include "llid_trace.h"
#include "qga_dialog.h"
#include "doors_rpc.h"
#include "doorways_mngt.h"
#include "kvm_order.h"
#include "suid_power.h"

int get_running_in_toy(void);

#define MAX_QGA_MSG_LEN 3000
#define MAX_QGA_B64_LEN ((((MAX_QGA_MSG_LEN) + 2) / 3) * 4 + 1)

/* EVERY REQUEST BELOW ENDS IN \n, AND THAT IS NOT COSMETIC. */
#define QGA_PING_BEATS   2400
/* Ping prodded every 20 beats while the agent is silent; unanswered prods
   bounded. */
#define QGA_PING_MAX_OUT 10
#define QGA_MAX_REBOOTS  2
/* a launcher that failed is launched again after so many beats */
#define QGA_RELAUNCH_BEATS 100

#define QGA_PING "{\"execute\":\"guest-ping\"}\n"
#define QGA_SYNC "{\"execute\":\"guest-sync\", \"arguments\":{\"id\":%d}}\n"

#define QGA_OPEN_FILE "{\"execute\":\"guest-file-open\", \"arguments\":{\"path\":\"/agent_cloonix_launcher\",\"mode\":\"w+\"}}\n"

#define QGA_WRITE_FILE "{\"execute\":\"guest-file-write\", \"arguments\":{\"handle\":%d,\"buf-b64\":\"%s\"}}\n"

#define QGA_CLOSE_FILE "{\"execute\":\"guest-file-close\", \"arguments\":{\"handle\":%d}}\n"

#define QGA_EXEC_FILE "{\"execute\": \"guest-exec\", \"arguments\": { \"path\": \"/bin/sh\", \"arg\": [\"/agent_cloonix_launcher\"], \"capture-output\": true }}\n"

#define QGA_EXEC_STATUS_FILE "{\"execute\": \"guest-exec-status\", \"arguments\": {\"pid\": %d}}\n"

/* Exit 1: no agent on any disc, 2: the agent, 3: the exec server ended
   with an error before its daemon(), the end of its log said. The ones of
   an earlier launch go first. */
#define QGA_SCRIPT_LAUNCH \
                "#!/bin/sh\n"\
                "F=/cloonixmnt/cnf_fs\n"\
                "T=/cloonixmnt/tmp\n"\
                "mkdir -p $F $T\n"\
                "if [ ! -x $F/cloonix-agent ]; then\n"\
                "  modprobe isofs 2>/dev/null\n"\
                "  for d in /dev/vd?; do\n"\
                "    mount -t iso9660 -o ro $d $F 2>/dev/null || continue\n"\
                "    [ -x $F/cloonix-agent ] && break\n"\
                "    umount $F 2>/dev/null\n"\
                "  done\n"\
                "fi\n"\
                "if [ ! -x $F/cloonix-agent ]; then\n"\
                "  echo no cloonix-agent on any disc /dev/vd?\n"\
                "  exit 1\n"\
                "fi\n"\
                "mount -o remount,exec $F 2>/dev/null\n"\
                "for p in /proc/[0-9]*; do\n"\
                "  case $(readlink $p/exe 2>/dev/null) in\n"\
                "    $F/cloonix-agent|$F/cloonix-cxp-srv)"\
                " kill -9 ${p#/proc/};;\n"\
                "  esac\n"\
                "done\n"\
                "said() {\n"\
                "  L=$(tail -c 120 $T/$1.log)\n"\
                "  echo \"$1 exit $2: ${L:-nothing in its log}\"\n"\
                "}\n"\
                "$F/cloonix-cxp-srv >$T/cloonix-cxp-srv.log 2>&1\n"\
                "C=$?\n"\
                "$F/cloonix-agent >$T/cloonix-agent.log 2>&1\n"\
                "R=$?\n"\
                "[ $R -ne 0 ] && { said cloonix-agent $R; exit 2; }\n"\
                "[ $C -ne 0 ] && { said cloonix-cxp-srv $C; exit 3; }\n"\
                "exit 0\n"

static void b64_txt(char *in, char *out, int outmax)
{
  int len = strlen(in), most = ((outmax - 1) / 3) * 4;
  char *p;
  /* groups of 4 alone; the padding gives zeros, the end of the text */
  len = EVP_DecodeBlock((unsigned char *) out, (unsigned char *) in,
                        ((len < most) ? len : most) & ~3);
  out[(len > 0) ? len : 0] = 0;
  for (p = out; (p = strpbrk(p, "\r\n")) != NULL; *p = ' ');
}

/* The end of its console, kept by dtach in <socket>.tail: its last two
   lines of text, escapes and controls out, 200 characters at most. */
static char *console_end(char *name)
{
  static char out[260];
  unsigned char raw[2049], txt[2049];
  char path[MAX_PATH_LEN], *line[2] = {NULL, NULL};
  int fd, len, i, j = 0, n = 0;
  out[0] = 0;
  snprintf(path, sizeof(path), "%s.tail", utils_get_dtach_sock_path(name));
  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
    KERR("WARNING %s: the end of its console is not readable in %s: %s",
         name, path, strerror(errno));
    return out;
    }
  len = read(fd, raw, sizeof(raw) - 1);
  close(fd);
  if (len < 0)
    {
    KERR("WARNING %s: the end of its console not read from %s: %s",
         name, path, strerror(errno));
    return out;
    }
  for (i = 0; i < len; i++)
    {
    if ((raw[i] == 0x1b) && (i + 1 < len) && (raw[i+1] == '['))
      for (i += 2; (i < len) && ((raw[i] < 0x40) || (raw[i] > 0x7e)); i++);
    else if ((raw[i] == 0x1b) && (i + 1 < len) && (raw[i+1] == ']'))
      {
      for (i += 2; (i < len) && (raw[i] != 7) && (raw[i] != 0x1b); i++);
      if ((i < len) && (raw[i] == 0x1b))
        i++;
      }
    else if (raw[i] == 0x1b)
      i++;
    else if ((raw[i] == '\n') || ((raw[i] >= 0x20) && (raw[i] < 0x7f)))
      txt[j++] = raw[i];
    }
  txt[j] = 0;
  for (i = j - 1; (i >= 0) && (n < 2); i--)
    {
    if (txt[i] == '\n')
      txt[i] = 0;
    else if ((i == 0) || (txt[i-1] == '\n'))
      {
      line[n] = (char *) txt + i;
      line[n] += strspn(line[n], " ");
      if (line[n][0])
        n++;
      }
    }
  if (n == 0)
    snprintf(out, sizeof(out), " Its console has said nothing.");
  else
    {
    len = snprintf((char *) raw, sizeof(raw), "%s%s%s", line[n-1],
                   (n == 2) ? " / " : "", (n == 2) ? line[0] : "");
    snprintf(out, sizeof(out), " Its console ends: \"%s%s\"",
             (len > 200) ? "..." : "",
             (char *) raw + ((len > 200) ? len - 200 : 0));
    }
  return out;
}

#define NO_PING_HINT "From the guest console: ls /dev/virtio-ports/, then "\
                     "ps auxww | grep qemu-ga"

typedef struct t_qrec
{
  char name[MAX_NAME_LEN];
  int  llid;
  int  reboot_count;
  int count_no_response;
  int request_reboot_done;
  int ping_launch;
  int ping_outstanding;
  int ping_prod_stopped;
  int sync_launch;
  int sync_rand;
  int file_open;
  int file_ref;
  int file_write;
  int file_close;
  int file_wait_count;
  int file_exec;
  int sync_launch_count;
  int file_open_count;
  int file_exec_count;
  int file_pid;
  char last_where[256];
  int  stall_beats;
  int  quiet_beats;                    /* its console says no more either */
  char last_console[MAX_PATH_LEN];
  int file_status;
  int file_status_poll;
  int launch_ko;
  int launch_wait;
  int up_vport_sent;
  char resp[MAX_QGA_MSG_LEN];
  int resp_offset;
  int count_conn_timeout;
  long long conn_abs;
  int conn_ref;
  int time_end;
  struct t_qrec *prev;
  struct t_qrec *next;
} t_qrec;

static int automate_rx_qga_msg(t_qrec *cur, char *msg);
static int automate_tx_qga_msg(t_qrec *cur);
static t_qrec *g_head_qrec;
static t_qrec *g_llid_qrec[CLOWNIX_MAX_CHANNELS];

#define QGA_SCRIPT_POLL_MAX 400

static char *qga_where(t_qrec *q)
{
  static char txt[256];
  memset(txt, 0, sizeof(txt));
  snprintf(txt, sizeof(txt)-1,
           "ping=%d sync=%d(%d) open=%d(%d) write=%d close=%d "
           "exec=%d(%d)",
           q->ping_launch, q->sync_launch, q->sync_launch_count,
           q->file_open, q->file_open_count, q->file_write, q->file_close,
           q->file_exec, q->file_exec_count);
  return txt;
}

/* Not the answer of the current step: late answers to prods are counted
   off, not reported. */
static void qga_unexpected(t_qrec *q, char *msg)
{
  if ((q->ping_outstanding > 0) && (strstr(msg, "\"return\": {}")))
    {
    q->ping_outstanding -= 1;
    q->ping_prod_stopped = 0;
    KTRC("%s: a late answer to a ping sent again, %d still out",
         q->name, q->ping_outstanding);
    }
  else
    KERR("ERROR %s: qga answer does not fit the step (%s): %s",
         q->name, qga_where(q), msg);
}

static void reset_diag(t_qrec *q)
{
  memset(q->resp, 0, MAX_QGA_MSG_LEN);
  q->resp_offset = 0;
}

static t_qrec *get_qrec_with_llid(int llid)
{
  if ((llid <= 0) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR qga llid %d out of range", llid);
  return (g_llid_qrec[llid]);
}

static void set_qrec_with_llid(int llid, t_qrec *q)
{
  if ((llid <= 0) || (llid >= CLOWNIX_MAX_CHANNELS))
    KOUT("ERROR qga llid %d out of range", llid);
  g_llid_qrec[llid] = q;
}

static void qrec_alloc(char *name)
{
  t_qrec *q;
  if (strlen(name) < 1)
    KERR("ERROR qga record for a name of %d chars", (int)strlen(name));
  else
    {
    q = (t_qrec *) clownix_malloc(sizeof(t_qrec), 6);
    memset(q, 0, sizeof(t_qrec));
    strncpy(q->name, name, MAX_NAME_LEN-1);
    q->time_end = util_get_max_tempo_fail();
    CHAIN_IN(g_head_qrec, q);
    }
}

static void qrec_free(t_qrec *qrec)
{
  t_qrec *q;
  char name[MAX_NAME_LEN];
  memset(name, 0, MAX_NAME_LEN);
  strncpy(name, qrec->name, MAX_NAME_LEN-1);
  if (qrec->conn_abs)
    clownix_timeout_del(qrec->conn_abs, qrec->conn_ref, __FILE__, __LINE__);
  if (qrec->llid)
    {
    q = get_qrec_with_llid(qrec->llid);
    if (qrec != q)
      KERR("ERROR qga record of %s not the one of its llid %d", name,
           qrec->llid);
    set_qrec_with_llid(qrec->llid, NULL);
    llid_trace_free(qrec->llid, 0, __FUNCTION__);
    }
  CHAIN_OUT(g_head_qrec, qrec);
  clownix_free(qrec, __FUNCTION__);
}

void qga_agent_not_heard(char *name)
{
  t_vm *vm;
  vm = cfg_get_vm(name);
  if ((vm) && (vm->kvm.vm_config_flags & VM_FLAG_CLOONIX_AGENT_PING_OK))
    {
    vm->kvm.vm_config_flags &= ~VM_FLAG_CLOONIX_AGENT_PING_OK;
    vm->kvm.ping_ok = 0;
    cfg_send_vm_evt_cloonix_ga_ping_ko(name);
    }
}

static void flag_ping_to_cloonix_agent_ok(char *name)
{
  t_vm *vm;
  vm = cfg_get_vm(name);
  if ((vm) &&
      (!(vm->kvm.vm_config_flags & VM_FLAG_CLOONIX_AGENT_PING_OK)))
    {
    vm->kvm.vm_config_flags |= VM_FLAG_CLOONIX_AGENT_PING_OK;
    vm->kvm.ping_ok = 1;
    cfg_send_vm_evt_cloonix_ga_ping_ok(name);
    }
}

static t_qrec *get_qrec_with_name(char *name)
{
  t_qrec *cur = g_head_qrec;
  if (strlen(name) < 1)
    {
    cur = NULL;
    KERR("ERROR qga record asked for a name of %d chars", (int)strlen(name));
    }
  while(cur)
    {
    if (!strcmp(name, cur->name))
      break;
    cur = cur->next;
    }
  return cur;
}

/* its kvm goes, or its agent is looked for again */
void qga_dialog_end(char *name)
{
  t_qrec *cur = get_qrec_with_name(name);
  if (cur)
    qrec_free(cur);
}

static void timer_agent_again(void *data)
{
  t_vm_ref *ref = (t_vm_ref *) data;
  t_vm *vm = cfg_vm_of_ref(ref);
  if (!vm)
    KTRC("%s: deleted before its agent was looked for again", ref->name);
  else if (vm->kvm.ping_ok)
    KTRC("%s: its agent answers again, its connections are kept", ref->name);
  else
    kvm_order_agent_again(ref->name);
  clownix_free(ref, __FUNCTION__);
}

static void qga_dialog_begin(char *name);

static void timer_redo_qga_dialog(void *data)
{
  t_vm_ref *ref = (t_vm_ref *) data;
  if (cfg_vm_of_ref(ref))
    qga_dialog_begin(ref->name);
  else
    KTRC("%s: deleted before its qga was tried again", ref->name);
  clownix_free(ref, __FUNCTION__);
}

/* its agent looked for again after ticks of 10 ms */
static void agent_again(char *name, int ticks)
{
  t_vm *vm = cfg_get_vm(name);
  if (vm)
    clownix_timeout_add(ticks, timer_agent_again, cfg_vm_ref(vm), NULL, NULL);
  qga_dialog_end(name);
}

static void guest_ga_fail(char *name)
{
  t_qrec *cur = get_qrec_with_name(name);
  t_qrec *prev, *next;
  char tmp_name[MAX_NAME_LEN];
  int time_end, llid, reboots;
  if (!cur)
    KOUT("ERROR qga failure on %s: no record", name);
  KERR("ERROR %s: the agent dialog is given up and the record dropped at "
       "step (%s)", name, qga_where(cur));
  memset(tmp_name, 0, MAX_NAME_LEN);
  strncpy(tmp_name, name, MAX_NAME_LEN-1);
  prev = cur->prev;
  next = cur->next;
  time_end = cur->time_end;
  llid = cur->llid;
  reboots = cur->reboot_count;
  memset(cur, 0, sizeof(t_qrec));
  strncpy(cur->name, tmp_name, MAX_NAME_LEN-1);
  cur->time_end = time_end;
  cur->prev = prev;
  cur->next = next;
  cur->llid = llid;
  cur->reboot_count = reboots;
}

/* The next step goes at once behind the answer of the last, the beat of
   100 ms paces what waits: a request on the wire, a program that runs, a
   launcher that failed, pings not all answered. */
static int qga_next_at_once(t_qrec *q)
{
  if (q->ping_outstanding)
    return 0;
  if ((q->ping_launch == 1) || (q->ping_launch == 3) ||
      (q->sync_launch == 1) || (q->file_open == 1) ||
      (q->file_write == 1) || (q->file_close == 1) ||
      (q->file_exec == 1) || (q->file_status == 1) || (q->file_status == 3))
    return 0;
  if ((q->file_status == 0) && (q->file_status_poll))
    return 0;
  return 1;
}

/* a whole {...} at the head of rx, cut there; next: the one behind it */
static int braces_complete(char *rx, char **next)
{
  int depth = 0;
  char *p;
  *next = NULL;
  for (p = rx; *p; p++)
    {
    if (*p == '{')
      depth += 1;
    else if ((*p == '}') && (--depth == 0))
      {
      *p = 0;
      *next = strchr(p + 1, '{');
      return 1;
      }
    }
  return 0;
}

static int qga_rx_cb(int llid, int fd)
{
  int len = -1, max;
  char *buf, *ptr, *next_ptr;
  t_qrec *cur = get_qrec_with_llid(llid);
  if (!cur)
    KERR("ERROR qga data on llid %d: no record", llid);
  else
    {
    max = MAX_QGA_MSG_LEN - cur->resp_offset;
    buf = cur->resp + cur->resp_offset;
    len = util_read(buf, max, fd);
    if (len < 0)
      {
      t_vm *vm = cfg_get_vm(cur->name);
      /* Ordinary while qemu-ga settles or the guest goes: only running out
         of retries is an ERROR. */
      KTRC("%s: the qga socket read failed", cur->name);
      if ((vm) && (vm->qga_retry < 10))
        {
        vm->qga_retry += 1;
        KTRC("%s: reconnecting to qga, try %d of 10",
             cur->name, vm->qga_retry);
        clownix_timeout_add(100, timer_redo_qga_dialog, cfg_vm_ref(vm),
                            NULL, NULL);
        }
      else if (vm)
        KERR("ERROR %s: the qga socket failed %d times, giving up on the "
             "agent for this guest", cur->name, vm->qga_retry);
      qrec_free(cur);
      }
    else
      {
      if (len == max)
        {
        KERR("ERROR %s: a qga answer of %d bytes fills the buffer with no "
             "complete message, dropping it and resyncing", cur->name, len);
        reset_diag(cur);
        }
      else
        {
        /* Every complete message of this read (a waking agent answers many at
                   once); the rest waits for the next read. */
        char work[MAX_QGA_MSG_LEN+1];
        char kname[MAX_NAME_LEN];
        int used = cur->resp_offset + len;
        int kept;
        memcpy(work, cur->resp, used);
        work[used] = 0;
        memset(kname, 0, MAX_NAME_LEN);
        strncpy(kname, cur->name, MAX_NAME_LEN-1);
        ptr = used ? work : NULL;
        while ((ptr) && (braces_complete(ptr, &next_ptr)))
          {
          if (automate_rx_qga_msg(cur, ptr) == 0)
            reset_diag(cur);
          /* a step that gives up frees the record: nothing left to keep */
          cur = get_qrec_with_name(kname);
          if (!cur)
            return len;
          ptr = next_ptr;
          }
        memset(cur->resp, 0, MAX_QGA_MSG_LEN);
        cur->resp_offset = 0;
        if (ptr)
          {
          kept = used - (int) (ptr - work);
          if ((kept > 0) && (kept < MAX_QGA_MSG_LEN))
            {
            memcpy(cur->resp, ptr, kept);
            cur->resp_offset = kept;
            }
          else
            KERR("ERROR %s: %d bytes of an unfinished qga answer cannot be "
                 "kept, resyncing", cur->name, kept);
          }
        if (qga_next_at_once(cur))
          automate_tx_qga_msg(cur);
        }
      }
    }
  return len;
}

static void qga_err_cb (int llid, int err, int from)
{
  t_qrec *cur = get_qrec_with_llid(llid);
  if (!cur)
    KERR("ERROR qga error on llid %d: no record", llid);
  else
    {
    qrec_free(cur);
    }
}

/* The guest starts again: its agent is gone at once, its new one begins as
   that of a first start. */
void qga_guest_reset(char *name)
{
  t_vm *vm = cfg_get_vm(name);
  if ((!vm) || (vm->kvm.vm_config_flags & VM_CONFIG_FLAG_NO_QEMU_GA))
    return;
  KTRC("%s: the guest starts again", name);
  qga_agent_not_heard(name);
  doors_send_command(get_doorways_llid(), 0, name,
                     CLOONIX_DOWN_AND_NOT_RUNNING);
  agent_again(name, 10);
}

/* armed by the record, taken off when it is freed */
static void timer_connect_qga(void *data)
{
  t_qrec *cur = (t_qrec *) data;
  t_vm *vm = cfg_get_vm(cur->name);
  int fd;
  cur->conn_abs = 0;
  if (!vm)
    {
    KERR("WARNING connect timer for %s: the vm is already gone", cur->name);
    qrec_free(cur);
    }
  else if (util_nonblock_client_socket_unix(utils_get_qga_path(vm->kvm.vm_id),
                                            &fd))
    {
    /* 60 tries of 500 ms */
    cur->count_conn_timeout += 1;
    if ((cur->count_conn_timeout % 20) == 1)
      KTRC("%s: no qga socket yet, try %d of 60 (the guest is probably "
           "still booting)", cur->name, cur->count_conn_timeout);
    if (cur->count_conn_timeout > 60)
      {
      KERR("ERROR %s: no qga socket after thirty seconds, giving up on "
           "the agent for this guest", cur->name);
      qrec_free(cur);
      }
    else
      clownix_timeout_add(50, timer_connect_qga, cur, &(cur->conn_abs),
                          &(cur->conn_ref));
    }
  else
    {
    if (fd < 0)
      KOUT("ERROR qga socket of %s connected with fd %d", cur->name, fd);
    cur->llid = msg_watch_fd(fd, qga_rx_cb, qga_err_cb, "qga");
    if (cur->llid == 0)
      KOUT("ERROR qga socket of %s: fd %d not watched", cur->name, fd);
    llid_trace_alloc(cur->llid);
    set_qrec_with_llid(cur->llid, cur);
    }
}

static void qga_dialog_begin(char *name)
{
  t_vm *vm;
  t_qrec *qrec;

  if (!name)
    KOUT("ERROR qga dialog asked for no name");
  if (strlen(name) < 1)
    KERR("ERROR qga dialog asked for an empty name");
  else
    {
    vm = cfg_get_vm(name);
    if (vm == NULL)
      KERR("WARNING %s: qga dialog asked for a kvm that is gone", name);
    else
      {
      qrec = get_qrec_with_name(name);
      if (!qrec)
        {
        qrec_alloc(name);
        qrec = get_qrec_with_name(name);
        if (!qrec)
          KOUT("ERROR qga record of %s not found just after its alloc", name);
        clownix_timeout_add(1, timer_connect_qga, qrec, &(qrec->conn_abs),
                            &(qrec->conn_ref));
        }
      else
        {
        /* declared again after a silence, the dialog begun meanwhile goes
           on */
        KTRC("%s: declared again, its qga dialog goes on", name);
        }
      }
    }
}

void qga_event_backdoor(char *name, int backdoor_evt)
{
  t_qrec *cur;
  int llid;
    if (backdoor_evt == backdoor_evt_connected)
      {
      qga_dialog_begin(name);
      }
    else if (backdoor_evt == backdoor_evt_disconnected)
      {
      /* one that lasts is said by doorways */
      KTRC("%s: its backdoor is not connected", name);
      }
    else if (backdoor_evt == backdoor_evt_ping_ok)
      {
      flag_ping_to_cloonix_agent_ok(name);
      }
    else if (backdoor_evt == backdoor_evt_ping_ko)
      {
      qga_agent_not_heard(name);
      llid = get_doorways_llid();
      doors_send_command(llid, 0, name, CLOONIX_DOWN_AND_NOT_RUNNING);
      cur = get_qrec_with_name(name);
      /* doorways says the silence */
      if (cur && (!cur->up_vport_sent))
        KTRC("%s: the agent is silent, its launch under way", name);
      else
        {
        KTRC("%s: the agent is silent, looked for again in 4 s", name);
        agent_again(name, 400);
        }
      }
    else
      KOUT("ERROR backdoor event %d of %s unknown", backdoor_evt, name);
}

static int automate_tx_qga_msg(t_qrec *cur)
{
  char req[MAX_QGA_B64_LEN + MAX_QGA_MSG_LEN];
  char out[MAX_QGA_B64_LEN];
  int llid;

  if ((cur->ping_launch == 0) || (cur->ping_launch == 2))
    {
    cur->count_no_response = 0;
    strncpy(req, QGA_PING, sizeof(req)-1);
    watch_tx(cur->llid, strlen(req), req);
    cur->ping_outstanding += 1;
    cur->ping_launch += 1;
    }
  else if ((cur->ping_launch == 1) || (cur->ping_launch == 3))
    {
    cur->count_no_response += 1;
    if ((cur->count_no_response%20) == 0 )
      {
      if (cur->ping_outstanding < QGA_PING_MAX_OUT)
        {
        strncpy(req, QGA_PING, sizeof(req)-1);
        watch_tx(cur->llid, strlen(req), req);
        cur->ping_outstanding += 1;
        }
      else if (cur->ping_prod_stopped == 0)
        {
        /* a boot under load: the stall watchdog speaks at 60 s */
        cur->ping_prod_stopped = 1;
        KTRC("%s: %d guest-ping prods unanswered, no more sent until one "
             "comes back", cur->name, cur->ping_outstanding);
        }
      }
    if (cur->count_no_response > QGA_PING_BEATS)
      {
      if ((cur->request_reboot_done == 0) &&
          (cur->reboot_count < QGA_MAX_REBOOTS))
        {
        cur->count_no_response = 0;
        cur->request_reboot_done = 1;
        cur->reboot_count += 1;
        KERR("WARNING %s: no answer to the guest-ping at step %d, rebooting "
             "(attempt %d of %d)", cur->name, cur->ping_launch,
             cur->reboot_count, QGA_MAX_REBOOTS);
        kvm_order_reset(cur->name, 0, 0);
        guest_ga_fail(cur->name);
        }
      else if (cur->request_reboot_done == 0)
        {
        cur->count_no_response = 0;
        cur->request_reboot_done = 1;
        KERR("ERROR %s: no answer to the guest-ping after %d reboots, so it "
             "is not a slow boot. Leaving the guest up to be looked at: "
             "%s", cur->name, cur->reboot_count, qga_where(cur));
        }
      }
    }
  else if (cur->sync_launch == 0)
    {
    cur->sync_rand = rand();
    snprintf(req, sizeof(req)-1, QGA_SYNC, cur->sync_rand);
    watch_tx(cur->llid, strlen(req), req);
    cur->sync_launch += 1;
    }
  else if (cur->sync_launch == 1)
    {
    cur->sync_launch_count += 1;
    if (cur->sync_launch_count > 400)
      {
      if (cur->request_reboot_done == 0)
        { 
        cur->sync_launch_count = 0;
        cur->request_reboot_done = 1;
        KERR("WARNING %s: the agent never answered the sync, rebooting the "
             "guest", cur->name);
        kvm_order_reset(cur->name, 0, 0);
        guest_ga_fail(cur->name);
        }
      else
        KERR("ERROR %s: the agent still does not answer the sync and a "
             "reboot has already been asked for", cur->name);
      }
    if ((cur->sync_launch_count >= 50) &&
        ((cur->sync_launch_count % 50) == 0))
      KERR("WARNING guest %s: qga sync waits: %s", cur->name, qga_where(cur));
    }
  else if ((cur->file_open == 0) && (cur->ping_launch == 4))
    {
    strncpy(req, QGA_OPEN_FILE, sizeof(req)-1);
    watch_tx(cur->llid, strlen(req), req);
    cur->file_open = 1;
    }
  else if (cur->file_open == 1)
    {
    cur->file_open_count += 1;
    if(cur->file_open_count > 400)
      {
      if (cur->request_reboot_done == 0)
        {
        cur->file_open_count = 0;
        cur->request_reboot_done = 1;
        KERR("WARNING guest %s: qga file open stuck, guest rebooted",
             cur->name);
        kvm_order_reset(cur->name, 0, 0);
        guest_ga_fail(cur->name);
        }
      else
        KERR("ERROR guest %s: qga file open stuck after its reboot",
             cur->name);
      }
    /* The whole state, not just the name */
    /* Not on the first beat. */
    if ((cur->file_open_count >= 50) && ((cur->file_open_count % 50) == 0))
      KERR("WARNING guest %s: qga file open waits: %s", cur->name,
           qga_where(cur));
    }
  else if ((cur->file_open == 2) && (cur->file_write == 0))
    {
    memset(out, 0, MAX_QGA_B64_LEN);
    EVP_EncodeBlock((unsigned char *) out,
                    (unsigned char *) QGA_SCRIPT_LAUNCH,
                    strlen(QGA_SCRIPT_LAUNCH));
    snprintf(req, sizeof(req)-1, QGA_WRITE_FILE, cur->file_ref, out);
    watch_tx(cur->llid, strlen(req), req);
    cur->file_write = 1;
    cur->file_wait_count = 0;
    }
  else if ((cur->file_write == 1) || (cur->file_close == 1))
    {
    /* One request on the wire at a time: the agent answers in order and
       nothing here tells a late answer from the awaited one. */
    cur->file_wait_count += 1;
    if (cur->file_wait_count > 400)
      {
      if (cur->request_reboot_done == 0)
        {
        cur->file_wait_count = 0;
        cur->request_reboot_done = 1;
        KERR("WARNING %s: no answer to the guest-file-%s, rebooting the "
             "guest", cur->name, (cur->file_write == 1) ? "write" : "close");
        kvm_order_reset(cur->name, 0, 0);
        guest_ga_fail(cur->name);
        }
      else
        KERR("ERROR %s: still no answer to the guest-file-%s and a reboot "
             "has already been asked for", cur->name,
             (cur->file_write == 1) ? "write" : "close");
      }
    }
  else if (cur->file_close == 0)
    {
    snprintf(req, sizeof(req)-1, QGA_CLOSE_FILE, cur->file_ref);
    watch_tx(cur->llid, strlen(req), req);
    cur->file_close = 1;
    cur->file_wait_count = 0;
    }
  else if (cur->file_exec == 0)
    {
    snprintf(req, sizeof(req)-1, QGA_EXEC_FILE);
    watch_tx(cur->llid, strlen(req), req);
    cur->file_exec = 1;
    }
  else if (cur->file_exec == 1)
    {
    cur->file_exec_count += 1;
    if (cur->file_exec_count > 400) 
      {
      if (cur->request_reboot_done == 0)
        {
        cur->file_exec_count = 0;
        cur->request_reboot_done = 1;
        KERR("WARNING guest %s: qga exec stuck, guest rebooted", cur->name);
        kvm_order_reset(cur->name, 0, 0);
        guest_ga_fail(cur->name);
        }
      else
        KERR("ERROR guest %s: qga exec stuck after its reboot", cur->name);
      }
    /* One in fifty. */
    if ((cur->file_exec_count >= 50) && ((cur->file_exec_count % 50) == 0))
      KERR("WARNING %s: the launcher script has not finished after %d beats "
           "(reboot at 400). If this keeps happening the agent is not "
           "returning -- look at /cloonixmnt/tmp/cloonix-agent.log inside "
           "the guest", cur->name, cur->file_exec_count);
    }
  else if ((cur->file_exec == 2) && (cur->file_status == 0))
    {
    snprintf(req, sizeof(req)-1, QGA_EXEC_STATUS_FILE, cur->file_pid);
    watch_tx(cur->llid, strlen(req), req);
    cur->file_status = 1;
    }
  else if (cur->file_status == 3)
    {
    cur->launch_wait += 1;
    if (cur->launch_wait > QGA_RELAUNCH_BEATS)
      {
      cur->launch_wait = 0;
      cur->file_exec = 0;
      cur->file_exec_count = 0;
      cur->file_status = 0;
      cur->file_status_poll = 0;
      }
    }
  else if (cur->file_status == 2)
    {
    if (cur->up_vport_sent == 0)
      {
      cur->up_vport_sent = 1;
      llid = get_doorways_llid();
      doors_send_command(llid, 0, cur->name, CLOONIX_UP_VPORT_AND_RUNNING);
      }
    qrec_free(cur);
    return 1;
    }
  return 0;
}

static void rx_qga_status(t_qrec *cur, char *msg)
{
  char *ptr;
  char txt[MAX_QGA_MSG_LEN];
  ptr = strstr(msg, "out-data\":");
  if (!ptr)
    {
    ptr = strstr(msg, "err-data\":");
    if (!ptr)
      {
      ptr = strstr(msg, "exited\":");
      if (!ptr)
        qga_unexpected(cur, msg);
      cur->file_status = 2;
      }
    else if (sscanf(ptr, "err-data\": \"%2999s\"", txt) == 1)
      {
      ptr = strchr(txt, '"');
      if (!ptr)
        qga_unexpected(cur, msg);
      cur->file_status = 2;
      }
    else
      qga_unexpected(cur, msg);
    }
  else if (sscanf(ptr, "out-data\": \"%2999s\"", txt) == 1)
    {
    ptr = strchr(txt, '"');
    if (!ptr)
      qga_unexpected(cur, msg);
    cur->file_status = 2;
    }
  else
    qga_unexpected(cur, msg);
}

static int automate_rx_qga_msg(t_qrec *cur, char *msg)
{
  char *ptr;
  int val, result = 0;
  
  if ((cur->ping_launch == 1) || (cur->ping_launch == 3))
    {
    ptr = strstr(msg, "return\":");
    if (!ptr)
      qga_unexpected(cur, msg);
    else
      {
      if (cur->ping_outstanding > 0)
        cur->ping_outstanding -= 1;
      cur->ping_prod_stopped = 0;
      cur->ping_launch += 1;
      }
    }

  else if ((cur->ping_launch == 4) && (cur->sync_launch == 1))
    {
    ptr = strstr(msg, "return\":");
    if (!ptr)
      qga_unexpected(cur, msg);
    else if (sscanf(ptr, "return\": %d", &val) == 1)
      {
      if (val != cur->sync_rand)
        KERR("ERROR guest %s: qga sync answered %d, %d sent", cur->name, val,
             cur->sync_rand);
      else
        cur->sync_launch += 1;
      }
    else
      qga_unexpected(cur, msg);
    }

  else if (cur->file_open == 1)
    {
    ptr = strstr(msg, "return\":");
    if (!ptr)
      qga_unexpected(cur, msg); 
    else if (sscanf(ptr, "return\": %d", &val) == 1)
      {
      cur->file_open = 2;
      cur->file_ref = val;
      }
    else
      qga_unexpected(cur, msg);
    }

  else if (cur->file_write == 1)
    {
    if (strstr(msg, "count\":"))
      cur->file_write = 2;
    else
      qga_unexpected(cur, msg);
    }

  else if (cur->file_close == 1)
    {
    if (strstr(msg, "return\": {}"))
      cur->file_close = 2;
    else
      qga_unexpected(cur, msg);
    }

  else if (cur->file_exec == 1)
    {
    ptr = strstr(msg, "pid\":");
    if (!ptr)
      qga_unexpected(cur, msg);
    else if (sscanf(ptr, "pid\": %d", &val) == 1)
      {
      cur->file_exec = 2;
      cur->file_pid = val;
      }
    else
      qga_unexpected(cur, msg);
    }

  else if (cur->file_status == 1)
    {
    ptr = strstr(msg, "exitcode\":");
    if (!ptr)
      {
      if (strstr(msg, "exited\": false"))
        {
        cur->file_status_poll += 1;
        if (cur->file_status_poll > QGA_SCRIPT_POLL_MAX)
          {
          /* The script really is not coming back. */
          KERR("ERROR %s: the launcher script is still running after %d "
               "polls, giving up on it", cur->name, cur->file_status_poll);
          cur->file_status = 2;
          if (cur->request_reboot_done == 0)
            {
            cur->request_reboot_done = 1;
            kvm_order_reset(cur->name, 0, 0);
            guest_ga_fail(cur->name);
            }
          }
        else
          {
          cur->file_status = 0;
          KTRC("%s: the launcher script has not exited yet, asking again",
               cur->name);
          }
        }
      else if (cur->request_reboot_done == 0)
        {
        cur->request_reboot_done = 1;
        cur->file_status = 2;
        if (!strstr(msg, "exited\":"))
          KERR("ERROR %s: unusable answer to guest-exec-status and a reboot "
               "has already been asked for: %s", cur->name, msg);
        }
      else
        KERR("ERROR %s: a second unusable answer to guest-exec-status: %s",
             cur->name, msg);
      }
    else if (sscanf(ptr, "exitcode\": %d", &val) == 1)
      {
      if (val != 0)
        {
        char said[160];
        char b64[216];
        said[0] = 0;
        ptr = strstr(msg, "out-data\": \"");
        if (ptr && (sscanf(ptr, "out-data\": \"%215[^\"]", b64) == 1))
          b64_txt(b64, said, sizeof(said));
        cur->file_status = 3;
        cur->launch_ko += 1;
        /* told at 1, 2, 4, 8... */
        if (cur->launch_ko & (cur->launch_ko - 1))
          KTRC("%s: launch %d of the agent failed, exit %d", cur->name,
               cur->launch_ko, val);
        else
          KERR("ERROR %s: the agent launcher exited %d saying \"%s\". Exit 1 "
               "is no cloonix-agent on any disc /dev/vd?, 2 the agent "
               "and 3 the exec server ended at their start, their logs in "
               "/cloonixmnt/tmp of the guest. Launched again each %d s",
               cur->name, val, said, QGA_RELAUNCH_BEATS / 10);
        }
      else
        {
        char said[MAX_NAME_LEN];
        char b64[MAX_NAME_LEN];
        char *o;
        said[0] = 0;
        o = strstr(msg, "out-data\": \"");
        if (o && (sscanf(o, "out-data\": \"%63[^\"]", b64) == 1))
          b64_txt(b64, said, sizeof(said));
        KTRC("%s: the agent launcher exited 0 saying \"%s\"",
             cur->name, said);
        rx_qga_status(cur, msg);
        }
      }
    else
      qga_unexpected(cur, msg);
    }
  return result;
}

static int qga_dialog_is_ok(char *name)
{
  t_vm *vm = cfg_get_vm(name);
  int result = 0;
  t_qrec *cur = get_qrec_with_name(name);
  if (cur && vm && (vm->vm_to_be_killed==0))
    {
    if ((cur->llid) && (msg_exist_channel(cur->llid)))
      result = 1;
    }
  return result;
}

/* Report vms whose agent never woke. */
static void timer_no_backdoor_watch(void)
{
  static int beats;
  int nb = 0;
  t_vm *vm;
  beats += 1;
  if ((beats % 100) != 0)
    return;
  vm = cfg_get_first_vm(&nb);
  while (vm)
    {
    /* A guest started with --no_qemu_ga has no backdoor channel, so it can
       never connect and there is nothing to report. */
    if (vm->kvm.vm_config_flags & VM_CONFIG_FLAG_NO_QEMU_GA)
      {
      vm = vm->next;
      continue;
      }
    /* A finished dialog frees its qrec: the flag says the agent answered. */
    if ((!get_qrec_with_name(vm->kvm.name)) &&
        (!(vm->kvm.vm_config_flags & VM_FLAG_CLOONIX_AGENT_PING_OK)))
      {
      vm->qga_silent_beats += 1;
      /* 18 beats is three minutes, not one. */
      if ((vm->qga_silent_beats == 18) ||
          ((vm->qga_silent_beats > 18) &&
           ((vm->qga_silent_beats % 30) == 0)))
        KERR("WARNING kvm %s up %d seconds and its agent has not "
             "connected. %s",
             vm->kvm.name, vm->qga_silent_beats * 10,
             kvm_order_ready(vm->kvm.name) ?
             "Its machine runs: the image has no qemu-guest-agent, or the "
             "agent does not start inside it" :
             "Its machine does not answer either");
      }
    else
      vm->qga_silent_beats = 0;
    vm = vm->next;
    }
}

static void timer_heartbeat_qga(void *data)
{
 t_qrec *next, *cur = g_head_qrec;
 timer_no_backdoor_watch();
  while(cur)
    {
    next = cur->next;
    if (qga_dialog_is_ok(cur->name))
      {
      /* The last step of a successful dialog frees this record, so the
         stall watchdog below must not touch cur afterwards. */
      if (automate_tx_qga_msg(cur))
        {
        cur = next;
        continue;
        }
      }
    {
    char *where = qga_where(cur);
    if (strcmp(cur->last_where, where))
      {
      snprintf(cur->last_where, sizeof(cur->last_where)-1, "%s", where);
      cur->stall_beats = 0;
      cur->quiet_beats = 0;
      }
    else
      {
      cur->stall_beats += 1;
      cur->quiet_beats += 1;
      /* a guest that boots slowly writes on its console all along */
      if (((cur->quiet_beats % 100) == 0) &&
          strncmp(cur->last_console, console_end(cur->name),
                  sizeof(cur->last_console)-1))
        {
        snprintf(cur->last_console, sizeof(cur->last_console), "%s",
                 console_end(cur->name));
        cur->quiet_beats = 0;
        }
      /* the first word after 60 s of it, then one a minute */
      if (cur->quiet_beats && ((cur->quiet_beats % 600) == 0))
        {
        if ((cur->ping_launch == 1) && (cur->sync_launch == 0))
          KERR("WARNING agent startup for %s has not moved for %ds, stuck "
               "at: %s. guest-ping got no answer: the guest is still "
               "booting, or its qemu guest agent is not on this port. %s.%s",
               cur->name, cur->stall_beats / 10, where,
               NO_PING_HINT, console_end(cur->name));
        else
          KERR("WARNING agent startup for %s has not moved for %ds, stuck "
               "at: %s.%s", cur->name, cur->stall_beats / 10, where,
               console_end(cur->name));
        }
      }
    }
    cur = next;
    }
  clownix_timeout_every(10, timer_heartbeat_qga, NULL);
}

void qga_dialog_init(void)
{
  g_head_qrec = NULL;
  memset(g_llid_qrec, 0, CLOWNIX_MAX_CHANNELS * sizeof(t_qrec *));
  clownix_timeout_add(200, timer_heartbeat_qga, NULL, NULL, NULL);
}

/* cli <net> why <guest>: the lines of a kvm, 0 when no kvm has that name */
int qga_why(char *name, t_list_commands *list, int qty)
{
  t_vm *vm = cfg_get_vm(name);
  t_qrec *cur;
  char said[MAX_PRINT_LEN];
  char *end;
  int pid;
  if (!vm)
    return 0;
  pid = suid_power_get_pid(vm->kvm.vm_id);
  if (vm->kvm_off_seen)
    qty = utils_line_store(list, qty, "kvm %s: the guest powered itself "
                           "down", name);
  else if (pid)
    qty = utils_line_store(list, qty, "kvm %s: pid %d, running", name,
                           pid);
  else
    qty = utils_line_store(list, qty, "kvm %s: no pid%s", name,
                           vm->pid ? ", it died" : " yet");
  if (vm->kvm.vm_config_flags & VM_CONFIG_FLAG_NO_QEMU_GA)
    return utils_line_store(list, qty, "its agent: none, made with "
                            "--no_qemu_ga: its Console, in the canvas");
  qty = utils_line_store(list, qty, "its agent: %s", vm->kvm.ping_ok ?
                         "answers its pings" : "does not answer its pings");
  cur = get_qrec_with_name(name);
  if (!cur)
    qty = utils_line_store(list, qty, "its startup dialog: %s",
                           vm->kvm.ping_ok ? "done" : "not running");
  else
    {
    qty = utils_line_store(list, qty, "its startup dialog: %s, unchanged "
                           "for %d s", qga_where(cur), cur->stall_beats / 10);
    if ((cur->ping_launch == 1) && (cur->sync_launch == 0))
      qty = utils_line_store(list, qty, "no answer to the guest-ping: %s",
                             NO_PING_HINT);
    }
  /* " Its console ...", as its warnings end */
  end = console_end(name);
  if (end[0])
    qty = utils_line_store(list, qty, "i%s", end + 2);
  utils_kvm_said(name, said, sizeof(said));
  qty = utils_line_store(list, qty, "its stderr ends: %s",
                         said[0] ? said : "nothing");
  return qty;
}

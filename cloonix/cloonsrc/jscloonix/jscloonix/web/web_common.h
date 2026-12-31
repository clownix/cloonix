/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */

/* One TU: cloonix_gui_server.c includes web_*.c then topo_web.c. Routes: /ws-,
 * /vnc-, /sh-<net>/<kind>/ pty, /topo /images ws, POST /ctl/, static files. */

#ifndef WEB_COMMON_H
#define WEB_COMMON_H

#include <ctype.h>
#include "util_sock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <pty.h>
#include <dirent.h>
#include <limits.h>
#include <poll.h>
#include <sys/time.h>
#include <sys/resource.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define OPENSSL_SUPPRESS_DEPRECATED      /* SHA1_Init, see ws_handshake */
#include <openssl/evp.h>
#include <openssl/sha.h>

#define MAX_HDR       16384
#define BUF_SIZE      65536
#define WS_PREFIX     "/ws-"
#define VNC_PREFIX    "/vnc-"
#define SH_PREFIX     "/sh-"
#define XTERM_PREFIX  "/xterm/"

#define MAX_PUSH_WS   64                 /* /topo, /images: browsers each */
#define WS_SEND_S     5                  /* see ws_bound */
#define WS_QUEUE_MAX  (8 * 1024 * 1024)  /* waiting for a /topo, /images browser */
#define WS_RX_MAX     (2 * 1024 * 1024)  /* a frame from a browser */
/* a request header, a POST body; past PEER_START_S of proxymous, which
   closes first, with a KERR, a connection with no tls handshake */
#define HDR_WAIT_S    30
#define KEEP_WAIT_S   5   /* the next request of a connection that is kept */

typedef struct { int fd; } conn_t;

extern int  g_srv_fd;

void http_fail(int fd, int code, const char *ctx, const char *body);
void http_ok(int fd, const char *body);
void http_send(int fd, int code, const char *type, const char *body);
void ws_write_frame(int fd, const uint8_t *hdr, int hlen,
                    const char *msg, int len);
extern char g_www_dir[512];
extern char g_snf_dir[512];
extern char g_webshark_bin[512];

void topo_web_send_snapshot(int cfd);
void topo_web_send_images_snapshot(int cfd);
void topo_web_add_vm(t_topo_kvm *kvm);
void topo_web_add_cnt(t_topo_cnt *cnt);
void topo_web_add_lan(char *name);
void topo_web_del_lan(char *name);
void topo_web_add_tap(char *name);
void topo_web_commands(int fd);
void topo_web_add_nat(char *name);
void topo_web_add_a2b(char *name);
void topo_web_add_sat(char *name, int gw, int st);
void topo_web_add_bt(char *name);
void topo_web_cnf_sat(char *name, char *cmd, char *txt);
void topo_web_add_lte(char *name, int enb, int pdn, int ue, int nr, int gnb);
void topo_web_cnf_lte(char *name, char *cmd, char *txt);
void topo_web_cnf_map(char *name, char *cmd, char *txt);
void topo_web_add_phy(char *name, int macvlan);
void topo_web_cnf_a2b(char *name, int dir, char *cmd, int val);
void topo_web_cnf_a2b_profile(char *name, int dir, char *file, char *txt);
void topo_web_cnf_answer(char *type, int ok, char *txt);
void topo_web_cnf_setting(char *name, char *kind, char *cmd);
/* the tid of the cnf of an a2b, of a sat, of an lte, of the map, sent by
   a panel, its answer shown there; of a request of the menu of the canvas,
   its refusal shown by the page */
#define TOPO_WEB_TID_A2B 7
#define TOPO_WEB_TID_SAT 8
#define TOPO_WEB_TID_LTE 9
#define TOPO_WEB_TID_MAP 10
#define TOPO_WEB_TID_SETTING 11
void topo_web_position(char *name, int x, int y);
void topo_web_poseth(char *name, int num, int deg);
void topo_web_note(char *name, char *txt);
void topo_web_add_c2c(char *name_and_dest);
void topo_web_del_node(char *name);
void topo_web_reboot_vm(char *name);
void topo_web_save_vm(char *name, char *path);
void topo_web_add_edge(char *name, int num, char *lan);
void topo_web_del_edge(char *name, int num, char *lan);
void topo_web_rma(void);
void topo_web_wireshark_start(char *name, int num);
void topo_web_snf_set(char *name, int num, int on);
void topo_web_link_set(char *name, int num, int up);
int  snf_webshark_stop(const char *name, int num);
char *topo_web_get_snapshot_json(int *out_len);
void ws_send_text(int fd, const char *msg, int len);
int  ws_broadcast_topo_json(const char *json, int len);
void ws_broadcast_images_json(const char *json, int len);
static int  poll_two(int a, int b);
static void ws_bound(int fd);
static void ws_pong(int fd, const uint8_t *payload, uint64_t plen);
static int  read_full(int fd, void *buf, size_t n);
static int  is_upgrade(const char *hdr);
static int  ws_handshake(int fd, const char *full_hdr);
static int  ws_write(int fd, const void *data, size_t len);
static int  ws_read_frame(int fd, uint8_t **buf_out, uint64_t *plen_out);

static void kill_all_children(void);
static void child_close_fds(int keep);
static void child_stop(pid_t pid, int sig, const char *what);
static void sighandler(int sig);
static void url_decode(char *s);
static void ctl_start(int fd, const char *query);
static void ctl_stop(int fd, const char *query);
static const char *mime(const char *path);
static int  hdr_value(const char *hdr, const char *key, char *out, int outsz);
static int  serve_file(int fd, const char *rel_path, const char *hdr,
                       int keep);
static void share_dir_check(void);
static int  web_name_ok(const char *s);
static void files_list(int fd, const char *query);
static int  safe_subdir(const char *sub, char *out, int outsz);
static void files_get(int fd, const char *query);

static void ws_vnc_bridge(int browser_fd, int vnc_fd);
static void pump(int a, int b);
static void proxy_to_vnc_unix(int browser_fd, const char *path,
                              const char *full_hdr);
static void proxy_to_unix(int browser_fd,
                          const char *method, const char *path,
                          const char *proto, const char *full_hdr,
                          int full_hdr_len);

static void ws_pty_bridge(int browser_fd, int pty_master);
static void proxy_to_sh(int browser_fd,
                        const char *method, const char *path,
                        const char *proto, const char *full_hdr,
                        int full_hdr_len);

/* topo_web.c: the vm_id of the kvm of that name, -1 when the net has none */
static int topo_web_kvm_id(const char *name);
static void handle_webshark_save(int fd, char *body);

void handle_rec_ws(int browser_fd, const char *full_hdr);
int  rec_iface_is_reserved(const char *key);
void rec_stop_all_unlocked(void);

void handle_play_ws(int browser_fd, const char *full_hdr);
void play_stop_all(void);
static void ctl_topo(int fd);
static void *handle_conn(void *arg);
static int  http_server_init(const char *snf_dir, const char *unix_path);
static void *http_server_thread(void *arg);

#endif

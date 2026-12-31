/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _IO_CLOWNIX_H
#define _IO_CLOWNIX_H

#include <stdio.h>
#include <asm/types.h>
#include <syslog.h>
#include <stdlib.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include "glob_common.h"

/* a record in or out of a list with prev and next, the new one at its head */
#define CHAIN_IN(head, cur) \
  do \
    { \
    (cur)->prev = NULL; \
    (cur)->next = (head); \
    if (head) \
      (head)->prev = (cur); \
    (head) = (cur); \
    } while (0)
#define CHAIN_OUT(head, cur) \
  do \
    { \
    if ((cur)->prev) \
      (cur)->prev->next = (cur)->next; \
    if ((cur)->next) \
      (cur)->next->prev = (cur)->prev; \
    if ((head) == (cur)) \
      (head) = (cur)->next; \
    } while (0)

int i_am_a_clone(void);
void set_cloonix_name(char *name);

#define IO_MAX_BUF_LEN 50000

#define MAX_SIZE_BIGGEST_MSG 10000000
#define MAX_MALLOC_TYPES 64

int get_fd_with_cidx(int cidx);
int get_fd_with_llid(int llid);

void channel_rx_local_flow_ctrl(int llid, int stop);
long long channel_turn_count(void);
void channel_cb_label(const char *label, uint64_t us);
void channel_watch_start(void);
/* what is queued on llid sent before a long work of the turn */
void channel_send_now(int llid);
void channel_tx_local_flow_ctrl(int llid, int stop);

typedef void (*t_fct_timeout)(void *data);
void clownix_timer_report_top(char *txt, int txt_len);
void msg_layer_report_queues(char *txt, int txt_len);
void clownix_timeout_add_named(int nb_beats, t_fct_timeout cb, void *data,
                               long long *abs_beat, int *ref,
                               const char *name);
/* named after its callback and its file, for the late loop warning */
#ifdef __FILE_NAME__
#define CLOWNIX_TIMER_NAME(cb) __FILE_NAME__ ":" #cb
#else
#define CLOWNIX_TIMER_NAME(cb) #cb
#endif
/* a permanent timer, due at the next multiple of its period: those of one
   period, and of its multiples, wake a loop at rest once for all */
#define clownix_timeout_every(nb, cb, data) \
        clownix_timeout_add_named(clownix_timer_to_multiple(nb), (cb), \
                                  (data), NULL, NULL, CLOWNIX_TIMER_NAME(cb))
int clownix_timer_to_multiple(int nb_beats);
/* the beats of a second, 100 but where msg_mngt_heartbeat_ms_set was */
int clownix_second_beats(void);
#define clownix_timeout_add(nb, cb, data, abs, ref) \
        clownix_timeout_add_named((nb), (cb), (data), (abs), (ref), \
                                  CLOWNIX_TIMER_NAME(cb))
void clownix_timer_note(const char *name, int ms);
const char *clownix_timer_slowest(int *ms);
void *clownix_timeout_del(long long abs_beat, int ref,
                          const char *file, int line);
void clownix_timeout_del_all(void);
void clownix_timer_beat(void);
int clownix_timer_next(int max);
void clownix_timer_init(void);
int ip_string_to_int (uint32_t *inet_addr, char *ip_string);
void int_to_ip_string (int addr, char *ip_string);
typedef void (*t_msg_rx_cb)(int llid, int len, char *str_rx); 
typedef void (*t_heartbeat_cb)(int delta);
typedef void  (*t_llid_tx)(int llid, int len, char *buf);
/* where a json message of MAX_SIZE_BIGGEST_MSG at most is written, the magic
   in front of it; json_tx sends both */
char *json_tx_buf(void);
void json_tx(t_llid_tx tx, int llid, int len, char *buf);

void msg_mngt_init (char *name, int max_len_per_read);
int  msg_exist_channel(int llid);
void msg_delete_channel(int llid);

void string_tx(int llid, int len, char *tx);
void watch_tx(int llid, int len, char *tx);
/* sent now, or queued behind and sent on EPOLLOUT: 0 sent, 1 queued,
   -1 refused past bound queued bytes, -2 the socket in error */
int watch_tx_queued(int llid, int len, char *buf, unsigned long bound);
int sock_bufs_set(int fd, int bytes, int *rcv, int *snd);
/* a callback before each wait of the loop: a batch of the turn sent */
typedef void (*t_turn_end)(void);
void channel_turn_end_add(t_turn_end cb);

int  string_client_unix(char *pname, t_fd_error err_cb, 
                        t_msg_rx_cb rx_cb, char *little_name);

void proxy_traf_tcp_tx(int llid, int len, char *str_tx);
int  proxy_traf_tcp_server(uint16_t port, t_fd_connect connect_cb); 

void proxy_traf_unix_tx(int llid, int len, char *str_tx);
int  proxy_traf_unix_client(char *pname, t_fd_error err_cb, t_msg_rx_cb rx_cb);

void proxy_sig_tx(int llid, int len, char *str_tx);
int  proxy_sig_client(char *pname, t_fd_error err_cb, t_msg_rx_cb rx_cb);
int  proxy_sig_server(char *pname, t_fd_connect connect_cb); 

int string_server_unix(char *pname,t_fd_connect connect_cb,char *little_name); 
void msg_mngt_set_callbacks (int llid, t_fd_error err_cb, 
                             t_msg_rx_cb rx_cb);
int msg_watch_fd(int fd, t_fd_event rx_data,
                 t_fd_error err, char *little_name);
void msg_mngt_heartbeat_init(t_heartbeat_cb heartbeat);
void msg_mngt_heartbeat_ms_set (int heartbeat_ms);
void msg_mngt_loop(void);
int  msg_mngt_daemon(void);
int  get_clownix_channels_nb(void);
void *clownix_malloc(int size, int id);
unsigned long *get_clownix_malloc_nb(void);
void clownix_free(void *ptr, const char *caller_ident);
int  channel_get_llid_with_cidx(int cidx);
void lio_clean_all_llid(void);
void nonblock_fd(int fd);
void nodelay_fd(int fd);

unsigned long channel_get_tx_queue_len(int llid);

void doors_tx_switch_val_c2c(int llid, int len, char *buf);

int msg_mngt_get_tx_queue_len(int llid);
void msg_relay_flow_ctrl(int rx_llid, int tx_llid, int *paused);
int msg_tx_queue_high(int llid);
int msg_tx_queue_low(int llid);

char *get_cloonix_name(void);
/* ctrl_link.c: the control link of an cloonix-lan helper to the main server. */
#define CTRL_LINK_GRACE_MS 5000
void ctrl_link_who(char *label);
void ctrl_link_init(char *net, char *kind, char *name, int type_hop,
                    char *ctrl_path);
void ctrl_link_add_path(char *path);
void ctrl_link_pid_req(int llid, int tid, char *name, int num);
void ctrl_link_stop(void);
int  ctrl_link_llid(void);
#endif


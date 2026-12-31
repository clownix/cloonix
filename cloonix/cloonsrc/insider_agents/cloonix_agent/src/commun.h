/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <sys/select.h>

#define MAX_ASCII_LEN 200
#define VIRTIOPORT "/dev/virtio-ports/net.cloon.0"
#define VIRTIOPORT_NAME "net.cloon.0"
#define BOXSOCK           "/cloonixmnt/mountbear/sock"
#define UNIX_CXP_SOCK      "/cloonixmnt/tmp/unix_cloonix_cxp_sock"

/* One open byte pipe: the llid the host knows it by, and the socket to the
   exec server that it is joined to. */
typedef struct t_pipe_ctx
{
  int dido_llid;
  int fd;
  /* the host said xoff: the pipe is not read */
  int host_xoff;
  /* the host was told xoff: too much queued for the exec server */
  int told_xoff;
  struct t_pipe_ctx *prev;
  struct t_pipe_ctx *next;
} t_pipe_ctx;

void agent_init(void);
void agent_purge(int fd);
void agent_run(int fd);
void send_to_virtio(int dido_llid, int vwifi_base, int vwifi_cid,
                    int type, int val, int len, char *msg);
int virtio_tx_high(void);
char *scan_numbers(char *txt, const char *fmt, unsigned int *out);
void virtio_tx_stats(unsigned long *writes, unsigned long *bytes);

void action_rx_virtio(int dido_llid, int vwifi_base, int vwifi_cid,
                      int type, int val, int len, char *rx);
void action_heartbeat(int cur_sec);
void action_init(void);

void action_prepare_fd_set(fd_set *infd, fd_set *outfd, int virtio_full);
void action_events(fd_set *infd);
int  action_get_biggest_fd(void);


/* none yet, told: the host may still believe the agent before this one */
void bt_start(void);
void wifi_start(void);
void bt_rx_host_ctrl(int val, int len, char *rx);
void bt_rx_host_frame(int len, char *rx);
void bt_events(fd_set *infd);
int  bt_get_fd(void);
void wifi_rx_host_ctrl(int val, int len, char *rx);
void wifi_rx_host_frame(int len, char *rx);
void wifi_events(fd_set *infd);
void wifi_beat(void);
void wifi_flush(void);
/* a flow on the radios: 1, looked at again before a sleep; 2, and what it
   gave waits for more */
int  wifi_looks(void);
int  wifi_get_fd(void);
/* under the name cloonix-cxp-srv: the shells, the commands and the files */
int  cxp_srv(int argc, char **argv);
/* dhcp <itf>: an address asked to the lan, said on stdout */
int  dhcp(char *itf);
/* in a cnt only */
int  small_ip(char **argv);

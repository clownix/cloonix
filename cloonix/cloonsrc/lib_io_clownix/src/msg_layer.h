/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
typedef struct t_data_chunk
  {
  struct t_data_chunk *next;
  char *chunk;
  int len;
  int len_done;
  } t_data_chunk;
typedef struct t_data_channel
  {
  /* what came, not yet given */
  char *rx;
  int rx_len;
  t_data_chunk *tx;
  t_data_chunk *last_tx;
  int llid;
  int fd;
  int  decoding_state;
  int is_stream;
  unsigned long tot_txq_size;
  t_fd_connect server_connect_callback;
  t_fd_error error_callback;
  t_msg_rx_cb rx_callback;
  } t_data_channel;

enum
{
  rx_type_watch = 421,
  rx_type_proxy_traf_tcp_start,
  rx_type_proxy_traf_unix_start,
  rx_type_proxy_sig_start,
  rx_type_listen,
  rx_type_ascii_start,
  rx_type_doorways,
} ;

t_data_channel *get_dchan(int cidx);
int new_rx_to_process(t_data_channel *dchan, int len, char *new_rx);
int tx_try_send(t_data_channel *dchan, int cidx, int *correct_send,
                t_fd_error cb);
int tx_fd_is_stream(int fd);
void err_dchan_cb(int llid, int err, int from);
void rx_delete(t_data_channel *dchan);
/* buf, of clownix_malloc, sent after what is queued, then freed */
void tx_queue(t_data_channel *dchan, int len, char *buf);
void tx_delete(t_data_channel *dchan);
int get_tot_txq_size(int cidx);

/* the messages of proxymous */
#define PROXY_HEADER_LEN 4
#define MAX_TOT_LEN_PROXY 2000

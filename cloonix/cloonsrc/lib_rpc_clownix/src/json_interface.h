/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef JSON_INTERFACE_H
#define JSON_INTERFACE_H

#define MAX_CLOWNIX_BOUND_LEN  64

void doors_io_basic_json_init(t_llid_tx llid_tx);
int  doors_io_basic_decoder(int llid, int len, char *buf);
int  doors_io_c2c_peer_decoder(int llid, int len, char *buf);
void doors_io_basic_tx_set(t_llid_tx llid_tx);

#endif

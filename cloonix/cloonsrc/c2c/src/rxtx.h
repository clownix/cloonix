/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void rxtx_tx_enqueue(int len, uint8_t *buf);
void rxtx_tx_flush(void);
void rxtx_mac_mangle(uint8_t *mac);
void rxtx_tap_open(char *netns, char *tap);
void rxtx_start(void);

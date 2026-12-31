/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
void packet_arp_mangle(int udp2tap, int len, uint8_t *data);
void set_arp_mangle_mac_hwaddr(uint8_t *mac);

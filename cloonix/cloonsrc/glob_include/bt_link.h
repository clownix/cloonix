/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The link doorways <-> a Bluetooth air, cloonix-bt-air: the seqpacket
   <root>/a2b/b<air>, one connection a kvm; a message: its type, then its
   payload; the first, BT_LINK_JOIN, names the kvm. */
#ifndef BT_LINK_H
#define BT_LINK_H

#define BT_LINK_SOCK "%s/" A2B_DIR "/b%s"
/* doorways to the air: the name of the kvm, its nul */
#define BT_LINK_JOIN 1
/* an H4 packet of the controller of the kvm, either way */
#define BT_LINK_H4 2
/* the type byte and an H4 packet of an LE controller */
#define BT_LINK_MAX 1024

#endif

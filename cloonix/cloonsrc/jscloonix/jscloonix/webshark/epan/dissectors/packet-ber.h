/* packet-ber.h
 * Helpers for ASN.1/BER dissection
 * Ronnie Sahlberg (C) 2004
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __PACKET_BER_H__
#define __PACKET_BER_H__

#include <epan/proto.h>
#include <epan/to_str.h>

/* value for value and size constraints */
#ifndef NO_BOUND
#define NO_BOUND -1
#endif

/* To be removed when the transition to the "New" type is complete */


/* UNIVERSAL 14-15
 * Reserved for future editions of this
 * Recommendation | International Standard
 */
/* UNIVERSAL 18-22 Character string types */
/* UNIVERSAL 23-24 Time types */
/* UNIVERSAL 25-30 Character string types */
/* UNIVERSAL 31- ...
 * Reserved for addenda to this Recommendation | International Standard
 */


/* To be removed when the transition to the "New" type is complete */


#endif  /* __PACKET_BER_H__ */


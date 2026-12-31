/** @file
 *
 * AF_ values on various OSes; they're used in some network protocols, as
 * well as in BSD DLT_NULL and DLT_LOOP headers.
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 *
 * This file created and by Mike Hall <mlh@io.com>
 * Copyright 1998
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __AFTYPES_H__
#define __AFTYPES_H__

#include <epan/value_string.h>


/* Pretty much everybody uses the same value for AF_INET. */

/* BSD AF_ values. */

/* Linux AF_ values. */
#define LINUX_AF_INET		 2


/* Solaris AF_ values. */

/* Winsock AF_ values. */


#endif /* aftypes.h */

/* ws_log_defs.h
 * log domain definitions
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WS_LOG_DOMAINS_H__
#define __WS_LOG_DOMAINS_H__

/*
 * Which log domain to use is a matter of policy. Any string is valid.
 * There are no hard rules but using a pre-defined log domain is a good
 * rule of thumb (there is no pre-defined domain below for dissectors
 * though).
 */

/* Main execution domain (wireshark, tshark, etc) */

/* Capture domain (except for capture child, see below) */

/* Capture child domain (the capture child might also contain
 * file domain messages!) */


#define LOG_DOMAIN_EPAN       "Epan"

#define LOG_DOMAIN_DFILTER    "DFilter"

#define LOG_DOMAIN_WSUTIL     "WSUtil"


#endif /* __WS_LOG_DOMAINS_H__ */

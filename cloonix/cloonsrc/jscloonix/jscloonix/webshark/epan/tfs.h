/* tfs.h
 * true_false strings
 * Copyright 2007, Jaap Keuter <jaap.keuter@xs4all.nl>
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __TFS_H__
#define __TFS_H__

#include <stdbool.h>


typedef struct true_false_string {
    const char *true_string;   /**< The string presented when true  */
    const char *false_string;  /**< The string presented when false */
} true_false_string;

const char *tfs_get_string(bool value, const true_false_string *tfs);


extern const true_false_string tfs_yes_no;
extern const true_false_string tfs_no_yes;
extern const true_false_string tfs_set_notset;
extern const true_false_string tfs_enabled_disabled;
extern const true_false_string tfs_on_off;
extern const true_false_string tfs_present_absent;
extern const true_false_string tfs_present_not_present;
extern const true_false_string tfs_active_inactive;
extern const true_false_string tfs_capable_not_capable;
extern const true_false_string tfs_supported_not_supported;
extern const true_false_string tfs_not_supported_supported;
extern const true_false_string tfs_used_notused;
extern const true_false_string tfs_not_allowed_allowed;
extern const true_false_string tfs_valid_invalid;
extern const true_false_string tfs_inuse_not_inuse;
extern const true_false_string tfs_critical_not_critical;
extern const true_false_string tfs_response_request;
extern const true_false_string tfs_defined_not_defined;
extern const true_false_string tfs_server_client;
extern const true_false_string tfs_preferred_no_preference;
extern const true_false_string tfs_down_up;
extern const true_false_string tfs_external_internal;


#endif /* __TFS_H__ */


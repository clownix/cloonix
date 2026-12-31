/* column-info.h
 * Definitions for internal column structures and routines
 *
 * For internal Wireshark use only. Don't include this header in dissectors!
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __COLUMN_INFO_H__
#define __COLUMN_INFO_H__

#include <epan/column-utils.h>


/** @file
 * Column info.
 */

typedef struct _proto_node proto_tree;


/** Individual column info */
typedef struct {
  int                 col_fmt;              /**< Format of column */
  bool               *fmt_matx;             /**< Specifies which formats apply to a column */
  char               *col_title;            /**< Column titles */
  const char         *col_data;             /**< Column data */
  char               *col_buf;              /**< Buffer into which to copy data for column */
  int                 col_fence;            /**< Stuff in column buffer before this index is immutable */
  bool                writable;             /**< writable or not */
  int                 hf_id;
} col_item_t;

/** Column info */
struct epan_column_info {
  const struct epan_session *epan;
  int                 num_cols;             /**< Number of columns */
  col_item_t         *columns;              /**< All column data */
  int                *col_first;            /**< First column number with a given format */
  int                *col_last;             /**< Last column number with a given format */
  bool                writable;             /**< writable or not @todo Are we still writing to the columns? */
};

/** Allocate all the data structures for constructing column data, given
 * the number of columns.
 */
 void col_setup(column_info *cinfo, const int num_cols);


/** Initialize the data structures for constructing column data.
 */
extern void col_init(column_info *cinfo, const struct epan_session *epan);

/** Fill in all columns of the given packet which are based on values from frame_data.
 */
 void col_fill_in_frame_data(const frame_data *fd, column_info *cinfo, const int col);

/** Fill in all (non-custom) columns of the given packet.
 */
 void col_fill_in(packet_info *pinfo, const bool fill_fd_colums);


bool col_based_on_frame_data(column_info *cinfo, const int col);

void
col_register_protocol(void);

extern
void col_dissect(tvbuff_t *tvb, packet_info *pinfo, proto_tree *tree);


#endif /* __COLUMN_INFO_H__ */

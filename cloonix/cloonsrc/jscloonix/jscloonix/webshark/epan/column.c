/* column.c
 * Routines for handling column preferences
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <epan/dfilter/dfilter.h>
#include <epan/column.h>
#include <epan/column-info.h>
#include <epan/packet.h>
#include <wsutil/ws_assert.h>


void get_column_format_matches(bool *fmt_list, const int format) {

  /* Get the obvious: the format itself */
  if ((format >= 0) && (format < NUM_COL_FMTS))
    fmt_list[format] = true;

  /* Get any formats lower down on the chain */
  switch (format) {
    case COL_DEF_SRC:
      fmt_list[COL_RES_DL_SRC] = true;
      fmt_list[COL_RES_NET_SRC] = true;
      break;
    case COL_DEF_DST:
      fmt_list[COL_RES_DL_DST] = true;
      fmt_list[COL_RES_NET_DST] = true;
      break;
    default:
      break;
  }
}

/* the columns of the packet list */
static const struct {
  const char *title;
  int fmt;
  const char *desc;
  const char *abbrev;
} cols[] = {
  { "No.", COL_NUMBER, "Number", "_ws.col.number" },
  { "Time", COL_CLS_TIME, "Time (format as specified)", "_ws.col.cls_time" },
  { "Source", COL_DEF_SRC, "Source address", "_ws.col.def_src" },
  { "Destination", COL_DEF_DST, "Destination address", "_ws.col.def_dst" },
  { "Protocol", COL_PROTOCOL, "Protocol", "_ws.col.protocol" },
  { "Length", COL_PACKET_LENGTH, "Packet length (bytes)",
    "_ws.col.packet_length" },
  { "Info", COL_INFO, "Information", "_ws.col.info" }
};

const char*
get_column_text(column_info *cinfo, const int col)
{
  ws_assert(cinfo);
  ws_assert(col < cinfo->num_cols);

  return cinfo->columns[col].col_data;
}

void
col_finalize(column_info *cinfo)
{
  int i;
  col_item_t* col_item;

  for (i = 0; i < cinfo->num_cols; i++) {
    col_item = &cinfo->columns[i];

    col_item->fmt_matx = g_new0(bool, NUM_COL_FMTS);
    get_column_format_matches(col_item->fmt_matx, col_item->col_fmt);
    col_item->col_data = NULL;

    col_item->col_buf = g_new(char, (col_item->col_fmt == COL_INFO) ? COL_MAX_INFO_LEN : COL_MAX_LEN);
  }


  for (i = 0; i < cinfo->num_cols; i++) {
    int j;

    for (j = 0; j < NUM_COL_FMTS; j++) {
      if (!cinfo->columns[i].fmt_matx[j])
          continue;

      if (cinfo->col_first[j] == -1)
        cinfo->col_first[j] = i;

      cinfo->col_last[j] = i;
    }
  }
}

void
build_column_format_array(column_info *cinfo)
{
  int i;
  col_item_t* col_item;

  col_setup(cinfo, array_length(cols));

  for (i = 0; i < cinfo->num_cols; i++) {
    col_item = &cinfo->columns[i];
    col_item->col_fmt = cols[i].fmt;
    col_item->col_title = g_strdup(cols[i].title);
    col_item->hf_id = proto_registrar_get_id_byname(cols[i].abbrev);
    col_item->col_fence = 0;
  }

  col_finalize(cinfo);
}

void
column_register_fields(void)
{
  static int ids[array_length(cols)];
  static hf_register_info hf[array_length(cols)];

  for (unsigned i = 0; i < array_length(cols); i++)
    hf[i] = (hf_register_info) { &ids[i],
      { cols[i].desc, cols[i].abbrev, FT_STRING, BASE_NONE, NULL, 0, NULL, HFILL } };
  proto_register_field_array(proto_get_id_by_filter_name("_ws.col"), hf, array_length(cols));
}

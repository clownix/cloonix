/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Wire values shared with other builds; since 76 never break: retire as
 * <name>_reserved_N, add before _max, fields at the end (debug/check_wire.sh). */
#ifndef GLOB_WIRE_H
#define GLOB_WIRE_H

/* Sent in the leg request. Bump VERSION on additions; move MIN only on a deliberate break. */
/* 78: nat_add carries a ports field; empty from an older client. */
/* 79: cnt_cnf, the cap of a running container; images_req/resp, bulk. */
/* 80: sat_add, sat_cnf; the sat array of the topology. */
/* 81: lte_add, lte_cnf; the lte array of the topology. */
/* 82: map_cnf. */
/* 83: header_val_gps_from, the fix a guest gives the map. */
/* 84: link_cnf, the cable of an eth cut or mended; link_down of an eth. */
/* 85: nr of lte_add and of an lte of the topology, the item an nr. */
/* 86: gnbs of lte_add and of an lte of the topology, its en-gnbs. */
/* 87: bt_add, the bt array of the topology, the bt of a kvm; bt_frame and
   bt_ctrl, the controller of a kvm on a Bluetooth air. */
#define CLOONIX_WIRE_VERSION     87
#define CLOONIX_WIRE_VERSION_MIN 76
#define CLOONIX_WIRE_VERSION_FMT " wire=%d"

enum{
  doors_type_min = 100,

  doors_type_listen_server,
  doors_type_server,

  doors_type_high_prio_begin,
  doors_type_switch,
  doors_type_high_prio_end,

  doors_type_low_prio_begin,
  doors_type_dbssh,
  doors_type_openssh,  /* retired: kept for the numbering, answered link_ko */
  doors_type_vnc,      /* retired: the canvas reaches vnc through the gui server */
  doors_type_low_prio_end,

  doors_type_max,
};

enum{
  doors_val_min = 200,
  doors_val_c2c,
  doors_val_none,
  doors_val_sig,
  doors_val_init_link,
  doors_val_link_ok,
  doors_val_link_ko,
  doors_val_max,
};

/* The end of the first frame of a client on the unix socket of the net, signed
   as ever: it takes frames with no signature, zeros in its place, and sends
   them so once it got one. Nobody else writes in that connection. */
#define DOORS_UNSIGNED "\0unsigned"

enum{
  header_type_traffic = 999,
  header_type_vwifi_cli, /* retired */
  header_type_vwifi_spy, /* retired */
  header_type_vwifi_ctr, /* retired */
  header_type_ctrl,
  header_type_ctrl_agent,
  header_type_stats,     /* retired: sysinfo is no longer asked of an agent */
  /* the radios of a kvm: freq, rate, index, 802.11 frame; on, ko, off */
  header_type_wifi_frame,
  header_type_wifi_ctrl,
  /* agent to host: one KERR line of the guest, for the syslog of the net */
  header_type_kerr,
  /* the controller of a kvm on a Bluetooth air: an H4 packet either way;
     bt_on, bt_ko, bt_off */
  header_type_bt_frame,
  header_type_bt_ctrl,

};

enum{
  header_val_none = 777,
  header_val_vwifi_syn_ok, /* retired */
  header_val_vwifi_syn_ko, /* retired */
  header_val_vwifi_trf_ok, /* retired */
  header_val_vwifi_trf_ko, /* retired */
  header_val_vwifi_bad_ko, /* retired */
  header_val_add_dido_llid,
  header_val_del_dido_llid,
  header_val_ping,
  header_val_ack,
  header_val_reboot,     /* retired */
  header_val_halt,       /* retired */
  header_val_sysinfo,    /* retired */
  header_val_sysinfo_df, /* retired */
  /* appended, never inserted */
  header_val_clip_set,   /* retired */
  header_val_clip_get,   /* retired */
  header_val_clip_txt,   /* retired */
  header_val_wifi_on,
  header_val_wifi_ko,
  header_val_wifi_off,
  /* host to agent: the addresses on the air of a radio, its index then
   6 bytes each, for the acks the agent gives */
  header_val_wifi_peers,
  /* ctrl_agent: the sender has too much queued, the peer waits for xon */
  header_val_xoff,
  header_val_xon,
  /* host to agent: nmea sentences, a space between two, AGENT_GPS_PORT;
     the ads-b squitters among them, *<hex>;, AGENT_ADSB_PORT */
  header_val_gps,
  /* agent to host: the last RMC and GGA of AGENT_GPS_FROM_PORT, a space
     between two */
  header_val_gps_from,
  /* bt_ctrl: the host asks bt_on, the agent answers bt_on or bt_ko and its
     reason, bt_off when it has no controller; the host asks bt_off */
  header_val_bt_on,
  header_val_bt_ko,
  header_val_bt_off,

};

#endif

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* suid-power side, air_proc.c: the medium is asked, never run here */
char *vwifi_why_no_radio(void);
int vwifi_radios_create(char *cnt, int vm_id, char *nspacebox, int nb,
                        uint8_t *mac_vwif);
int vwifi_radios_delete(char *name);
void vwifi_air_msg(int llid, int tid, char *line);
void vwifi_init(void);
void vwifi_after_suidroot_init(void);
/* vwifi.c too, called by suid-power: a radio the medium made, moved from the
   namespace of the net into nspacebox as wlan<idx> */
int vwifi_radio_move(int wiphy, char *nspacebox, int idx);

/* the medium process, vwifi.c */
void medium_main(int fd_sync, int fd_async);

/* the pipes between the two: one line a message */
#define AIR_LINE_BUF 4096
int  air_lines(int fd, char *buf, int *len, void (*cb)(char *line));
void air_line_send(int fd, const char *fmt, ...)
     __attribute__((format(printf, 2, 3)));

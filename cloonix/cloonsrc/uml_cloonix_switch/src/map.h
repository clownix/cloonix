/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
int map_is_air(char *name);
int map_cnf(int llid, int tid, char *name, char *cmd, char *why);
void map_air_resp(char *line);
void map_gps_from(char *name, char *nmea);
int map_lte_is_at(char *cmd);
int map_lte_cnf(int llid, int tid, char *lte, char *cmd, char *why);
void map_lte_hand(char *lte, char *cmd);
void map_lte_resp(char *lte, int id, int ok, char *txt);
void map_forget_absent(void);
int map_commands(char lines[][MAX_PATH_LEN], int max);
void map_bt_kvm_up(char *name);
void map_bt_gone(char *air);
void map_bt_kvms(char *air, char *out, int len);
void map_del_all(void);
void map_init(void);

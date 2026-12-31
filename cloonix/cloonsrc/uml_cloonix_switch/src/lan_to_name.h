/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
enum {
  item_cnt=7,
  item_kvm,
  item_tap,
  item_phya,
  item_phym,
  item_nat,
  item_a2b,
  item_c2c,
};
/* item_name item_num: who joins or leaves, for the history of the lan */
int  lan_add_name(char *name, char *item_name, int item_num);
void lan_del_name(char *name, char *item_name, int item_num);
int  lan_get_with_name(char *name);
void lan_stp_set(char *name, int val);
int  lan_stp_names(char names[][MAX_NAME_LEN], int max);
void lan_history_dump(char *name);
void lan_init(void);


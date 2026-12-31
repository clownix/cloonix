/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The start of an a2b, a c2c, a nat or a snf: root there, its arguments not trusted,
   the net, its work directory, the name of the item, the rest its own. */
typedef struct t_flow_item
{
  char *net, *root, *name;
  char netns[MAX_PATH_LEN], ctrl[MAX_PATH_LEN], stat[MAX_PATH_LEN];
} t_flow_item;
/* nb arguments, the second a path, the others names; dir: where its kind has
   its control socket and its counters in the work directory */
void flow_item_args(t_flow_item *it, int argc, char **argv, int nb,
                    const char *dir);

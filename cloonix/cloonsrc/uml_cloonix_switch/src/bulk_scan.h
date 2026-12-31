/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#define BULK_LIST (MAX_BULK_FILES-1)
#define BULK_NOTES 16
#define BULK_TRACE 0
#define BULK_WARNING 1
#define BULK_ERROR 2

typedef struct t_bulk_scan
{
  int nb_qcow2;
  int nb_cnt;
  int nb_images;
  int full_qcow2;
  int full_cnt;
  int full_images;
  t_slowperiodic qcow2[BULK_LIST];
  t_slowperiodic cnt[BULK_LIST];
  t_image_item images[BULK_LIST];
  /* the owner of each image, -1 unreadable: its name is given by the loop */
  long owner_uid[BULK_LIST];
  t_slowperiodic scratch[BULK_LIST];
  int nb_notes;
  int note_level[BULK_NOTES];
  char notes[BULK_NOTES][MAX_PATH_LEN];
} t_bulk_scan;

/* Syscalls and string work only: no lock of libc is ever held, so a clone
   of the loop inherits none. */
void bulk_scan(t_bulk_scan *s, char *bulk, char *bulk_host);
/* count(), the fds of the process, less those a walk held meanwhile; -1
   when walks kept opening and closing */
int bulk_scan_fds_less(int (*count)(void));

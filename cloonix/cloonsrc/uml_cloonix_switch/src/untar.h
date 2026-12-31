/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A root file-system, tar or tar.gz, in the empty directory dir: the modes and
   the dates kept, the owner is who runs, nothing under dev/. -1: the reason
   in said; 0: a warning may be in it. */
int untar(char *targz, char *dir, char *said, int len);

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What the selftests of a sat, an lte and the air of a bt share, in the
   programs of selftest.mk only: their checks, and what stands before
   radio_item.c and item_warn.c: a frame to a side goes to g_item_tx_hook,
   a bounded warning is kept, the capture goes into a file. */
#ifndef RADIO_CHECK_H
#define RADIO_CHECK_H

extern int g_fail;
extern int g_checks;

#define CHECK(c, ...) do { g_checks += 1; if (!(c)) { g_fail += 1; \
  printf("FAILED %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); \
  printf("\n"); } } while (0)

/* a test fails on a warning or a KERR none of its checks took */
#define RUN(t) do { t(); g_fail += warn_left(#t) + kerr_left(#t); } while (0)

/* its name selftest, its KERR in a socket of its own, each to be taken by
   the check that caused it, the TRACE lines skipped */
void selftest_start(void);
int selftest_end(void);
/* at each ms with the recorder told: within the 10 lines a socket keeps on
   a host without systemd */
void kerr_read(void);

extern void (*g_item_tx_hook)(int side, uint8_t *d, int len);
/* the capture into path until sky_off */
void sky_file(const char *path);
/* the number of warnings, of KERR lines holding part, taken */
int warn_taken(const char *part);
int kerr_taken(const char *part);
/* those no check took, printed then forgotten */
int warn_left(const char *test);
int kerr_left(const char *test);
/* the warning as the item logs it */
void __real_warn_bound(const char *what, int who);
#endif

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What a sat, an lte and the air of a bt do alike around their engine: their
   process, their taps, the lines of the server, their capture, their queues.
   lte/src and bt_air/src take it from here. */
#ifndef RADIO_ITEM_H
#define RADIO_ITEM_H
#include <stdint.h>
#include "item_warn.h"
#include "points.h"

typedef struct t_radio_item
{
  /* in its lines of the server */
  const char *word;
  int tap_buf;
  uint32_t (*linktype)(void);
  /* its clock, microseconds */
  uint64_t (*now)(void);
  int (*cnf)(char *line, char *why, int len);
  int (*show)(char *out, int len);
  /* those of taps, NULL for the others: show events, a frame, the beat, its
     line of <name>.stats, words and numbers */
  int (*events)(char *out, int len);
  void (*rx)(int side, uint8_t *d, int len);
  void (*tick)(void);
  void (*counts)(char *buf, int len);
  /* that of a socket of its own: it is opened */
  void (*listen)(char *path);
  /* a side of item_gate, put on a lan */
  void (*plugged)(int side);
} t_radio_item;
/* that of the program */
extern const t_radio_item g_radio_item;

/* argv: net root name, then a vhost per tap: the names checked, the taps
   opened; then its engine is made ready; then the loop, path the file or
   the socket it leaves for the others, removed at its end */
void item_open(char **argv, int nb_tap);
/* the side of a gateway, which tells its lan its address */
void item_gate(int side);
void item_serve(const char *path);
char *item_path(const char *fmt);
/* a frame to a side */
void item_tx(int side, uint8_t *d, int len);
/* a line of the server, its answer in resp; -1 one it does not know */
#define ITEM_RESP_LEN 49000
int item_diag(char *line, char *resp, int len);

/* the capture: its socket opened, 0, or why; the records kept until the
   flush */
int sky_on(char *path, char *why, int len);
void sky_off(void);
int sky_is_on(void);
int sky_takes(void);
void sky_put(uint8_t *h, int hlen, uint8_t *d, int dlen);
void sky_flush(void);
/* dB in hundredths, 0x8000 when not known */
int centi(double db);

/* a refusal: its text in why; -1 */
int ko(char *why, int len, const char *fmt, ...)
  __attribute__((format(printf, 3, 4)));

/* zeroed, made longer, a text again: never NULL, a KOUT */
void *item_alloc(size_t len);
void *item_more(void *p, size_t len);
char *item_dup(const char *text);

double lin(double db);
double db_of(double l);

/* a frame or an sdu waiting; src dst qos of a sat, t of an lte */
typedef struct t_pk
{
  struct t_pk *next;
  int len;
  int src;
  int dst;
  int qos;
  uint64_t t;
  uint8_t d[];
} t_pk;

typedef struct t_pq
{
  t_pk *head;
  t_pk *tail;
  int nb;
  int max;
  uint64_t bytes;
  uint64_t arrived_bits;
  uint64_t drops;
} t_pq;

t_pk *pk_new(uint8_t *d, int len);
/* -1 when full, the packet not taken */
int pq_put(t_pq *q, t_pk *pk);
t_pk *pq_get(t_pq *q);
void pq_flush(t_pq *q);

/* a hop: release in arrival order, never before its time; what it holds
   begins as a t_due */
#define DQ_MAX 200000
typedef struct t_due
{
  struct t_due *next;
  uint64_t due;
} t_due;

typedef struct t_dq
{
  t_due *head;
  t_due *tail;
  int nb;
  uint64_t last;
} t_dq;

int dq_put(t_dq *q, void *e, uint64_t due);
void *dq_due(t_dq *q, uint64_t now);
#endif

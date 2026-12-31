/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "profile.h"

/* A profile: per key, points of time and value played in a loop; linear
   between two points, a step where two share a time. */

#define PK_DELAY 0
#define PK_RATE  1
#define PK_LOSS  2
#define PK_GAIN  3
#define PK_NB    4
#define MAX_PROFILE_SEC 604800

typedef struct t_point
{
  uint64_t usec;
  int64_t val;
} t_point;

typedef struct t_profile
{
  int on;
  uint64_t epoch;
  uint64_t period;
  int64_t esno;
  int64_t symrate;
  int64_t rate_max;
  int nb[PK_NB];
  int cur[PK_NB];
  t_point *pt[PK_NB];
} t_profile;

/* delay in usec, rate in bytes/s, loss in 1/10000, gain in 1/100 dB */
static const struct
{
  char *key;
  double lo, hi, scale;
  char *unit;
} g_key[PK_NB] = {
  { "delay",       0,    60000, 1000, "ms" },
  { "rate",        0, 10000000, 1000, "kB/s" },
  { "loss",        0,    10000,    1, "in 1/10000" },
  { "gain",     -100,      100,  100, "dB" },
};

/* DVB-S2, EN 302 307 table 13: ideal Es/N0 in 1/100 dB, bits per symbol
   in millionths, QPSK 1/4 to 32APSK 9/10 */
static const struct { int64_t cdb; int64_t ueff; } g_modcod[] = {
  { -235,  490243 }, { -124,  656448 }, {  -30,  789412 }, {  100,  988858 },
  {  223, 1188304 }, {  310, 1322253 }, {  403, 1487473 }, {  468, 1587196 },
  {  518, 1654663 }, {  620, 1766451 }, {  642, 1788612 },
  {  550, 1779991 }, {  662, 1980636 }, {  791, 2228124 }, {  935, 2478562 },
  { 1069, 2646012 }, { 1098, 2679207 },
  {  897, 2637201 }, { 1021, 2966728 }, { 1103, 3165623 }, { 1161, 3300184 },
  { 1289, 3523143 }, { 1313, 3567342 },
  { 1273, 3703295 }, { 1364, 3951571 }, { 1428, 4119540 }, { 1569, 4397854 },
  { 1605, 4453027 },
};

static t_profile g_prof[2];

/* bytes/s of the best modcod at an Es/N0, 0 under the lowest */
static int64_t acm_rate(int64_t symrate, int64_t cdb)
{
  int i;
  int64_t ueff = 0;
  for (i = 0; i < (int) (sizeof(g_modcod) / sizeof(g_modcod[0])); i++)
    if ((g_modcod[i].cdb <= cdb) && (g_modcod[i].ueff > ueff))
      ueff = g_modcod[i].ueff;
  return (symrate * ueff) / 8000000;
}

static int number(char *s, double lo, double hi, double *d)
{
  char *end;
  if (!s[0])
    return -1;
  *d = strtod(s, &end);
  if ((*end) || (*d != *d) || (*d < lo) || (*d > hi))
    return -1;
  return 0;
}

static int key_rank(char *key)
{
  int i;
  for (i = 0; i < PK_NB; i++)
    if (!strcmp(key, g_key[i].key))
      return i;
  return -1;
}

static void free_points(t_point *pt[PK_NB])
{
  int i;
  for (i = 0; i < PK_NB; i++)
    {
    free(pt[i]);
    pt[i] = NULL;
    }
}

/* esno= or symrate= of a line with no time */
static int setting(t_profile *p, int ln, char *tok, int *seen,
                   char *err, int len)
{
  char *val = strchr(tok, '=');
  double d;
  *val++ = 0;
  if (key_rank(tok) >= 0)
    snprintf(err, len, "line %d: %s= needs a time in seconds before it",
             ln, tok);
  else if (!strcmp(tok, "esno"))
    {
    if (seen[0]++)
      snprintf(err, len, "line %d: esno= given a second time", ln);
    else if (number(val, -20, 40, &d))
      snprintf(err, len, "line %d: esno=%s, -20 to 40 dB", ln, val);
    else
      {
      p->esno = (int64_t) (d * 100 + ((d < 0) ? -0.5 : 0.5));
      return 0;
      }
    }
  else if (!strcmp(tok, "symrate"))
    {
    if (seen[1]++)
      snprintf(err, len, "line %d: symrate= given a second time", ln);
    else if (number(val, 1, 10000000, &d))
      snprintf(err, len, "line %d: symrate=%s, 1 to 10000000 kbaud", ln, val);
    else
      {
      p->symrate = (int64_t) (d * 1000);
      return 0;
      }
    }
  else
    snprintf(err, len, "line %d: %s= is not a key of a profile, one of "
             "delay rate loss gain esno symrate", ln, tok);
  return -1;
}

/* a point: key=value after its time */
static int point(t_profile *p, int ln, uint64_t usec, char *tok, int *done,
                 char *err, int len)
{
  char *val = strchr(tok, '=');
  double d;
  int k;
  if (!val)
    {
    snprintf(err, len, "line %d: '%s', key=value expected", ln, tok);
    return -1;
    }
  *val++ = 0;
  k = key_rank(tok);
  if (k < 0)
    {
    if (!strcmp(tok, "esno") || !strcmp(tok, "symrate"))
      snprintf(err, len, "line %d: %s= goes on a line of its own, with no "
               "time", ln, tok);
    else
      snprintf(err, len, "line %d: %s= is not a key of a profile, one of "
               "delay rate loss gain esno symrate", ln, tok);
    return -1;
    }
  if (done[k]++)
    {
    snprintf(err, len, "line %d: %s= twice", ln, tok);
    return -1;
    }
  if (number(val, g_key[k].lo, g_key[k].hi, &d))
    {
    snprintf(err, len, "line %d: %s=%s, %g to %g %s", ln, tok, val,
             g_key[k].lo, g_key[k].hi, g_key[k].unit);
    return -1;
    }
  p->pt[k][p->nb[k]].usec = usec;
  p->pt[k][p->nb[k]].val = (int64_t) (d * g_key[k].scale +
                                      (d < 0 ? -0.5 : 0.5));
  p->nb[k] += 1;
  return 0;
}

/* one line, its comment already cut */
static int parse_line(t_profile *p, int ln, char *line, uint64_t *last,
                      int *nb_lines, int *seen, char *err, int len)
{
  char *save = NULL, *tok;
  int done[PK_NB] = { 0 }, nb = 0;
  double sec;
  uint64_t usec;
  tok = strtok_r(line, " \t\r", &save);
  if (!tok)
    return 0;
  if (strchr(tok, '='))
    {
    for (; tok; tok = strtok_r(NULL, " \t\r", &save))
      {
      if (!strchr(tok, '='))
        {
        snprintf(err, len, "line %d: '%s', key=value expected", ln, tok);
        return -1;
        }
      if (setting(p, ln, tok, seen, err, len))
        return -1;
      }
    return 0;
    }
  if (number(tok, 0, MAX_PROFILE_SEC, &sec))
    {
    snprintf(err, len, "line %d: '%s', a time from 0 to %d s or a "
             "key=value expected", ln, tok, MAX_PROFILE_SEC);
    return -1;
    }
  usec = (uint64_t) (sec * 1000000 + 0.5);
  if ((*nb_lines) && (usec < *last))
    {
    snprintf(err, len, "line %d: %s s is before the %g s of an earlier line",
             ln, tok, (double) (*last) / 1000000);
    return -1;
    }
  while ((tok = strtok_r(NULL, " \t\r", &save)) != NULL)
    {
    if (point(p, ln, usec, tok, done, err, len))
      return -1;
    nb += 1;
    }
  if (!nb)
    {
    snprintf(err, len, "line %d: a time with nothing to set", ln);
    return -1;
    }
  *last = usec;
  *nb_lines += 1;
  return 0;
}

static int check_whole(t_profile *p, uint64_t last, int nb_lines,
                       char *err, int len)
{
  int i;
  if (!nb_lines)
    snprintf(err, len, "no line with a time, nothing to play");
  else if (!last)
    snprintf(err, len, "the last time is the length of the loop, it "
             "cannot be 0");
  else if (p->nb[PK_RATE] && p->nb[PK_GAIN])
    snprintf(err, len, "rate= and gain= both give the rate, one of the two");
  else if (p->nb[PK_GAIN] && ((!p->symrate) || (p->esno == INT64_MIN)))
    snprintf(err, len, "gain= needs esno= and symrate=, on lines with no "
             "time");
  else
    {
    p->period = last;
    p->rate_max = -1;
    for (i = 0; i < p->nb[PK_RATE]; i++)
      if (p->pt[PK_RATE][i].val > p->rate_max)
        p->rate_max = p->pt[PK_RATE][i].val;
    for (i = 0; i < p->nb[PK_GAIN]; i++)
      if (acm_rate(p->symrate, p->esno + p->pt[PK_GAIN][i].val) > p->rate_max)
        p->rate_max = acm_rate(p->symrate, p->esno + p->pt[PK_GAIN][i].val);
    return 0;
    }
  return -1;
}

/* 0 and the profile of dir in place, or -1 and why in err, the one in
   place kept */
int profile_set(int dir, uint64_t epoch, char *text, char *err, int len)
{
  t_profile p;
  char *line = text, *end, *hash;
  int i, ln = 0, nb_lines = 0, seen[2] = { 0, 0 }, max = 1;
  uint64_t last = 0;
  memset(&p, 0, sizeof(t_profile));
  p.esno = INT64_MIN;
  if ((dir != 0) && (dir != 1))
    {
    snprintf(err, len, "direction %d, 0 or 1 expected", dir);
    return -1;
    }
  for (end = text; *end; end++)
    if (*end == '\n')
      max += 1;
  for (i = 0; i < PK_NB; i++)
    p.pt[i] = (t_point *) malloc(max * sizeof(t_point));
  while (line)
    {
    ln += 1;
    end = strchr(line, '\n');
    if (end)
      *end = 0;
    hash = strchr(line, '#');
    if (hash)
      *hash = 0;
    if (parse_line(&p, ln, line, &last, &nb_lines, seen, err, len))
      {
      free_points(p.pt);
      return -1;
      }
    line = end ? end + 1 : NULL;
    }
  if (check_whole(&p, last, nb_lines, err, len))
    {
    free_points(p.pt);
    return -1;
    }
  for (i = 0; i < PK_NB; i++)
    if (!p.nb[i])
      {
      free(p.pt[i]);
      p.pt[i] = NULL;
      }
  free_points(g_prof[dir].pt);
  p.on = 1;
  p.epoch = epoch;
  memcpy(&(g_prof[dir]), &p, sizeof(t_profile));
  return 0;
}

void profile_off(int dir)
{
  if ((dir == 0) || (dir == 1))
    {
    free_points(g_prof[dir].pt);
    memset(&(g_prof[dir]), 0, sizeof(t_profile));
    }
}

/* the highest rate of the profile in bytes/s, -1 when it sets none */
int64_t profile_rate_max(int dir)
{
  return g_prof[dir].on ? g_prof[dir].rate_max : -1;
}

static int64_t value_at(t_profile *p, int k, uint64_t t)
{
  t_point *pt = p->pt[k];
  int i = p->cur[k], n = p->nb[k];
  double v0, v1, dt;
  if (t < pt[i].usec)
    i = 0;
  while ((i + 1 < n) && (pt[i + 1].usec <= t))
    i++;
  p->cur[k] = i;
  if ((t < pt[i].usec) || (i + 1 == n))
    return pt[i].val;
  v0 = (double) pt[i].val;
  v1 = (double) pt[i + 1].val;
  dt = (double) (pt[i + 1].usec - pt[i].usec);
  return (int64_t) (v0 + (v1 - v0) * (double) (t - pt[i].usec) / dt);
}

/* the values at usec, -1 for what the profile does not set */
int profile_on(int dir)
{
  return g_prof[dir].on;
}

void profile_now(int dir, uint64_t usec,
                 int64_t *delay, int64_t *rate, int64_t *loss)
{
  t_profile *p = &(g_prof[dir]);
  uint64_t t = 0;
  *delay = *rate = *loss = -1;
  if (!p->on)
    return;
  if (usec > p->epoch)
    t = (usec - p->epoch) % p->period;
  if (p->nb[PK_DELAY])
    *delay = value_at(p, PK_DELAY, t);
  if (p->nb[PK_LOSS])
    *loss = value_at(p, PK_LOSS, t);
  if (p->nb[PK_RATE])
    *rate = value_at(p, PK_RATE, t);
  else if (p->nb[PK_GAIN])
    *rate = acm_rate(p->symrate, p->esno + value_at(p, PK_GAIN, t));
}

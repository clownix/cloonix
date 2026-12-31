/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "glob_common.h"
#include "map_move.h"
#include "radio_wifi.h"

static const char *g_env[env_max] = { "indoor", "open", "free" };
static const double g_exponent[env_max] = { 3.5, 2.7, 2.0 };

/* <seconds> <x> <y> a line, seconds growing, "loop" a line alone */
t_path *path_parse(char *text, char *err, int len)
{
  t_path *p = (t_path *) calloc(1, sizeof(t_path));
  char *line, *save = NULL, *buf = strdup(text);
  double t, x, y;
  int max = 0, n;
  if ((!p) || (!buf))
    KOUT("ERROR path: out of memory");
  for (line = strtok_r(buf, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save))
    {
    while ((*line == ' ') || (*line == '\t'))
      line++;
    if ((!*line) || (*line == '#'))
      continue;
    if (!strncmp(line, "loop", 4))
      {
      p->loop = 1;
      continue;
      }
    n = 0;
    if ((sscanf(line, "%lf %lf %lf %n", &t, &x, &y, &n) != 3) ||
        line[n] || (!((t >= 0) && (t <= 1e9) && (fabs(x) <= 1e6) &&
                      (fabs(y) <= 1e6))) ||
        (p->nb && (t <= p->t[p->nb - 1])))
      {
      snprintf(err, len, "path line '%.40s': <seconds> <x> <y>, seconds "
               "growing", line);
      free(buf);
      path_free(p);
      return NULL;
      }
    if (p->nb == max)
      {
      max = max ? 2 * max : 16;
      p->t = (double *) realloc(p->t, max * sizeof(double));
      p->x = (double *) realloc(p->x, max * sizeof(double));
      p->y = (double *) realloc(p->y, max * sizeof(double));
      if ((!p->t) || (!p->x) || (!p->y))
        KOUT("ERROR path: out of memory");
      }
    p->t[p->nb] = t;
    p->x[p->nb] = x;
    p->y[p->nb++] = y;
    }
  free(buf);
  if (!p->nb)
    {
    snprintf(err, len, "path: no point");
    path_free(p);
    return NULL;
    }
  return p;
}

void path_free(t_path *p)
{
  if (p)
    {
    free(p->t);
    free(p->x);
    free(p->y);
    free(p);
    }
}

void move_position(t_move *m, uint64_t now, double *x, double *y)
{
  double s, f;
  int i;
  t_path *p = m->path;
  if (p && (p->nb > 0))
    {
    s = (double) ((now > m->path_t0) ? now - m->path_t0 : 0) / 1e6;
    if (p->loop && (p->t[p->nb - 1] > 0))
      s = fmod(s, p->t[p->nb - 1]);
    for (i = 0; (i < p->nb - 1) && (s >= p->t[i + 1]); i++);
    if ((i == p->nb - 1) || (p->t[i + 1] <= p->t[i]))
      {
      *x = p->x[i];
      *y = p->y[i];
      return;
      }
    f = (s - p->t[i]) / (p->t[i + 1] - p->t[i]);
    *x = p->x[i] + f * (p->x[i + 1] - p->x[i]);
    *y = p->y[i] + f * (p->y[i + 1] - p->y[i]);
    return;
    }
  s = (double) ((now > m->move_t) ? now - m->move_t : 0) / 1e6;
  *x = m->x + m->speed / 3.6 * s * cos(m->heading * M_PI / 180.0);
  *y = m->y + m->speed / 3.6 * s * sin(m->heading * M_PI / 180.0);
}

/* where it is now becomes its start, its path dropped */
void move_rebase(t_move *m, uint64_t now)
{
  double x, y;
  move_position(m, now, &x, &y);
  m->x = x;
  m->y = y;
  m->move_t = now;
  if (m->path)
    {
    path_free(m->path);
    m->path = NULL;
    m->path_file[0] = 0;
    }
}

void move_path(t_move *m, t_path *p, char *file, uint64_t now)
{
  move_rebase(m, now);
  m->path = p;
  m->path_t0 = now;
  snprintf(m->path_file, sizeof(m->path_file), "%s", file);
}

/* the height at now: alt at alt_t, climbing climb m/s, 0..MAP_MAX_ALT */
double move_alt(t_move *m, uint64_t now)
{
  double dt = (now > m->alt_t) ? (now - m->alt_t) / 1e6 : 0;
  return fmax(fmin(m->alt + m->climb * dt, MAP_MAX_ALT), 0);
}

/* the climb at now, 0 once at the ground or at MAP_MAX_ALT */
double move_climb(t_move *m, uint64_t now)
{
  double h = move_alt(m, now);
  if (((h <= 0) && (m->climb < 0)) || ((h >= MAP_MAX_ALT) && (m->climb > 0)))
    return 0;
  return m->climb;
}

void move_alt_set(t_move *m, uint64_t now, double alt, double climb)
{
  m->alt = fmax(fmin(alt, MAP_MAX_ALT), 0);
  m->climb = climb;
  m->alt_t = now;
}

/* degrees of x y, lat0 lon0 at x=0 y=0, the earth flat around it */
void move_latlon(double lat0, double lon0, double x, double y, double *lat,
                 double *lon)
{
  double r = 6371008.8;
  *lat = lat0 + y / r * 180.0 / M_PI;
  *lon = lon0 + x / (r * cos(lat0 * M_PI / 180.0)) * 180.0 / M_PI;
  *lon = fmod(*lon + 540.0, 360.0) - 180.0;
}

/* x y of degrees, the inverse of move_latlon */
void move_xy(double lat0, double lon0, double lat, double lon, double *x,
             double *y)
{
  double r = 6371008.8, dlon = fmod(lon - lon0 + 540.0, 360.0) - 180.0;
  *y = (lat - lat0) * M_PI / 180.0 * r;
  *x = dlon * M_PI / 180.0 * r * cos(lat0 * M_PI / 180.0);
}

const char *radio_env_name(int env)
{
  return ((env >= 0) && (env < env_max)) ? g_env[env] : "?";
}

int radio_env_of(const char *word)
{
  int i;
  for (i = 0; i < env_max; i++)
    if (!strcmp(word, g_env[i]))
      return i;
  return -1;
}

/* free space at 1 m, then 10 n log10 of the metres */
double radio_loss_db(double metres, uint32_t freq, int env)
{
  if (metres < 1.0)
    metres = 1.0;
  if (!freq)
    freq = RADIO_FREQ_DEFAULT;
  if ((env < 0) || (env >= env_max))
    env = env_indoor;
  return 20.0 * log10((double) freq) - 27.55 +
         10.0 * g_exponent[env] * log10(metres);
}

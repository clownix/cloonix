/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* A thing that moves on a plane of metres: x, y, a speed of km/h toward a
   heading of degrees, 0 toward x and 90 toward y, or a path of <seconds>
   <x> <y> lines; a height above the ground climbing m/s; times in
   microseconds. */
#ifndef MAP_MOVE_H
#define MAP_MOVE_H
#include <stdint.h>

#define MAP_MAX_M     100000
#define MAP_MAX_KMH   1000
#define MAP_PATH_FILE 160
/* x=0 y=0 by default: the prime meridian at Greenwich */
#define MAP_LAT0      51.4779
#define MAP_LON0      0.0
#define MAP_MAX_LAT   80
#define MAP_MAX_ALT   15000
#define MAP_MAX_CLIMB 100

/* the path loss exponent of an air */
enum { env_indoor = 0, env_open, env_free, env_max };

typedef struct t_path
{
  int nb;
  int loop;
  double *t;
  double *x;
  double *y;
} t_path;

typedef struct t_move
{
  double x;
  double y;
  double speed;
  double heading;
  uint64_t move_t;
  t_path *path;
  uint64_t path_t0;
  char path_file[MAP_PATH_FILE];
  double alt;
  double climb;
  uint64_t alt_t;
} t_move;

t_path *path_parse(char *text, char *err, int len);
void path_free(t_path *p);
void move_position(t_move *m, uint64_t now, double *x, double *y);
void move_rebase(t_move *m, uint64_t now);
void move_path(t_move *m, t_path *p, char *file, uint64_t now);
double move_alt(t_move *m, uint64_t now);
double move_climb(t_move *m, uint64_t now);
void move_alt_set(t_move *m, uint64_t now, double alt, double climb);
void move_latlon(double lat0, double lon0, double x, double y, double *lat,
                 double *lon);
void move_xy(double lat0, double lon0, double lat, double lon, double *x,
             double *y);
const char *radio_env_name(int env);
int radio_env_of(const char *word);
double radio_loss_db(double metres, uint32_t freq, int env);

#endif

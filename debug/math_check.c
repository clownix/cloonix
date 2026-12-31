/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* small_math.c, what the programs have in place of the libm, against it: 2
   units of the last place apart at most, 1e-15 for a sine, the infinities and
   what is no number, the powers of ten whole. */
#define _GNU_SOURCE
#define log2 s_log2
#define log s_log
#define log10 s_log10
#define exp s_exp
#define pow s_pow
#define sincos s_sincos
#define sin s_sin
#define cos s_cos
#define sqrt s_sqrt
#define hypot s_hypot
#define atan2 s_atan2
#define acos s_acos
#define fmod s_fmod
#define fmax s_fmax
#define fmin s_fmin
#define trunc s_trunc
#define floor s_floor
#define ceil s_ceil
#define round s_round
#define lround s_lround
#define llround s_llround
#include "small_math.c"
#undef log2
#undef log
#undef log10
#undef exp
#undef pow
#undef sincos
#undef sin
#undef cos
#undef sqrt
#undef hypot
#undef atan2
#undef acos
#undef fmod
#undef fmax
#undef fmin
#undef trunc
#undef floor
#undef ceil
#undef round
#undef lround
#undef llround
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static int g_bad;

static void same(const char *what, double x, double y, double got, double want,
                 double near)
{
  double ulp = fabs(nextafter(want, INFINITY) - want);
  if ((got == want) || (isnan(got) && isnan(want)) ||
      (isfinite(got) && isfinite(want) &&
       ((fabs(got - want) <= 2 * ulp) || (fabs(got - want) <= near))))
    return;
  if (g_bad++ < 20)
    printf("not ok %s(%.17g, %.17g): %.17g, the libm %.17g\n", what, x, y,
           got, want);
}

#define ONE(f, x, near) same(#f, x, 0, s_##f(x), f(x), near)
#define TWO(f, x, y) same(#f, x, y, s_##f(x, y), f(x, y), 0)

static void at(double x)
{
  double s, c;
  ONE(log2, x, 0);
  ONE(log, x, 0);
  ONE(log10, x, 0);
  ONE(exp, x, 0);
  ONE(sqrt, x, 0);
  ONE(acos, x, 0);
  ONE(trunc, x, 0);
  ONE(floor, x, 0);
  ONE(ceil, x, 0);
  ONE(round, x, 0);
  if (fabs(x) > 1e4)
    return;
  ONE(sin, x, 1e-15);
  ONE(cos, x, 1e-15);
  s_sincos(x, &s, &c);
  same("sincos", x, 0, s, s_sin(x), 0);
  same("sincos", x, 1, c, s_cos(x), 0);
  if ((s_lround(x) != lround(x)) || (s_llround(x) != llround(x)))
    same("lround", x, 0, (double) s_lround(x), (double) lround(x), 0);
}

static void at_two(double x, double y)
{
  if (x > 0)
    TWO(pow, x, y);
  TWO(hypot, x, y);
  TWO(atan2, x, y);
  TWO(fmod, x, y);
  TWO(fmax, x, y);
  TWO(fmin, x, y);
}

int main(void)
{
  static const double odd[] = { 0, -0.0, 0.5, -0.5, 1, -1, 1.5, 2.5, 710, -746,
    0.49999999999999994, 4503599627370495.5, 1e300, 1e-300, 5e-324, INFINITY,
    -INFINITY, NAN };
  int i, k, nb = sizeof(odd) / sizeof(odd[0]);
  for (i = 0; i < nb; i++)
    {
    at(odd[i]);
    for (k = 0; k < nb; k++)
      if (!isnan(odd[i]) && !isnan(odd[k]))
        at_two(odd[i], odd[k]);
    }
  for (i = 0; i < 300000; i++)
    {
    at(1400 * drand48() - 700);
    at(4 * drand48() - 2);
    at(s_exp(60 * drand48() - 30));
    at_two(200 * drand48() - 100, 40 * drand48() - 20);
    }
  for (i = -20; i <= 20; i++)
    {
    TWO(pow, 10, i);
    TWO(pow, -3, i);
    same("log10", pow(10, i), 0, s_log10(pow(10, i)), i, 0);
    }
  if (!g_bad)
    printf("small_math: 21 functions as those of the libm, 2 ulp at most\n");
  return g_bad != 0;
}

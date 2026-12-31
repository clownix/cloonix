/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* What cloonix asks of the libm, 1 MB that is left out: the x87 of the
   processor has it, in 64 bits of mantissa, rounded here to the 53 of a
   double. debug/math_check.c holds it against the libm. */
#ifndef __x86_64__
#error "x87 only: link with -lm in place of this file"
#endif

/* y * log2(x) */
static long double y_log2(long double y, long double x)
{
  long double r;
  __asm__("fyl2x" : "=t" (r) : "0" (x), "u" (y) : "st(1)");
  return r;
}

/* 2^z, past the exponents of a double the same as at their ends */
static double two_to(long double z)
{
  long double n, r;
  if (z > 1100)
    z = 1100;
  if (z < -1200)
    z = -1200;
  __asm__("frndint" : "=t" (n) : "0" (z));
  __asm__("f2xm1" : "=t" (r) : "0" (z - n));
  __asm__("fscale" : "=t" (r) : "0" (r + 1), "u" (n));
  return (double) r;
}

static long double constant_ln2(void)
{
  long double r;
  __asm__("fldln2" : "=t" (r));
  return r;
}

static long double constant_lg2(void)
{
  long double r;
  __asm__("fldlg2" : "=t" (r));
  return r;
}

double log2(double x)
{
  return (double) y_log2(1, x);
}

double log(double x)
{
  return (double) y_log2(constant_ln2(), x);
}

double log10(double x)
{
  return (double) y_log2(constant_lg2(), x);
}

double exp(double x)
{
  long double l2e;
  __asm__("fldl2e" : "=t" (l2e));
  return two_to(x * l2e);
}

double pow(double x, double y)
{
  double r;
  long long n;
  if (y == 1)
    return x;
  if ((y == 0) || (x == 1))
    return 1;
  if (x == 0)
    return (y > 0) ? 0 : 1 / (x * x);
  if (x > 0)
    return two_to(y_log2(y, x));
  /* of a negative number, an integer power alone */
  n = (long long) y;
  if ((double) n != y)
    return (x - x) / (x - x);
  r = two_to(y_log2(y, -x));
  return (n & 1) ? -r : r;
}

void sincos(double x, double *s, double *c)
{
  long double ls, lc;
  __asm__("fsincos" : "=t" (lc), "=u" (ls) : "0" ((long double) x));
  *s = (double) ls;
  *c = (double) lc;
}

double sin(double x)
{
  long double r;
  __asm__("fsin" : "=t" (r) : "0" ((long double) x));
  return (double) r;
}

double cos(double x)
{
  long double r;
  __asm__("fcos" : "=t" (r) : "0" ((long double) x));
  return (double) r;
}

static long double root(long double x)
{
  __asm__("fsqrt" : "+t" (x));
  return x;
}

double sqrt(double x)
{
  __asm__("sqrtsd %0, %0" : "+x" (x));
  return x;
}

double hypot(double x, double y)
{
  long double a = x, b = y;
  return (double) root(a * a + b * b);
}

static double arc(long double y, long double x)
{
  long double r;
  __asm__("fpatan" : "=t" (r) : "0" (x), "u" (y) : "st(1)");
  return (double) r;
}

double atan2(double y, double x)
{
  return arc(y, x);
}

double acos(double x)
{
  long double a = x;
  return arc(root((1 - a) * (1 + a)), a);
}

double fmod(double x, double y)
{
  long double r = x, m = y;
  unsigned short st;
  do
    __asm__("fprem; fnstsw %1" : "+t" (r), "=a" (st) : "u" (m));
  while (st & 0x400);
  return (double) r;
}

double fmax(double x, double y)
{
  return ((x > y) || (y != y)) ? x : y;
}

double fmin(double x, double y)
{
  return ((x < y) || (y != y)) ? x : y;
}

/* from 2^52 on, a double is whole; gcc asks for it in place of a floor */
double trunc(double x)
{
  if (!((x < 4503599627370496.0) && (x > -4503599627370496.0)))
    return x;
  return (double) (long long) x;
}

double floor(double x)
{
  double n = trunc(x);
  return (n > x) ? n - 1 : n;
}

double ceil(double x)
{
  return -floor(-x);
}

/* half away from zero */
double round(double x)
{
  double a = (x < 0) ? -x : x;
  if (!(a < 4503599627370496.0))
    return x;
  a = (double) (long long) (a + 0.49999999999999994);
  return (x < 0) ? -a : a;
}

long lround(double x)
{
  return (long) round(x);
}

long long llround(double x)
{
  return (long long) round(x);
}

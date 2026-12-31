/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The radio: where each ue is, the path loss of TR 36.942 to each cell,
   the shadowing, the fading of the profiles of TS 36.104 annex B, the
   sinr of each transmission, the rsrp each ue measures. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "lte.h"

/* the noise of a re: 15 kHz << mu wide */
#define NOISE_UE (-174.0 + 41.76 + 3.0103 * g_lte.mu + 9.0)
#define NOISE_ENB (-174.0 + 41.76 + 3.0103 * g_lte.mu + 5.0)
#define NOISE_PRACH (-174.0 + 60.33 + 5.0)
#define P0_PUSCH (-85.0)
#define ALPHA 0.7
#define PMAX 23.0
#define PRACH_TARGET (-104.0)
#define PRACH_STEP 6.0
#define MCL 70.0
#define BETA 5.0
#define T310_US 1000000ULL
#define QOUT (-8.0)
#define QIN (-6.0)

/* TS 36.104 B.2: delays ns, powers dB */
static const int g_nb_tap[4] = { 0, 7, 9, 9 };
static const double g_tap_ns[4][LTE_TAP_MAX] = {
  { 0 },
  { 0, 30, 70, 90, 110, 190, 410 },
  { 0, 30, 150, 310, 370, 710, 1090, 1730, 2510 },
  { 0, 50, 120, 200, 230, 500, 1600, 2300, 5000 } };
static const double g_tap_db[4][LTE_TAP_MAX] = {
  { 0 },
  { 0.0, -1.0, -2.0, -3.0, -8.0, -17.2, -20.8 },
  { 0.0, -1.5, -1.4, -3.6, -0.6, -9.1, -7.0, -12.0, -16.9 },
  { -1.0, -1.0, -1.0, 0.0, 0.0, 0.0, -3.0, -5.0, -7.0 } };
static const double g_doppler[4] = { 0, 5, 70, 300 };

static void fad_init(t_fad *f, int model)
{
  int l, m;
  memset(f, 0, sizeof(t_fad));
  if (model == fd_off)
    return;
  f->on = model;
  f->fd = g_doppler[model];
  for (l = 0; l < g_nb_tap[model]; l++)
    for (m = 0; m < LTE_SOS; m++)
      {
      f->cosa[l][m] = cos(2.0 * M_PI * (m + rnd_u()) / LTE_SOS);
      f->phi[l][m] = 2.0 * M_PI * rnd_u();
      f->psi[l][m] = 2.0 * M_PI * rnd_u();
      }
}

/* the fading of a ue: two of its downlink, one of its uplink */
void ue_fad_init(t_ue *ue, int model)
{
  fad_init(&(ue->fd_dl[0]), model);
  fad_init(&(ue->fd_dl[1]), model);
  fad_init(&(ue->fd_ul), model);
}

/* |H(f)|^2 of nsub subbands across the band at time t, mean 1 */
static void fad_gains(t_fad *f, double t, int nprb, int nsub, double *g)
{
  double re[LTE_TAP_MAX], im[LTE_TAP_MAX], p, sum = 0, a, hr, hi, fk;
  int l, m, k, nt = g_nb_tap[f->on];
  for (l = 0; l < nt; l++)
    sum += lin(g_tap_db[f->on][l]);
  for (l = 0; l < nt; l++)
    {
    p = sqrt(lin(g_tap_db[f->on][l]) / sum / LTE_SOS);
    re[l] = im[l] = 0;
    for (m = 0; m < LTE_SOS; m++)
      {
      a = 2.0 * M_PI * f->fd * f->cosa[l][m] * t;
      re[l] += p * cos(a + f->phi[l][m]);
      im[l] += p * sin(a + f->psi[l][m]);
      }
    }
  for (k = 0; k < nsub; k++)
    {
    fk = ((k + 0.5) / nsub - 0.5) * nprb * (180e3 * (1 << g_lte.mu));
    hr = hi = 0;
    for (l = 0; l < nt; l++)
      {
      a = -2.0 * M_PI * fk * g_tap_ns[f->on][l] * 1e-9;
      hr += re[l] * cos(a) - im[l] * sin(a);
      hi += re[l] * sin(a) + im[l] * cos(a);
      }
    g[k] = hr * hr + hi * hi;
    }
}

/* the head of a tti: the links of a ue to fade, their gains made by the
   first that asks: a block or a cqi, few of the ues of a tti */
void radio_fading(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int c = ue->cell;
  ue->nsub = 0;
  if ((!ue->fading) || (c < 1))
    return;
  ue->nsub = (g_lte.enb[c].nprb >= 25) ? 8 : 4;
  ue->fad_c = c;
  ue->fad_t = g_lte.now;
  ue->gdl_ok = ue->gul_ok = 0;
}

static double *gains_dl(t_ue *ue)
{
  double g2[LTE_SUB_MAX], t = (double) ue->fad_t / 1e6;
  t_enb *e = &(g_lte.enb[ue->fad_c]);
  const char *was;
  int k;
  if ((!ue->nsub) || ue->gdl_ok)
    return ue->gdl;
  was = part("fading");
  ue->gdl_ok = 1;
  fad_gains(&(ue->fd_dl[0]), t, e->nprb, ue->nsub, ue->gdl);
  if (e->tm >= 2)
    {
    fad_gains(&(ue->fd_dl[1]), t, e->nprb, ue->nsub, g2);
    for (k = 0; k < ue->nsub; k++)
      ue->gdl[k] = (ue->gdl[k] + g2[k]) / 2.0;
    }
  part(was);
  return ue->gdl;
}

static double *gains_ul(t_ue *ue)
{
  const char *was;
  if ((!ue->nsub) || ue->gul_ok)
    return ue->gul;
  was = part("fading");
  ue->gul_ok = 1;
  fad_gains(&(ue->fd_ul), (double) ue->fad_t / 1e6,
            g_lte.enb[ue->fad_c].nprb, ue->nsub, ue->gul);
  part(was);
  return ue->gul;
}

/* the effective sinr of a mean sinr over faded subbands, eesm */
static double eesm(double snr_db, int nsub, double *g)
{
  double s = lin(snr_db), sum = 0;
  int k;
  if (nsub <= 0)
    return snr_db;
  for (k = 0; k < nsub; k++)
    sum += exp(-s * g[k] / BETA);
  sum /= nsub;
  if (sum < 1e-300)
    sum = 1e-300;
  return db_of(-BETA * log(sum));
}

/* TR 36.777 B.1, an ue in flight: urban above 22.5 m, rural above 10 m;
   its cell at 25 m urban, 35 m rural; LOS sure above 100 m urban, 40 m
   rural; 300 m at most */
#define AV_UMA_LOW  22.5
#define AV_UMA_SURE 100.0
#define AV_UMA_BS   25.0
#define AV_RMA_LOW  10.0
#define AV_RMA_SURE 40.0
#define AV_RMA_BS   35.0
#define AV_TOP      300.0

/* the probability of LOS at d2 m on the ground, table B-1 */
static double los_prob(double d2, double d1, double p1)
{
  if (d2 <= d1)
    return 1.0;
  return d1 / d2 + exp(-d2 / p1) * (1.0 - d1 / d2);
}

/* table B-2, fc in GHz, h the height of the ue: LOS and NLOS weighted by
   the probability of LOS */
static double aerial_loss(double d2, double h, double fc)
{
  double hh = fmin(h, AV_TOP), lh = log10(hh);
  double fs = 20.0 * log10(40.0 * M_PI * fc / 3.0), d3, los, nlos, p;
  if ((g_lte.pathloss == pl_urban) || (g_lte.pathloss == pl_uma))
    {
    d3 = hypot(d2, hh - AV_UMA_BS);
    los = 28.0 + 22.0 * log10(d3) + 20.0 * log10(fc);
    nlos = fmax(los, -17.5 + (46.0 - 7.0 * lh) * log10(d3) + fs);
    p = (hh > AV_UMA_SURE) ? 1.0 :
        los_prob(d2, fmax(460.0 * lh - 700.0, 18.0), 4300.0 * lh - 3800.0);
    }
  else
    {
    d3 = hypot(d2, hh - AV_RMA_BS);
    los = fmax(23.9 - 1.8 * lh, 20.0) * log10(d3) + fs;
    nlos = fmax(los, -12.0 + (35.0 - 5.3 * lh) * log10(d3) + fs);
    p = (hh > AV_RMA_SURE) ? 1.0 :
        los_prob(d2, fmax(1350.8 * lh - 1602.0, 18.0),
                 fmax(15021.0 * lh - 16053.0, 1000.0));
    }
  return p * los + (1.0 - p) * nlos;
}

/* TR 38.901 7.4.1 UMa, its cell at 25 m, a ue of 1.5 to 22.5 m; LOS and
   NLOS weighted by the probability of LOS of 7.4.2; fc in GHz */
static double uma_loss(double d2, double h, double fc)
{
  double hbs = 25.0, d3 = hypot(d2, hbs - h);
  double dbp = 4.0 * (hbs - 1.0) * (h - 1.0) * fc * 10.0 / 3.0;
  double los, nlos, p, c = (h > 13.0) ? pow((h - 13.0) / 10.0, 1.5) : 0;
  if (d2 <= dbp)
    los = 28.0 + 22.0 * log10(d3) + 20.0 * log10(fc);
  else
    los = 28.0 + 40.0 * log10(d3) + 20.0 * log10(fc) -
          9.0 * log10(dbp * dbp + (hbs - h) * (hbs - h));
  nlos = fmax(los, 13.54 + 39.08 * log10(d3) + 20.0 * log10(fc) -
                   0.6 * (h - 1.5));
  p = (d2 <= 18.0) ? 1.0 : (18.0 / d2 + exp(-d2 / 63.0) * (1.0 - 18.0 / d2)) *
      (1.0 + c * 1.25 * pow(d2 / 100.0, 3.0) * exp(-d2 / 150.0));
  p = fmin(p, 1.0);
  return p * los + (1.0 - p) * nlos;
}

/* TR 38.901 7.4.1 RMa, its cell at 35 m, streets of 20 m, buildings of
   5 m; LOS and NLOS weighted by the probability of LOS of 7.4.2 */
static double rma_one(double d3, double fc)
{
  double hb = 5.0;
  return 20.0 * log10(40.0 * M_PI * d3 * fc / 3.0) +
         fmin(0.03 * pow(hb, 1.72), 10.0) * log10(d3) -
         fmin(0.044 * pow(hb, 1.72), 14.77) + 0.002 * log10(hb) * d3;
}

static double rma_loss(double d2, double h, double fc)
{
  double hbs = 35.0, w = 20.0, hb = 5.0, d3 = hypot(d2, hbs - h);
  double dbp = 2.0 * M_PI * hbs * h * fc * 10.0 / 3.0, los, nlos, p;
  if (d2 <= dbp)
    los = rma_one(d3, fc);
  else
    los = rma_one(dbp, fc) + 40.0 * log10(d3 / dbp);
  nlos = fmax(los, 161.04 - 7.1 * log10(w) + 7.5 * log10(hb) -
                   (24.37 - 3.7 * (hb / hbs) * (hb / hbs)) * log10(hbs) +
                   (43.42 - 3.1 * log10(hbs)) * (log10(d3) - 3.0) +
                   20.0 * log10(fc) -
                   (3.2 * pow(log10(11.75 * h), 2.0) - 4.97));
  p = (d2 <= 10.0) ? 1.0 : exp(-(d2 - 10.0) / 1000.0);
  return p * los + (1.0 - p) * nlos;
}

/* TR 38.901 7.4.1 UMi street canyon, its cell at 10 m, a ue of 1.5 to
   22.5 m; LOS and NLOS weighted by the probability of LOS of 7.4.2; the
   small cells of the millimetre waves */
static double umi_loss(double d2, double h, double fc)
{
  double hbs = 10.0, d3 = hypot(d2, hbs - h);
  double dbp = 4.0 * (hbs - 1.0) * (h - 1.0) * fc * 10.0 / 3.0, los, nlos, p;
  if (d2 <= dbp)
    los = 32.4 + 21.0 * log10(d3) + 20.0 * log10(fc);
  else
    los = 32.4 + 40.0 * log10(d3) + 20.0 * log10(fc) -
          9.5 * log10(dbp * dbp + (hbs - h) * (hbs - h));
  nlos = fmax(los, 35.3 * log10(d3) + 22.4 + 21.3 * log10(fc) -
                   0.3 * (h - 1.5));
  p = (d2 <= 18.0) ? 1.0 : 18.0 / d2 + exp(-d2 / 36.0) * (1.0 - 18.0 / d2);
  return p * los + (1.0 - p) * nlos;
}

/* TR 38.901 7.4.3 the walls of a building, low or high loss, and the mean
   depth inside, 25/3 m, 10/3 m rural; f in MHz */
static double o2i_loss(int indoor, double f)
{
  double fc = f / 1000.0, tw;
  double glass = 2.0 + 0.2 * fc, concrete = 5.0 + 4.0 * fc;
  double irr = 23.0 + 0.3 * fc;
  int rural = (g_lte.pathloss == pl_rural) || (g_lte.pathloss == pl_rma);
  if (indoor == o2i_low)
    tw = 5.0 - 10.0 * log10(0.3 * pow(10.0, -glass / 10.0) +
                            0.7 * pow(10.0, -concrete / 10.0));
  else if (indoor == o2i_high)
    tw = 5.0 - 10.0 * log10(0.7 * pow(10.0, -irr / 10.0) +
                            0.3 * pow(10.0, -concrete / 10.0));
  else
    return 0;
  return tw + 0.5 * (rural ? 10.0 : 25.0) / 3.0;
}

/* TR 36.942 4.5.2 urban macro, 4.5.3 rural, an ue on the ground; TR
   38.901 UMa and RMa; in flight TR 36.777; free space, the height
   counted; d on the ground, h the height of the ue, f in MHz; the
   coupling loss of 70 dB at least */
static double pathloss(double d, double h, double f)
{
  double km, l;
  if (d < 10.0)
    d = 10.0;
  km = d / 1000.0;
  if ((((g_lte.pathloss == pl_urban) || (g_lte.pathloss == pl_uma)) &&
       (h > AV_UMA_LOW)) ||
      (((g_lte.pathloss == pl_rural) || (g_lte.pathloss == pl_rma)) &&
       (h > AV_RMA_LOW)))
    {
    l = aerial_loss(d, h, f / 1000.0);
    return (l < MCL) ? MCL : l;
    }
  switch (g_lte.pathloss)
    {
    case pl_uma:
      l = uma_loss(d, fmax(h, 1.5), f / 1000.0);
      break;
    case pl_rma:
      l = rma_loss(d, fmax(h, 1.5), f / 1000.0);
      break;
    case pl_umi:
      l = umi_loss(d, fmin(fmax(h, 1.5), 22.5), f / 1000.0);
      break;
    case pl_urban:
      l = 40.0 * (1.0 - 4e-3 * 15.0) * log10(km) - 18.0 * log10(15.0) +
          21.0 * log10(f) + 80.0;
      break;
    case pl_rural:
      l = 69.55 + 26.16 * log10(f) - 13.82 * log10(45.0) +
          (44.9 - 6.55 * log10(45.0)) * log10(km) -
          4.78 * log10(f) * log10(f) + 18.33 * log10(f) - 40.94;
      break;
    case pl_free:
      l = 20.0 * log10(hypot(d, h)) + 20.0 * log10(f) - 27.55;
      break;
    default:
      KERR("ERROR %s %s: path loss model %d", get_item_kind(), get_item_name(),
           g_lte.pathloss);
      l = 20.0 * log10(d) + 20.0 * log10(f) - 27.55;
    }
  return (l < MCL) ? MCL : l;
}

/* the pattern of TR 36.814 table A.2.1.1-2, dB taken off the gain: the
   horizontal one of az=, the vertical one of tilt=, the antenna LTE_MAST_M
   above a ue on the ground, z m less above one in flight; 25 dB at most;
   0 omnidirectional and untilted */
static double pattern(t_enb *e, double x, double y, double z)
{
  double phi, th, h = 0, v = 0, d = hypot(x - e->x, y - e->y);
  if ((e->az >= 0) && (d > 0))
    {
    phi = fabs(fmod(atan2(y - e->y, x - e->x) * 180.0 / M_PI - e->az +
                    540.0, 360.0) - 180.0);
    h = 12.0 * (phi / 70.0) * (phi / 70.0);
    }
  if (e->tilt >= 0)
    {
    th = atan2(LTE_MAST_M - z, d) * 180.0 / M_PI - e->tilt;
    v = fmin(12.0 * (th / 10.0) * (th / 10.0), 20.0);
    }
  return fmin(h + v, 25.0);
}

/* the ssb beams of a cell, TS 38.213 4.1 swept across the 120 degrees of
   its sector, or all round with no az=: beam b at the centre of its
   share, of the width of that share at 3 dB; 10 log10(n) dB at its centre,
   12 (delta / width)^2 dB less off it, 30 at most, the shape of TR 38.901
   7.3; in the horizontal plane alone; phi: beam_phi of a ue */
static double beam_loss(t_enb *e, int b, double phi)
{
  double span = (e->az >= 0) ? 120.0 : 360.0, w = span / e->beams;
  double ctr = ((e->az >= 0) ? e->az - 60.0 : 0.0) + (b + 0.5) * w;
  double dlt = fabs(fmod(phi - ctr + 720.0, 360.0) - 180.0);
  dlt = 180.0 - dlt;
  return fmin(12.0 * (dlt / w) * (dlt / w), 30.0);
}

static double beam_phi(t_enb *e, double x, double y)
{
  return atan2(y - e->y, x - e->x) * 180.0 / M_PI;
}

/* the best beam of cell c toward x y and its gain; none of a cell of one */
static void beam_best(int u, int c, double x, double y)
{
  t_enb *e = &(g_lte.enb[c]);
  t_ue *ue = &(g_lte.ue[u]);
  double g, phi, top;
  int b;
  ue->bbest[c] = 0;
  ue->gbest[c] = 0;
  if (e->beams <= 1)
    return;
  phi = beam_phi(e, x, y);
  top = 10.0 * log10((double) e->beams);
  ue->gbest[c] = -1000.0;
  for (b = 0; b < e->beams; b++)
    if ((g = top - beam_loss(e, b, phi)) > ue->gbest[c])
      {
      ue->gbest[c] = g;
      ue->bbest[c] = b;
      }
}

/* the beam a ue uses: the best when it connects or changes cell, then
   the one of its last report, every 20 ms, the period of the ssb; a
   switch of beam a report seen in the capture */
static void beam_serving(int u, double x, double y)
{
  t_ue *ue = &(g_lte.ue[u]);
  int c = ue->cell;
  t_enb *e;
  ue->gserv = 0;
  if ((c < 1) || (g_lte.enb[c].beams <= 1))
    {
    ue->beam = -1;
    return;
    }
  e = &(g_lte.enb[c]);
  if ((ue->rrc != rrc_conn) || (ue->beam < 0) || (ue->beam_cell != c))
    {
    ue->beam = ue->bbest[c];
    ue->beam_cell = c;
    ue->beam_t = g_lte.now;
    }
  else if (g_lte.now >= ue->beam_t + 20000)
    {
    ue->beam_t = g_lte.now;
    if (ue->beam != ue->bbest[c])
      {
      ue->beam = ue->bbest[c];
      ue->bsw += 1;
      sky_rec(sk_pucch, vd_ok, c, ue->rnti, u, 0, 0, 0, 1, 0,
              pucch_snr(u, c), 4, 0, (uint32_t) ue->beam, NULL, 0);
      }
    }
  ue->gserv = 10.0 * log10((double) e->beams) -
              beam_loss(e, ue->beam, beam_phi(e, x, y));
}

/* every 10 ms: the losses of each ue to each cell, shadowing gudmundson
   correlated over 50 m on the ground, drawn anew when shadow= changes, for
   those that stand still too; the beams; a leg takes the losses
   of its ue, its own beam */
void radio_tick(void)
{
  static double lx[LTE_MAX_UE + 1], ly[LTE_MAX_UE + 1], drawn;
  double x, y, z, d, rho, f;
  int u, c, anew = (drawn != g_lte.shadow);
  t_ue *ue;
  t_enb *e;
  drawn = g_lte.shadow;
  for (u = 1; u <= g_lte.nb_ue; u++)
    {
    ue = &(g_lte.ue[u]);
    move_position(&(ue->mv), g_lte.now, &x, &y);
    z = move_alt(&(ue->mv), g_lte.now);
    d = hypot(x - lx[u], y - ly[u]);
    lx[u] = x;
    ly[u] = y;
    for (c = 1; c <= g_lte.nb_enb; c++)
      {
      e = &(g_lte.enb[c]);
      if (g_lte.shadow > 0)
        {
        rho = anew ? 0 : exp(-d / 50.0);
        g_lte.shd[u][c] = rho * g_lte.shd[u][c] +
                          sqrt(1.0 - rho * rho) * g_lte.shadow * rnd_n();
        }
      else
        g_lte.shd[u][c] = 0;
      f = e->nr ? nr_arfcn_mhz(e->earfcn) : g_rat->arfcn_mhz(e->earfcn);
      ue->pl[c] = pathloss(hypot(x - e->x, y - e->y), z, f) +
                  o2i_loss(ue->indoor, f) + g_lte.shd[u][c] - e->gain +
                  pattern(e, x, y, z) + ue->loss;
      beam_best(u, c, x, y);
      }
    beam_serving(u, x, y);
    }
  for (u = g_lte.nb_ue + 1; u <= g_lte.nb_uex; u++)
    {
    leg_radio(u);
    move_position(&(g_lte.ue[g_lte.ue[u].of].mv), g_lte.now, &x, &y);
    beam_serving(u, x, y);
    }
}

/* the gain of the beam of cell c toward ue u: the one it reported to its
   cell, the best of the others */
static double beam_of(int u, int c)
{
  t_ue *ue = &(g_lte.ue[u]);
  return (c == ue->cell) ? ue->gserv : ue->gbest[c];
}

static double re_dbm(int c)
{
  t_enb *e = &(g_lte.enb[c]);
  return e->tx_dbm - db_of(12.0 * e->nprb);
}

/* the link of a ue cut: its cycle of rlf=, its cell or itself off */
int link_cut(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint64_t ms, per;
  if ((!ue->power) || (ue->cell < 1) || (!g_lte.enb[ue->cell].power))
    return 1;
  if ((!ue->rlf_on) || (!ue->rlf_off))
    return 0;
  per = (uint64_t) (ue->rlf_on + ue->rlf_off);
  ms = (g_lte.now > ue->rlf_t0) ? ((g_lte.now - ue->rlf_t0) / 1000) % per : 0;
  return ms >= (uint64_t) ue->rlf_on;
}

/* the rsrp of the best ssb beam of the cell */
double rsrp_of(int u, int c)
{
  if (!g_lte.enb[c].power)
    return -200.0;
  return re_dbm(c) - g_lte.ue[u].pl[c] + g_lte.ue[u].gbest[c];
}

/* the sinr of the downlink of cell c at ue u; scheduled: with its fading */
double dl_sinr(int u, int c, int scheduled)
{
  t_enb *e = &(g_lte.enb[c]);
  t_ue *ue = &(g_lte.ue[u]);
  double s, i = 0, load, sinr;
  int k;
  if ((!e->power) || (!ue->power))
    return -100.0;
  /* the interference of the beams of the other cells, toward their own
     ues: their mean gain, 0 dB */
  s = re_dbm(c) - ue->pl[c] + beam_of(u, c);
  for (k = 1; k <= g_lte.nb_enb; k++)
    if ((k != c) && g_lte.enb[k].power &&
        (g_lte.enb[k].earfcn == e->earfcn))
      {
      load = g_lte.enb[k].dl_load;
      if (load < 0.05)
        load = 0.05;
      i += lin(re_dbm(k) - ue->pl[k]) * load;
      }
  sinr = s - db_of(i + lin(NOISE_UE));
  if (scheduled && (c == ue->cell))
    sinr = eesm(sinr, ue->nsub, gains_dl(ue));
  return sinr;
}

/* the radio link of a ue or of a leg, each 10 ms: t310 starts after 200 ms
   under Qout, stops after 100 above Qin; 1 at its end */
int radio_link_lost(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  double s;
  if ((!sf_first()) || (ms_now() % 10))
    return 0;
  s = link_cut(u) ? -100.0 : dl_sinr(u, ue->cell, 0);
  if (s < QOUT)
    {
    ue->qout_ms += 10;
    ue->qin_ms = 0;
    }
  else if (s > QIN)
    {
    ue->qin_ms += 10;
    ue->qout_ms = 0;
    }
  if ((!ue->t310) && (ue->qout_ms >= 200))
    {
    ue->t310 = 1;
    ue->t310_t = g_lte.now + T310_US;
    }
  if (ue->t310 && (ue->qin_ms >= 100))
    ue->t310 = 0;
  return ue->t310 && (g_lte.now >= ue->t310_t);
}

/* the power of a pusch of nprb, open loop of TS 36.213 5.1.1 */
static double pusch_dbm(int u, int c, int nprb)
{
  double p = P0_PUSCH + db_of((double) (nprb << g_lte.mu)) +
             ALPHA * g_lte.ue[u].pl[c];
  return (p > PMAX) ? PMAX : p;
}

/* the snr per re of a pusch of nprb of ue u at cell c */
double ul_snr_re(int u, int c, int nprb)
{
  t_ue *ue = &(g_lte.ue[u]);
  double rx, snr;
  if ((!g_lte.enb[c].power) || (!ue->power) || (nprb < 1))
    return -100.0;
  rx = pusch_dbm(u, c, nprb) - db_of(12.0 * nprb) - ue->pl[c] +
       beam_of(u, c);
  snr = rx - db_of(lin(NOISE_ENB) + g_lte.enb[c].ul_ifc);
  if (c == ue->cell)
    snr = eesm(snr, ue->nsub, gains_ul(ue));
  return snr;
}

/* the power per re a pusch of ue u brings to cell c, mW, for the
   interference of the other cells */
double ul_ifc_mw(int u, int c, int nprb, int cell_nprb)
{
  double rx = pusch_dbm(u, g_lte.ue[u].cell, nprb) - db_of(12.0 * nprb) -
              g_lte.ue[u].pl[c];
  return lin(rx) * ((double) nprb / cell_nprb);
}

/* the snr of a pucch of one prb, its power of TS 36.213 5.1.2 */
double pucch_snr(int u, int c)
{
  double p = -108.0 + g_lte.ue[u].pl[c];
  if ((!g_lte.enb[c].power) || (!g_lte.ue[u].power))
    return -100.0;
  if (p > PMAX)
    p = PMAX;
  return p - db_of(12.0) - g_lte.ue[u].pl[c] + beam_of(u, c) -
         db_of(lin(NOISE_ENB) + g_lte.enb[c].ul_ifc);
}

/* the snr of a preamble of attempt try, power ramping */
double prach_snr(int u, int c, int try)
{
  double p = PRACH_TARGET + g_lte.ue[u].pl[c] + (try - 1) * PRACH_STEP;
  if (p > PMAX)
    p = PMAX;
  return p - g_lte.ue[u].pl[c] + g_lte.ue[u].gbest[c] -
         db_of(lin(NOISE_PRACH) + g_lte.enb[c].ul_ifc * 72.0);
}

/* every 40 ms: the rsrp of each cell, layer 3 filter of k 4 */
void measure_tick(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  int c;
  double m;
  for (c = 1; c <= g_lte.nb_enb; c++)
    {
    m = rsrp_of(u, c);
    if (!ue->meas_ok)
      ue->rsrp[c] = m;
    else
      ue->rsrp[c] = 0.5 * ue->rsrp[c] + 0.5 * m;
    }
  ue->meas_ok = 1;
}


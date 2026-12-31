/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>

#include "io_clownix.h"
#include "sat.h"

/* EN 302 307-1 table 13 (ids 1-28), EN 302 307-2 table 20a
   (29-66), normal frames: spectral efficiency, ideal Es/N0, Kbch */
t_mc g_s2[SAT_NB_MC] = {
  {0, "", 0, 0, 0, 0},
  {1, "QPSK-1/4", 0.490, -2.35, 16008, 0},
  {2, "QPSK-1/3", 0.656, -1.24, 21408, 0},
  {3, "QPSK-2/5", 0.789, -0.30, 25728, 0},
  {4, "QPSK-1/2", 0.988, 1.00, 32208, 0},
  {5, "QPSK-3/5", 1.188, 2.23, 38688, 0},
  {6, "QPSK-2/3", 1.322, 3.10, 43040, 0},
  {7, "QPSK-3/4", 1.487, 4.03, 48408, 0},
  {8, "QPSK-4/5", 1.587, 4.68, 51648, 0},
  {9, "QPSK-5/6", 1.655, 5.18, 53840, 0},
  {10, "QPSK-8/9", 1.767, 6.20, 57472, 0},
  {11, "QPSK-9/10", 1.789, 6.42, 58192, 0},
  {12, "8PSK-3/5", 1.780, 5.50, 38688, 0},
  {13, "8PSK-2/3", 1.981, 6.62, 43040, 0},
  {14, "8PSK-3/4", 2.228, 7.91, 48408, 0},
  {15, "8PSK-5/6", 2.479, 9.35, 53840, 0},
  {16, "8PSK-8/9", 2.646, 10.69, 57472, 0},
  {17, "8PSK-9/10", 2.679, 10.98, 58192, 0},
  {18, "16APSK-2/3", 2.637, 8.97, 43040, 0},
  {19, "16APSK-3/4", 2.967, 10.21, 48408, 0},
  {20, "16APSK-4/5", 3.166, 11.03, 51648, 0},
  {21, "16APSK-5/6", 3.300, 11.61, 53840, 0},
  {22, "16APSK-8/9", 3.523, 12.89, 57472, 0},
  {23, "16APSK-9/10", 3.567, 13.13, 58192, 0},
  {24, "32APSK-3/4", 3.703, 12.73, 48408, 0},
  {25, "32APSK-4/5", 3.952, 13.64, 51648, 0},
  {26, "32APSK-5/6", 4.120, 14.28, 53840, 0},
  {27, "32APSK-8/9", 4.398, 15.69, 57472, 0},
  {28, "32APSK-9/10", 4.453, 16.05, 58192, 0},
  {29, "QPSK-13/45", 0.567805, -2.03, 18528, 0},
  {30, "QPSK-9/20", 0.889135, 0.22, 28968, 0},
  {31, "QPSK-11/20", 1.088581, 1.45, 35448, 0},
  {32, "8APSK-5/9-L", 1.647211, 4.73, 35808, 0},
  {33, "8APSK-26/45-L", 1.713601, 5.13, 37248, 0},
  {34, "8PSK-23/36", 1.896173, 6.12, 41208, 0},
  {35, "8PSK-25/36", 2.062148, 7.02, 44808, 0},
  {36, "8PSK-13/18", 2.145136, 7.49, 46608, 0},
  {37, "16APSK-1/2-L", 1.972253, 5.97, 32208, 0},
  {38, "16APSK-8/15-L", 2.104850, 6.55, 34368, 0},
  {39, "16APSK-5/9-L", 2.193247, 6.84, 35808, 0},
  {40, "16APSK-26/45", 2.281645, 7.51, 37248, 0},
  {41, "16APSK-3/5", 2.370043, 7.80, 38688, 0},
  {42, "16APSK-3/5-L", 2.370043, 7.41, 38688, 0},
  {43, "16APSK-28/45", 2.458441, 8.10, 40128, 0},
  {44, "16APSK-23/36", 2.524739, 8.38, 41208, 0},
  {45, "16APSK-2/3-L", 2.635236, 8.43, 43008, 0},
  {46, "16APSK-25/36", 2.745734, 9.27, 44808, 0},
  {47, "16APSK-13/18", 2.856231, 9.71, 46608, 0},
  {48, "16APSK-7/9", 3.077225, 10.65, 50208, 0},
  {49, "16APSK-77/90", 3.386618, 11.99, 55248, 0},
  {50, "32APSK-2/3-L", 3.289502, 11.10, 43008, 0},
  {51, "32APSK-32/45", 3.510192, 11.75, 45888, 0},
  {52, "32APSK-11/15", 3.620536, 12.17, 47328, 0},
  {53, "32APSK-7/9", 3.841226, 13.05, 50208, 0},
  {54, "64APSK-32/45-L", 4.206428, 13.98, 45888, 0},
  {55, "64APSK-11/15", 4.338659, 14.81, 47328, 0},
  {56, "64APSK-7/9", 4.603122, 15.47, 50208, 0},
  {57, "64APSK-4/5", 4.735354, 15.87, 51648, 0},
  {58, "64APSK-5/6", 4.933701, 16.55, 53840, 0},
  {59, "128APSK-3/4", 5.163248, 17.73, 48408, 0},
  {60, "128APSK-7/9", 5.355556, 18.53, 50208, 0},
  {61, "256APSK-29/45-L", 5.065690, 16.98, 41568, 0},
  {62, "256APSK-2/3-L", 5.241514, 17.24, 43008, 0},
  {63, "256APSK-31/45-L", 5.417338, 18.10, 44448, 0},
  {64, "256APSK-32/45", 5.593162, 18.59, 45888, 0},
  {65, "256APSK-11/15-L", 5.768987, 18.84, 47328, 0},
  {66, "256APSK-3/4", 5.900855, 19.57, 48408, 0},
};

/* DVB-RCS2 reference waveforms 3-22 */
t_mc g_rcs2[SAT_NB_WF] = {
  {0, "", 0, 0, 0, 0}, {1, "", 0, 0, 0, 0}, {2, "", 0, 0, 0, 0},
  {3, "QPSK-1/3", 0.56, 0.22, 0, 536},
  {4, "QPSK-1/2", 0.87, 2.34, 0, 536},
  {5, "QPSK-2/3", 1.26, 4.29, 0, 536},
  {6, "QPSK-3/4", 1.42, 5.36, 0, 536},
  {7, "QPSK-5/6", 1.60, 6.68, 0, 536},
  {8, "8PSK-2/3", 1.70, 8.08, 0, 536},
  {9, "8PSK-3/4", 1.93, 9.31, 0, 536},
  {10, "8PSK-5/6", 2.13, 10.82, 0, 536},
  {11, "16QAM-3/4", 2.59, 11.17, 0, 536},
  {12, "16QAM-5/6", 2.87, 12.56, 0, 536},
  {13, "QPSK-1/3", 0.61, -0.51, 0, 1616},
  {14, "QPSK-1/2", 0.93, 1.71, 0, 1616},
  {15, "QPSK-2/3", 1.30, 3.69, 0, 1616},
  {16, "QPSK-3/4", 1.47, 4.73, 0, 1616},
  {17, "QPSK-5/6", 1.64, 5.94, 0, 1616},
  {18, "8PSK-2/3", 1.75, 7.49, 0, 1616},
  {19, "8PSK-3/4", 1.98, 8.77, 0, 1616},
  {20, "8PSK-5/6", 2.19, 10.23, 0, 1616},
  {21, "16QAM-3/4", 2.66, 10.72, 0, 1616},
  {22, "16QAM-5/6", 2.96, 12.04, 0, 1616},
};

/* the tables as shipped, for modcods=default and waveforms=default */
static t_mc g_s2_ref[SAT_NB_MC];
static t_mc g_rcs2_ref[SAT_NB_WF];
static int g_ref_kept;
static uint32_t g_crc_tab[8][256];

static void ref_keep(void)
{
  if (!g_ref_kept)
    {
    memcpy(g_s2_ref, g_s2, sizeof(g_s2));
    memcpy(g_rcs2_ref, g_rcs2, sizeof(g_rcs2));
    g_ref_kept = 1;
    }
}

t_mc *mc_get(int id)
{
  if ((id < 1) || (id >= SAT_NB_MC))
    KOUT("ERROR sat %s: modcod %d", get_item_name(), id);
  return &(g_s2[id]);
}

t_mc *wf_get(int id)
{
  if ((id < 3) || (id >= SAT_NB_WF))
    KOUT("ERROR sat %s: waveform %d", get_item_name(), id);
  return &(g_rcs2[id]);
}

int mc_robust(void)
{
  return 1;
}

/* among the modcods ok, the most efficient the c/n carries, else the most
   robust of them */
int mc_required(uint8_t *ok, double cn)
{
  int i, best = 0, low = 0;
  for (i = 1; i < SAT_NB_MC; i++)
    {
    if (!ok[i])
      continue;
    if ((!low) || (g_s2[i].esn0 < g_s2[low].esn0))
      low = i;
    if ((g_s2[i].esn0 <= cn) && ((!best) || (g_s2[i].eff > g_s2[best].eff)))
      best = i;
    }
  if (best)
    return best;
  return low ? low : mc_robust();
}

int wf_required(uint8_t *ok, int burst, double cn)
{
  int i, best = 0, low = 0, lo = (burst == 1616) ? 13 : 3;
  for (i = lo; i < lo + 10; i++)
    {
    if (ok && !ok[i])
      continue;
    if ((!low) || (g_rcs2[i].esn0 < g_rcs2[low].esn0))
      low = i;
    if ((g_rcs2[i].esn0 <= cn) &&
        ((!best) || (g_rcs2[i].eff > g_rcs2[best].eff)))
      best = i;
    }
  if (best)
    return best;
  return low ? low : lo;
}

int wf_payload(int id)
{
  t_mc *w = wf_get(id);
  return (int) floor(w->burst * w->eff / 8.0);
}

/* symbols of a whole frame: Kbch / efficiency */
double mc_bbf_sym(int id)
{
  t_mc *m = mc_get(id);
  return (double) m->kbch / m->eff;
}

/* bytes of the data field: Kbch less the BBHEADER */
int mc_bbf_data(int id)
{
  return mc_get(id)->kbch / 8 - SAT_BBHDR;
}

/* "1-28" or "3,5,7-9": the ids lo..hi it names; 0 when it names one at
   least and nothing else */
int ids_parse(char *v, int lo, int hi, uint8_t *ok)
{
  char buf[200], *w, *save = NULL;
  int a, b, n, i, nb = 0;
  uint8_t tmp[SAT_NB_MC];
  memset(tmp, 0, sizeof(tmp));
  snprintf(buf, sizeof(buf), "%s", v);
  for (w = strtok_r(buf, ",", &save); w; w = strtok_r(NULL, ",", &save))
    {
    n = 0;
    if ((sscanf(w, "%d-%d%n", &a, &b, &n) == 2) && (!w[n]))
      ;
    else if ((sscanf(w, "%d%n", &a, &n) == 1) && (!w[n]))
      b = a;
    else
      return -1;
    if ((a < lo) || (b > hi) || (a > b))
      return -1;
    for (i = a; i <= b; i++)
      {
      nb += !tmp[i];
      tmp[i] = 1;
      }
    }
  if (!nb)
    return -1;
  memcpy(ok, tmp, hi + 1);
  return 0;
}

/* the ids ok as ids_parse reads them */
int ids_word(uint8_t *ok, int lo, int hi, char *out, int len)
{
  int i, j, n = 0;
  out[0] = 0;
  for (i = lo; i <= hi; i = j + 1)
    {
    for (; (i <= hi) && (!ok[i]); i++);
    if (i > hi)
      break;
    for (j = i; (j + 1 <= hi) && ok[j + 1]; j++);
    if (n < len)
      n += snprintf(out + n, len - n, (j > i) ? "%s%d-%d" : "%s%d",
                    n ? "," : "", i, j);
    }
  return n;
}

/* lines "<id> <efficiency> <threshold dB>" replacing those of the table of
   modcods (wf 0, ids 1-66) or of waveforms (wf 1, ids 3-22), checked only
   when not apply; text is cut by the reading */
int table_parse(char *text, int wf, int apply, char *err, int len)
{
  t_mc tmp[SAT_NB_MC];
  char *line, *save = NULL;
  int ln = 0, id, n, nb = 0, lo = wf ? 3 : 1, hi = wf ? SAT_NB_WF - 1 :
                                                         SAT_NB_MC - 1;
  double eff, thr;
  ref_keep();
  memcpy(tmp, wf ? (void *) g_rcs2 : (void *) g_s2,
         (wf ? SAT_NB_WF : SAT_NB_MC) * sizeof(t_mc));
  for (line = strtok_r(text, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save))
    {
    ln += 1;
    while ((*line == ' ') || (*line == '\t'))
      line++;
    if ((!*line) || (*line == '#') || (*line == '\r'))
      continue;
    n = 0;
    if ((sscanf(line, "%d %lf %lf%n", &id, &eff, &thr, &n) != 3) ||
        (line[n] && (line[n] != ' ') && (line[n] != '\t') &&
         (line[n] != '\r')))
      return ko(err, len, "line %d is not <id> <efficiency> <threshold>", ln);
    if ((id < lo) || (id > hi) || (!((eff >= 0.1) && (eff <= 10))) ||
        (!((thr >= -10) && (thr <= 40))))
      return ko(err, len, "line %d: ids %d..%d, efficiency 0.1..10, "
                "threshold -10..40 dB", ln, lo, hi);
    n = wf ? (int) floor(tmp[id].burst * eff / 8.0) : SAT_BURST_MIN;
    if ((n < SAT_BURST_MIN) || (n > SAT_BURST_MAX))
      return ko(err, len, "line %d: a payload of %d bytes for a burst of %d "
                "symbols, %d to %d expected", ln, n, tmp[id].burst,
                SAT_BURST_MIN, SAT_BURST_MAX);
    tmp[id].eff = eff;
    tmp[id].esn0 = thr;
    nb += 1;
    }
  if (!nb)
    return ko(err, len, "no line");
  if (apply)
    memcpy(wf ? (void *) g_rcs2 : (void *) g_s2, tmp,
           (wf ? SAT_NB_WF : SAT_NB_MC) * sizeof(t_mc));
  return 0;
}

void table_default(int wf)
{
  ref_keep();
  if (wf)
    memcpy(g_rcs2, g_rcs2_ref, sizeof(g_rcs2));
  else
    memcpy(g_s2, g_s2_ref, sizeof(g_s2));
}

/* 8 bytes a turn: table k is of a byte k bytes before the end */
uint32_t crc32_mpeg(uint32_t crc, uint8_t *d, int len)
{
  uint32_t (*t)[256] = g_crc_tab, a, b, c;
  int i, j;
  if (!t[0][1])
    for (i = 0; i < 8 * 256; i++)
      {
      c = (i < 256) ? ((uint32_t) i) << 24 : t[i / 256 - 1][i % 256];
      for (j = 0; j < 8; j++)
        c = (c & 0x80000000) ? (c << 1) ^ 0x04C11DB7 : (c << 1);
      t[i / 256][i % 256] = c;
      }
  for (; len >= 8; len -= 8, d += 8)
    {
    a = crc ^ get32(d);
    b = get32(d + 4);
    crc = t[7][a >> 24] ^ t[6][(a >> 16) & 0xFF] ^ t[5][(a >> 8) & 0xFF] ^
          t[4][a & 0xFF] ^ t[3][b >> 24] ^ t[2][(b >> 16) & 0xFF] ^
          t[1][(b >> 8) & 0xFF] ^ t[0][b & 0xFF];
    }
  for (i = 0; i < len; i++)
    crc = (crc << 8) ^ t[0][((crc >> 24) ^ d[i]) & 0xFF];
  return crc;
}

uint8_t crc8_s2(uint8_t *d, int len)
{
  uint8_t crc = 0;
  int i, j;
  for (i = 0; i < len; i++)
    {
    crc ^= d[i];
    for (j = 0; j < 8; j++)
      crc = (crc & 0x80) ? (uint8_t) ((crc << 1) ^ 0xD5) : (uint8_t) (crc << 1);
    }
  return crc;
}

/* transparent: 1/C/N = 1/C/N up + 1/C/N down */
double cn_total(double up, double down)
{
  return db_of(1.0 / (1.0 / lin(up) + 1.0 / lin(down)));
}

t_buf *buf_new(int len)
{
  t_buf *b = item_alloc(sizeof(t_buf) + len);
  b->ref = 1;
  b->len = len;
  return b;
}

t_buf *buf_ref(t_buf *b)
{
  b->ref += 1;
  return b;
}

void buf_unref(t_buf *b)
{
  if (b && (--(b->ref) == 0))
    free(b);
}

/* a new transmission: its number, its time */
t_it *it_new(int kind, int spot, int st)
{
  t_it *it = item_alloc(sizeof(t_it));
  it->kind = kind;
  it->spot = spot;
  it->st = st;
  it->seq = ++(g_sat.seq);
  it->sent = g_sat.now;
  return it;
}

/* the same transmission for one more receiver */
t_it *it_copy(t_it *it)
{
  t_it *c = item_alloc(sizeof(t_it));
  *c = *it;
  c->next = NULL;
  if (c->buf)
    buf_ref(c->buf);
  return c;
}

void it_free(t_it *it)
{
  buf_unref(it->buf);
  free(it);
}

t_pk *pk_for(uint8_t *d, int len, int src, int dst, int qos)
{
  t_pk *pk = pk_new(d, len);
  pk->src = src;
  pk->dst = dst;
  pk->qos = qos;
  return pk;
}

void pq_init(t_pq *q, int *size)
{
  int i;
  for (i = 0; i < SAT_NB_QOS; i++)
    {
    memset(&(q[i]), 0, sizeof(t_pq));
    q[i].max = size[i];
    }
}

/* a fifo made smaller keeps what it holds */
void pq_resize(t_pq *q, int *size)
{
  int i;
  for (i = 0; i < SAT_NB_QOS; i++)
    q[i].max = size[i];
}

int pq_nb(t_pq *q)
{
  int i, n = 0;
  for (i = 0; i < SAT_NB_QOS; i++)
    n += q[i].nb;
  return n;
}

uint64_t pq_drops(t_pq *q)
{
  uint64_t n = 0;
  int i;
  for (i = 0; i < SAT_NB_QOS; i++)
    n += q[i].drops;
  return n;
}

double ser_at(t_ser *s, double sec)
{
  int i, k, end = s->nb - 1;
  double last = s->t[end];
  if (s->loop && (last > 0))
    sec = fmod(sec, last);
  if (sec <= s->t[0])
    return s->v[0];
  if (sec >= last)
    return s->v[end];
  for (i = 1; i < end; )
    {
    k = (i + end) / 2;
    if (s->t[k] < sec)
      i = k + 1;
    else
      end = k;
    }
  return s->v[i-1] + (s->v[i] - s->v[i-1]) * (sec - s->t[i-1]) /
                     (s->t[i] - s->t[i-1]);
}

/* each station applying a cnf for all keeps a copy of its own */
t_ser *ser_copy(t_ser *s)
{
  t_ser *c = item_alloc(sizeof(t_ser));
  c->t = item_alloc(s->nb * sizeof(double));
  c->v = item_alloc(s->nb * sizeof(double));
  c->nb = s->nb;
  c->loop = s->loop;
  memcpy(c->t, s->t, s->nb * sizeof(double));
  memcpy(c->v, s->v, s->nb * sizeof(double));
  return c;
}

void ser_free(t_ser *s)
{
  if (s)
    {
    free(s->t);
    free(s->v);
    free(s);
    }
}

/* lines "<seconds> <value>", '#' comments, "loop" to start again */
t_ser *ser_parse(char *text, double lo, double hi, char *err, int len)
{
  t_ser *s = item_alloc(sizeof(t_ser));
  char *line, *save = NULL;
  double t, v;
  int ln = 0, max = 0, n;
  for (line = strtok_r(text, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save))
    {
    ln += 1;
    while ((*line == ' ') || (*line == '\t'))
      line++;
    if ((!*line) || (*line == '#') || (*line == '\r'))
      continue;
    if (!strncmp(line, "loop", 4))
      {
      s->loop = 1;
      continue;
      }
    n = 0;
    if ((sscanf(line, "%lf %lf %n", &t, &v, &n) != 2) ||
        (line[n] && (line[n] != '#')) || (!isfinite(t)) || (!isfinite(v)))
      snprintf(err, len, "line %d is not <seconds> <value>", ln);
    else if ((t < 0) || (s->nb && (t <= s->t[s->nb - 1])))
      snprintf(err, len, "line %d: times start at 0 or more and grow", ln);
    else if ((v < lo) || (v > hi))
      snprintf(err, len, "line %d: %g is out of %g..%g", ln, v, lo, hi);
    else if (s->nb >= 100000)
      snprintf(err, len, "more than 100000 points");
    else
      {
      if (s->nb == max)
        {
        max = max ? 2 * max : 64;
        s->t = item_more(s->t, max * sizeof(double));
        s->v = item_more(s->v, max * sizeof(double));
        }
      s->t[s->nb] = t;
      s->v[s->nb] = v;
      s->nb += 1;
      continue;
      }
    ser_free(s);
    return NULL;
    }
  if (!s->nb)
    {
    snprintf(err, len, "no point");
    ser_free(s);
    return NULL;
    }
  return s;
}

/* a value, on/off, triangular, a file */
double fade_db(t_fade *f, uint64_t now)
{
  uint64_t m, el = (now > f->t0) ? now - f->t0 : 0;
  double x;
  switch (f->kind)
    {
    case fade_const:
      return f->db;
    case fade_onoff:
      m = el % (f->on + f->off);
      return (m < f->off) ? 0 : f->db;
    case fade_tri:
      x = (double) (el % f->per) / (double) f->per;
      return f->db * ((x < 0.5) ? 2 * x : 2 * (1 - x));
    case fade_file:
      return ser_at(f->ser, (double) el / 1000000.0);
    case fade_none:
      return 0;
    default:
      KERR("ERROR sat %s: a fade of kind %d", get_item_name(), f->kind);
      return 0;
    }
}

double node_cn_up(t_node *n, uint64_t now)
{
  return n->up - fade_db(&(n->fup), now);
}

double node_cn_down(t_node *n, uint64_t now)
{
  return n->down - fade_db(&(n->fdown), now);
}

/* cn_total, the same as of the frame before most often */
double node_cn_total(t_node *n, double up, double down)
{
  if ((n->tot[0] != up) || (n->tot[1] != down) || (!n->tot[2]))
    {
    n->tot[0] = up;
    n->tot[1] = down;
    n->tot[2] = cn_total(up, down);
    }
  return n->tot[2];
}

uint64_t node_delay(t_node *n, uint64_t now)
{
  double ms = n->delay_ms;
  if (n->dser)
    ms = ser_at(n->dser, (double) ((now > n->dt0) ? now - n->dt0 : 0) /
                         1000000.0);
  return (uint64_t) (ms * 1000.0);
}

/* the qos classes by pcp, 0 for a frame with no tag */
void qos_defaults(t_qos *q)
{
  static const int map[8] = { qos_be, qos_be, qos_af, qos_af, qos_af,
                              qos_ef, qos_sig, qos_nm };
  static const int size[SAT_NB_QOS] = { 1000, 3000, 1000, 2000, 6000 };
  memcpy(q->map, map, sizeof(map));
  memcpy(q->size, size, sizeof(size));
  q->dflt = 0;
  q->dscp = 0;
}

/* dscp of an ip frame with no tag: CS7 nm, CS6 sig, EF VA CS5 ef, AFxy and
   CS2-CS4 af, else the class of the pcp of a frame with no tag */
static int qos_of_dscp(t_qos *q, int dscp)
{
  if (dscp >= 56)
    return qos_nm;
  if (dscp >= 48)
    return qos_sig;
  if ((dscp == 46) || (dscp == 44) || (dscp == 40))
    return qos_ef;
  if ((dscp >= 10) && (dscp <= 38))
    return qos_af;
  return q->map[q->dflt];
}

/* the pcp of 802.1Q or 802.1ad, the dscp of an ip frame with no tag when
   asked, else the pcp of a frame with no tag */
int qos_of_frame(t_qos *q, uint8_t *d, int len)
{
  int et;
  if (len < 16)
    return q->map[q->dflt];
  et = (d[12] << 8) | d[13];
  if ((et == 0x8100) || (et == 0x88a8) || (et == 0x9100))
    return q->map[d[14] >> 5];
  if (q->dscp && (et == 0x0800) && ((d[14] >> 4) == 4))
    return qos_of_dscp(q, d[15] >> 2);
  if (q->dscp && (et == 0x86dd) && ((d[14] >> 4) == 6))
    return qos_of_dscp(q, (((d[14] & 0x0f) << 4) | (d[15] >> 4)) >> 2);
  return q->map[q->dflt];
}

/* what the emulation lost, a frame under its threshold, a queue full, a
   terminal reset: a pdu put back wrong while it did not move is a fault */
uint64_t g_sat_lost;

void sat_lost(void)
{
  g_sat_lost += 1;
}

/* who: st<who> when > 0, gw<-who> when < 0, the sat when 0 */
void who_word(int who, char *w, int len)
{
  if (who > 0)
    snprintf(w, len, " st%d", who);
  else if (who < 0)
    snprintf(w, len, " gw%d", -who);
  else
    w[0] = 0;
}

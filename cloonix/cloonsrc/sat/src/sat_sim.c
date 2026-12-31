/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* Simulated terminals of a gateway, random or of a trace file: logons and
   capacity requests of terminals of no lan, a load on the dama; the events
   of the dama kept as a trace. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "io_clownix.h"
#include "sat.h"

enum { cr_vbdc = 0, cr_rbdc = 1 };

/* one line of a trace: SF<n> LOGON st<id> rt= rbdc= vbdc=, SF<n> CR st<id>
   cr= type=, SF<n> LOGOFF st<id>; 0 for a comment or a blank */
static int trace_line(char *line, t_ev *e)
{
  int n = 0;
  memset(e, 0, sizeof(t_ev));
  while ((*line == ' ') || (*line == '\t'))
    line++;
  if ((!*line) || (*line == '#') || (*line == '\r'))
    return 0;
  if ((sscanf(line, "SF%d LOGON st%d rt=%d rbdc=%d vbdc=%d%n", &(e->sf),
              &(e->id), &(e->a), &(e->b), &(e->c), &n) == 5) && n)
    e->kind = ev_logon;
  else if ((sscanf(line, "SF%d CR st%d cr=%d type=%d%n", &(e->sf), &(e->id),
                   &(e->a), &(e->b), &n) == 4) && n)
    e->kind = ev_cr;
  else if ((sscanf(line, "SF%d LOGOFF st%d%n", &(e->sf), &(e->id), &n) == 2)
           && n)
    e->kind = ev_logoff;
  else
    return -1;
  line += n;
  while ((*line == ' ') || (*line == '\t') || (*line == '\r'))
    line++;
  if (*line || (e->sf < 0) || (e->id < 1) || (e->id > 65535) ||
      (e->a < 0) || (e->b < 0) || (e->c < 0) || (e->a > SAT_SIM_KBPS) ||
      (e->b > SAT_SIM_KBPS) || (e->c > SAT_SIM_KBPS) ||
      ((e->kind == ev_cr) && (e->b != cr_vbdc) && (e->b != cr_rbdc)))
    return -1;
  return 1;
}

/* <n>:<cra>:<rbdc>:<vbdc>:<mean>:<amplitude>: 0 when it is one */
static int random_spec(char *spec, int *par)
{
  char *p = spec, *end;
  long v;
  int i;
  for (i = 0; i < 6; i++)
    {
    v = strtol(p, &end, 10);
    if ((end == p) || (v < 0) || (v > SAT_SIM_KBPS) ||
        (*end != ((i < 5) ? ':' : 0)))
      return -1;
    par[i] = (int) v;
    p = end + 1;
    }
  if ((par[0] < 1) || (par[0] > SAT_SIM_MAX) || (par[5] > 2 * par[4]))
    return -1;
  return 0;
}

/* off, <n>:<cra>:<rbdc>:<vbdc>:<mean>:<amplitude>, or a trace file */
int sim_check(char *spec, char *text, char *why, int len)
{
  char *dup, *line, *save = NULL;
  int par[6], ln = 0, last = 0, r;
  t_ev e;
  if (!text)
    {
    if ((!strcmp(spec, "off")) || (!random_spec(spec, par)))
      return 0;
    snprintf(why, len, "dama_simu=%s: off, <terminals 1..%d>:<cra>:<rbdc>:"
             "<vbdc>:<mean kb/s>:<amplitude kb/s, at most twice the mean>, "
             "each 0..%d, or a trace file", spec, SAT_SIM_MAX, SAT_SIM_KBPS);
    return -1;
    }
  dup = item_dup(text);
  for (line = strtok_r(dup, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save))
    {
    ln += 1;
    r = trace_line(line, &e);
    if (r < 0)
      snprintf(why, len, "dama_simu=%s: line %d is not SF<n> LOGON st<id> "
               "rt=<kb/s> rbdc=<kb/s> vbdc=<kb>, SF<n> CR st<id> cr=<value> "
               "type=<0 vbdc|1 rbdc> or SF<n> LOGOFF st<id>, each value %d "
               "at most", spec, ln, SAT_SIM_KBPS);
    else if ((r > 0) && (e.sf < last))
      snprintf(why, len, "dama_simu=%s: line %d, SF%d after SF%d: the "
               "superframes grow", spec, ln, e.sf, last);
    else
      {
      if (r > 0)
        last = e.sf;
      continue;
      }
    free(dup);
    return -1;
    }
  free(dup);
  return 0;
}

static t_sim *sim_find(t_spot *p, int id)
{
  int i;
  for (i = 0; i < p->nb_sim; i++)
    if (p->sim[i].id == id)
      return &(p->sim[i]);
  return NULL;
}

static void sim_logon(t_spot *p, int spot, int id, int cra, int rbdc,
                      int vbdc)
{
  t_sim *m = sim_find(p, id);
  if ((!m) && (p->nb_sim == SAT_SIM_MAX))
    {
    warn_bound("its simulated terminals are 1000, a logon is refused", -spot);
    return;
    }
  if (!m)
    {
    if (!p->sim)
      {
      p->sim = item_alloc(SAT_SIM_MAX * sizeof(t_sim));
      }
    m = &(p->sim[p->nb_sim++]);
    }
  memset(m, 0, sizeof(t_sim));
  m->id = id;
  m->cra = cra;
  m->rbdc_max = rbdc;
  m->vbdc_max = vbdc;
  ev_add(p, ev_logon, id, cra, rbdc, vbdc);
}

static void sim_logoff(t_spot *p, int id)
{
  t_sim *m = sim_find(p, id);
  if (!m)
    warn_bound("a logoff of its trace for a terminal not logged on, skipped",
               -(int) (p - g_sat.spot));
  else
    {
    *m = p->sim[p->nb_sim - 1];
    p->nb_sim -= 1;
    ev_add(p, ev_logoff, id, 0, 0, 0);
    }
}

static void sim_cr(t_spot *p, int id, int val, int type)
{
  t_sim *m = sim_find(p, id);
  int sync_sf = (int) (g_sat.sync_ms / g_sat.rtn_ms);
  if (!m)
    {
    warn_bound("a request of its trace for a terminal not logged on, "
               "skipped", -(int) (p - g_sat.spot));
    return;
    }
  if (type == cr_rbdc)
    {
    m->rbdc_req = val;
    m->rbdc_expire = p->sf + sync_sf + 1;
    }
  else
    {
    m->vbdc_vol += val;
    if (m->vbdc_vol > 10.0 * m->vbdc_max)
      m->vbdc_vol = 10.0 * m->vbdc_max;
    }
  ev_add(p, ev_cr, id, val, type, 0);
}

static void sim_free(t_spot *p)
{
  free(p->sim);
  free(p->sim_text);
  p->sim = NULL;
  p->sim_text = NULL;
  p->nb_sim = 0;
  p->sim_mode = sim_off;
  memset(p->sim_file, 0, sizeof(p->sim_file));
}

/* the terminals of a random simulation log on at once, those of a trace
   at their superframe */
void sim_set(t_spot *p, char *spec, char *text)
{
  int i, spot = (int) (p - g_sat.spot);
  sim_free(p);
  if (text)
    {
    p->sim_mode = sim_file;
    snprintf(p->sim_file, sizeof(p->sim_file), "%s", spec);
    p->sim_text = item_dup(text);
    p->sim_line = 0;
    p->sim_sf0 = p->sf;
    }
  else if (!random_spec(spec, p->sim_par))
    {
    p->sim_mode = sim_random;
    for (i = 0; i < p->sim_par[0]; i++)
      sim_logon(p, spot, SAT_OBP + 1 + i, p->sim_par[1], p->sim_par[2],
                p->sim_par[3]);
    }
}

/* the next line of the trace from sim_line, its length with its end of
   line in adv; NULL at the end */
static char *trace_next(t_spot *p, char *buf, int len, int *adv)
{
  char *s = p->sim_text + p->sim_line, *nl;
  int n;
  if (!*s)
    return NULL;
  nl = strchr(s, '\n');
  n = nl ? (int) (nl - s) : (int) strlen(s);
  *adv = n + (nl ? 1 : 0);
  snprintf(buf, len, "%.*s", n, s);
  return buf;
}

/* each superframe: the requests of a random simulation every sync, the
   lines of a trace whose superframe has come */
void sim_tick(t_spot *p, int spot)
{
  int sync_sf = (int) (g_sat.sync_ms / g_sat.rtn_ms), i, val, n, adv;
  char buf[200], *line;
  t_ev e;
  if (sync_sf < 1)
    sync_sf = 1;
  if ((p->sim_mode == sim_random) && ((p->sf % sync_sf) == 0))
    for (i = 0; i < p->nb_sim; i++)
      {
      val = p->sim_par[4];
      if (p->sim_par[5])
        val = p->sim_par[4] - p->sim_par[5] / 2 +
              (int) (drand48() * p->sim_par[5]);
      sim_cr(p, p->sim[i].id, (val < 0) ? 0 : val, cr_rbdc);
      }
  if (p->sim_mode != sim_file)
    return;
  while ((line = trace_next(p, buf, sizeof(buf), &adv)) != NULL)
    {
    n = trace_line(line, &e);
    if (n < 0)
      warn_bound("a line of its trace it cannot read, skipped", -spot);
    else if (n > 0)
      {
      if (e.sf > p->sf - p->sim_sf0)
        return;
      if (e.kind == ev_logon)
        sim_logon(p, spot, e.id, e.a, e.b, e.c);
      else if (e.kind == ev_cr)
        sim_cr(p, e.id, e.a, e.b);
      else
        sim_logoff(p, e.id);
      }
    p->sim_line += adv;
    }
}

void ev_add(t_spot *p, int kind, int id, int a, int b, int c)
{
  t_ev *e = &(p->ev[p->ev_next]);
  e->sf = p->sf;
  e->kind = kind;
  e->id = id;
  e->a = a;
  e->b = b;
  e->c = c;
  p->ev_next = (p->ev_next + 1) % SAT_EVT_MAX;
  if (p->nb_ev < SAT_EVT_MAX)
    p->nb_ev += 1;
}

#define APP(...) do { if (n < len) n += snprintf(out + n, len - n, __VA_ARGS__); } while (0)

/* the cra, rbdc and vbdc a terminal logs on with: simulated, of the spot,
   or none known */
static void logon_of(t_spot *p, int id, int *rt, int *rbdc, int *vbdc)
{
  t_sim *m = sim_find(p, id);
  t_st *s = ((id >= 1) && (id <= g_sat.nb_st)) ? &(g_sat.st[id]) : NULL;
  *rt = *rbdc = *vbdc = 0;
  if (m)
    {
    *rt = m->cra;
    *rbdc = m->rbdc_max;
    *vbdc = m->vbdc_max;
    }
  else if (s && (&(g_sat.spot[s->spot]) == p))
    {
    *rt = s->cra;
    *rbdc = s->rbdc_max;
    *vbdc = s->vbdc_max;
    }
}

/* the events of each gateway, oldest first, superframes counted from the
   first shown, a logon at SF0 for a terminal logged on before: a trace
   dama_simu replays */
int ev_show(char *out, int len)
{
  int i, k, j, n = 0, nb, sf0, nid, rt, rbdc, vbdc;
  int ids[200];
  t_spot *p;
  t_ev *e;
  APP("# events of the dama of sat %s, a trace dama_simu reads",
      get_item_name());
  for (i = 1; i <= g_sat.nb_gw; i++)
    {
    p = &(g_sat.spot[i]);
    nb = (p->nb_ev > 200) ? 200 : p->nb_ev;
    APP("\n# gw%d, superframe %d, %d events, the last %d", i, p->sf,
        p->nb_ev, nb);
    /* a terminal whose logon is before the window logs on at its start */
    for (k = 0, nid = 0; k < nb; k++)
      {
      e = &(p->ev[(p->ev_next - nb + k + SAT_EVT_MAX) % SAT_EVT_MAX]);
      for (j = 0; (j < nid) && (ids[j] != e->id); j++);
      if (j < nid)
        continue;
      ids[nid++] = e->id;
      if (e->kind != ev_logon)
        {
        logon_of(p, e->id, &rt, &rbdc, &vbdc);
        APP("\nSF0 LOGON st%d rt=%d rbdc=%d vbdc=%d", e->id, rt, rbdc, vbdc);
        }
      }
    for (k = 0, sf0 = -1; k < nb; k++)
      {
      j = (p->ev_next - nb + k + SAT_EVT_MAX) % SAT_EVT_MAX;
      e = &(p->ev[j]);
      if (sf0 < 0)
        sf0 = e->sf;
      if (e->kind == ev_logon)
        APP("\nSF%d LOGON st%d rt=%d rbdc=%d vbdc=%d", e->sf - sf0, e->id,
            e->a, e->b, e->c);
      else if (e->kind == ev_cr)
        APP("\nSF%d CR st%d cr=%d type=%d", e->sf - sf0, e->id, e->a, e->b);
      else
        APP("\nSF%d LOGOFF st%d", e->sf - sf0, e->id);
      }
    }
  if (n >= len)
    KERR("WARNING sat %s: show events cut at %d bytes", get_item_name(), len);
  return n;
}

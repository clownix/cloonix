/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The system: its cells, its pdns, its ues and their core; one slot of
   1000 >> mu us after the other, the tti of the lte a ms, the frames of
   the lans in and out, show and its events. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/resource.h>

#include "io_clownix.h"
#include "lte.h"

t_lte g_lte;
const t_rat *g_rat = &g_rat_lte;

typedef struct t_ev
{
  uint64_t t;
  int kind;
  int ue;
  int enb;
  int v;
} t_ev;

static t_ev g_ev[LTE_EVT_MAX];
static int g_ev_nb;
static int g_ev_next;
static uint64_t g_t0;

int side_of_pdn(int p)
{
  return p - 1;
}

int side_of_ue(int u)
{
  return g_lte.nb_pdn + u - 1;
}

void ev_add(int kind, int ue, int enb, int v)
{
  t_ev *e = &(g_ev[g_ev_next]);
  e->t = g_lte.now;
  e->kind = kind;
  e->ue = ue;
  e->enb = enb;
  e->v = v;
  g_ev_next = (g_ev_next + 1) % LTE_EVT_MAX;
  if (g_ev_nb < LTE_EVT_MAX)
    g_ev_nb += 1;
}

/* the word of a value of a table, "?" and a warning for one off it */
const char *word_of(const char **w, int nb, int k, const char *what)
{
  if ((k >= 0) && (k < nb))
    return w[k];
  warn_bound(what, 0);
  return "?";
}

static const char *lte_ev_word(int k)
{
  static const char *w[] = { "?", "attach", "detach", "connected", "idle",
                             "paging", "service", "handover", "rlf", "reject",
                             "auth_fail", "ra_fail", "session", "inactive",
                             "resume", "ran_paging", "scg_add",
                             "scg_release" };
  return word_of(w, ev_scg_release + 1, (k > 0) ? k : -1,
                 "an event of a kind not known, shown as ?");
}

/* the last 200 events, the oldest first */
int ev_show(char *out, int len)
{
  int i, k, n = 0, first = (g_ev_nb > 200) ? g_ev_nb - 200 : 0;
  char cn[16];
  t_ev *e;
  n += snprintf(out + n, len - n, "# events of %s %s, %d", get_item_kind(),
                get_item_name(), g_ev_nb);
  for (i = first; (i < g_ev_nb) && (n < len - 80); i++)
    {
    k = (g_ev_next - g_ev_nb + i + LTE_EVT_MAX) % LTE_EVT_MAX;
    e = &(g_ev[k]);
    n += snprintf(out + n, len - n, "\n%.3f %s ue%d %s %d",
                  (double) (e->t - g_t0) / 1e6, g_rat->ev_word(e->kind),
                  e->ue, cell_name(e->enb, cn, sizeof(cn)), e->v);
    }
  return n;
}

/* the slots of an lte cell: its configuration in band 40, none in fdd */
void enb_tdd_set(t_enb *e)
{
  e->tdd_n = 0;
  if (earfcn_tdd(e->earfcn))
    {
    snprintf(e->tdd, sizeof(e->tdd), "%s", lte_tdd_pattern(e->tdd_cfg));
    e->tdd_n = 10;
    }
}

/* cell k: 500 m from the one before, 10 MHz, band 7, 46 dBm */
static void enb_defaults(t_enb *e, int k)
{
  memset(e, 0, sizeof(t_enb));
  e->power = 1;
  e->x = (k - 1) * 500.0;
  e->tx_dbm = 46.0;
  e->gain = 15.0;
  e->az = -1;
  e->tilt = -1;
  e->bw10 = 100;
  e->nprb = 50;
  e->earfcn = 3350;
  e->tdd_cfg = 2;
  e->beams = 1;
  e->tm = 1;
  e->pci = k;
  e->rnti_next = 0x46;
}

/* ue k: 100 m from its cell, the cells of the item in turn */
static void ue_defaults(t_ue *ue, int k)
{
  t_enb *e = &(g_lte.enb[1 + (k - 1) % (g_lte.nb_enb - g_lte.nb_gnb)]);
  double a = (k * 37.0) * M_PI / 180.0;
  int l;
  for (l = 0; l < LTE_NB_LC; l++)
    rb_free(&(ue->rb[l]));
  path_free(ue->mv.path);
  pq_flush(&(ue->ulq));
  memset(ue, 0, sizeof(t_ue));
  ue->id = k;
  ue->mv.x = e->x + 100.0 * cos(a);
  ue->mv.y = e->y + 100.0 * sin(a);
  ue->mv.move_t = g_lte.now;
  ue->apn = 1;
  ue->ulq.max = LTE_ULQ_MAX;
  usim_defaults(ue, k);
  ue_mac_addr(ue, k);
}

/* nb_enb cells of the item, nb_gnb en-gnbs after them */
void lte_init(int nb_enb, int nb_gnb, int nb_pdn, int nb_ue)
{
  static int again;
  int i;
  if ((nb_enb + nb_gnb > LTE_MAX_ENB) ||
      (nb_gnb && (nb_ue > LTE_MAX_UE / 2)))
    KOUT("ERROR %s %s: %d cells and %d en-gnbs, %d ues", get_item_kind(),
         get_item_name(), nb_enb, nb_gnb, nb_ue);
  /* zeros at its start: not written, a ue not there takes no memory */
  if (again++)
    memset(&g_lte, 0, sizeof(t_lte));
  g_rat_item = g_rat;
  g_lte.nb_enb = nb_enb + nb_gnb;
  g_lte.nb_gnb = nb_gnb;
  g_lte.nb_pdn = nb_pdn;
  g_lte.nb_ue = nb_ue;
  g_lte.sched = sch_pf;
  g_lte.pf = 1.0;
  g_lte.seed = 1;
  g_lte.pathloss = pl_urban;
  g_lte.inactivity = 30000;
  g_lte.s1_ms = 2.0;
  g_lte.ho = 1;
  g_lte.a3 = 3.0;
  g_lte.ttt = 480;
  g_lte.mcc = 1;
  g_lte.mnc = 1;
  g_lte.tac = 7;
  g_lte.teid_next = 1;
  rnd_seed(g_lte.seed);
  g_ev_nb = g_ev_next = 0;
  g_t0 = 0;
  for (i = 1; i <= nb_enb + nb_gnb; i++)
    enb_defaults(&(g_lte.enb[i]), i);
  for (i = 1; i <= nb_pdn; i++)
    pdn_defaults(&(g_lte.pdn[i]), i);
  for (i = 1; i <= nb_ue; i++)
    {
    ue_defaults(&(g_lte.ue[i]), i);
    g_lte.emm[i].pagq.max = LTE_PAGQ_MAX;
    }
  endc_init();
  g_rat->defaults();
  for (i = 1; i <= nb_ue; i++)
    ue_power(i, 1);
}

static void lte_defaults(void)
{
}

void lte_rx(int side, uint8_t *d, int len)
{
  if ((side < 0) || (side >= g_lte.nb_pdn + g_lte.nb_ue))
    KOUT("ERROR %s %s: a frame of side %d", get_item_kind(), get_item_name(),
         side);
  if (side < g_lte.nb_pdn)
    pdn_rx(side + 1, d, len);
  else
    modem_rx(side - g_lte.nb_pdn + 1, d, len);
}

/* the rates of the last second, Mbit/s */
static void rates(void)
{
  int k;
  for (k = 1; k <= g_lte.nb_enb; k++)
    {
    g_lte.enb[k].dl_rate = g_lte.enb[k].rate_dl_b * 8e-6;
    g_lte.enb[k].ul_rate = g_lte.enb[k].rate_ul_b * 8e-6;
    g_lte.enb[k].rate_dl_b = g_lte.enb[k].rate_ul_b = 0;
    }
  for (k = 1; k <= g_lte.nb_ue; k++)
    {
    g_lte.ue[k].dl_rate = g_lte.ue[k].rate_dl_b * 8e-6;
    g_lte.ue[k].ul_rate = g_lte.ue[k].rate_ul_b * 8e-6;
    g_lte.ue[k].rate_dl_b = g_lte.ue[k].rate_ul_b = 0;
    }
}

/* the ues, their legs past nb_ue, and the cells each under its rat */
static void tti_run(void)
{
  uint64_t t = ms_now();
  int k, first = sf_first();
  part("core");
  s1_tick();
  mme_tick();
  part("radio");
  if (first && !(t % 10))
    radio_tick();
  for (k = 1; k <= g_lte.nb_uex; k++)
    radio_fading(k);
  part("ue_rrc");
  for (k = 1; k <= g_lte.nb_ue; k++)
    ue_rrc_tti(k);
  for (k = g_lte.nb_ue + 1; k <= g_lte.nb_uex; k++)
    leg_tti(k);
  part("ue_mac");
  for (k = 1; k <= g_lte.nb_uex; k++)
    {
    rat_ue(k);
    ue_mac_tti(k);
    }
  for (k = 1; k <= g_lte.nb_uex; k++)
    {
    rat_ue(k);
    ue_tti_tx(k);
    }
  rat_item();
  part("cell_mac");
  ul_ifc_update();
  for (k = 1; k <= g_lte.nb_enb; k++)
    {
    rat_cell(k);
    enb_tti(k);
    }
  rat_item();
  part("core");
  for (k = 1; k <= g_lte.nb_ue; k++)
    modem_flush(k);
  if (first && !(t % 100))
    for (k = 1; k <= g_lte.nb_pdn; k++)
      pdn_tick(k);
  if (first && !(t % 1000))
    rates();
  part("tick");
}

/* ms on a cpu and ms waiting for one, from schedstat, and the major
   faults; 0 if unknown */
static int sched_take(long *run, long *wait, long *flt)
{
  static int fd = -2;
  char buf[96];
  unsigned long long r, w;
  struct rusage ru;
  ssize_t len = 0;
  *run = *wait = 0;
  *flt = getrusage(RUSAGE_SELF, &ru) ? 0 : ru.ru_majflt;
  if (fd == -2)
    {
    fd = open("/proc/self/schedstat", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
      KERR("WARNING /proc/self/schedstat: %s, late ticks said without "
           "their cpu facts", strerror(errno));
    }
  if (fd >= 0)
    {
    len = pread(fd, buf, sizeof(buf) - 1, 0);
    if (len > 0)
      {
      buf[len] = 0;
      if (sscanf(buf, "%llu %llu", &r, &w) == 2)
        {
        *run = r / 1000000;
        *wait = w / 1000000;
        return 1;
        }
      }
    KERR("WARNING /proc/self/schedstat unread (%zd), late ticks said "
         "without their cpu facts", len);
    close(fd);
    fd = -1;
    }
  return 0;
}

/* the slots due, of 1000 >> mu us of its clock */
void lte_tick(uint64_t now)
{
  uint64_t slot = 1000 >> g_lte.mu;
  static long run0, wait0, flt0;
  static unsigned int beats;
  static char late[256];
  long run, wait, flt, gap, on, queued;
  int n, known;
  if (!g_lte.tti_t)
    {
    g_lte.tti_t = now;
    g_t0 = now;
    }
  if (now > g_lte.tti_t + LTE_LATE_MAX * 1000)
    {
    /* one buffer, one key of warn_bound: the facts of the latest */
    gap = (long) ((now - g_lte.now) / 1000);
    known = sched_take(&run, &wait, &flt);
    on = run - run0;
    queued = wait - wait0;
    n = snprintf(late, sizeof(late), "the ticks are %ld ms late, more than "
                 "the %d ms it catches up, its clock starts again from now: "
                 "%ld ms since the last tick",
                 (long) ((now - g_lte.tti_t) / 1000), LTE_LATE_MAX, gap);
    if (known)
      snprintf(late + n, sizeof(late) - n, ", %ld on a cpu, %ld waiting for "
               "one, %ld asleep, %ld major faults", on, queued,
               (gap > on + queued) ? gap - on - queued : 0, flt - flt0);
    warn_bound(late, 0);
    g_lte.late += 1;
    g_lte.tti_t = now - slot;
    beats = 0;
    }
  /* a beat in 17, not always one that part_turn times: 5 us each, for some
     ms more in a line that speaks of 200 */
  if (!(beats++ % 17))
    {
    part("schedstat");
    sched_take(&run0, &wait0, &flt0);
    part("tick");
    }
  while (now >= g_lte.tti_t + slot)
    {
    g_lte.tti_t += slot;
    g_lte.now = g_lte.tti_t;
    tti_run();
    g_lte.tti += 1;
    }
  g_lte.now = now;
  part("capture");
  sky_flush();
}

static const char *rrc_word(int s)
{
  static const char *w[] = { "off", "idle", "connecting", "connected",
                             "handover", "inactive" };
  return word_of(w, rrc_inactive + 1, s,
                 "an rrc state not known, shown as ?");
}

static const char *emm_word(int s)
{
  static const char *w[] = { "deregistered", "authenticating", "securing",
                             "accepting", "registered" };
  return word_of(w, emm_reg + 1, s, "an emm state not known, shown as ?");
}

static const char *fd_word(int f)
{
  static const char *w[] = { "off", "epa5", "eva70", "etu300" };
  return word_of(w, fd_etu300 + 1, f, "a fading not known, shown as ?");
}

static int ctx_nb(int c)
{
  int u, n = 0;
  for (u = 1; u <= g_lte.nb_uex; u++)
    if (g_lte.enb[c].ctx[u] && (g_lte.enb[c].ctx[u]->state == cx_conn))
      n += 1;
  return n;
}

/* what a cell of an lte and of an nr shows from its load on, cfi the word
   of its control region set */
static int cell_show_tail(int c, char *out, int n, int len, const char *cfi)
{
  t_enb *e = &(g_lte.enb[c]);
  n += snprintf(out + n, len - n, " load=%d ues=%d dl_mbps=%.2f ul_mbps=%.2f "
                "dl_tb=%lu dl_lost=%lu ul_tb=%lu ul_lost=%lu prach=%lu "
                "coll=%lu ho_in=%lu ho_out=%lu pdcch_full=%lu", e->load,
                ctx_nb(c), e->dl_rate, e->ul_rate, e->dl_tb, e->dl_lost,
                e->ul_tb, e->ul_lost, e->prach, e->coll, e->ho_in, e->ho_out,
                e->pdcch_full);
  if (e->cfi_fix)
    n += snprintf(out + n, len - n, " %s_fix=%d", cfi, e->cfi_fix);
  if (e->az >= 0)
    n += snprintf(out + n, len - n, " az=%g", e->az);
  if (e->tilt >= 0)
    n += snprintf(out + n, len - n, " tilt=%g", e->tilt);
  return n;
}

static int cell_show(int c, char *out, int n, int len)
{
  t_enb *e = &(g_lte.enb[c]);
  char w[24], tdd[8];
  n += snprintf(out + n, len - n, "\n%s power=%s x=%g y=%g",
                cell_name(c, w, sizeof(w)), e->power ? "on" : "off", e->x,
                e->y);
  if (cell_gnb(c) || (g_rat_item == &g_rat_nr))
    {
    n += snprintf(out + n, len - n, " band=n%d tdd=%s bw=%d prb=%d arfcn=%d "
                  "tx=%g gain=%g coreset=%d", e->band,
                  e->tdd_n ? e->tdd : "off", e->bw10 / 10, e->nprb, e->earfcn,
                  e->tx_dbm, e->gain, e->cfi);
    n = cell_show_tail(c, out, n, len, "coreset");
    if (e->beams > 1)
      n += snprintf(out + n, len - n, " beams=%d", e->beams);
    return n;
    }
  snprintf(tdd, sizeof(tdd), "%d", e->tdd_cfg);
  n += snprintf(out + n, len - n, " bw=%g prb=%d earfcn=%d tdd=%s tx=%g "
                "gain=%g tm=%d cfi=%d", e->bw10 / 10.0, e->nprb, e->earfcn,
                e->tdd_n ? tdd : "off", e->tx_dbm, e->gain, e->tm, e->cfi);
  return cell_show_tail(c, out, n, len, "cfi");
}

static int pdn_show(int k, char *out, int n, int len)
{
  t_pdn *p = &(g_lte.pdn[k]);
  int nr = (g_rat_item == &g_rat_nr), i, nat;
  char a[20], b[20], g[20], d[20], w[32], s6[48];
  uint8_t a6[16];
  for (i = 0, nat = 0; i < LTE_NAT_MAX; i++)
    nat += p->nt[i].used;
  n += snprintf(out + n, len - n, "\n%s%d %s=%s", g_rat_item->net, k,
                nr ? "dnn" : "apn", p->apn);
  if (nr)
    n += snprintf(out + n, len - n, " sst=%d", p->sst);
  if (nr && (p->sd >= 0))
    n += snprintf(out + n, len - n, " sd=%06x", p->sd);
  n += snprintf(out + n, len - n, " ip=%s/%d gw=%s pool=%s/%d nat=%s dns=%s "
                "%s=%s bindings=%d tx_bytes=%lu rx_bytes=%lu drops=%lu",
                ip_str(p->ip, a), p->plen, p->gw ? ip_str(p->gw, g) : "none",
                ip_str(p->pool, b), p->pool_len, p->nat ? "on" : "off",
                ip_str(p->dns, d), nr ? "qos" : "bearer",
                tft_word(&(p->bearer), w, sizeof(w)), nat, p->tx_bytes,
                p->rx_bytes, p->drops);
  if (!p->v6)
    return n + snprintf(out + n, len - n, " ipv6=off");
  n += snprintf(out + n, len - n, " ipv6=on ip6=%s/64",
                ip6_str(p->ip6, s6, sizeof(s6)));
  n += snprintf(out + n, len - n, " pool6=%s/48",
                ip6_str(p->pool6, s6, sizeof(s6)));
  memset(a6, 0, 16);
  return n + snprintf(out + n, len - n, " gw6=%s", memcmp(p->gw6, a6, 16) ?
                      ip6_str(p->gw6, s6, sizeof(s6)) : "none");
}

static int ue_show(int k, char *out, int n, int len)
{
  static const char *suci[] = { "null", "a", "b" };
  static const char *sess[] = { "none", "asked", "up" };
  t_ue *ue = &(g_lte.ue[k]);
  t_ctx *cx = (ue->cell > 0) ? g_lte.enb[ue->cell].ctx[k] : NULL;
  int nr = (g_rat_item == &g_rat_nr), c;
  char a[20], s6[48];
  uint8_t a6[16];
  double x, y;
  move_position(&(ue->mv), g_lte.now, &x, &y);
  n += snprintf(out + n, len - n, "\nue%d power=%s %s %s cell=%d rnti=0x%x "
                "ip=%s %s=%d", k, ue->power ? "on" : "off",
                rrc_word(ue->rrc), emm_word(ue->emm), ue->cell, ue->rnti,
                ue->ip ? ip_str(ue->ip, a) : "none", g_rat_item->ue_net,
                ue->apn);
  if (nr)
    n += snprintf(out + n, len - n, " session=%s", sess[ue->sess]);
  n += snprintf(out + n, len - n, " x=%.1f y=%.1f speed=%g heading=%g "
                "rsrp=%.1f sinr=%.1f cqi=%d dl_mbps=%.2f ul_mbps=%.2f "
                "tx=%lu rx=%lu tx_bytes=%lu rx_bytes=%lu ho=%lu "
                "rlf=%lu %s=%s", x, y, ue->mv.speed, ue->mv.heading,
                (ue->cell > 0) ? ue->rsrp[ue->cell] : -200.0,
                (ue->cell > 0) ? dl_sinr(k, ue->cell, 0) : -100.0,
                cx ? cx->cqi : 0, ue->dl_rate, ue->ul_rate, ue->tx_pk,
                ue->rx_pk, ue->tx_bytes, ue->rx_bytes, ue->ho, ue->rlf,
                g_rat_item->ue_id, ue->imsi);
  if (nr)
    n += snprintf(out + n, len - n, " suci=%s sst=%d", suci[ue->suci],
                  ue->sst);
  if (move_alt(&(ue->mv), g_lte.now) > 0)
    {
    n += snprintf(out + n, len - n, " alt=%g",
                  round(move_alt(&(ue->mv), g_lte.now) * 10) / 10);
    if (move_climb(&(ue->mv), g_lte.now))
      n += snprintf(out + n, len - n, " climb=%g", ue->mv.climb);
    n += snprintf(out + n, len - n, " rsrp_cells=");
    for (c = 1; c <= g_lte.nb_enb; c++)
      n += snprintf(out + n, len - n, "%s%.1f", (c > 1) ? "," : "",
                    g_lte.enb[c].power ? (ue->meas_ok ? ue->rsrp[c] :
                                          rsrp_of(k, c)) : -200.0);
    }
  if (ue->loss)
    n += snprintf(out + n, len - n, " loss=%g", ue->loss);
  if (ue->beam >= 0)
    n += snprintf(out + n, len - n, " beam=%d beam_switches=%lu", ue->beam,
                  ue->bsw);
  if (ue->indoor)
    n += snprintf(out + n, len - n, " indoor=%s",
                  (ue->indoor == o2i_low) ? "low" : "high");
  if (ue->fading)
    n += snprintf(out + n, len - n, " fading=%s", fd_word(ue->fading));
  if (ue->rlf_on && ue->rlf_off)
    n += snprintf(out + n, len - n, " rlf_cycle=%d:%d", ue->rlf_on,
                  ue->rlf_off);
  if (ue->mv.path)
    n += snprintf(out + n, len - n, " path=%s", ue->mv.path_file);
  if (ue->ip_static)
    n += snprintf(out + n, len - n, " ip_static=%s",
                  ip_str(ue->ip_static, a));
  if (ue->usim_k_set)
    n += snprintf(out + n, len - n, " usim_k=set");
  if (ue->ip6on)
    {
    memset(a6, 0, 16);
    memcpy(a6, ue->pfx6, 8);
    n += snprintf(out + n, len - n, " ip6=%s",
                  (ue->ip6on == 2) ? ip6_str(a6, s6, sizeof(s6)) :
                  "waiting");
    if (ue->ip6on == 2)
      n += snprintf(out + n, len - n, "/64");
    }
  if (ue->tft.qci)
    n += snprintf(out + n, len - n, " %s%d b_tx=%lu b_rx=%lu "
                  "b_late=%lu", nr ? "qos=5qi" : "bearer=qci", ue->tft.qci,
                  ue->b_tx, ue->b_rx, ue->b_late);
  if (ue->ulq.nb)
    n += snprintf(out + n, len - n, " waiting=%d", ue->ulq.nb);
  if (ue->noconn || ue->spoof || ue->v6)
    n += snprintf(out + n, len - n, " noconn=%lu spoof=%lu ipv6=%lu",
                  ue->noconn, ue->spoof, ue->v6);
  if (g_lte.emm[k].paged)
    n += snprintf(out + n, len - n, " paged=%lu page_lost=%lu",
                  g_lte.emm[k].paged, g_lte.emm[k].page_lost);
  if (g_lte.nb_gnb)
    n = endc_show_ue(k, out, n, len);
  return n;
}

/* the slots, the transport blocks of all the cells, those lost, the packets
   that wait for a paging or an uplink */
void lte_counts(char *buf, int len)
{
  uint64_t tb = 0, lost = 0;
  int k, wait = 0;
  for (k = 1; k <= g_lte.nb_enb; k++)
    {
    tb += g_lte.enb[k].dl_tb + g_lte.enb[k].ul_tb;
    lost += g_lte.enb[k].dl_lost + g_lte.enb[k].ul_lost;
    }
  for (k = 1; k <= g_lte.nb_ue; k++)
    wait += g_lte.ue[k].ulq.nb + g_lte.emm[k].pagq.nb;
  snprintf(buf, len, "slots %lu blocks %lu lost %lu waiting %d late %d",
           g_lte.tti, tb, lost, wait, g_lte.late);
}

/* a line for the item, one per cell, one per net, one per ue */
int lte_show(char *out, int len)
{
  static const char *pl[] = { "urban", "rural", "free", "uma", "rma",
                              "umi" };
  int nr = (g_rat_item == &g_rat_nr), k, n;
  n = snprintf(out, len, "%s %s %ss=%d", g_rat_item->name, get_item_name(),
               g_rat_item->cell, g_lte.nb_enb - g_lte.nb_gnb);
  if (g_lte.nb_gnb)
    n += snprintf(out + n, len - n, " gnbs=%d endc=%s b1=%g", g_lte.nb_gnb,
                  g_lte.endc ? "on" : "off", g_lte.b1);
  n += snprintf(out + n, len - n, " %ss=%d ues=%d", g_rat_item->net,
                g_lte.nb_pdn, g_lte.nb_ue);
  if (nr)
    n += snprintf(out + n, len - n, " scs=%d", 15 << g_lte.mu);
  n += snprintf(out + n, len - n, " sched=%s pf=%g seed=%u pathloss=%s "
                "shadow=%g %s_ms=%g inactivity=%d",
                (g_lte.sched == sch_pf) ? "pf" : "rr", g_lte.pf, g_lte.seed,
                pl[g_lte.pathloss], g_lte.shadow, nr ? "ng" : "s1",
                g_lte.s1_ms, g_lte.inactivity);
  if (nr)
    n += snprintf(out + n, len - n, " inactive=%d", g_lte.inactive);
  n += snprintf(out + n, len - n, " cipher=%s%d ho=%s a3=%g hyst=%g ttt=%d "
                "mcc=%03d mnc=%02d tac=%d capture=%s lost=%lu late=%d",
                nr ? "nea" : "eea", g_lte.eea, g_lte.ho ? "on" : "off",
                g_lte.a3, g_lte.hyst, g_lte.ttt, g_lte.mcc, g_lte.mnc,
                g_lte.tac, sky_is_on() ? "on" : "off", g_lte_lost, g_lte.late);
  for (k = 1; (k <= g_lte.nb_enb) && (n < len - 400); k++)
    n = cell_show(k, out, n, len);
  for (k = 1; (k <= g_lte.nb_pdn) && (n < len - 400); k++)
    n = pdn_show(k, out, n, len);
  for (k = 1; (k <= g_lte.nb_ue) && (n < len - 900); k++)
    n = ue_show(k, out, n, len);
  return n;
}

static int lte_tb_bits(int mcs, int nprb, int nre, int ul)
{
  (void) nre;
  return tbs_bits(mcs_itbs(mcs, ul), nprb);
}

const t_rat g_rat_lte = {
  .name = "lte", .cell = "enb", .net = "pdn", .ue_net = "apn",
  .ue_id = "imsi", .linktype = 148, .magic = 0x4C, .nas_hdr = 6, .s_pucch = 0,
  .cqi_eff = g_cqi_eff, .cqi_of_sinr = cqi_of_sinr,
  .mcs_select = mcs_select, .tb_bits = lte_tb_bits, .nre_dl = nre_dl,
  .nre_ul = nre_ul, .ul_nprb_ok = ul_nprb_ok, .rbg_size = rbg_size,
  .nb_cce = nb_cce, .arfcn_mhz = earfcn_mhz, .mac_pdu_build = mac_pdu_build,
  .mac_pdu_parse = mac_pdu_parse, .bsr_ce = lte_bsr_ce,
  .bsr_read = lte_bsr_read, .sib_put = lte_sib_put, .sky_hdr = lte_sky_hdr,
  .rar_put = lte_rar_put, .rar_get = lte_rar_get, .grant_of = lte_grant_of,
  .grant_dec = lte_grant_dec, .rlc_pending = rlc_pending,
  .rlc_build = rlc_build, .rlc_rx = rlc_rx, .rlc_timers = rlc_timers,
  .sn_mask = LTE_SN - 1, .pdcp_hdr = 1, .drb_bearer = LTE_DRB - 1,
  .key_alg = key_alg, .kenb_of = kenb_of,
  .kenb_star = kenb_star, .nas_attach_req = nas_attach_req,
  .nas_service_req = nas_service_req, .nas_detach_req = nas_detach_req,
  .nas_ue_rx = nas_ue_rx, .core_initial = mme_initial,
  .core_ul_nas = mme_ul_nas, .core_ctx_setup_resp = mme_ctx_setup_resp,
  .gtpu_hdr = lte_gtpu_hdr, .defaults = lte_defaults,
  .keys = { g_lte_item_keys, g_lte_cell_keys, g_lte_net_keys, g_lte_ue_keys },
  .ev_word = lte_ev_word };

/* the item radio_item.c runs; its kind, lte even on its en-gnbs */
char *get_item_kind(void)
{
  return (char *) g_rat_item->name;
}

static uint32_t linktype(void)
{
  return (uint32_t) g_rat_item->linktype;
}

static uint64_t now(void)
{
  return g_lte.now;
}

static int cnf(char *line, char *why, int len)
{
  return lte_cnf(line, why, len, cloonix_get_usec());
}

static void tick(void)
{
  lte_tick(cloonix_get_usec());
}

const t_radio_item g_radio_item = { "lte", TRAF_TAP_BUF_LEN, linktype, now,
                                    cnf, lte_show, ev_show, lte_rx, tick,
                                    lte_counts, NULL, pdn_plugged };

/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* The map of the net: the machines placed on it and their motion, the
   settings of the airs; the air medium is told every place, at each change,
   every 100 ms while a machine moves and every 5 s for all. An ue of an lte
   at a machine is told its place and motion when they part from what it
   was told, and every 5 s. A machine with gps=on is given its place every
   second by its agent, nmea on udp 127.0.0.1; one with follow=on takes its
   place from the RMC and GGA its programs give its agent. An aircraft,
   adsb=<icao>, sends its extended squitters each second to the machines
   of adsb=rx in its radio horizon, raw on tcp 127.0.0.1:30001 by their
   agent. A kvm with bt=<bt> has its controller on that Bluetooth air
   through doorways, its place told the air as an ue its lte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <math.h>
#include <ctype.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "cnt.h"
#include "suid_power.h"
#include "wifi_air.h"
#include "map_move.h"
#include "radio_wifi.h"
#include "a2b.h"
#include "lte.h"
#include "bt.h"
#include "doorways_mngt.h"
#include "doors_rpc.h"
#include "map.h"
#include "ack_pending.h"

int get_glob_req_self_destruction(void);

#define MAP_TICK_MS    100
#define MAP_REFRESH_MS 5000
#define MAP_GPS_MS     1000
#define MAP_NMEA_LEN   32768
#define MAP_AIS_MAX    64
#define MAP_AIS_RANGE_M 40000
#define MAP_AIS_MOVING_MS 2000
#define MAP_AIS_STILL_MS  10000
#define MAP_AIS_STATIC_MS 360000
#define MAP_ADSB_MAX   32
#define MAP_ADSB_ID_MS 5000
#define MAP_ANTENNA_M  10.0
#define MAP_WAIT_MS    5000
#define BT_WAIT_MS     25000
#define BT_BOOT_MS     180000
#define MAP_MAX_AIRS   32
#define MAP_MOVED_M    0.05
#define AIR_WHO        "the air medium"
#define LTE_WHO        "the lte"

typedef struct t_spot
{
  char name[MAX_NAME_LEN];
  t_move mv;
  int power;
  int gps;
  int follow;
  int mmsi;
  uint64_t ais_t;
  uint64_t ais5_t;
  uint32_t icao;
  int adsb_rx;
  uint64_t adsb_id_t;
  double px;
  double py;
  double pz;
  /* the Bluetooth air of a kvm, the place it was told */
  char bt[MAX_NAME_LEN];
  int bt_told;
  double bx;
  double by;
  struct t_spot *next;
} t_spot;

typedef struct t_env
{
  char air[MAX_NAME_LEN];
  int env;
  double fading;
} t_env;

/* an ue of an lte at a machine; first: the wait of its first place */
typedef struct t_link
{
  char lte[MAX_NAME_LEN];
  int ue;
  char machine[MAX_NAME_LEN];
  int first;
  int told;
  double px, py, pv, ph, pz, pc;
  uint64_t pt;
  struct t_link *next;
} t_link;

/* bt= of a kvm: its answer once its controller is on the air or off it */
typedef struct t_bt_wait
{
  char kvm[MAX_NAME_LEN];
  char air[MAX_NAME_LEN];
  int on;
  uint64_t until;
  uint64_t boot_until;
} t_bt_wait;

/* a request of a client in the air medium or in an lte: its answer, or
   MAP_WAIT_MS; one with a bt= then waits for its controller */
typedef struct t_wait
{
  int id;
  int llid;
  int tid;
  const char *who;
  uint64_t until;
  t_bt_wait bt;
  struct t_wait *next;
} t_wait;

/* the keys of a cnf of a machine, checked whole before any is applied: those
   given in has, a bit each, the numbers in nb */
enum { key_x, key_y, key_alt, key_climb, key_speed, key_heading, key_power,
       NB_NUMBERS, key_gps = NB_NUMBERS, key_follow, key_ais, key_adsb,
       key_bt };
#define HAS(a, key) (((a)->has >> (key)) & 1)
#define TXT(nb) TXT_(nb)
#define TXT_(nb) #nb
static const struct { char *key; double lo; double hi; char *is; }
g_number[NB_NUMBERS] = {
  {"x", -MAP_MAX_M, MAP_MAX_M,
   "a number of m -" TXT(MAP_MAX_M) ".." TXT(MAP_MAX_M)},
  {"y", -MAP_MAX_M, MAP_MAX_M,
   "a number of m -" TXT(MAP_MAX_M) ".." TXT(MAP_MAX_M)},
  {"alt", 0, MAP_MAX_ALT,
   "a number of m 0.." TXT(MAP_MAX_ALT) " above the ground"},
  {"climb", -MAP_MAX_CLIMB, MAP_MAX_CLIMB, "a number of m/s -"
   TXT(MAP_MAX_CLIMB) ".." TXT(MAP_MAX_CLIMB) ", up or down"},
  {"speed", 0, MAP_MAX_KMH, "a number of km/h 0.." TXT(MAP_MAX_KMH)},
  {"heading", 0, 360, "a number of degrees 0..360"},
  {"power", RADIO_POWER_MIN, RADIO_POWER_MAX, "a whole number of dBm "
   TXT(RADIO_POWER_MIN) ".." TXT(RADIO_POWER_MAX)} };

typedef struct t_ask
{
  int off;
  int has;
  double nb[NB_NUMBERS];
  int gps, mmsi, follow, adsb_rx;
  uint32_t icao;
  t_path *path;
  int path_off;
  char path_file[MAP_PATH_FILE];
  char bt[MAX_NAME_LEN];
} t_ask;

static t_spot *g_spots;
static t_link *g_links;
static t_env g_env[MAP_MAX_AIRS];
static t_wait *g_waits;
static int g_id;
static uint64_t g_refresh;
static uint64_t g_gps;
static double g_lat0 = MAP_LAT0;
static double g_lon0 = MAP_LON0;

static int machine_exists(char *name)
{
  return ((cfg_get_vm(name) != NULL) || (find_cnt(name) != NULL));
}

static t_spot *spot_find(char *name)
{
  t_spot *s = g_spots;
  while (s && strcmp(s->name, name))
    s = s->next;
  return s;
}

static t_env *env_find(char *air)
{
  int i;
  for (i = 0; i < MAP_MAX_AIRS; i++)
    if (g_env[i].air[0] && (!strcmp(g_env[i].air, air)))
      return &(g_env[i]);
  return NULL;
}

int map_is_air(char *name)
{
  return (wifi_air_in_use(name) || (env_find(name) != NULL) ||
          (!strcmp(name, CNTWIFI_LAN)) || (!strcmp(name, KVMWIFI_LAN)));
}

/* to the air medium; id 0 needs no answer */
static int air_tell(char *req)
{
  if (suid_power_ask(req))
    {
    /* at a stop suid_power goes first */
    if (!get_glob_req_self_destruction())
      KERR("WARNING map: suid_power not reachable, not told: %s", req);
    return -1;
    }
  return 0;
}

static int wait_add(int llid, int tid, const char *who)
{
  t_wait *w = (t_wait *) clownix_malloc(sizeof(t_wait), 5);
  memset(w, 0, sizeof(t_wait));
  g_id = (g_id % 1000000) + 1;
  w->id = g_id;
  w->llid = llid;
  w->tid = tid;
  w->who = who;
  w->until = cloonix_get_msec() + MAP_WAIT_MS;
  w->next = g_waits;
  g_waits = w;
  return w->id;
}

static void wait_bt(int id, char *kvm, char *air, int on)
{
  t_wait *w;
  for (w = g_waits; w && (w->id != id); w = w->next);
  if (w)
    {
    strncpy(w->bt.kvm, kvm, MAX_NAME_LEN-1);
    strncpy(w->bt.air, air, MAX_NAME_LEN-1);
    w->bt.on = on;
    }
}

static t_wait *wait_take(int id)
{
  t_wait *w = g_waits, *prev = NULL;
  while (w && (w->id != id))
    {
    prev = w;
    w = w->next;
    }
  if (w)
    {
    if (prev)
      prev->next = w->next;
    else
      g_waits = w->next;
    }
  return w;
}

static void spot_push(t_spot *s, int id)
{
  char req[MAX_PATH_LEN];
  uint64_t now = cloonix_get_usec();
  double x, y, z = move_alt(&(s->mv), now);
  move_position(&(s->mv), now, &x, &y);
  memset(req, 0, MAX_PATH_LEN);
  snprintf(req, MAX_PATH_LEN-1, "cloonsuid_air_map id=%d name=%s x=%.2f "
           "y=%.2f z=%.2f power=%d", id, s->name, x, y, z, s->power);
  if (!air_tell(req))
    {
    s->px = x;
    s->py = y;
    s->pz = z;
    }
}

static void spot_off(char *name, int id)
{
  char req[MAX_PATH_LEN];
  memset(req, 0, MAX_PATH_LEN);
  snprintf(req, MAX_PATH_LEN-1, "cloonsuid_air_map id=%d name=%s off", id,
           name);
  air_tell(req);
}

static void env_push(t_env *e, int id)
{
  char req[MAX_PATH_LEN];
  memset(req, 0, MAX_PATH_LEN);
  snprintf(req, MAX_PATH_LEN-1, "cloonsuid_air_env id=%d air=%s env=%d "
           "fading=%g", id, e->air, e->env, e->fading);
  air_tell(req);
}

/* the settings of an air go with its last radio, cntwifi and kvmwifi
   keep theirs */
static int air_kept(char *air)
{
  return (wifi_air_in_use(air) || (!strcmp(air, CNTWIFI_LAN)) ||
          (!strcmp(air, KVMWIFI_LAN)));
}

static void env_forget_absent(void)
{
  int i;
  for (i = 0; i < MAP_MAX_AIRS; i++)
    if (g_env[i].air[0] && (!air_kept(g_env[i].air)))
      {
      g_env[i].env = env_indoor;
      g_env[i].fading = 0;
      env_push(&(g_env[i]), 0);
      memset(&(g_env[i]), 0, sizeof(t_env));
      }
}

static t_a2b *bt_of(char *name)
{
  t_a2b *cur = a2b_exists(name);
  return ((cur && cur->bt) ? cur : NULL);
}

/* the controller of the kvm on its air or off it, by doorways */
static void bt_ask(char *kvm, char *air)
{
  char cmd[MAX_PATH_LEN];
  if (!get_doorways_llid())
    return;
  memset(cmd, 0, MAX_PATH_LEN);
  if (air[0])
    snprintf(cmd, MAX_PATH_LEN-1, "%s%s", KVMBT_ON, air);
  else
    snprintf(cmd, MAX_PATH_LEN-1, "%s", KVMBT_OFF);
  doors_send_command(get_doorways_llid(), 0, kvm, cmd);
}

/* the place of the kvm told its air */
static void bt_push(t_spot *s)
{
  t_a2b *cur = bt_of(s->bt);
  char msg[MAX_PATH_LEN];
  double x, y;
  if ((!cur) || !helper_up(&(cur->h)))
    return;
  move_position(&(s->mv), cloonix_get_usec(), &x, &y);
  memset(msg, 0, MAX_PATH_LEN);
  snprintf(msg, MAX_PATH_LEN-1, "a2b_param_config 0 0 %s bt %s x=%.2f "
           "y=%.2f", s->bt, s->name, x, y);
  rpct_send_sigdiag_msg(cur->h.llid, type_hop_a2b, msg);
  s->bt_told = 1;
  s->bx = x;
  s->by = y;
}

static void bt_set(t_spot *s, char *air)
{
  if (!strcmp(s->bt, air))
    return;
  memset(s->bt, 0, MAX_NAME_LEN);
  strncpy(s->bt, air, MAX_NAME_LEN-1);
  s->bt_told = 0;
  bt_ask(s->name, s->bt);
  if (s->bt[0])
    bt_push(s);
  cfg_hysteresis_send_topo_info();
}

static void spot_free(char *name)
{
  t_spot *s = g_spots, *prev = NULL;
  while (s && strcmp(s->name, name))
    {
    prev = s;
    s = s->next;
    }
  if (s)
    {
    if (prev)
      prev->next = s->next;
    else
      g_spots = s->next;
    if (s->bt[0] && machine_exists(s->name))
      {
      bt_ask(s->name, "");
      cfg_hysteresis_send_topo_info();
      }
    path_free(s->mv.path);
    clownix_free(s, __FUNCTION__);
    }
}

static int num(char *v, double lo, double hi, double *d)
{
  char *end;
  *d = strtod(v, &end);
  return ((end == v) || (*end) || isnan(*d) || (*d < lo) || (*d > hi));
}

/* x= y= alt= climb= speed= heading= power= gps= follow= ais= adsb= bt=
   path=<file>|off, or off alone */
static int ask_parse(char *cmd, t_ask *a, char *why)
{
  char line[MAX_PATH_LEN], *text, *tok, *save = NULL, *v;
  int k;
  memset(a, 0, sizeof(t_ask));
  memset(line, 0, MAX_PATH_LEN);
  text = strchr(cmd, '\n');
  strncpy(line, cmd, (text && (text - cmd < MAX_PATH_LEN - 1)) ?
          (size_t) (text - cmd) : MAX_PATH_LEN - 1);
  if (text)
    text += 1;
  if (!strcmp(line, "off"))
    {
    a->off = 1;
    return 0;
    }
  for (tok = strtok_r(line, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    {
    v = strchr(tok, '=');
    if (!v)
      goto bad_key;
    *v++ = 0;
    for (k = 0; (k < NB_NUMBERS) && strcmp(tok, g_number[k].key); k++);
    if (k < NB_NUMBERS)
      {
      if (num(v, g_number[k].lo, g_number[k].hi, &(a->nb[k])) ||
          ((k == key_power) && (a->nb[k] != floor(a->nb[k]))))
        {
        snprintf(why, MAX_PATH_LEN-1, "%s=%s: %s", tok, v, g_number[k].is);
        goto bad;
        }
      a->has |= 1 << k;
      }
    else if ((!strcmp(tok, "gps")) || (!strcmp(tok, "follow")))
      {
      k = !strcmp(v, "on");
      if ((!k) && strcmp(v, "off"))
        {
        snprintf(why, MAX_PATH_LEN-1, "%s=%s: on or off", tok, v);
        goto bad;
        }
      if (tok[0] == 'g')
        a->gps = k;
      else
        a->follow = k;
      a->has |= 1 << ((tok[0] == 'g') ? key_gps : key_follow);
      }
    else if (!strcmp(tok, "ais"))
      {
      if (!strcmp(v, "off"))
        a->mmsi = 0;
      else if ((strlen(v) != 9) || (strspn(v, "0123456789") != 9) ||
               (!strcmp(v, "000000000")))
        {
        snprintf(why, MAX_PATH_LEN-1, "ais=%s: an mmsi of 9 digits, or off",
                 v);
        goto bad;
        }
      else
        a->mmsi = atoi(v);
      a->has |= 1 << key_ais;
      }
    else if (!strcmp(tok, "adsb"))
      {
      if (!strcmp(v, "rx"))
        a->adsb_rx = 1;
      else if (strcmp(v, "off"))
        {
        a->icao = (uint32_t) strtoul(v, NULL, 16);
        if ((strlen(v) != 6) || (strspn(v, "0123456789abcdefABCDEF") != 6) ||
            (!a->icao) || (a->icao == 0xffffff))
          {
          snprintf(why, MAX_PATH_LEN-1, "adsb=%s: an icao address of 6 hex "
                   "digits, rx, or off", v);
          goto bad;
          }
        }
      a->has |= 1 << key_adsb;
      }
    else if (!strcmp(tok, "bt"))
      {
      if (strcmp(v, "off") && !name_is_sane(v))
        {
        snprintf(why, MAX_PATH_LEN-1, "bt=%s: the name of a bt, or off", v);
        goto bad;
        }
      a->has |= 1 << key_bt;
      if (strcmp(v, "off"))
        strncpy(a->bt, v, MAX_NAME_LEN-1);
      }
    else if (!strcmp(tok, "path"))
      {
      if (a->path || a->path_off)
        {
        snprintf(why, MAX_PATH_LEN-1, "path= twice");
        goto bad;
        }
      if (!strcmp(v, "off"))
        a->path_off = 1;
      else if (!text)
        {
        snprintf(why, MAX_PATH_LEN-1, "path=%s: its file did not come", v);
        goto bad;
        }
      else
        {
        a->path = path_parse(text, why, MAX_PATH_LEN-1);
        if (!a->path)
          goto bad;
        snprintf(a->path_file, MAP_PATH_FILE, "%s", v);
        }
      }
    else
      goto bad_key;
    }
  if ((!a->has) && (!a->path) && (!a->path_off))
    {
    snprintf(why, MAX_PATH_LEN-1, "x= y= alt= climb= speed= heading= power= "
             "gps= follow= ais= adsb= bt= path=, or off");
    return -1;
    }
  return 0;
bad_key:
  snprintf(why, MAX_PATH_LEN-1, "%s: not a key of the map, x= y= alt= "
           "climb= speed= heading= power= gps= follow= ais= adsb= bt= "
           "path=, or off", tok);
bad:
  path_free(a->path);
  return -1;
}

/* bt=<air>: a bt, and a kvm whose agent can open /dev/vhci */
static int bt_check(char *name, char *air, char *why)
{
  t_vm *vm = cfg_get_vm(name);
  int flags = vm ? vm->kvm.vm_config_flags : 0;
  if (!bt_of(air))
    snprintf(why, MAX_PATH_LEN-1, "bt=%s: no bt of that name", air);
  else if (!vm)
    snprintf(why, MAX_PATH_LEN-1, "bt=%s: a container has no Bluetooth, "
             "the kernel refusing its sockets out of the first network "
             "namespace; a kvm takes bt=", air);
  else if (flags & VM_CONFIG_FLAG_NO_QEMU_GA)
    snprintf(why, MAX_PATH_LEN-1, "bt=%s: a kvm with its agent "
             "takes bt=, its kernel the controller of /dev/vhci", air);
  else
    return 0;
  return -1;
}

static int machine_cnf(int llid, int tid, char *name, char *cmd, char *why)
{
  t_ask a;
  t_spot *s;
  char old[MAX_NAME_LEN];
  int id, placed;
  uint64_t now = cloonix_get_usec();
  if (!strcmp(cmd, "show"))
    {
    snprintf(why, MAX_PATH_LEN-1, "show is of an air, dump map shows the "
             "map");
    return -1;
    }
  if (ask_parse(cmd, &a, why))
    return -1;
  if (HAS(&a, key_bt) && a.bt[0] && bt_check(name, a.bt, why))
    {
    path_free(a.path);
    return -1;
    }
  s = spot_find(name);
  memset(old, 0, MAX_NAME_LEN);
  if (s)
    strncpy(old, s->bt, MAX_NAME_LEN-1);
  if (a.off)
    {
    spot_free(name);
    id = wait_add(llid, tid, AIR_WHO);
    if (old[0])
      wait_bt(id, name, old, 0);
    spot_off(name, id);
    return 0;
    }
  if (!s)
    {
    s = (t_spot *) clownix_malloc(sizeof(t_spot), 5);
    memset(s, 0, sizeof(t_spot));
    strncpy(s->name, name, MAX_NAME_LEN-1);
    s->power = RADIO_POWER_DBM;
    s->mv.move_t = now;
    s->next = g_spots;
    g_spots = s;
    }
  placed = HAS(&a, key_x) || HAS(&a, key_y) || HAS(&a, key_speed) ||
           HAS(&a, key_heading) || a.path_off;
  if (placed)
    move_rebase(&(s->mv), now);
  /* a place given by hand ends the following, unless asked with it */
  if (HAS(&a, key_follow) || placed || a.path)
    s->follow = a.follow;
  if (HAS(&a, key_x))
    s->mv.x = a.nb[key_x];
  if (HAS(&a, key_y))
    s->mv.y = a.nb[key_y];
  if (HAS(&a, key_speed))
    s->mv.speed = a.nb[key_speed];
  if (HAS(&a, key_heading))
    s->mv.heading = a.nb[key_heading];
  if (a.path)
    move_path(&(s->mv), a.path, a.path_file, now);
  if (HAS(&a, key_power))
    s->power = (int) a.nb[key_power];
  if (HAS(&a, key_gps))
    s->gps = a.gps;
  if (HAS(&a, key_ais))
    {
    s->mmsi = a.mmsi;
    s->ais_t = 0;
    s->ais5_t = 0;
    }
  if (HAS(&a, key_alt) || HAS(&a, key_climb))
    move_alt_set(&(s->mv), now, HAS(&a, key_alt) ? a.nb[key_alt] :
                 move_alt(&(s->mv), now), HAS(&a, key_climb) ?
                 a.nb[key_climb] : s->mv.climb);
  if (HAS(&a, key_adsb))
    {
    s->icao = a.icao;
    s->adsb_rx = a.adsb_rx;
    s->adsb_id_t = 0;
    }
  if (HAS(&a, key_bt))
    bt_set(s, a.bt);
  else if (s->bt[0])
    bt_push(s);
  id = wait_add(llid, tid, AIR_WHO);
  if (HAS(&a, key_bt) && (a.bt[0] || old[0]))
    wait_bt(id, name, a.bt[0] ? a.bt : old, a.bt[0] != 0);
  spot_push(s, id);
  return 0;
}

/* a kvm whose backdoor is declared again: its controller asked again */
void map_bt_kvm_up(char *name)
{
  t_spot *s = spot_find(name);
  if (s && s->bt[0])
    bt_ask(s->name, s->bt);
}

/* a bt deleted: its kvm off it */
void map_bt_gone(char *air)
{
  t_spot *s;
  for (s = g_spots; s; s = s->next)
    if (!strcmp(s->bt, air))
      {
      if (machine_exists(s->name))
        bt_ask(s->name, "");
      memset(s->bt, 0, MAX_NAME_LEN);
      }
}

/* the kvm of a bt, a space between two */
void map_bt_kvms(char *air, char *out, int len)
{
  t_spot *s;
  int n = 0;
  out[0] = 0;
  for (s = g_spots; s && (n < len); s = s->next)
    if (!strcmp(s->bt, air))
      n += snprintf(out + n, len - n, "%s%s", n ? " " : "", s->name);
}

/* env= fading=, or show */
static int air_cnf(int llid, int tid, char *air, char *cmd, char *why)
{
  char line[MAX_PATH_LEN], req[MAX_PATH_LEN], *tok, *save = NULL, *v;
  int i, env = -1;
  double d, fading = -1;
  t_env *e;
  if (!strcmp(cmd, "show"))
    {
    memset(req, 0, MAX_PATH_LEN);
    snprintf(req, MAX_PATH_LEN-1, "cloonsuid_air_show id=%d air=%s",
             wait_add(llid, tid, AIR_WHO), air);
    air_tell(req);
    return 0;
    }
  memset(line, 0, MAX_PATH_LEN);
  strncpy(line, cmd, MAX_PATH_LEN-1);
  for (tok = strtok_r(line, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    {
    v = strchr(tok, '=');
    if (v)
      *v++ = 0;
    if (v && (!strcmp(tok, "env")) && (radio_env_of(v) >= 0))
      env = radio_env_of(v);
    else if (v && (!strcmp(tok, "fading")) &&
             (!num(v, 0, RADIO_FADING_MAX, &d)))
      fading = d;
    else if (v && (!strcmp(tok, "env")))
      {
      snprintf(why, MAX_PATH_LEN-1, "env=%s: indoor, open or free", v);
      return -1;
      }
    else if (v && (!strcmp(tok, "fading")))
      {
      snprintf(why, MAX_PATH_LEN-1, "fading=%s: a number of dB 0..%d", v,
               RADIO_FADING_MAX);
      return -1;
      }
    else
      {
      snprintf(why, MAX_PATH_LEN-1, "%s: not a key of an air, env= fading=, "
               "or show", tok);
      return -1;
      }
    }
  e = env_find(air);
  if (!e)
    {
    for (i = 0; (i < MAP_MAX_AIRS) && g_env[i].air[0]; i++);
    if (i == MAP_MAX_AIRS)
      {
      snprintf(why, MAX_PATH_LEN-1, "%d airs have settings already",
               MAP_MAX_AIRS);
      return -1;
      }
    e = &(g_env[i]);
    memset(e, 0, sizeof(t_env));
    strncpy(e->air, air, MAX_NAME_LEN-1);
    e->env = env_indoor;
    }
  if (env >= 0)
    e->env = env;
  if (fading >= 0)
    e->fading = fading;
  env_push(e, wait_add(llid, tid, AIR_WHO));
  return 0;
}

/* lat= lon=: the degrees of x=0 y=0 */
static int origin_cnf(int llid, int tid, char *cmd, char *why)
{
  char line[MAX_PATH_LEN], *tok, *save = NULL, *v;
  double d, lat = g_lat0, lon = g_lon0;
  memset(line, 0, MAX_PATH_LEN);
  strncpy(line, cmd, MAX_PATH_LEN-1);
  for (tok = strtok_r(line, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
    {
    v = strchr(tok, '=');
    if (v)
      *v++ = 0;
    if (v && (!strcmp(tok, "lat")) && (!num(v, -MAP_MAX_LAT, MAP_MAX_LAT, &d)))
      lat = d;
    else if (v && (!strcmp(tok, "lon")) && (!num(v, -180, 180, &d)))
      lon = d;
    else if (v && (!strcmp(tok, "lat")))
      {
      snprintf(why, MAX_PATH_LEN-1, "lat=%s: degrees -%d..%d, north above 0",
               v, MAP_MAX_LAT, MAP_MAX_LAT);
      return -1;
      }
    else if (v && (!strcmp(tok, "lon")))
      {
      snprintf(why, MAX_PATH_LEN-1, "lon=%s: degrees -180..180, east above "
               "0", v);
      return -1;
      }
    else
      {
      snprintf(why, MAX_PATH_LEN-1, "%s: not a key of the map, lat= lon=",
               tok);
      return -1;
      }
    }
  g_lat0 = lat;
  g_lon0 = lon;
  send_status_ok(llid, tid, "OK");
  return 0;
}

static t_a2b *lte_of(char *name)
{
  t_a2b *cur = a2b_exists(name);
  return ((cur && cur->lte) ? cur : NULL);
}

static void map_show(char *out, int len)
{
  t_spot *s;
  t_link *l;
  double x, y;
  int i, n;
  uint64_t now = cloonix_get_usec();
  n = snprintf(out, len, "the map of %s: x, y and alt in m, climb in m/s, "
               "speed in km/h, heading in degrees, power in dBm\n  x=0 y=0 at "
               "lat=%.6f lon=%.6f", cfg_get_cloonix_name(), g_lat0, g_lon0);
  for (s = g_spots; s && (n < len - 400); s = s->next)
    {
    move_position(&(s->mv), now, &x, &y);
    n += snprintf(out + n, len - n, "\n  %-16s x=%.1f y=%.1f", s->name, x, y);
    if (move_alt(&(s->mv), now) > 0)
      n += snprintf(out + n, len - n, " alt=%g",
                    round(move_alt(&(s->mv), now) * 10) / 10);
    if (move_climb(&(s->mv), now))
      n += snprintf(out + n, len - n, " climb=%g", s->mv.climb);
    if (s->mv.path)
      n += snprintf(out + n, len - n, " path=%s", s->mv.path_file);
    else if (s->mv.speed > 0)
      n += snprintf(out + n, len - n, " speed=%g heading=%g", s->mv.speed,
                    s->mv.heading);
    n += snprintf(out + n, len - n, " power=%d%s%s", s->power,
                  s->gps ? " gps=on" : "", s->follow ? " follow=on" : "");
    if (s->mmsi)
      n += snprintf(out + n, len - n, " ais=%09d", s->mmsi);
    if (s->icao)
      n += snprintf(out + n, len - n, " adsb=%06x", s->icao);
    else if (s->adsb_rx)
      n += snprintf(out + n, len - n, " adsb=rx");
    if (s->bt[0])
      n += snprintf(out + n, len - n, " bt=%s", s->bt);
    }
  if (!g_spots)
    n += snprintf(out + n, len - n, "\n  no machine on the map");
  for (l = g_links; l && (n < len - 200); l = l->next)
    n += snprintf(out + n, len - n, "\n  %-3s %-12s ue%d at %s",
                  lte_of(l->lte) ? lte_kind(lte_of(l->lte)->lte) : "lte",
                  l->lte, l->ue, l->machine);
  for (i = 0; (i < MAP_MAX_AIRS) && (n < len - 200); i++)
    if (g_env[i].air[0])
      n += snprintf(out + n, len - n, "\n  air %-12s env=%s fading=%g",
                    g_env[i].air, radio_env_name(g_env[i].env),
                    g_env[i].fading);
}

int map_cnf(int llid, int tid, char *name, char *cmd, char *why)
{
  static char out[MAX_PRINT_LEN];
  memset(why, 0, MAX_PATH_LEN);
  if ((!name[0]) && (!strcmp(cmd, "show")))
    {
    memset(out, 0, MAX_PRINT_LEN);
    map_show(out, MAX_PRINT_LEN - 1);
    send_status_ok(llid, tid, out);
    return 0;
    }
  if (!name[0])
    return origin_cnf(llid, tid, cmd, why);
  if (machine_exists(name))
    return machine_cnf(llid, tid, name, cmd, why);
  if (map_is_air(name))
    return air_cnf(llid, tid, name, cmd, why);
  snprintf(why, MAX_PATH_LEN-1, "no machine and no air of that name, an air "
           "being named by a radio plugged on it");
  return -1;
}

static t_link *link_find(char *lte, int ue)
{
  t_link *l = g_links;
  while (l && (strcmp(l->lte, lte) || (l->ue != ue)))
    l = l->next;
  return l;
}

static void link_free(t_link *l)
{
  t_link *cur = g_links, *prev = NULL;
  while (cur && (cur != l))
    {
    prev = cur;
    cur = cur->next;
    }
  if (cur)
    {
    if (prev)
      prev->next = cur->next;
    else
      g_links = cur->next;
    clownix_free(cur, __FUNCTION__);
    }
}

/* where a machine is, its speed and heading of the next tick */
static void spot_motion(t_spot *s, uint64_t now, double *x, double *y,
                        double *v, double *h)
{
  double x2, y2, d;
  move_position(&(s->mv), now, x, y);
  move_position(&(s->mv), now + MAP_TICK_MS * 1000, &x2, &y2);
  d = hypot(x2 - *x, y2 - *y);
  *v = fmin(d * 3600.0 / MAP_TICK_MS, MAP_MAX_KMH);
  *h = (d > 0) ? atan2(y2 - *y, x2 - *x) * 180.0 / M_PI : 0;
  if (*h < 0)
    *h += 360;
  *x = fmax(fmin(*x, MAP_MAX_M), -MAP_MAX_M);
  *y = fmax(fmin(*y, MAP_MAX_M), -MAP_MAX_M);
}

/* the place and motion of the machine told to the ue, id the wait of a
   client or 0 */
static void link_push(t_link *l, t_spot *s, int id)
{
  t_a2b *cur = lte_of(l->lte);
  char msg[MAX_PATH_LEN];
  uint64_t now = cloonix_get_usec();
  double x, y, v, h, z = move_alt(&(s->mv), now), c = move_climb(&(s->mv), now);
  if ((!cur) || !helper_up(&(cur->h)))
    return;
  spot_motion(s, now, &x, &y, &v, &h);
  memset(msg, 0, MAX_PATH_LEN);
  snprintf(msg, MAX_PATH_LEN-1, "a2b_param_config 0 %d %s lte ue%d x=%.2f "
           "y=%.2f speed=%.2f heading=%.2f alt=%.2f climb=%.2f", id, l->lte,
           l->ue, x, y, v, h, z, c);
  rpct_send_sigdiag_msg(cur->h.llid, type_hop_a2b, msg);
  l->told = 1;
  l->px = x;
  l->py = y;
  l->pv = v;
  l->ph = h;
  l->pz = z;
  l->pc = c;
  l->pt = now;
}

/* the ue no longer where it was told: a turn, a stop, a jump, a climb */
static int link_parted(t_link *l, t_spot *s, uint64_t now)
{
  double x, y, dt = (double) (now - l->pt) / 1e6, s_m = dt * l->pv / 3.6;
  double z = fmax(fmin(l->pz + l->pc * dt, MAP_MAX_ALT), 0);
  move_position(&(s->mv), now, &x, &y);
  return (hypot(hypot(x - (l->px + s_m * cos(l->ph * M_PI / 180.0)),
                      y - (l->py + s_m * sin(l->ph * M_PI / 180.0))),
                move_alt(&(s->mv), now) - z) >= MAP_MOVED_M);
}

/* at= in the first line */
int map_lte_is_at(char *cmd)
{
  char *p = strstr(cmd, " at="), *nl = strchr(cmd, '\n');
  return ((!strncmp(cmd, "at=", 3)) || (p && ((!nl) || (p < nl))));
}

/* ue<k> at=<machine>|off: ok once the ue took the place of the machine,
   or at once when the machine is not on the map */
int map_lte_cnf(int llid, int tid, char *lte, char *cmd, char *why)
{
  t_a2b *cur = a2b_exists(lte);
  char m[MAX_NAME_LEN];
  t_link *l;
  t_spot *s;
  int k, n = 0;
  memset(why, 0, MAX_PATH_LEN);
  memset(m, 0, MAX_NAME_LEN);
  if ((!cur) || (!cur->lte))
    snprintf(why, MAX_PATH_LEN-1, "at= is a key of an ue of an lte or an "
             "nr");
  else if ((sscanf(cmd, "ue%d at=%63s%n", &k, m, &n) != 2) || cmd[n])
    snprintf(why, MAX_PATH_LEN-1, "at= goes alone after ue<k>: ue<k> "
             "at=<machine>|off");
  else if ((k < 1) || (k > cur->lte->ue))
    snprintf(why, MAX_PATH_LEN-1, "ue%d: no such ue, ue1..ue%d", k,
             cur->lte->ue);
  else if (!strcmp(m, "off"))
    {
    if ((l = link_find(lte, k)) != NULL)
      link_free(l);
    send_status_ok(llid, tid, lte);
    return 0;
    }
  else if (!machine_exists(m))
    snprintf(why, MAX_PATH_LEN-1, "%s: no machine of that name", m);
  else if (!helper_up(&(cur->h)))
    snprintf(why, MAX_PATH_LEN-1, "the %s is starting or stopping",
             lte_kind(cur->lte));
  if (why[0])
    return -1;
  l = link_find(lte, k);
  if (!l)
    {
    l = (t_link *) clownix_malloc(sizeof(t_link), 5);
    memset(l, 0, sizeof(t_link));
    strncpy(l->lte, lte, MAX_NAME_LEN-1);
    l->ue = k;
    l->next = g_links;
    g_links = l;
    }
  strncpy(l->machine, m, MAX_NAME_LEN-1);
  l->told = 0;
  l->first = 0;
  s = spot_find(m);
  if (!s)
    send_status_ok(llid, tid, lte);
  else
    {
    l->first = wait_add(llid, tid, LTE_WHO);
    link_push(l, s, l->first);
    }
  return 0;
}

/* a place or a motion given to an ue by hand ends its following */
void map_lte_hand(char *lte, char *cmd)
{
  const char *keys[] = {" x=", " y=", " speed=", " heading=", " path=",
                        " alt=", " climb=", NULL};
  char line[MAX_PATH_LEN], *nl;
  t_link *l;
  int i, k, n = 0;
  memset(line, 0, MAX_PATH_LEN);
  strncpy(line, cmd, MAX_PATH_LEN-1);
  if ((nl = strchr(line, '\n')) != NULL)
    *nl = 0;
  if ((sscanf(line, "ue%d%n", &k, &n) != 1) || (line[n] != ' ') ||
      ((l = link_find(lte, k)) == NULL))
    return;
  for (i = 0; keys[i]; i++)
    if (strstr(line + n, keys[i]))
      {
      link_free(l);
      return;
      }
}

/* the answer of an lte to a place, id that of a client or 0 */
void map_lte_resp(char *lte, int id, int ok, char *txt)
{
  char why[MAX_PATH_LEN];
  t_link *l = g_links;
  t_wait *w;
  if (!id)
    {
    if (!ok)
      KERR("WARNING map: lte %s refused a place: %.100s", lte, txt);
    return;
    }
  w = wait_take(id);
  if (!w)
    {
    KERR("WARNING map: an answer of lte %s too late: %d", lte, id);
    return;
    }
  while (l && (l->first != id))
    l = l->next;
  memset(why, 0, MAX_PATH_LEN);
  if (!l)
    snprintf(why, MAX_PATH_LEN-1, "cnf %s at=: ended before the lte "
             "answered", lte);
  else if (!ok)
    {
    snprintf(why, MAX_PATH_LEN-1, "cnf %s ue%d at=%s refused: %.100s", lte,
             l->ue, l->machine, txt);
    link_free(l);
    }
  else
    l->first = 0;
  if (why[0])
    KERR("WARNING map: %s", why);
  if (!msg_exist_channel(w->llid))
    KERR("WARNING map: lte %s answered, its client left", lte);
  else if (why[0])
    send_status_ko(w->llid, w->tid, why);
  else
    send_status_ok(w->llid, w->tid, lte);
  clownix_free(w, __FUNCTION__);
}

/* 1 its controller on the air, or off it; 0 not yet; -1 never in its
   time, -2 another request on its bt= */
static int bt_test(void *ctx, char *err)
{
  t_bt_wait *b = (t_bt_wait *) ctx;
  t_spot *s = spot_find(b->kvm);
  t_vm *vm = cfg_get_vm(b->kvm);
  int up = (bt_of(b->air) && bt_kvm_up(b->air, b->kvm)), late;
  uint64_t now = cloonix_get_msec();
  /* a kvm still booting: its BT_WAIT_MS from its agent's first answer */
  if (b->on && vm && (!vm->kvm.ping_ok) && (now <= b->boot_until))
    b->until = now + BT_WAIT_MS;
  late = (now > b->until);
  if (!b->on)
    {
    if (!up)
      return 1;
    if (late)
      snprintf(err, MAX_PATH_LEN-1, "%s still on %s after %d s", b->kvm,
               b->air, BT_WAIT_MS / 1000);
    return late ? -1 : 0;
    }
  if (!vm)
    snprintf(err, MAX_PATH_LEN-1, "%s is gone", b->kvm);
  else if (!bt_of(b->air))
    snprintf(err, MAX_PATH_LEN-1, "%s is gone", b->air);
  else if ((!s) || strcmp(s->bt, b->air))
    {
    snprintf(err, MAX_PATH_LEN-1, "bt= of %s changed meanwhile", b->kvm);
    return -2;
    }
  else if (up)
    return 1;
  else if (!late)
    return 0;
  else if (!vm->kvm.ping_ok)
    snprintf(err, MAX_PATH_LEN-1, "the agent of %s not answering in %d s; "
             "bt=%s kept, its controller on the air once it answers",
             b->kvm, (BT_BOOT_MS + BT_WAIT_MS) / 1000, b->air);
  else
    snprintf(err, MAX_PATH_LEN-1, "the kernel of %s has not driven its "
             "controller in %d s, the reason in the KERR of doorways; "
             "bt=%s kept",
             b->kvm, BT_WAIT_MS / 1000, b->air);
  return -1;
}

static void bt_wait_start(t_wait *w)
{
  char what[MAX_NAME_LEN];
  t_bt_wait *b = (t_bt_wait *) malloc(sizeof(t_bt_wait));
  if (!b)
    KOUT("ERROR map: out of memory");
  *b = w->bt;
  b->until = cloonix_get_msec() + BT_WAIT_MS;
  b->boot_until = cloonix_get_msec() + BT_BOOT_MS;
  memset(what, 0, MAX_NAME_LEN);
  snprintf(what, MAX_NAME_LEN-1, "cnf %s bt=%s", b->kvm,
           b->on ? b->air : "off");
  ack_pending(w->llid, w->tid, BT_BOOT_MS + BT_WAIT_MS + 5000, what,
              bt_test, b);
}

/* cloonsuid_air_<what>_resp id=<id> ok [<text, | for a new line>] or ko
   <reason> */
void map_air_resp(char *line)
{
  char *p = strstr(line, " id="), *txt, *c;
  t_wait *w;
  int id, n = 0;
  if ((!p) || (sscanf(p, " id=%d %n", &id, &n) != 1) || (!n))
    {
    KERR("ERROR map: an answer of the air not understood: %.100s", line);
    return;
    }
  txt = p + n;
  w = wait_take(id);
  if (!w)
    {
    KERR("WARNING map: an answer of the air too late: %.100s", line);
    return;
    }
  for (c = txt; *c; c++)
    if (*c == '|')
      *c = '\n';
  if (strncmp(txt, "ok", 2))
    {
    KERR("WARNING map: the air refused request %d: %.100s", id, txt);
    if (msg_exist_channel(w->llid))
      send_status_ko(w->llid, w->tid, (txt[2] == ' ') ? txt + 3 : txt);
    }
  else if (w->bt.kvm[0] && msg_exist_channel(w->llid))
    bt_wait_start(w);
  else if (msg_exist_channel(w->llid))
    send_status_ok(w->llid, w->tid, (txt[2] == ' ') ? txt + 3 : "OK");
  clownix_free(w, __FUNCTION__);
}

/* the places and the links of the machines gone */
void map_forget_absent(void)
{
  t_spot *s, *next;
  t_link *l, *ln;
  for (s = g_spots; s; s = next)
    {
    next = s->next;
    if (!machine_exists(s->name))
      {
      spot_off(s->name, 0);
      spot_free(s->name);
      }
    }
  for (l = g_links; l; l = ln)
    {
    ln = l->next;
    if ((!lte_of(l->lte)) || (!machine_exists(l->machine)))
      link_free(l);
    }
}

int map_commands(char lines[][MAX_PATH_LEN], int max)
{
  char *net = cfg_get_cloonix_name();
  t_spot *s;
  t_link *l;
  int i, n = 0, len;
  map_forget_absent();
  if ((g_lat0 != MAP_LAT0) || (g_lon0 != MAP_LON0))
    {
    memset(lines[n], 0, MAX_PATH_LEN);
    snprintf(lines[n], MAX_PATH_LEN-1, "cloonix cli %s cnf map lat=%.6f "
             "lon=%.6f", net, g_lat0, g_lon0);
    n += 1;
    }
  for (s = g_spots; s && (n < max); s = s->next)
    {
    memset(lines[n], 0, MAX_PATH_LEN);
    if (s->mv.path)
      len = snprintf(lines[n], MAX_PATH_LEN-1, "cloonix cli %s cnf %s map "
                     "path=%s", net, s->name, s->mv.path_file);
    else
      {
      len = snprintf(lines[n], MAX_PATH_LEN-1, "cloonix cli %s cnf %s map "
                     "x=%g y=%g", net, s->name, s->mv.x, s->mv.y);
      if (s->mv.speed > 0)
        len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " speed=%g "
                        "heading=%g", s->mv.speed, s->mv.heading);
      }
    if (s->mv.alt > 0)
      len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " alt=%g",
                      s->mv.alt);
    if (s->mv.climb)
      len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " climb=%g",
                      s->mv.climb);
    if (s->power != RADIO_POWER_DBM)
      len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " power=%d",
                      s->power);
    if (s->gps)
      len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " gps=on");
    if (s->follow)
      len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " follow=on");
    if (s->mmsi)
      len += snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " ais=%09d",
                      s->mmsi);
    if (s->icao)
      snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " adsb=%06x", s->icao);
    else if (s->adsb_rx)
      snprintf(lines[n] + len, MAX_PATH_LEN-1-len, " adsb=rx");
    n += 1;
    }
  env_forget_absent();
  for (i = 0; (i < MAP_MAX_AIRS) && (n < max); i++)
    if (g_env[i].air[0] &&
        ((g_env[i].env != env_indoor) || (g_env[i].fading > 0)))
      {
      memset(lines[n], 0, MAX_PATH_LEN);
      snprintf(lines[n], MAX_PATH_LEN-1, "cloonix cli %s cnf %s env=%s "
               "fading=%g", net, g_env[i].air, radio_env_name(g_env[i].env),
               g_env[i].fading);
      n += 1;
      }
  for (l = g_links; l && (n < max); l = l->next)
    {
    memset(lines[n], 0, MAX_PATH_LEN);
    snprintf(lines[n], MAX_PATH_LEN-1, "cloonix cli %s cnf %s ue%d at=%s",
             net, l->lte, l->ue, l->machine);
    n += 1;
    }
  for (s = g_spots; s && (n < max); s = s->next)
    if (s->bt[0])
      {
      memset(lines[n], 0, MAX_PATH_LEN);
      snprintf(lines[n], MAX_PATH_LEN-1, "cloonix cli %s cnf %s bt=%s", net,
               s->name, s->bt);
      n += 1;
      }
  return n;
}

void map_del_all(void)
{
  while (g_links)
    link_free(g_links);
  while (g_spots)
    {
    spot_off(g_spots->name, 0);
    spot_free(g_spots->name);
    }
  memset(g_env, 0, sizeof(g_env));
  g_lat0 = MAP_LAT0;
  g_lon0 = MAP_LON0;
  air_tell("cloonsuid_air_env id=0 air=- env=0 fading=0");
}

/* <start><body>*<checksum>, after a space but the first */
static void nmea_add(char *out, int len, char start, char *body, int first)
{
  int i, cs = 0, n = strlen(out);
  for (i = 0; body[i]; i++)
    cs ^= (unsigned char) body[i];
  snprintf(out + n, len - n, "%s%c%s*%02X", first ? "" : " ", start, body, cs);
}

/* ddmm.mmmmm,N of a latitude, dddmm.mmmmm,E of a longitude */
static void nmea_deg(char *out, int len, double deg, int lat)
{
  long long u = llround(fabs(deg) * 6000000.0);
  snprintf(out, len, lat ? "%02lld%02lld.%05lld,%c" : "%03lld%02lld.%05lld,%c",
           u / 6000000, (u / 100000) % 60, u % 100000,
           lat ? ((deg < 0) ? 'S' : 'N') : ((deg < 0) ? 'W' : 'E'));
}

/* the course from north, clockwise, of a heading from x, a tenth kept */
static double course(double h)
{
  double c = floor(fmod(450.0 - h, 360.0) * 10 + 0.5) / 10;
  return (c >= 360) ? c - 360 : c;
}

/* a fix of GGA and RMC, after the command word */
static void gps_fix(t_spot *s, uint64_t usec, char *cmd, int len)
{
  char body[MAX_PATH_LEN], la[32], lo[32], cog[16];
  double x, y, v, h, lat, lon;
  time_t t = time(NULL);
  struct tm tm;
  spot_motion(s, usec, &x, &y, &v, &h);
  move_latlon(g_lat0, g_lon0, x, y, &lat, &lon);
  gmtime_r(&t, &tm);
  nmea_deg(la, sizeof(la), lat, 1);
  nmea_deg(lo, sizeof(lo), lon, 0);
  memset(cog, 0, sizeof(cog));
  if (v > 0)
    snprintf(cog, sizeof(cog), "%.1f", course(h));
  memset(cmd, 0, len);
  snprintf(cmd, len - 1, "%s", GPS_NMEA);
  snprintf(body, MAX_PATH_LEN, "GPGGA,%02d%02d%02d.00,%s,%s,1,08,0.9,%.1f,M,"
           "0.0,M,,", tm.tm_hour, tm.tm_min, tm.tm_sec, la, lo,
           move_alt(&(s->mv), usec));
  nmea_add(cmd, len - 1, '$', body, 1);
  snprintf(body, MAX_PATH_LEN, "GPRMC,%02d%02d%02d.00,A,%s,%s,%.1f,%s,"
           "%02d%02d%02d,,,A", tm.tm_hour, tm.tm_min, tm.tm_sec, la, lo,
           v / 1.852, cog, tm.tm_mday, tm.tm_mon + 1, tm.tm_year % 100);
  nmea_add(cmd, len - 1, '$', body, 0);
}

/* the fields of a sentence, its checksum checked: their number, -1 bad */
static int nmea_fields(char *s, char **f, int max)
{
  char *star = strrchr(s, '*'), *p;
  unsigned int want;
  int cs = 0, n = 0;
  if ((s[0] != '$') || (!star) || (sscanf(star + 1, "%2X", &want) != 1))
    return -1;
  for (p = s + 1; p < star; p++)
    cs ^= (unsigned char) *p;
  if (cs != (int) want)
    return -1;
  *star = 0;
  for (p = s + 1; p && (n < max); n++)
    {
    f[n] = p;
    p = strchr(p, ',');
    if (p)
      *p++ = 0;
    }
  return n;
}

/* the degrees of ddmm.mmmm or dddmm.mmmm and N S E W, NAN for none */
static double nmea_degrees(char *v, char *h)
{
  char *end;
  double d, m = strtod(v, &end);
  if ((end == v) || (*end) || (m < 0))
    return NAN;
  d = floor(m / 100.0);
  d += (m - d * 100.0) / 60.0;
  if ((!strcmp(h, "S")) || (!strcmp(h, "W")))
    return -d;
  if ((!strcmp(h, "N")) || (!strcmp(h, "E")))
    return d;
  return NAN;
}

/* once a minute at most, each warning of a fix of a guest */
static int follow_say(uint64_t *said)
{
  uint64_t now = cloonix_get_msec();
  if (now < *said)
    return 0;
  *said = now + 60000;
  return 1;
}

/* the RMC and GGA a program of machine name gave its agent: with
   follow=on its place, the speed and the course of the RMC, a speed of 0
   without RMC, the altitude of the GGA; the last fixes of a machine
   going away, off the map, into the recorder */
void map_gps_from(char *name, char *nmea)
{
  static uint64_t said_off, said_bad, said_out;
  char line[MAX_PATH_LEN], *sent, *save = NULL, *f[16];
  t_spot *s = spot_find(name);
  double lat = NAN, lon = NAN, kn = NAN, cog = NAN, alt = NAN, x, y;
  int n;
  if ((!s) && (get_inhib_new_clients() || (!machine_exists(name))))
    {
    KTRC("map: %s gives a fix on udp %d as it goes away, the end of its "
         "program", name, AGENT_GPS_FROM_PORT);
    return;
    }
  if ((!s) || (!s->follow))
    {
    if (follow_say(&said_off))
      KERR("WARNING map: %s gives a fix on udp %d, its map without "
           "follow=on, dropped", name, AGENT_GPS_FROM_PORT);
    return;
    }
  memset(line, 0, MAX_PATH_LEN);
  strncpy(line, nmea, MAX_PATH_LEN-1);
  for (sent = strtok_r(line, " ", &save); sent;
       sent = strtok_r(NULL, " ", &save))
    {
    n = nmea_fields(sent, f, 16);
    if (n < 0)
      {
      if (follow_say(&said_bad))
        KERR("WARNING map: %s gives on udp %d a sentence of a bad "
             "checksum, dropped", name, AGENT_GPS_FROM_PORT);
      }
    else if ((n >= 9) && (!strcmp(f[0] + 2, "RMC")) && (f[2][0] == 'A'))
      {
      lat = nmea_degrees(f[3], f[4]);
      lon = nmea_degrees(f[5], f[6]);
      kn = f[7][0] ? strtod(f[7], NULL) : 0;
      cog = f[8][0] ? strtod(f[8], NULL) : NAN;
      }
    else if ((n >= 7) && (!strcmp(f[0] + 2, "GGA")) && (f[6][0] > '0'))
      {
      if (isnan(lat))
        {
        lat = nmea_degrees(f[2], f[3]);
        lon = nmea_degrees(f[4], f[5]);
        }
      if ((n >= 10) && f[9][0])
        alt = strtod(f[9], NULL);
      }
    }
  if (isnan(lat) || isnan(lon))
    return;
  move_xy(g_lat0, g_lon0, lat, lon, &x, &y);
  if ((fabs(x) > MAP_MAX_M) || (fabs(y) > MAP_MAX_M))
    {
    if (follow_say(&said_out))
      KERR("WARNING map: %s gives a fix on udp %d farther than %d m from "
           "x=0 y=0, dropped", name, AGENT_GPS_FROM_PORT, MAP_MAX_M);
    return;
    }
  move_rebase(&(s->mv), cloonix_get_usec());
  s->mv.x = x;
  s->mv.y = y;
  s->mv.speed = (kn > 0) ? fmin(kn * 1.852, MAP_MAX_KMH) : 0;
  if (isfinite(cog))
    s->mv.heading = fmod(450.0 - cog, 360.0);
  if (!isnan(alt))
    move_alt_set(&(s->mv), cloonix_get_usec(), alt, 0);
}

/* v on n bits, the most significant first, past 32 of them zeros */
static void bits_put(uint8_t *b, int *pos, uint32_t v, int n)
{
  int i;
  for (i = n - 1; i >= 0; i--, (*pos)++)
    if ((i < 32) && ((v >> i) & 1))
      b[*pos / 8] |= (0x80 >> (*pos % 8));
}

/* the position report of a ship, AIS message 1 of ITU-R M.1371, its 168
   bits in 28 characters of 6 bits */
static void ais_report(t_spot *s, uint64_t usec, char *out, int len)
{
  uint8_t b[22];
  char pay[29];
  double x, y, v, h, lat, lon, c;
  int pos = 0, i, k;
  memset(b, 0, sizeof(b));
  spot_motion(s, usec, &x, &y, &v, &h);
  move_latlon(g_lat0, g_lon0, x, y, &lat, &lon);
  c = course(h);
  bits_put(b, &pos, 1, 6);
  bits_put(b, &pos, 0, 2);
  bits_put(b, &pos, s->mmsi, 30);
  bits_put(b, &pos, (v > 0) ? 0 : 1, 4);
  bits_put(b, &pos, 0x80, 8);
  bits_put(b, &pos, (uint32_t) fmin(lround(v / 1.852 * 10), 1022), 10);
  bits_put(b, &pos, 1, 1);
  bits_put(b, &pos, ((uint32_t) lround(lon * 600000)) & 0xfffffff, 28);
  bits_put(b, &pos, ((uint32_t) lround(lat * 600000)) & 0x7ffffff, 27);
  bits_put(b, &pos, (v > 0) ? ((uint32_t) lround(c * 10)) % 3600 : 3600, 12);
  bits_put(b, &pos, (v > 0) ? ((uint32_t) lround(c)) % 360 : 511, 9);
  bits_put(b, &pos, (uint32_t) (time(NULL) % 60), 6);
  bits_put(b, &pos, 0, 2 + 3 + 1 + 19);
  for (i = 0; i < 28; i++)
    {
    k = (b[(i * 6) / 8] << 8 | b[(i * 6) / 8 + 1]) >> (10 - (i * 6) % 8);
    k &= 0x3f;
    pay[i] = (k < 40) ? k + 48 : k + 56;
    }
  pay[28] = 0;
  snprintf(out, len, "AIVDM,1,1,,A,%s,0", pay);
}

/* n characters of the 6-bit ascii of AIS, the letters and digits of name
   in upper case, '@' after */
static void ais_text(uint8_t *b, int *pos, const char *name, int n)
{
  int i = 0, k, c;
  for (k = 0; k < n; k++)
    {
    while (name[i] && (!isalnum((unsigned char) name[i])))
      i++;
    c = name[i] ? toupper((unsigned char) name[i++]) : '@';
    bits_put(b, pos, (uint32_t) ((c >= 64) ? c - 64 : c), 6);
    }
}

/* the static data of a ship, AIS message 5, its 424 bits in two sentences
   of 60 and 11 characters, 2 fill bits: its call sign and its name those
   of the machine, its position fixed by GPS, no ETA, no destination */
static void ais_static(t_spot *s, int seq, char *one, char *two, int len)
{
  uint8_t b[54];
  char pay[72];
  int pos = 0, i, k;
  memset(b, 0, sizeof(b));
  bits_put(b, &pos, 5, 6);
  bits_put(b, &pos, 0, 2);
  bits_put(b, &pos, s->mmsi, 30);
  bits_put(b, &pos, 0, 2 + 30);
  ais_text(b, &pos, s->name, 7);
  ais_text(b, &pos, s->name, 20);
  bits_put(b, &pos, 0, 8 + 9 + 9 + 6 + 6);
  bits_put(b, &pos, 1, 4);
  bits_put(b, &pos, 0, 4 + 5);
  bits_put(b, &pos, 24, 5);
  bits_put(b, &pos, 60, 6);
  bits_put(b, &pos, 0, 8);
  ais_text(b, &pos, "", 20);
  bits_put(b, &pos, 0, 2);
  for (i = 0; i < 71; i++)
    {
    k = (b[(i * 6) / 8] << 8 | b[(i * 6) / 8 + 1]) >> (10 - (i * 6) % 8);
    k &= 0x3f;
    pay[i] = (k < 40) ? k + 48 : k + 56;
    }
  pay[71] = 0;
  snprintf(one, len, "AIVDM,2,1,%d,A,%.60s,0", seq, pay);
  snprintf(two, len, "AIVDM,2,2,%d,A,%s,2", seq, pay + 60);
}

/* the 24 bits of parity of mode s, its generator 0xfff409 */
static uint32_t adsb_crc(const uint8_t *m, int n)
{
  uint32_t r = 0;
  int i, b;
  for (i = 0; i < n; i++)
    {
    r ^= ((uint32_t) m[i]) << 16;
    for (b = 0; b < 8; b++)
      {
      r <<= 1;
      if (r & 0x1000000)
        r ^= 0x1fff409;
      }
    }
  return r & 0xffffff;
}

/* the longitude zones of CPR at a latitude, NL of DO-260B */
static int cpr_nl(double lat)
{
  double a;
  lat = fabs(lat);
  if (lat < 1e-9)
    return 59;
  if (lat >= 87)
    return (lat > 87) ? 1 : 2;
  a = 1 - (1 - cos(M_PI / 30.0)) / pow(cos(M_PI / 180.0 * lat), 2);
  return (int) floor(2 * M_PI / acos(a));
}

static double cpr_mod(double a, double b)
{
  return a - b * floor(a / b);
}

/* the 17 bits of latitude and longitude of an airborne position, even 0
   or odd 1 */
static void cpr_enc(double lat, double lon, int odd, uint32_t *yz,
                    uint32_t *xz)
{
  double dlat = 360.0 / (60 - odd), dlon, rlat, y;
  int nl;
  y = floor(131072.0 * cpr_mod(lat, dlat) / dlat + 0.5);
  rlat = dlat * (y / 131072.0 + floor(lat / dlat));
  nl = cpr_nl(rlat) - odd;
  dlon = 360.0 / ((nl > 0) ? nl : 1);
  *yz = ((uint32_t) y) & 0x1ffff;
  *xz = ((uint32_t) floor(131072.0 * cpr_mod(lon, dlon) / dlon + 0.5)) &
        0x1ffff;
}

/* one extended squitter of me after a space, df 17 and its parity, raw:
   *<28 hex digits>; */
static void adsb_add(char *out, int len, uint32_t icao, uint8_t *me)
{
  uint8_t f[14];
  uint32_t p;
  int i, n = strlen(out);
  f[0] = 0x8d;
  f[1] = (icao >> 16) & 0xff;
  f[2] = (icao >> 8) & 0xff;
  f[3] = icao & 0xff;
  memcpy(f + 4, me, 7);
  p = adsb_crc(f, 11);
  f[11] = (p >> 16) & 0xff;
  f[12] = (p >> 8) & 0xff;
  f[13] = p & 0xff;
  n += snprintf(out + n, len - n, " *");
  for (i = 0; (i < 14) && (n < len); i++)
    n += snprintf(out + n, len - n, "%02X", f[i]);
  snprintf(out + n, len - n, ";");
}

/* the squitters of an aircraft for one second: its two positions, even and
   odd, its velocity and its climb, every 5 s its identification, the
   callsign of its name */
static void adsb_second(t_spot *s, uint64_t now, uint64_t usec, char *out,
                        int len)
{
  uint8_t me[7];
  double x, y, v, h, lat, lon, kt;
  uint32_t yz, xz, alt, vew, vns, vr;
  int pos, odd, i, k, c;
  double up = move_climb(&(s->mv), usec);
  spot_motion(s, usec, &x, &y, &v, &h);
  move_latlon(g_lat0, g_lon0, x, y, &lat, &lon);
  alt = (uint32_t) fmin(floor((move_alt(&(s->mv), usec) / 0.3048 + 1000) / 25.0 +
                              0.5), 2047);
  alt = ((alt & 0x7f0) << 1) | 0x10 | (alt & 0x0f);
  out[0] = 0;
  for (odd = 0; odd < 2; odd++)
    {
    memset(me, 0, sizeof(me));
    pos = 0;
    cpr_enc(lat, lon, odd, &yz, &xz);
    bits_put(me, &pos, 11, 5);
    bits_put(me, &pos, 0, 3);
    bits_put(me, &pos, alt, 12);
    bits_put(me, &pos, 0, 1);
    bits_put(me, &pos, (uint32_t) odd, 1);
    bits_put(me, &pos, yz, 17);
    bits_put(me, &pos, xz, 17);
    adsb_add(out, len, s->icao, me);
    }
  kt = v / 1.852;
  vew = (uint32_t) fmin(fabs(kt * cos(h * M_PI / 180.0)) + 1.5, 1023);
  vns = (uint32_t) fmin(fabs(kt * sin(h * M_PI / 180.0)) + 1.5, 1023);
  memset(me, 0, sizeof(me));
  pos = 0;
  bits_put(me, &pos, 19, 5);
  bits_put(me, &pos, 1, 3);
  bits_put(me, &pos, 0, 5);
  bits_put(me, &pos, (cos(h * M_PI / 180.0) < 0) ? 1 : 0, 1);
  bits_put(me, &pos, vew, 10);
  bits_put(me, &pos, (sin(h * M_PI / 180.0) < 0) ? 1 : 0, 1);
  bits_put(me, &pos, vns, 10);
  /* the vertical rate, barometric, by 64 ft/min, plus 1 */
  vr = (uint32_t) fmin(floor(fabs(up) / 0.3048 * 60 / 64 + 0.5) + 1, 511);
  bits_put(me, &pos, 1, 1);
  bits_put(me, &pos, (up < 0) ? 1 : 0, 1);
  bits_put(me, &pos, vr, 9);
  adsb_add(out, len, s->icao, me);
  if (now >= s->adsb_id_t)
    {
    s->adsb_id_t = now + MAP_ADSB_ID_MS;
    memset(me, 0, sizeof(me));
    pos = 0;
    bits_put(me, &pos, 4, 5);
    bits_put(me, &pos, 0, 3);
    for (i = 0, k = 0; k < 8; k++)
      {
      while (s->name[i] && (!isalnum((unsigned char) s->name[i])))
        i++;
      c = s->name[i] ? toupper((unsigned char) s->name[i++]) : ' ';
      bits_put(me, &pos, (uint32_t) (isalpha(c) ? c - 'A' + 1 : c), 6);
      }
    adsb_add(out, len, s->icao, me);
    }
}

/* the radio horizon of two antennas of heights in m, the earth of 4/3 */
static double horizon_m(double h1, double h2)
{
  return 4120.0 * (sqrt(fmax(h1, MAP_ANTENNA_M)) +
                   sqrt(fmax(h2, MAP_ANTENNA_M)));
}

/* each second: the fix of each machine with gps and the AIS of the ships
   in reach of it, a ship every 2 s moving, 10 s still, its static data
   every 6 min; the squitters of the aircraft in the radio horizon of each
   machine of adsb=rx */
static void gps_tick(uint64_t now, uint64_t usec)
{
  static char cmd[MAP_NMEA_LEN];
  static char ais[MAP_AIS_MAX][64];
  static char ais5[MAP_AIS_MAX][2][96];
  static char sq[MAP_ADSB_MAX][160];
  static uint64_t said, said_ais, said_len;
  static int seq;
  t_spot *ships[MAP_AIS_MAX], *planes[MAP_ADSB_MAX], *s, *r;
  double x, y, v, h, rx, ry;
  int nb = 0, over = 0, np = 0, pover = 0, i, n, head = strlen(GPS_NMEA);
  for (s = g_spots; s; s = s->next)
    if (s->mmsi && ((now >= s->ais_t) || (now >= s->ais5_t)))
      {
      if (nb == MAP_AIS_MAX)
        {
        over += 1;
        continue;
        }
      ais[nb][0] = 0;
      ais5[nb][0][0] = 0;
      if (now >= s->ais_t)
        {
        spot_motion(s, usec, &x, &y, &v, &h);
        s->ais_t = now + ((v > 0) ? MAP_AIS_MOVING_MS : MAP_AIS_STILL_MS);
        ais_report(s, usec, ais[nb], sizeof(ais[nb]));
        }
      if (now >= s->ais5_t)
        {
        s->ais5_t = now + MAP_AIS_STATIC_MS;
        ais_static(s, seq, ais5[nb][0], ais5[nb][1], sizeof(ais5[nb][0]));
        seq = (seq + 1) % 10;
        }
      ships[nb++] = s;
      }
  if (over && (now >= said_ais))
    {
    said_ais = now + 60000;
    KERR("WARNING map: %d ships to report, %d this second, the others the "
         "next", nb + over, nb);
    }
  for (s = g_spots; s; s = s->next)
    if (s->icao)
      {
      if (np == MAP_ADSB_MAX)
        {
        pover += 1;
        continue;
        }
      adsb_second(s, now, usec, sq[np], sizeof(sq[np]));
      planes[np++] = s;
      }
  if (pover && (now >= said))
    {
    said = now + 60000;
    KERR("WARNING map: %d aircraft, the first %d heard only", np + pover, np);
    }
  for (r = g_spots; r; r = r->next)
    if (r->gps || r->adsb_rx)
      {
      memset(cmd, 0, MAP_NMEA_LEN);
      if (r->gps)
        gps_fix(r, usec, cmd, MAP_NMEA_LEN);
      else
        snprintf(cmd, MAP_NMEA_LEN - 1, "%s", GPS_NMEA);
      move_position(&(r->mv), usec, &rx, &ry);
      for (i = 0; r->gps && (i < nb); i++)
        {
        move_position(&(ships[i]->mv), usec, &x, &y);
        if ((ships[i] == r) || (hypot(x - rx, y - ry) > MAP_AIS_RANGE_M))
          continue;
        if (ais[i][0])
          nmea_add(cmd, MAP_NMEA_LEN - 1, '!', ais[i], 0);
        if (ais5[i][0][0])
          {
          nmea_add(cmd, MAP_NMEA_LEN - 1, '!', ais5[i][0], 0);
          nmea_add(cmd, MAP_NMEA_LEN - 1, '!', ais5[i][1], 0);
          }
        }
      for (i = 0; r->adsb_rx && (i < np); i++)
        {
        move_position(&(planes[i]->mv), usec, &x, &y);
        if (hypot(x - rx, y - ry) > horizon_m(move_alt(&(planes[i]->mv), usec),
                                              move_alt(&(r->mv), usec)))
          continue;
        n = strlen(cmd);
        snprintf(cmd + n, MAP_NMEA_LEN - 1 - n, "%s",
                 (n == head) ? sq[i] + 1 : sq[i]);
        }
      if (((int) strlen(cmd) >= MAP_NMEA_LEN - 2) && (now >= said_len))
        {
        said_len = now + 60000;
        KERR("WARNING map: the nmea of %s past %d bytes, cut", r->name,
             MAP_NMEA_LEN);
        }
      if ((int) strlen(cmd) > head)
        doors_send_command(get_doorways_llid(), 0, r->name, cmd);
      }
}

static void timer_map(void *data)
{
  char why[MAX_PATH_LEN];
  t_spot *s;
  t_link *l;
  t_wait *w, *wn;
  double x, y;
  int i, all = 0;
  uint64_t now = cloonix_get_msec(), usec = cloonix_get_usec();
  if (now >= g_refresh)
    {
    g_refresh = now + MAP_REFRESH_MS;
    all = 1;
    }
  map_forget_absent();
  for (s = g_spots; s; s = s->next)
    {
    move_position(&(s->mv), usec, &x, &y);
    if (all || (hypot(hypot(x - s->px, y - s->py),
                      move_alt(&(s->mv), usec) - s->pz) >= MAP_MOVED_M))
      spot_push(s, 0);
    if (s->bt[0] && (all || (!s->bt_told) ||
                     (hypot(x - s->bx, y - s->by) >= MAP_MOVED_M)))
      bt_push(s);
    }
  env_forget_absent();
  for (i = 0; all && (i < MAP_MAX_AIRS); i++)
    if (g_env[i].air[0])
      env_push(&(g_env[i]), 0);
  if ((now >= g_gps) && get_doorways_llid())
    {
    g_gps = now + MAP_GPS_MS;
    gps_tick(now, usec);
    }
  for (l = g_links; l; l = l->next)
    if ((!l->first) && ((s = spot_find(l->machine)) != NULL) &&
        (all || (!l->told) || link_parted(l, s, usec)))
      link_push(l, s, 0);
  for (w = g_waits; w; w = wn)
    {
    wn = w->next;
    if (now >= w->until)
      {
      wait_take(w->id);
      for (l = g_links; l && (l->first != w->id); l = l->next);
      if (l)
        link_free(l);
      KERR("WARNING map: %s did not answer request %d", w->who, w->id);
      memset(why, 0, MAX_PATH_LEN);
      snprintf(why, MAX_PATH_LEN-1, "%s did not answer", w->who);
      if (msg_exist_channel(w->llid))
        send_status_ko(w->llid, w->tid, why);
      clownix_free(w, __FUNCTION__);
      }
    }
  clownix_timeout_every(MAP_TICK_MS / 10, timer_map, NULL);
}

void map_init(void)
{
  g_refresh = cloonix_get_msec() + MAP_REFRESH_MS;
  clownix_timeout_every(MAP_TICK_MS / 10, timer_map, NULL);
}

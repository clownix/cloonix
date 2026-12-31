/* topo_web.c — included into cloonix_gui_server.c after the web_*.c fragments
   and all cloonix headers. */

/* Defined further down. Included into cloonix_gui_server.c: no includes. */
static void topo_seed_vmstate(const char *name, int ping_ok);
static void prune_vm_state(t_topo_info *topo);
static void layout_keep_prune(t_topo_info *was);
static int g_nb_vm_state;
static int g_topo_was_lost;
static int g_said_not_ready;

void topo_web_layout_forget_all(void);

static t_topo_info *g_topo_current      = NULL;
static int          g_topo_llid         = 0;
static int          g_topo_connect_llid = 0;
static char         g_topo_passwd[MSG_DIGEST_LEN];
static char         g_topo_doors_path[MAX_PATH_LEN];
static void timer_topo_connect(void *data);
static const char *etype_word(int endp_type)
{
  switch (endp_type)
    {
    case endp_type_eths:  case endp_type_taps:  case endp_type_nats:
    case endp_type_c2cs:  case endp_type_phyas: case endp_type_phyms:
    case endp_type_a2b:
      return "eths";
    case endp_type_ethv:  case endp_type_tapv:  case endp_type_natv:
    case endp_type_c2cv:  case endp_type_phyav: case endp_type_phymv:
      return "ethv";
    default:
      return "none";
    }
}

static char *topo_to_json(t_topo_info *topo, int *out_len)
{
  int i, j, used = 0, cap = 65536;
  char *buf = (char *) clownix_malloc(cap, 1);
  if (!buf)
    {
    KERR("ERROR topo: no memory for the json buffer");
    *out_len = 0; return NULL;
    }

#define TW_APPEND(fmt, ...) \
  do { \
    int _n = snprintf(buf + used, cap - used, fmt, ##__VA_ARGS__); \
    if (_n < 0) { clownix_free(buf, __FUNCTION__); *out_len = 0; return NULL; } \
    if (used + _n >= cap) { \
      int _newcap = (used + _n + 1) * 2; \
      char *_nb = (char *) clownix_malloc(_newcap, 1); \
      if (!_nb) { clownix_free(buf, __FUNCTION__); *out_len = 0; return NULL; } \
      memcpy(_nb, buf, used); \
      clownix_free(buf, __FUNCTION__); \
      buf = _nb; cap = _newcap; \
      snprintf(buf + used, cap - used, fmt, ##__VA_ARGS__); \
    } \
    used += _n; \
  } while (0)

/* one more of an array: a comma but after its [ */
#define TW_ITEM(fmt, ...) \
  TW_APPEND("%s" fmt, (buf[used - 1] == '[') ? "" : ",", ##__VA_ARGS__)

/* the eths of a kvm or of a cnt, then its wlans, etype "wlan", each on its
   air; down: the cables cut, link=down, a wlan never */
#define TW_ETHS(x) \
  do { \
    int _e, _nb = (x)->nb_tot_eth + (x)->nb_tot_nb_vwif; \
    TW_APPEND(",\"etype\":["); \
    for (_e = 0; _e < _nb; _e++) \
      TW_ITEM("\"%s\"", _e < (x)->nb_tot_eth ? \
              etype_word((x)->eth_table[_e].endp_type) : "wlan"); \
    TW_APPEND("],\"down\":["); \
    for (_e = 0; _e < _nb; _e++) \
      TW_ITEM("%d", _e < (x)->nb_tot_eth ? (x)->eth_table[_e].link_down : 0); \
    TW_APPEND("]}"); \
  } while (0)

#define TW_WLANS(x) \
  for (j = 0; (j < (x)->nb_tot_nb_vwif) && (j < MAX_VWIF); j++) \
    if ((x)->vwif_air[j][0]) \
      TW_ITEM("{\"name\":\"%s\",\"num\":%d,\"lan\":\"%s\"}", (x)->name, \
              (x)->nb_tot_eth + j, (x)->vwif_air[j])

  TW_APPEND("{\"type\":\"topo\",\"net\":\"%s\"", topo->clc.network);

  TW_APPEND(",\"kvm\":[");
  for (i = 0; i < topo->nb_kvm; i++)
    {
    t_topo_kvm *k = &topo->kvm[i];
    TW_ITEM("{\"name\":\"%s\",\"nb_eth\":%d,\"vm_id\":%d,"
            "\"cpu\":%d,\"mem\":%d,\"rootfs\":\"%s\","
            "\"rootfs_used\":\"%s\",\"rootfs_backing\":\"%s\","
            "\"vm_config_flags\":%d",
            k->name, k->nb_tot_eth + k->nb_tot_nb_vwif,
            k->vm_id, k->cpu, k->mem, k->rootfs_input,
            k->rootfs_used, k->rootfs_backing, k->vm_config_flags);
    TW_ETHS(k);
    }

  TW_APPEND("],\"cnt\":[");
  for (i = 0; i < topo->nb_cnt; i++)
    {
    t_topo_cnt *c = &topo->cnt[i];
    TW_ITEM("{\"name\":\"%s\",\"nb_eth\":%d,\"vm_id\":%d,"
            "\"image\":\"%s\",\"persistent\":%d",
            c->name, c->nb_tot_eth + c->nb_tot_nb_vwif,
            c->vm_id, c->image, c->is_persistent);
    TW_ETHS(c);
    }

  TW_APPEND("],\"info_phy\":[");
  for (i = 0; i < topo->nb_info_phy; i++)
    TW_ITEM("\"%s\"", topo->info_phy[i].name);

  /* tap, nat, a2b, sat, lte, c2c, phy: one array each in t_topo_info;
     topo->endp carries only the lan attachments. */
  TW_APPEND("],\"endp\":[");
  for (i = 0; i < topo->nb_tap; i++)
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"tap\",\"num\":0,\"etype\":[\"%s\"]}",
            topo->tap[i].name, etype_word(topo->tap[i].endp_type));
  for (i = 0; i < topo->nb_nat; i++)
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"nat\",\"num\":0,\"etype\":[\"%s\"]}",
            topo->nat[i].name, etype_word(topo->nat[i].endp_type));
  for (i = 0; i < topo->nb_a2b; i++)
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"a2b\",\"num\":0,"
            "\"etype\":[\"%s\",\"%s\"]}", topo->a2b[i].name,
            etype_word(topo->a2b[i].endp_type0),
            etype_word(topo->a2b[i].endp_type1));
  /* a sat: gateway k on attachment k-1, terminal k on SAT_MAX_GW+k-1 */
  for (i = 0; i < topo->nb_sat; i++)
    {
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"sat\",\"num\":0,"
            "\"gw\":%d,\"st\":%d,\"sky\":%d,\"etype\":[", topo->sat[i].name,
            topo->sat[i].gw, topo->sat[i].st, topo->sat[i].sky);
    for (j = 0; (j < SAT_MAX_GW + topo->sat[i].st) && (j < SAT_MAX_SIDE); j++)
      TW_ITEM("\"%s\"", etype_word(topo->sat[i].endp_type[j]));
    TW_APPEND("]}");
    }
  /* an lte or an nr: pdn k on attachment k-1, ue k on LTE_MAX_PDN+k-1 */
  for (i = 0; i < topo->nb_lte; i++)
    {
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"lte\",\"num\":0,"
            "\"enb\":%d,\"pdn\":%d,\"ue\":%d,\"sky\":%d,\"nr\":%d,"
            "\"gnb\":%d,\"etype\":[", topo->lte[i].name, topo->lte[i].enb,
            topo->lte[i].pdn, topo->lte[i].ue, topo->lte[i].sky,
            topo->lte[i].nr, topo->lte[i].gnb);
    for (j = 0; (j < LTE_MAX_PDN + topo->lte[i].ue) && (j < LTE_MAX_SIDE); j++)
      TW_ITEM("\"%s\"", etype_word(topo->lte[i].endp_type[j]));
    TW_APPEND("]}");
    }
  /* a bt: no attachment, the kvm of its controllers in kvms */
  for (i = 0; i < topo->nb_bt; i++)
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"bt\",\"num\":0,"
            "\"sky\":%d,\"kvms\":\"%s\",\"etype\":[]}",
            topo->bt[i].name, topo->bt[i].sky, topo->bt[i].kvms);
  for (i = 0; i < topo->nb_c2c; i++)
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"c2c\",\"num\":0,"
            "\"tcp_peered\":%d,\"udp_peered\":%d,\"etype\":[\"%s\"]}",
            topo->c2c[i].name, topo->c2c[i].tcp_connection_peered,
            topo->c2c[i].udp_connection_peered,
            etype_word(topo->c2c[i].endp_type));
  for (i = 0; i < topo->nb_phy; i++)
    TW_ITEM("{\"name\":\"%s\",\"kind\":\"phy\",\"num\":0,"
            "\"etype\":[\"%s\"],\"phykind\":\"%s\"}", topo->phy[i].name,
            etype_word(topo->phy[i].endp_type),
            ((topo->phy[i].endp_type == endp_type_phyms) ||
             (topo->phy[i].endp_type == endp_type_phymv)) ? "macvlan"
                                                          : "absorb");

  /* one edge for each attached interface */
  TW_APPEND("],\"edge\":[");
  for (i = 0; i < topo->nb_endp; i++)
    for (j = 0; j < topo->endp[i].lan.nb_lan; j++)
      TW_ITEM("{\"name\":\"%s\",\"num\":%d,\"lan\":\"%s\"}",
              topo->endp[i].name, topo->endp[i].num,
              topo->endp[i].lan.lan[j].lan);
  for (i = 0; i < topo->nb_kvm; i++)
    TW_WLANS(&topo->kvm[i]);
  for (i = 0; i < topo->nb_cnt; i++)
    TW_WLANS(&topo->cnt[i]);
  TW_APPEND("]");

  /* each air once, its capture as an eth's: the radios on it carry it */
  TW_APPEND(",\"air\":[");
  {
  char seen[64][MAX_NAME_LEN];
  int nb_seen = 0, k;
  for (i = 0; i < topo->nb_kvm + topo->nb_cnt; i++)
    {
    int nb   = (i < topo->nb_kvm) ? topo->kvm[i].nb_tot_nb_vwif
                                  : topo->cnt[i - topo->nb_kvm].nb_tot_nb_vwif;
    char (*air)[MAX_NAME_LEN] = (i < topo->nb_kvm) ? topo->kvm[i].vwif_air
                              : topo->cnt[i - topo->nb_kvm].vwif_air;
    int *endp = (i < topo->nb_kvm) ? topo->kvm[i].vwif_endp_type
                                   : topo->cnt[i - topo->nb_kvm].vwif_endp_type;
    for (j = 0; (j < nb) && (j < MAX_VWIF); j++)
      {
      if (!air[j][0])
        continue;
      for (k = 0; (k < nb_seen) && strcmp(seen[k], air[j]); k++);
      if (k < nb_seen)
        continue;
      if (nb_seen >= (int) (sizeof(seen)/sizeof(seen[0])))
        {
        KERR("WARNING topo: more than %d airs, %s not given to the canvas",
             nb_seen, air[j]);
        continue;
        }
      strncpy(seen[nb_seen], air[j], MAX_NAME_LEN-1);
      seen[nb_seen][MAX_NAME_LEN-1] = 0;
      TW_APPEND("%s{\"name\":\"%s\",\"etype\":\"%s\"}", nb_seen ? "," : "",
                air[j], endp[j] == endp_type_eths ? "eths" : "ethv");
      nb_seen += 1;
      }
    }
  }
  TW_APPEND("]");

  TW_APPEND("}");
  *out_len = used;
  return buf;
#undef TW_WLANS
#undef TW_ETHS
#undef TW_ITEM
#undef TW_APPEND
}

#define MAX_PENDING_LANS 64
static char g_pending_lans[MAX_PENDING_LANS][MAX_NAME_LEN];
static int  g_nb_pending_lans = 0;

#define PENDING_JSON_LEN (MAX_PENDING_LANS * (MAX_NAME_LEN + 3) + 64)
static int pending_lans_json(char *buf)
{
  int i, used;
  used = sprintf(buf, "{\"type\":\"pending_lans\",\"lans\":[");
  for (i = 0; i < g_nb_pending_lans; i++)
    used += sprintf(buf + used, "%s\"%s\"", i ? "," : "",
                    g_pending_lans[i]);
  used += sprintf(buf + used, "]}");
  return used;
}

static void broadcast_pending_lans(void)
{
  char buf[PENDING_JSON_LEN];
  ws_broadcast_topo_json(buf, pending_lans_json(buf));
}

static int pending_lan_del(char *name)
{
  int i;
  for (i = 0; i < g_nb_pending_lans; i++)
    {
    if (!strcmp(g_pending_lans[i], name))
      {
      memmove(&g_pending_lans[i], &g_pending_lans[i+1],
              (g_nb_pending_lans - i - 1) * MAX_NAME_LEN);
      g_nb_pending_lans--;
      broadcast_pending_lans();
      return 1;
      }
    }
  return 0;
}

/* at once: an event that follows a topology is newer than it */
static void topo_web_recv_topo(int tid, t_topo_info *topo)
{
  uint64_t t0 = point_now();
  int len = 0;
  char *json;
  (void) tid;
  pthread_mutex_lock(&g_canvas_mtx);
  if ((!g_topo_current) || topo_compare(topo, g_topo_current))
    {
    int i, j;
    t_topo_info *was = g_topo_current;
    g_topo_current = topo_duplicate(topo);
    if (was)
      layout_keep_prune(was);
    topo_free_topo(was);
    prune_vm_state(topo);
    for (i = 0; i < topo->nb_kvm; i++)
      topo_seed_vmstate(topo->kvm[i].name, topo->kvm[i].ping_ok);
    for (i = 0; i < topo->nb_cnt; i++)
      topo_seed_vmstate(topo->cnt[i].name, topo->cnt[i].ping_ok);
    if (g_nb_vm_state != topo->nb_kvm + topo->nb_cnt)
      KERR("ERROR %d states of guests for %d kvm and %d cnt", g_nb_vm_state,
           topo->nb_kvm, topo->nb_cnt);
    if ((topo->nb_kvm + topo->nb_cnt + topo->nb_c2c + topo->nb_nat +
         topo->nb_tap + topo->nb_a2b + topo->nb_phy +
         topo->nb_sat + topo->nb_lte + topo->nb_bt) == 0)
      topo_web_layout_forget_all();
    json = topo_to_json(topo, &len);
    if (json)
      {
      ws_broadcast_topo_json(json, len);
      clownix_free(json, __FUNCTION__);
      }
    else
      KERR("ERROR topo_to_json returned NULL");
    /* after it: a lan in neither list would leave the canvas and its place */
    for (i = 0; i < topo->nb_endp; i++)
      for (j = 0; j < topo->endp[i].lan.nb_lan; j++)
        pending_lan_del(topo->endp[i].lan.lan[j].lan);
    point_note("canvas", "topology", point_now() - t0);
    }
  pthread_mutex_unlock(&g_canvas_mtx);
}

/* From an http thread: the vm_id of the kvm of that name, -1 when the
   topology has none. */
static int topo_web_kvm_id(const char *name)
{
  int i, id = -1;
  pthread_mutex_lock(&g_canvas_mtx);
  for (i = 0; g_topo_current && (i < g_topo_current->nb_kvm); i++)
    {
    if (!strcmp(g_topo_current->kvm[i].name, name))
      {
      id = g_topo_current->kvm[i].vm_id;
      break;
      }
    }
  pthread_mutex_unlock(&g_canvas_mtx);
  return id;
}

void topo_doorways_tx(int llid, int len, char *buf)
{
  if (doorways_tx_bufraw(llid, 0, doors_type_switch, doors_val_none, len, buf))
    KERR("ERROR topo send failed on llid %d", llid);
}

/* A message over one frame comes in several, all full but the last. */
static int g_msg_len;

static void topo_msg_rx(int llid, int len, char *buf)
{
  static char msg[MAX_SIZE_BIGGEST_MSG + 1];
  int full = (len == MAX_DOORWAYS_BUF_LEN - doorways_header_size());
  if (g_msg_len || full)
    {
    if (g_msg_len + len > MAX_SIZE_BIGGEST_MSG)
      {
      KERR("ERROR topo client: a message over %d bytes on llid %d, dropped",
           MAX_SIZE_BIGGEST_MSG, llid);
      g_msg_len = 0;
      return;
      }
    memcpy(msg + g_msg_len, buf, len);
    g_msg_len += len;
    if (full)
      return;
    len = g_msg_len;
    g_msg_len = 0;
    msg[len] = 0;
    buf = msg;
    }
  if ((doors_io_basic_decoder(llid, len, buf) == -1) &&
      rpct_decoder(llid, len, buf))
    KERR("ERROR topo client: unknown message on llid %d, %d bytes", llid, len);
}

static void topo_doors_rx(int llid, int tid,
                           int len_bufraw, char *doors_bufraw,
                           int type, int val, int len, char *buf)
{
  if (type == doors_type_switch)
    {
    if (val == doors_val_link_ok || val == doors_val_init_link)
      {
      }
    else if (val == doors_val_link_ko)
      {
      KERR("WARNING topo client: link lost on llid %d", llid);
      }
    else
      topo_msg_rx(llid, len, buf);
    }
  else
    KERR("ERROR topo client: unexpected doors type %d", type);
}

/* A beat on the topology socket, twice a second. */
#define TOPO_BEAT_MS 500

static void timer_topo_beat(void *data)
{
  char beat[128];
  int len;
  (void) data;
  len = snprintf(beat, sizeof(beat),
                 "{\"type\":\"beat\",\"srv\":%d,\"bld\":\"%s %s\"}",
                 g_topo_llid ? 1 : 0, __DATE__, __TIME__);
  {
  static int said;
  int nb = ws_broadcast_topo_json(beat, len);
  if ((nb > 0) && (!said))
    {
    said = 1;
    KTRC("the beat is running, %d browser(s) hearing it, every %d ms",
         nb, TOPO_BEAT_MS);
    }
  }
  clownix_timeout_every(TOPO_BEAT_MS / 10, timer_topo_beat, NULL);
}

static void topo_err_cb(int llid)
{
  KERR("WARNING topo client: connection closed llid=%d — will reconnect", llid);
  g_topo_was_lost = 1;
  g_topo_llid = 0;
  g_topo_connect_llid = 0;
  clownix_timeout_add(5, timer_topo_connect, NULL, NULL, NULL);
}

int topo_callback_connect(int llid, int fd)
{
  if (llid != g_topo_connect_llid)
    KERR("ERROR topo connect: llid %d where %d was expected", llid, g_topo_connect_llid);
  g_topo_connect_llid = 0;

  g_topo_llid = doorways_sock_client_inet_end(doors_type_switch, llid, fd,
                                               g_topo_passwd,
                                               topo_err_cb,
                                               topo_doors_rx);
  if (!g_topo_llid)
    {
    KERR("ERROR topo client: doorways_sock_client_inet_end failed");
    return 0;
    }
  if (doorways_sig_bufraw(g_topo_llid, llid, doors_type_switch,
                           doors_val_init_link, "OK"))
    KERR("ERROR topo client: doorways_sig_bufraw failed");

  g_msg_len = 0;
  send_event_topo_sub(g_topo_llid, 0);
  send_slowperiodic_sub(g_topo_llid, 0);
  send_eventfull_sub(g_topo_llid, 0);
  send_topo_small_event_sub(g_topo_llid, 0);
  if (g_topo_was_lost)
    {
    g_topo_was_lost = 0;
    KERR("WARNING topo client: reconnected llid=%d", g_topo_llid);
    }
  return 0;
}

/* every name of the two lists, quoted, with a comma */
static char g_images_json[2 * MAX_BULK_FILES * (MAX_NAME_LEN + 3) + 128];
static int  g_images_json_len = 0;

static void build_images_json(int nb_kvm, t_slowperiodic *kvm,
                               int nb_cnt, t_slowperiodic *cnt)
{
  int i, used = 0;
  int cap = (int)sizeof(g_images_json);
  char esc[2 * MAX_NAME_LEN];
#define IJ_APPEND(fmt, ...) \
  do { int _n = snprintf(g_images_json+used, cap-used, fmt, ##__VA_ARGS__); \
       if (_n > 0 && used+_n < cap) used += _n; } while(0)

  IJ_APPEND("{\"type\":\"images\"");
  if (!pthexec_kvm_bin())
    IJ_APPEND(",\"kvm_absent\":1");
  IJ_APPEND(",\"kvm\":[");
  for (i = 0; i < nb_kvm; i++)
    {
    json_escape(esc, kvm[i].name, sizeof(esc));
    IJ_APPEND("%s\"%s\"", i ? "," : "", esc);
    }
  IJ_APPEND("]");
  IJ_APPEND(",\"cnt\":[");
  for (i = 0; i < nb_cnt; i++)
    {
    json_escape(esc, cnt[i].name, sizeof(esc));
    IJ_APPEND("%s\"%s\"", i ? "," : "", esc);
    }
  IJ_APPEND("]}");
  g_images_json_len = used;
#undef IJ_APPEND
}

#define MAX_SLOWP MAX_BULK_FILES
static t_slowperiodic g_sp_kvm[MAX_SLOWP];
static t_slowperiodic g_sp_cnt[MAX_SLOWP];
static int g_nb_kvm = 0, g_nb_cnt = 0;

static void slowperiodic_qcow2_cb(int nb, t_slowperiodic *spic)
{
  pthread_mutex_lock(&g_canvas_mtx);
  g_nb_kvm = (nb < MAX_SLOWP) ? nb : MAX_SLOWP;
  memcpy(g_sp_kvm, spic, g_nb_kvm * sizeof(t_slowperiodic));
  build_images_json(g_nb_kvm, g_sp_kvm, g_nb_cnt, g_sp_cnt);
  if (g_images_json_len > 0)
    ws_broadcast_images_json(g_images_json, g_images_json_len);
  pthread_mutex_unlock(&g_canvas_mtx);
}

static void slowperiodic_cnt_cb(int nb, t_slowperiodic *spic)
{
  pthread_mutex_lock(&g_canvas_mtx);
  g_nb_cnt = (nb < MAX_SLOWP) ? nb : MAX_SLOWP;
  memcpy(g_sp_cnt, spic, g_nb_cnt * sizeof(t_slowperiodic));
  build_images_json(g_nb_kvm, g_sp_kvm, g_nb_cnt, g_sp_cnt);
  if (g_images_json_len > 0)
    ws_broadcast_images_json(g_images_json, g_images_json_len);
  pthread_mutex_unlock(&g_canvas_mtx);
}

void topo_web_send_images_snapshot(int cfd)
{
  if (g_images_json_len > 0)
    ws_send_text(cfd, g_images_json, g_images_json_len);
}

static void pending_lan_add(char *name)
{
  int i;
  for (i = 0; i < g_nb_pending_lans; i++)
    if (!strcmp(g_pending_lans[i], name)) return;
  if (g_nb_pending_lans < MAX_PENDING_LANS)
    {
    strncpy(g_pending_lans[g_nb_pending_lans], name, MAX_NAME_LEN-1);
    g_nb_pending_lans++;
    }
  else
    KERR("WARNING gui lan %s not kept: %d lans wait for a plug already",
         name, MAX_PENDING_LANS);
  broadcast_pending_lans();
}

/* GET /ctl/commands: the dump commands of the switch, one a line. Each
   request waits in its http thread for the answer to its own tid, which
   the main loop files in its t_cmds_wait. */
#define COMMANDS_WAIT_S 5
#define MAX_CMDS_WAIT  64
typedef struct t_cmds_wait
{
  int tid;
  char *text;
  struct t_cmds_wait *next;
} t_cmds_wait;
static pthread_mutex_t g_cmds_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cmds_cond;
static pthread_once_t  g_cmds_once = PTHREAD_ONCE_INIT;
static t_cmds_wait    *g_cmds_head;
static int             g_cmds_nb;

/* http threads never touch doorways (owned by the main loop): queued here,
   sent from the loop. */
typedef struct t_job
{
  void (*fn)(struct t_job *);
  char what[MAX_NAME_LEN];
  char s1[MAX_PATH_LEN];
  char s2[NAT_PORTS_LEN + 16];   /* publish=, the longest */
  char *big;
  int i1;
  int i2;
  t_topo_kvm kvm;
  t_topo_cnt cnt;
  struct t_job *next;
} t_job;

/* the requests of the browsers waiting for the main loop, at most */
#define JOB_MAX 1000

static pthread_mutex_t g_job_mutex = PTHREAD_MUTEX_INITIALIZER;
static t_job *g_job_head;
static t_job *g_job_tail;
static int g_job_nb;
static int g_job_pipe[2] = { -1, -1 };

static t_job *job_new(void (*fn)(t_job *), const char *what)
{
  t_job *j = (t_job *) malloc(sizeof(t_job));
  if (!j)
    KOUT("ERROR web job %s: out of memory", what);
  memset(j, 0, sizeof(t_job));
  j->fn = fn;
  strncpy(j->what, what, MAX_NAME_LEN-1);
  return j;
}

static void job_free(t_job *j)
{
  free(j->big);
  free(j);
}

static void job_post(t_job *j)
{
  static unsigned long dropped;
  static t_say say;
  char c = 0;
  pthread_mutex_lock(&g_job_mutex);
  if (g_job_nb >= JOB_MAX)
    {
    dropped += 1;
    if (say_due(&say))
      {
      KERR("WARNING web request %s dropped: %d wait already, %lu dropped "
           "so far", j->what, JOB_MAX, dropped);
      }
    pthread_mutex_unlock(&g_job_mutex);
    job_free(j);
    return;
    }
  g_job_nb += 1;
  if (g_job_tail)
    g_job_tail->next = j;
  else
    g_job_head = j;
  g_job_tail = j;
  pthread_mutex_unlock(&g_job_mutex);
  /* EAGAIN: the pipe is full, the main loop is woken already */
  if ((write(g_job_pipe[1], &c, 1) != 1) && (errno != EAGAIN))
    KERR("ERROR web request: the main loop was not woken: %s",
         strerror(errno));
}

/* main loop: every queued request, in order */
static int job_rx(int llid, int fd)
{
  char buf[256];
  int len, waiting, nb = 0;
  t_job *j, *next;
  (void) llid;
  while ((len = read(fd, buf, sizeof(buf))) > 0)
    nb += len;
  pthread_mutex_lock(&g_job_mutex);
  j = g_job_head;
  g_job_head = NULL;
  g_job_tail = NULL;
  waiting = g_job_nb;
  g_job_nb = 0;
  pthread_mutex_unlock(&g_job_mutex);
  for (; j; j = next)
    {
    next = j->next;
    if (!g_topo_llid)
      KERR("WARNING %s: no connection to the server of the net", j->what);
    else
      j->fn(j);
    job_free(j);
    waiting -= 1;
    }
  if (waiting)
    KERR("ERROR web requests: %d counted that were not queued", waiting);
  return nb;
}

static void job_err(int llid, int err, int from)
{
  KOUT("ERROR the web request pipe broke: %d %d %d", llid, err, from);
}

static void job_init(void)
{
  if ((pipe(g_job_pipe)) ||
      (fcntl(g_job_pipe[0], F_SETFL, O_NONBLOCK)) ||
      (fcntl(g_job_pipe[1], F_SETFL, O_NONBLOCK)))
    KOUT("ERROR web request pipe: %s", strerror(errno));
  if (msg_watch_fd(g_job_pipe[0], job_rx, job_err, "webjob") <= 0)
    KOUT("ERROR web request pipe not watched");
}

/* the requests of the menu of the canvas go with TOPO_WEB_TID_SETTING: the
   page shows a refusal */
static void do_add_vm(t_job *j)
{
  send_add_vm(g_topo_llid, TOPO_WEB_TID_SETTING, &(j->kvm));
}

static void do_add_cnt(t_job *j)
{
  send_cnt_add(g_topo_llid, TOPO_WEB_TID_SETTING, &(j->cnt));
}

static void do_commands(t_job *j)
{
  send_list_commands_req(g_topo_llid, j->i1);
}

static void do_add_tap(t_job *j)
{
  send_tap_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1);
}

static void do_add_nat(t_job *j)
{
  send_nat_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, "none");
}

static void do_add_lan(t_job *j)
{
  pthread_mutex_lock(&g_canvas_mtx);
  pending_lan_add(j->s1);
  pthread_mutex_unlock(&g_canvas_mtx);
}

static void do_del_lan(t_job *j)
{
  int done;
  pthread_mutex_lock(&g_canvas_mtx);
  done = pending_lan_del(j->s1);
  pthread_mutex_unlock(&g_canvas_mtx);
  if (!done)
    KERR("WARNING gui del lan %s: no lan of this name waits for a plug",
         j->s1);
}

static void do_add_phy(t_job *j)
{
  send_phy_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1,
               j->i1 ? endp_type_phymv : endp_type_phyav);
}

static void do_add_a2b(t_job *j)
{
  send_a2b_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1);
}

static void do_add_bt(t_job *j)
{
  send_bt_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1);
}

static void do_add_sat(t_job *j)
{
  send_sat_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->i2);
}

/* i1 the cells, i2 the pdns, the ues then the en-gnbs in s2 */
static void do_add_lte(t_job *j)
{
  int ue = 0, gnb = 0;
  sscanf(j->s2, "%d %d", &ue, &gnb);
  send_lte_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->i2, ue, 0,
               gnb);
}

/* i1 the gnbs, i2 the dns, the ues in s2 */
static void do_add_nr(t_job *j)
{
  send_lte_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->i2,
               atoi(j->s2), 1, 0);
}

static void do_position(t_job *j)
{
  send_item_pos(g_topo_llid, 0, j->s1, j->i1, j->i2);
}

static void do_poseth(t_job *j)
{
  send_item_poseth(g_topo_llid, 0, j->s1, j->i1, j->i2);
}

static void do_note(t_job *j)
{
  send_item_note(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->s2);
}

/* the answer comes back with TOPO_WEB_TID_A2B, for the a2b panels */
static void do_cnf_a2b(t_job *j)
{
  send_a2b_cnf(g_topo_llid, TOPO_WEB_TID_A2B, j->s1, j->big ? j->big : j->s2);
}

/* the answer comes back with TOPO_WEB_TID_SAT, for the sat panels */
static void do_cnf_sat(t_job *j)
{
  send_sat_cnf(g_topo_llid, TOPO_WEB_TID_SAT, j->s1, j->big);
}

/* the answer comes back with TOPO_WEB_TID_LTE, for the lte panels */
static void do_cnf_lte(t_job *j)
{
  send_lte_cnf(g_topo_llid, TOPO_WEB_TID_LTE, j->s1, j->big);
}

/* the answer comes back with TOPO_WEB_TID_MAP, for the map panel; the
   name "-" is the map itself */
static void do_cnf_map(t_job *j)
{
  send_map_cnf(g_topo_llid, TOPO_WEB_TID_MAP, strcmp(j->s1, "-") ? j->s1 : "",
               j->big);
}

/* the cnf of a cnt, a nat, a lan or a c2c, i1 its kind; the answer comes
   back with TOPO_WEB_TID_SETTING, for the canvas */
static void do_cnf_setting(t_job *j)
{
  if (j->i1 == 0)
    send_cnt_cnf(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->s2);
  else if (j->i1 == 1)
    send_nat_cnf(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->s2);
  else if (j->i1 == 2)
    send_lan_cnf(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->s2);
  else
    send_c2c_cnf(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->s2);
}

static void do_add_c2c(t_job *j)
{
  int rank;
  char c2c_name[MAX_NAME_LEN];
  char dest[MAX_NAME_LEN];
  t_cloonix_conf_info *cnf, *local_cnf;
  t_rpct_tx saved_tx;
  memset(c2c_name, 0, MAX_NAME_LEN);
  memset(dest, 0, MAX_NAME_LEN);
  if (sscanf(j->s1, "%63s %63s", c2c_name, dest) != 2)
    {
    KERR("WARNING topo_web_add_c2c: bad params '%s' (need: name dest)", j->s1);
    return;
    }
  cnf = cloonix_cnf_info_get(dest, &rank);
  if (!cnf)
    {
    char why[MAX_PATH_LEN];
    snprintf(why, MAX_PATH_LEN, "c2c %s refused: no net %s in cloonix.cfg, "
             "its nets: %s", c2c_name, dest, cloonix_conf_info_get_names());
    KERR("WARNING web %s", why);
    topo_web_cnf_answer("setting_answer", 0, why);
    return;
    }
  local_cnf = get_own_cloonix_conf_info();
  if (!local_cnf)
    {
    KERR("ERROR topo_web_add_c2c: no local cloonix conf info");
    return;
    }
  saved_tx = rpct_get_string_tx();
  rpct_redirect_string_tx(doors_tx_switch_val_c2c);
  send_c2c_add(g_topo_llid, TOPO_WEB_TID_SETTING, c2c_name,
               local_cnf->c2c_udp_ip, dest, cnf->ip, (cnf->port & 0xFFFF),
               cnf->passwd, cnf->c2c_udp_ip,
               local_cnf->c2c_udp_port_low);
  rpct_redirect_string_tx(saved_tx);
}

static void do_del_node(t_job *j)
{
  send_del_name(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1);
}

static void do_rma(t_job *j)
{
  (void) j;
  /* the lans with no cable yet too: the server knows none of them */
  pthread_mutex_lock(&g_canvas_mtx);
  g_nb_pending_lans = 0;
  broadcast_pending_lans();
  pthread_mutex_unlock(&g_canvas_mtx);
  send_del_all(g_topo_llid, TOPO_WEB_TID_SETTING);
}

static void do_reboot_vm(t_job *j)
{
  send_vmcmd(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, vmcmd_reboot, 0);
}

static void do_save_vm(t_job *j)
{
  send_sav_vm(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->s2);
}

static void do_add_edge(t_job *j)
{
  send_add_lan_endp(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->s2);
}

static void do_del_edge(t_job *j)
{
  send_del_lan_endp(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->s2);
}

static void do_snf_set(t_job *j)
{
  send_snf_add(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->i2);
}

static void do_link_set(t_job *j)
{
  send_link_cnf(g_topo_llid, TOPO_WEB_TID_SETTING, j->s1, j->i1, j->i2);
}

static void do_wireshark_start(t_job *j)
{
  send_sync_wireshark_req(g_topo_llid, 0, j->s1, j->i1, 1);
}

/* the name s1, the numbers i1 i2, the text s2 */
static void job_named(void (*fn)(t_job *), const char *what, char *s1,
                      int i1, int i2, char *s2)
{
  t_job *j = job_new(fn, what);
  strncpy(j->s1, s1, MAX_PATH_LEN-1);
  if (s2)
    strncpy(j->s2, s2, sizeof(j->s2)-1);
  j->i1 = i1;
  j->i2 = i2;
  job_post(j);
}

void topo_web_add_vm(t_topo_kvm *kvm)
{
  t_job *j = job_new(do_add_vm, "add vm");
  memcpy(&(j->kvm), kvm, sizeof(t_topo_kvm));
  job_post(j);
}

void topo_web_add_cnt(t_topo_cnt *cnt)
{
  t_job *j = job_new(do_add_cnt, "add cnt");
  memcpy(&(j->cnt), cnt, sizeof(t_topo_cnt));
  job_post(j);
}

void recv_list_commands_resp(int llid, int tid, int qty, t_list_commands *list)
{
  t_cmds_wait *w;
  int i, len = 0;
  char *txt = (char *) malloc(qty * (MAX_LIST_COMMANDS_LEN + 1) + 1);
  (void) llid;
  if (!txt)
    {
    KERR("ERROR commands: no memory for %d lines", qty);
    return;
    }
  txt[0] = 0;
  for (i = 0; i < qty; i++)
    len += sprintf(txt + len, "%s\n", list[i].cmd);
  pthread_mutex_lock(&g_cmds_mutex);
  for (w = g_cmds_head; w; w = w->next)
    {
    if ((w->tid == tid) && (!w->text))
      {
      w->text = txt;
      txt = NULL;
      pthread_cond_broadcast(&g_cmds_cond);
      break;
      }
    }
  pthread_mutex_unlock(&g_cmds_mutex);
  if (txt)
    {
    KERR("WARNING commands: an answer %d nobody waits for", tid);
    free(txt);
    }
}

/* Its timeout on the monotonic clock. */
static void cmds_cond_init(void)
{
  pthread_condattr_t ca;
  pthread_condattr_init(&ca);
  pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
  pthread_cond_init(&g_cmds_cond, &ca);
  pthread_condattr_destroy(&ca);
}

void topo_web_commands(int fd)
{
  static int tid = 1000;
  t_cmds_wait w, **p;
  struct timespec end;
  char *txt;
  t_job *j;
  int err = 0;
  if (!g_topo_llid)
    {
    http_fail(fd, 503, "commands", "no connection to the server of the net");
    return;
    }
  pthread_once(&g_cmds_once, cmds_cond_init);
  memset(&w, 0, sizeof(w));
  clock_gettime(CLOCK_MONOTONIC, &end);
  end.tv_sec += COMMANDS_WAIT_S;
  pthread_mutex_lock(&g_cmds_mutex);
  if (g_cmds_nb >= MAX_CMDS_WAIT)
    {
    pthread_mutex_unlock(&g_cmds_mutex);
    KERR("WARNING commands: %d requests wait for the server, the most: one "
         "more refused", MAX_CMDS_WAIT);
    http_fail(fd, 503, NULL, "too many requests wait for the server");
    return;
    }
  w.tid = ++tid;
  w.next = g_cmds_head;
  g_cmds_head = &w;
  g_cmds_nb++;
  j = job_new(do_commands, "commands");
  j->i1 = w.tid;
  job_post(j);
  while ((!w.text) && (!err))
    err = pthread_cond_timedwait(&g_cmds_cond, &g_cmds_mutex, &end);
  for (p = &g_cmds_head; *p != &w; p = &((*p)->next))
    ;
  *p = w.next;
  g_cmds_nb--;
  txt = w.text;
  pthread_mutex_unlock(&g_cmds_mutex);
  if (!txt)
    {
    KERR("WARNING commands: no dump commands %d from the server in %d s",
         w.tid, COMMANDS_WAIT_S);
    http_fail(fd, 504, NULL, "the server did not answer");
    return;
    }
  http_send(fd, 200, "text/plain", txt);
  free(txt);
}

void topo_web_add_tap(char *name)
{
  job_named(do_add_tap, "add tap", name, 0, 0, NULL);
}

void topo_web_add_nat(char *name)
{
  job_named(do_add_nat, "add nat", name, 0, 0, NULL);
}

void topo_web_add_lan(char *name)
{
  job_named(do_add_lan, "add lan", name, 0, 0, NULL);
}

void topo_web_del_lan(char *name)
{
  job_named(do_del_lan, "del lan", name, 0, 0, NULL);
}

void topo_web_add_phy(char *name, int macvlan)
{
  job_named(do_add_phy, "add phy", name, macvlan, 0, NULL);
}

void topo_web_add_a2b(char *name)
{
  job_named(do_add_a2b, "add a2b", name, 0, 0, NULL);
}

void topo_web_add_bt(char *name)
{
  job_named(do_add_bt, "add bt", name, 0, 0, NULL);
}

void topo_web_add_sat(char *name, int gw, int st)
{
  job_named(do_add_sat, "add sat", name, gw, st, NULL);
}

/* <cmd>, a file text after when txt: the item says why it refuses */
static void job_cnf(void (*fn)(t_job *), const char *what, char *name,
                    char *cmd, char *txt)
{
  t_job *j = job_new(fn, what);
  int len = (txt ? strlen(txt) : 0) + 2 * MAX_PATH_LEN;
  strncpy(j->s1, name, MAX_PATH_LEN-1);
  j->big = (char *) malloc(len);
  if (!j->big)
    KOUT("ERROR web %s of %s: out of memory", what, name);
  snprintf(j->big, len, "%s%s%s", cmd, txt ? "\n" : "", txt ? txt : "");
  job_post(j);
}

void topo_web_cnf_sat(char *name, char *cmd, char *txt)
{
  job_cnf(do_cnf_sat, "cnf sat", name, cmd, txt);
}

void topo_web_cnf_lte(char *name, char *cmd, char *txt)
{
  job_cnf(do_cnf_lte, "cnf lte", name, cmd, txt);
}

void topo_web_cnf_map(char *name, char *cmd, char *txt)
{
  job_cnf(do_cnf_map, "cnf map", name, cmd, txt);
}

void topo_web_add_lte(char *name, int enb, int pdn, int ue, int nr, int gnb)
{
  char s2[32];
  snprintf(s2, sizeof(s2), "%d %d", ue, gnb);
  job_named(nr ? do_add_nr : do_add_lte, nr ? "add nr" : "add lte", name,
            enb, pdn, s2);
}

void topo_web_position(char *name, int x, int y)
{
  job_named(do_position, "position", name, x, y, NULL);
}

void topo_web_poseth(char *name, int num, int deg)
{
  job_named(do_poseth, "poseth", name, num, deg, NULL);
}

void topo_web_note(char *name, char *txt)
{
  job_named(do_note, "note", name, 0, 0, txt);
}

void topo_web_cnf_a2b(char *name, int dir, char *cmd, int val)
{
  char dir_cmd_val[MAX_PATH_LEN];
  if ((dir != 0) && (dir != 1))
    { KERR("WARNING topo_web_cnf_a2b: bad dir=%d name=%s", dir, name); return; }
  memset(dir_cmd_val, 0, MAX_PATH_LEN);
  snprintf(dir_cmd_val, MAX_PATH_LEN-1,
           "dir=%d cmd=%s val=%d", dir, cmd, val);
  job_named(do_cnf_a2b, "cnf", name, 0, 0, dir_cmd_val);
}

/* txt NULL: the profile of dir taken off */
void topo_web_cnf_a2b_profile(char *name, int dir, char *file, char *txt)
{
  t_job *j = job_new(do_cnf_a2b, "cnf profile");
  int len = (txt ? strlen(txt) : 0) + MAX_PATH_LEN;
  strncpy(j->s1, name, MAX_PATH_LEN-1);
  j->big = (char *) malloc(len);
  if (!j->big)
    KOUT("ERROR web cnf profile of %s: out of memory", name);
  if (txt)
    snprintf(j->big, len, "dir=%d profile %s\n%s", dir, file, txt);
  else
    snprintf(j->big, len, "dir=%d profile off", dir);
  job_post(j);
}

/* what the server said of a cnf sent by a panel, to the browsers; a show
   of a sat or of an lte answers a few kilobytes */
void topo_web_cnf_answer(char *type, int ok, char *txt)
{
  int len, size = 2 * (txt ? strlen(txt) : 0) + MAX_PATH_LEN;
  char *buf = (char *) malloc(size);
  if (!buf)
    KOUT("ERROR web %s: out of memory", type);
  len = snprintf(buf, MAX_PATH_LEN, "{\"type\":\"%s\",\"ok\":%d,"
                 "\"txt\":\"", type, ok);
  len += json_escape(buf + len, txt ? txt : "", size - len - 8);
  len += snprintf(buf + len, 8, "\"}");
  ws_broadcast_topo_json(buf, len);
  free(buf);
}

/* kind cnt, nat, lan or c2c, checked by the caller */
void topo_web_cnf_setting(char *name, char *kind, char *cmd)
{
  int k = (!strcmp(kind, "cnt")) ? 0 : (!strcmp(kind, "nat")) ? 1 :
          (!strcmp(kind, "lan")) ? 2 : 3;
  job_named(do_cnf_setting, "cnf", name, k, 0, cmd);
}

void topo_web_add_c2c(char *name_and_dest)
{
  job_named(do_add_c2c, "add c2c", name_and_dest, 0, 0, NULL);
}

void topo_web_del_node(char *name)
{
  job_named(do_del_node, "del", name, 0, 0, NULL);
}

void topo_web_rma(void)
{
  job_post(job_new(do_rma, "del all"));
}

void topo_web_reboot_vm(char *name)
{
  job_named(do_reboot_vm, "reboot vm", name, 0, 0, NULL);
}

void topo_web_save_vm(char *name, char *path)
{
  job_named(do_save_vm, "save vm", name, 0, 0, path);
}

void topo_web_add_edge(char *name, int num, char *lan)
{
  job_named(do_add_edge, "plug", name, num, 0, lan);
}

void topo_web_del_edge(char *name, int num, char *lan)
{
  job_named(do_del_edge, "unplug", name, num, 0, lan);
}

void topo_web_snf_set(char *name, int num, int on)
{
  job_named(do_snf_set, "snf", name, num, on, NULL);
}

void topo_web_link_set(char *name, int num, int up)
{
  job_named(do_link_set, "link", name, num, up, NULL);
}

void topo_web_wireshark_start(char *name, int num)
{
  job_named(do_wireshark_start, "wireshark start", name, num, 0, NULL);
}

/* the longest entry of the three frames of an eventfull */
#define EVT_LEN (MAX_NAME_LEN + 100)

/* the leds and the bytes of what moved; once a second the bytes of all, a
   rate falls to 0, and the gauges */
void recv_eventfull(int llid, int tid, int nb, t_eventfull_endp *endp)
{
  static int last_ms;
  int i, used, nb_active = 0, nb_bytes = 0, nb_node = 0;
  int all = nb && ((endp[0].ms < last_ms) || (endp[0].ms - last_ms >= 950));
  char *buf = (char *) clownix_malloc(nb * EVT_LEN + 64, 1);
  (void)llid; (void)tid;
  used = sprintf(buf, "{\"type\":\"activity\",\"evts\":[");
  for (i = 0; i < nb; i++)
    if (endp[i].ptx || endp[i].prx)
      used += sprintf(buf + used,
                      "%s{\"name\":\"%s\",\"num\":%d,\"ptx\":%d,\"prx\":%d}",
                      nb_active++ ? "," : "", endp[i].name, endp[i].num,
                      endp[i].ptx ? 1 : 0, endp[i].prx ? 1 : 0);
  used += sprintf(buf + used, "]}");
  if (nb_active)
    ws_broadcast_topo_json(buf, used);
  used = sprintf(buf, "{\"type\":\"traffic\",\"evts\":[");
  for (i = 0; i < nb; i++)
    if (all || endp[i].btx || endp[i].brx)
      used += sprintf(buf + used,
                      "%s{\"name\":\"%s\",\"num\":%d,\"btx\":%d,\"brx\":%d,"
                      "\"ms\":%d}", nb_bytes++ ? "," : "", endp[i].name,
                      endp[i].num, endp[i].btx, endp[i].brx, endp[i].ms);
  used += sprintf(buf + used, "]}");
  if (nb_bytes)
    ws_broadcast_topo_json(buf, used);
  if (all)
    last_ms = endp[0].ms;
  used = sprintf(buf, "{\"type\":\"usage\",\"evts\":[");
  for (i = 0; all && (i < nb); i++)
    if (endp[i].num == 0)
      used += sprintf(buf + used, "%s{\"name\":\"%s\",\"ram\":%d,\"cpu\":%d}",
                      nb_node++ ? "," : "", endp[i].name, endp[i].ram,
                      endp[i].cpu);
  used += sprintf(buf + used, "]}");
  if (nb_node)
    ws_broadcast_topo_json(buf, used);
  clownix_free(buf, __FUNCTION__);
}

#define MAX_VM_STATE MAX_VM
typedef struct t_vm_state
{
  char name[MAX_NAME_LEN];
  int  order_conn_ok;
  int  ping_ok;
  int  cga_ping_ok;
} t_vm_state;
static t_vm_state g_vm_state[MAX_VM_STATE];
static int        g_nb_vm_state = 0;

static t_vm_state *get_vm_state(const char *name)
{
  int i;
  for (i = 0; i < g_nb_vm_state; i++)
    if (!strcmp(g_vm_state[i].name, name)) return &g_vm_state[i];
  if (g_nb_vm_state < MAX_VM_STATE)
    {
    memset(&g_vm_state[g_nb_vm_state], 0, sizeof(t_vm_state));
    strncpy(g_vm_state[g_nb_vm_state].name, name, MAX_NAME_LEN-1);
    return &g_vm_state[g_nb_vm_state++];
    }
  KERR("ERROR vmstate table full at %d, no colour for %s",
       MAX_VM_STATE, name);
  return NULL;
}

/* Keep only the names the topology still lists. */
static void prune_vm_state(t_topo_info *topo)
{
  int i, j, keep = 0, found;
  if (!topo)
    return;
  for (i = 0; i < g_nb_vm_state; i++)
    {
    found = 0;
    for (j = 0; (!found) && (j < topo->nb_kvm); j++)
      if (!strcmp(g_vm_state[i].name, topo->kvm[j].name))
        found = 1;
    for (j = 0; (!found) && (j < topo->nb_cnt); j++)
      if (!strcmp(g_vm_state[i].name, topo->cnt[j].name))
        found = 1;
    if (found)
      {
      if (keep != i)
        memcpy(&(g_vm_state[keep]), &(g_vm_state[i]), sizeof(t_vm_state));
      keep += 1;
      }
    }
  g_nb_vm_state = keep;
}

/* Guest state, from vm_evt_* messages and from the topology. */
static void broadcast_vmstate(const char *name, const char *state);

static void topo_seed_vmstate(const char *name, int ping_ok)
{
  t_vm_state *vs = get_vm_state(name);
  if ((vs) && (vs->cga_ping_ok != ping_ok))
    {
    vs->cga_ping_ok = ping_ok;
    broadcast_vmstate(name,
                      (vs->ping_ok || vs->cga_ping_ok) ? "up" :
                      (vs->order_conn_ok ? "booting" : "down"));
    }
}

static void broadcast_vmstate(const char *name, const char *state)
{
  char buf[512];
  int len = snprintf(buf, sizeof(buf),
    "{\"type\":\"vmstate\",\"name\":\"%s\",\"state\":\"%s\"}", name, state);
  if (len > 0) ws_broadcast_topo_json(buf, len);
}

#define MAX_LAYOUT_KEEP 1024
typedef struct t_layout_keep
{
  char name[MAX_NAME_LEN];
  int x;
  int y;
  int has_xy;
  int deg[MAX_ETH_VM];
  int has_deg[MAX_ETH_VM];
  char note[MAX_NOTE_LEN];
} t_layout_keep;
static t_layout_keep g_layout_keep[MAX_LAYOUT_KEEP];
static int g_nb_layout_keep;

#define NAMED(tab, nb) for (i = 0; i < topo->nb; i++) \
                         if (!strcmp(topo->tab[i].name, name)) return 1
static int topo_names(t_topo_info *topo, char *name)
{
  int i, j;
  NAMED(kvm, nb_kvm);
  NAMED(cnt, nb_cnt);
  NAMED(c2c, nb_c2c);
  NAMED(nat, nb_nat);
  NAMED(tap, nb_tap);
  NAMED(a2b, nb_a2b);
  NAMED(phy, nb_phy);
  NAMED(sat, nb_sat);
  NAMED(lte, nb_lte);
  NAMED(bt, nb_bt);
  for (i = 0; i < topo->nb_endp; i++)
    for (j = 0; j < topo->endp[i].lan.nb_lan; j++)
      if (!strcmp(topo->endp[i].lan.lan[j].lan, name))
        return 1;
  return 0;
}

/* the places of the items gone leave the table: those the topology was had,
   all of them for NULL, the table full */
static void layout_keep_prune(t_topo_info *was)
{
  int i = 0;
  while (g_topo_current && (i < g_nb_layout_keep))
    {
    if (topo_names(g_topo_current, g_layout_keep[i].name) ||
        (was && (!topo_names(was, g_layout_keep[i].name))))
      i += 1;
    else
      g_layout_keep[i] = g_layout_keep[--g_nb_layout_keep];
    }
}

static t_layout_keep *layout_keep_find(char *name)
{
  int i;
  for (i = 0; i < g_nb_layout_keep; i++)
    if (!strcmp(g_layout_keep[i].name, name))
      return &g_layout_keep[i];
  if (g_nb_layout_keep >= MAX_LAYOUT_KEEP)
    layout_keep_prune(NULL);
  if (g_nb_layout_keep >= MAX_LAYOUT_KEEP)
    {
    KERR("WARNING the place of %s not kept: %d items have one, the most",
         name, MAX_LAYOUT_KEEP);
    return NULL;
    }
  memset(&g_layout_keep[g_nb_layout_keep], 0, sizeof(t_layout_keep));
  strncpy(g_layout_keep[g_nb_layout_keep].name, name, MAX_NAME_LEN-1);
  return &g_layout_keep[g_nb_layout_keep++];
}

void topo_web_layout_forget_all(void)
{
  g_nb_layout_keep = 0;
}

static int fmt_item_pos(char *buf, int size, char *name, int x, int y)
{
  return snprintf(buf, size,
    "{\"type\":\"itempos\",\"name\":\"%s\",\"x\":%d,\"y\":%d}", name, x, y);
}

static int fmt_item_poseth(char *buf, int size, char *name, int num, int deg)
{
  return snprintf(buf, size,
    "{\"type\":\"itemposeth\",\"name\":\"%s\",\"num\":%d,\"deg\":%d}",
    name, num, deg);
}

static int fmt_item_note(char *buf, int size, char *name, char *txt)
{
  int len = snprintf(buf, size, "{\"type\":\"itemnote\",\"name\":\"%s\","
                     "\"txt\":\"", name);
  if ((len < 0) || (len >= size - 8))
    return -1;
  len += json_escape(buf + len, txt, size - len - 3);
  len += snprintf(buf + len, size - len, "\"}");
  return len;
}

/* "" removes the note, the switch sends it for an item gone too */
void recv_item_note(int llid, int tid, char *name, char *txt)
{
  char buf[1024];
  int len;
  t_layout_keep *k;
  (void)llid; (void)tid;
  pthread_mutex_lock(&g_canvas_mtx);
  k = layout_keep_find(name);
  if (k)
    {
    memset(k->note, 0, MAX_NOTE_LEN);
    strncpy(k->note, txt, MAX_NOTE_LEN-1);
    }
  len = fmt_item_note(buf, sizeof(buf), name, txt);
  if (len > 0) ws_broadcast_topo_json(buf, len);
  pthread_mutex_unlock(&g_canvas_mtx);
}

void recv_item_pos(int llid, int tid, char *name, int x, int y)
{
  char buf[256];
  int len;
  t_layout_keep *k;
  (void)llid; (void)tid;
  pthread_mutex_lock(&g_canvas_mtx);
  k = layout_keep_find(name);
  if (k)
    {
    k->x = x;
    k->y = y;
    k->has_xy = 1;
    }
  len = fmt_item_pos(buf, sizeof(buf), name, x, y);
  if (len > 0) ws_broadcast_topo_json(buf, len);
  pthread_mutex_unlock(&g_canvas_mtx);
}

void recv_item_poseth(int llid, int tid, char *name, int num, int deg)
{
  char buf[256];
  int len;
  t_layout_keep *k;
  (void)llid; (void)tid;
  pthread_mutex_lock(&g_canvas_mtx);
  k = layout_keep_find(name);
  if ((k) && (num >= 0) && (num < MAX_ETH_VM))
    {
    k->deg[num] = deg;
    k->has_deg[num] = 1;
    }
  len = fmt_item_poseth(buf, sizeof(buf), name, num, deg);
  if (len > 0) ws_broadcast_topo_json(buf, len);
  pthread_mutex_unlock(&g_canvas_mtx);
}

static void send_layout_kept(int cfd)
{
  char buf[256];
  int i, j, len;
  for (i = 0; i < g_nb_layout_keep; i++)
    {
    t_layout_keep *k = &g_layout_keep[i];
    if (k->has_xy)
      {
      len = fmt_item_pos(buf, sizeof(buf), k->name, k->x, k->y);
      if (len > 0) ws_send_text(cfd, buf, len);
      }
    for (j = 0; j < MAX_ETH_VM; j++)
      if (k->has_deg[j])
        {
        len = fmt_item_poseth(buf, sizeof(buf), k->name, j, k->deg[j]);
        if (len > 0) ws_send_text(cfd, buf, len);
        }
    if (k->note[0])
      {
      char nbuf[1024];
      len = fmt_item_note(nbuf, sizeof(nbuf), k->name, k->note);
      if (len > 0) ws_send_text(cfd, nbuf, len);
      }
    }
}

void recv_topo_small_event(int llid, int tid, char *name,
                           char *p1, char *p2, int evt)
{
  const char *state;
  t_vm_state *vs;
  (void)llid; (void)tid; (void)p1; (void)p2;

  if ((evt != vm_evt_order_conn_ok) && (evt != vm_evt_order_conn_ko) &&
      (evt != vm_evt_ping_ok) && (evt != vm_evt_ping_ko) &&
      (evt != vm_evt_cloonix_ga_ping_ok) && (evt != vm_evt_cloonix_ga_ping_ko))
    return;
  pthread_mutex_lock(&g_canvas_mtx);
  vs = get_vm_state(name);
  if (vs)
    {
    switch (evt)
      {
      case vm_evt_order_conn_ok:        vs->order_conn_ok  = 1; break;
      case vm_evt_order_conn_ko:        vs->order_conn_ok  = 0; break;
      case vm_evt_ping_ok:            vs->ping_ok      = 1; break;
      case vm_evt_ping_ko:            vs->ping_ok      = 0; break;
      case vm_evt_cloonix_ga_ping_ok: vs->cga_ping_ok  = 1; break;
      default:                        vs->cga_ping_ok  = 0; break;
      }
    if (vs->ping_ok || vs->cga_ping_ok)
      state = "up";
    else if (vs->order_conn_ok)
      state = "booting";
    else
      state = "down";
    broadcast_vmstate(name, state);
    }
  pthread_mutex_unlock(&g_canvas_mtx);
}

static int topo_doors_try_connect(void)
{
  uint32_t ip;
  int port, llid;
  doorways_sock_address_detect(g_topo_doors_path, &ip, &port);
  if (ip == 0)
    llid = doorways_sock_client_unix_start(g_topo_doors_path,
                                           topo_callback_connect);
  else
    llid = doorways_sock_client_inet_start(ip, port, topo_callback_connect);
  return llid;
}

static void timer_topo_connect(void *data)
{
  int llid;
  (void)data;
  if (g_topo_llid)              /* already connected via the callback */
    return;
  llid = topo_doors_try_connect();
  if (llid)
    {
    g_topo_connect_llid = llid;
    }
  else
    clownix_timeout_add(5, timer_topo_connect, NULL, NULL, NULL);
}

void topo_web_init(char *doors_path, char *passwd)
{
  int llid;

  g_topo_current = NULL;
  g_topo_llid    = 0;
  memset(g_topo_passwd, 0, MSG_DIGEST_LEN);
  strncpy(g_topo_passwd, passwd, MSG_DIGEST_LEN-1);
  memset(g_topo_doors_path, 0, MAX_PATH_LEN);
  strncpy(g_topo_doors_path, doors_path, MAX_PATH_LEN-1);

  doors_io_basic_json_init(topo_doorways_tx);
  job_init();

  llid = topo_doors_try_connect();
  if (llid)
    {
    g_topo_connect_llid = llid;
    }
  else
    {
    if (!g_said_not_ready)
      {
      g_said_not_ready = 1;
      KERR("WARNING topo_web_init: doors %s not ready yet — retrying",
           doors_path);
      }
    clownix_timeout_add(5, timer_topo_connect, NULL, NULL, NULL);
    }
  clownix_timeout_every(TOPO_BEAT_MS / 10, timer_topo_beat, NULL);
}

char *topo_web_get_snapshot_json(int *out_len)
{
  *out_len = 0;
  if (!g_topo_current)
    return NULL;
  return topo_to_json(g_topo_current, out_len);
}

/* Send the whole topology to one browser. */
void topo_web_send_snapshot(int cfd)
{
  int i, len = 0;
  char *json;
  if (!g_topo_current)
    return;
  json = topo_to_json(g_topo_current, &len);
  if (json)
    {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdangling-pointer"
    ws_send_text(cfd, json, len);
#pragma GCC diagnostic pop
    clownix_free(json, __FUNCTION__);
    }
  send_layout_kept(cfd);
  for (i = 0; i < g_nb_vm_state; i++)
    {
    const char *state;
    char buf[512];
    int blen;
    if (g_vm_state[i].ping_ok || g_vm_state[i].cga_ping_ok)
      state = "up";
    else if (g_vm_state[i].order_conn_ok)
      state = "booting";
    else
      state = "down";
    blen = snprintf(buf, sizeof(buf),
      "{\"type\":\"vmstate\",\"name\":\"%s\",\"state\":\"%s\"}",
      g_vm_state[i].name, state);
    if (blen > 0) ws_send_text(cfd, buf, blen);
    }
  {
    char pbuf[PENDING_JSON_LEN];
    ws_send_text(cfd, pbuf, pending_lans_json(pbuf));
  }
}

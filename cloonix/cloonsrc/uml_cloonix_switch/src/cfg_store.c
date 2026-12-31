/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <asm/types.h>
#include <unistd.h>
#include <string.h>
#include <sys/un.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include "io_clownix.h"
#include "rpc_clownix.h"
#include "event_subscriber.h"
#include "lan_to_name.h"
#include "llid_trace.h"
#include "commun_daemon.h"
#include "cfg_store.h"
#include "stall_detect.h"
#include "layout_store.h"
#include "utils_cmd_line_maker.h"
#include "qga_dialog.h"
#include "suid_power.h"
#include "cnt.h"
#include "kvm.h"
#include "nat.h"
#include "a2b.h"
#include "sat.h"
#include "lte.h"
#include "bt.h"
#include "map.h"
#include "c2c.h"
#include "c2c_chainlan.h"
#include "tap.h"
#include "phy.h"
#include "wifi_air.h"
#include "snf.h"

static t_cfg cfg;
static int32_t vm_id_tab[MAX_VM];
static t_zombie *head_zombie;
static int nb_zombie;
static int glob_vm_id;

static t_zombie *cfg_is_a_zombie_with_vm_id(int vm_id);
static t_newborn *head_newborn;
static int g_hysteresis_send_topo_info;

int get_conf_rank(void);

static t_vm *find_vm(char *name)
{
  t_vm *cur = cfg.vm_head;
  while (cur && strcmp(cur->kvm.name, name))
    cur = cur->next;
  return cur;
}

/* 1 to max written with no leading 0 */
static int word_rank(char *d, int max)
{
  int n = 0;
  if ((!d[0]) || (d[0] == '0'))
    return 0;
  for (; *d; d++)
    {
    if ((*d < '0') || (*d > '9') || (n > max))
      return 0;
    n = n * 10 + (*d - '0');
    }
  return ((n >= 1) && (n <= max));
}

/* The words of an interface on a plug line, as the client reads them:
   eth<i> and wlan<i> of a guest, A and B of an a2b, gw<k> and st<k> of a
   sat, pdn<k> and ue<k> of an lte, dn<k> and ue<k> of an nr. */
int cfg_name_is_iface(char *name)
{
  char *d = NULL;
  if ((!strcmp(name, "A")) || (!strcmp(name, "B")))
    return 1;
  if (!strncmp(name, "gw", 2))
    return word_rank(name + 2, SAT_MAX_GW);
  if (!strncmp(name, "st", 2))
    return word_rank(name + 2, SAT_MAX_ST);
  if (!strncmp(name, "pdn", 3))
    return word_rank(name + 3, LTE_MAX_PDN);
  if (!strncmp(name, "dn", 2))
    return word_rank(name + 2, LTE_MAX_PDN);
  if (!strncmp(name, "ue", 2))
    return word_rank(name + 2, LTE_MAX_UE);
  if (!strncmp(name, "eth", 3))
    d = name + 3;
  else if (!strncmp(name, "wlan", 4))
    d = name + 4;
  if ((!d) || (!d[0]))
    return 0;
  for (; *d; d++)
    if ((*d < '0') || (*d > '9'))
      return 0;
  return 1;
}

/* The longest name of the net: <net>_<name>, the id of a container, and
   <name>_<eth>, the files of a sniff, are names, 62 chars; the longest
   socket, <work dir>/snf/<name>_<eth>_pcap_sock, then holds in 107. */
static int name_room(void)
{
  int room = MAX_NAME_LEN - 2 - 1 - (int) strlen(cfg.clc.network);
  if (room > MAX_NAME_LEN - 2 - 3)
    room = MAX_NAME_LEN - 2 - 3;
  return room;
}

int cfg_name_fits(char *name)
{
  return ((int) strlen(name) <= name_room());
}

/* what has that name in the net, NULL for nothing */
static char *holder(char *name, int is_lan)
{
  t_a2b *a2b = a2b_exists(name);
  int nb_eth;
  if (cfg_is_a_zombie(name))
    return "a kvm still being deleted";
  if (cfg_is_a_newborn(name))
    return "a kvm still being created";
  if (find_vm(name))
    return "a kvm";
  if (cnt_name_exists(name, &nb_eth))
    return "a container";
  if (nat_exists(name))
    return "a nat";
  if (a2b)
    return a2b->sat ? "a sat" : (a2b->bt ? "a bt" : (!a2b->lte ? "an a2b" :
           (a2b->lte->nr ? "an nr" : "an lte")));
  if (c2c_exists(name))
    return "a c2c";
  if (tap_exists(name))
    return "a tap";
  if (phy_exists_vhost(name))
    return "a phy";
  if ((!is_lan) && (lan_get_with_name(name) || shadown_lan_named(name)))
    return "a lan";
  if ((!is_lan) && wifi_air_in_use(name))
    return "an air";
  return NULL;
}

int cfg_name_is_in_use(int is_lan, char *name, char *use)
{
  char *who;
  int result = 0;
  memset(use, 0, MAX_PATH_LEN);
  /* The one place defining the shape of an object or lan name. */
  if (!name_is_sane(name))
    {
    snprintf(use, MAX_PATH_LEN-1, "bad name %s: letters, digits, _ - . "
             "only, not starting with - or ., under %d chars",
             (name && name[0]) ? name : "(empty or too long)", MAX_NAME_LEN);
    result = 1;
    }
  else if (!cfg_name_fits(name))
    {
    snprintf(use, MAX_PATH_LEN-1, "name of %d chars, %d at most in this "
             "net: <net>_<name> and <name>_<eth> hold %d", (int) strlen(name),
             name_room(), MAX_NAME_LEN - 2);
    result = 1;
    }
  else if (is_lan && cfg_name_is_iface(name))
    {
    snprintf(use, MAX_PATH_LEN-1, "%s is the word of an interface, a lan "
             "cannot take it", name);
    result = 1;
    }
  else if ((!strcmp(name, "bulk")) || (!strcmp(name, "cloonix")) ||
           (!strcmp(name, "lan")) || (!strcmp(name, "all")))
    {
    snprintf(use, MAX_PATH_LEN-1, "%s is for system use", name);
    result = 1;
    }
  else if (!strcmp(name, CNTWIFI_LAN))
    {
    snprintf(use, MAX_PATH_LEN-1, "%s is the air of the cnt radios, no item "
             "or lan may take the name", name);
    result = 1;
    }
  else if (!strcmp(name, KVMWIFI_LAN))
    {
    snprintf(use, MAX_PATH_LEN-1, "%s is the air of the kvm radios, no item "
             "or lan may take the name", name);
    result = 1;
    }
  else if ((who = holder(name, is_lan)) != NULL)
    {
    snprintf(use, MAX_PATH_LEN-1, "%s is %s", name, who);
    result = c2c_exists(name) ? 2 : 3;
    }
  return result;
}

int cfg_name_is_taken(char *name, char *use)
{
  int result = cfg_name_is_in_use(0, name, use);
  /* a new item has nothing of one deleted just before under its name */
  if (!result)
    {
    layout_forget_absent();
    map_forget_absent();
    }
  if (result > 1)
    snprintf(use, MAX_PATH_LEN-1, "the name %s is taken, by %s", name,
             holder(name, 0));
  return result;
}

t_vm *find_vm_with_id(int vm_id)
{
  t_vm *cur = cfg.vm_head;
  while (cur && (cur->kvm.vm_id != vm_id))
    cur = cur->next;
  return cur;
}

void cfg_free_obj_id(int vm_id)
{
  if (!vm_id_tab[vm_id])
    KOUT("ERROR a free of object id %d, which is not in use", vm_id);
  vm_id_tab[vm_id] = 0;
}

int cfg_obj_id_left(void)
{
  int i, nb = 0;
  for (i = 1; i < MAX_VM; i++)
    if ((!vm_id_tab[i]) && (!cfg_is_a_zombie_with_vm_id(i)))
      nb += 1;
  return (nb > 1);
}

int cfg_alloc_obj_id(void)
{
  int found = glob_vm_id;
  int count = 0;
  if (vm_id_tab[found])
    KOUT("ERROR object id %d is taken already", found);
  vm_id_tab[found] = 1;
  do
    {
    count += 1;
    if (count > MAX_VM)
      KOUT("ERROR no object id left, %d in use", MAX_VM);
    glob_vm_id += 1;
    if (glob_vm_id == MAX_VM)
      glob_vm_id = 1;
    } while((vm_id_tab[glob_vm_id]) || 
             cfg_is_a_zombie_with_vm_id(glob_vm_id));
  return found;
}

/* the newest last */
t_vm *cfg_set_vm(t_topo_kvm *kvm, int vm_id)
{
  static int births;
  t_vm *last = cfg.vm_head, *vm = (t_vm *) clownix_malloc(sizeof(t_vm),24);
  memset(vm, 0, sizeof(t_vm));
  vm->birth = ++births;
  memcpy(&(vm->kvm), kvm, sizeof(t_topo_kvm));
  vm->kvm.vm_id = vm_id;
  while (last && last->next)
    last = last->next;
  vm->prev = last;
  if (last)
    last->next = vm;
  else
    cfg.vm_head = vm;
  cfg.nb_vm += 1;
  return vm;
}

t_vm_ref *cfg_vm_ref(t_vm *vm)
{
  t_vm_ref *ref = (t_vm_ref *) clownix_malloc(sizeof(t_vm_ref), 35);
  memset(ref, 0, sizeof(t_vm_ref));
  strncpy(ref->name, vm->kvm.name, MAX_NAME_LEN-1);
  ref->birth = vm->birth;
  return ref;
}

t_vm *cfg_vm_of_ref(t_vm_ref *ref)
{
  t_vm *vm = find_vm(ref->name);
  return ((vm) && (vm->birth == ref->birth)) ? vm : NULL;
}

int cfg_unset_vm(t_vm *vm)
{
  int id = vm->kvm.vm_id;
  qga_dialog_end(vm->kvm.name);
  if (vm->wake_up_eths != NULL)
    {
    KERR("ERROR %s still had eths waiting to wake", vm->kvm.name);
    free_wake_up_eths(vm);
    }
  CHAIN_OUT(cfg.vm_head, vm);
  cfg.nb_vm -= 1;
  clownix_free(vm, __FUNCTION__);
  nat_vm_event();
  return id;
}

t_vm *cfg_get_vm(char *name)
{
  return find_vm(name);
}

t_vm   *cfg_get_first_vm(int *nb)
{
  *nb = cfg.nb_vm; return cfg.vm_head;
}

static t_zombie *cfg_is_a_zombie_with_vm_id(int vm_id)
{
  t_zombie *cur = head_zombie;
  while (cur && (cur->vm_id != vm_id))
    cur = cur->next;
  return cur;
}

t_zombie *cfg_is_a_zombie(char *name)
{
  t_zombie *cur = head_zombie;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

void cfg_del_zombie(char *name)
{
  t_zombie *target = cfg_is_a_zombie(name);
  if (target)
    {
    CHAIN_OUT(head_zombie, target);
    clownix_free(target, __FUNCTION__);
    nb_zombie--;
    }
}

void cfg_add_zombie(int vm_id, char *name)
{
  t_zombie *target = (t_zombie *) clownix_malloc(sizeof(t_zombie),26);
  if (cfg_is_a_zombie_with_vm_id(vm_id))
    KOUT("ERROR %s: object id %d is a zombie already", name, vm_id);
  memset(target, 0, sizeof(t_zombie));
  strncpy(target->name, name, MAX_NAME_LEN-1);
  target->vm_id = vm_id;
  CHAIN_IN(head_zombie, target);
  nb_zombie++;
  if (nb_zombie > MAX_VM-5)
    KOUT("ERROR %d zombies, %d at most", nb_zombie, MAX_VM - 5);
}

int cfg_zombie_qty(void)
{
  return nb_zombie;
}

int cfg_newborn_qty(void)
{
  t_newborn *cur;
  int nb = 0;
  for (cur = head_newborn; cur; cur = cur->next)
    nb += 1;
  return nb;
}

void cfg_add_newborn(char *name)
{
  t_newborn *target = (t_newborn *) clownix_malloc(sizeof(t_newborn),26);
  if (cfg_is_a_newborn(name))
    KOUT("ERROR %s is a newborn already", name);
  memset(target, 0, sizeof(t_newborn));
  strncpy(target->name, name, MAX_NAME_LEN-1);
  CHAIN_IN(head_newborn, target);
}

void cfg_del_newborn(char *name)
{
  t_newborn *target = cfg_is_a_newborn(name);
  if (target)
    {
    CHAIN_OUT(head_newborn, target);
    clownix_free(target, __FUNCTION__);
    }
}

t_newborn *cfg_is_a_newborn(char *name)
{
  t_newborn *cur = head_newborn;
  while (cur && strcmp(cur->name, name))
    cur = cur->next;
  return cur;
}

void cfg_set_host_conf(t_topo_clc *conf)
{
  if (cfg.clc.network[0])
    KOUT("ERROR the host conf is set a second time");
  memcpy(&(cfg.clc), conf, sizeof(t_topo_clc));
}

t_topo_clc *cfg_get_topo_clc(void)
{
  return (&(cfg.clc));
}

int cfg_get_server_port(void)
{
  int result = cfg.clc.server_port;
  if (!result)
    KOUT("ERROR no doors port in the conf");
  return result;
}

int cfg_get_web_port(void)
{
  return cfg.clc.web_port;
}

char *cfg_get_ctrl_doors_sock(void)
{
  static char path[MAX_PATH_LEN];
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, sizeof(path), "%s/%s", cfg_get_root_work(), DOORS_CTRL_SOCK);
  return path;
}

char *cfg_get_root_work(void)
{
  static char path[MAX_PATH_LEN];
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path, sizeof(path), "/var/lib/cloonix/%s", cfg.clc.network);
  return(path);
}

char *cfg_get_work(void)
{
  static char path[MAX_PATH_LEN];
  memset(path, 0, MAX_PATH_LEN);
  strncpy(path, cfg_get_root_work(), MAX_PATH_LEN - 1 - strlen(VM_WORKDIR));
  strcat(path, "/");
  strcat(path, VM_WORKDIR);
  return(path);
}

char *cfg_get_work_vm(int vm_id)
{
  static char path[MAX_PATH_LEN];
  memset(path, 0, MAX_PATH_LEN);
  snprintf(path,MAX_PATH_LEN-1, "%s/vm%d", cfg_get_work(), vm_id);
  return(path);
}

char *cfg_get_bin_dir(void)
{
  if (cfg.clc.bin_dir[0] == 0)
    KOUT("ERROR no binaries directory in the conf");
  return(cfg.clc.bin_dir);
}

char *cfg_get_bulk(void)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "/var/lib/cloonix/bulk");
  return path;
}

char *cfg_get_bulk_host(void)
{
  static char path[MAX_PATH_LEN];
  snprintf(path, sizeof(path), "/var/lib/cloonix/bulk_host");
  return path;
}

char *cfg_get_cloonix_name(void)
{
  return (cfg.clc.network);
}

char *cfg_get_version(void)
{
  return (cfg.clc.version);
}

/* a radio is captured with its air, told as the endp_type of an eth */
static void fill_vwif_endp(int nb, char air[MAX_VWIF][MAX_NAME_LEN], int *endp)
{
  int j;
  for (j = 0; j < MAX_VWIF; j++)
    {
    if ((j < nb) && (air[j][0]))
      endp[j] = wifi_air_snf_on(air[j]) ? endp_type_eths : endp_type_ethv;
    else
      endp[j] = 0;
    }
}

static void fill_topo_cnt(t_topo_cnt *topo_cnt, t_cnt *cnt)
{
  int i;
  memcpy(topo_cnt, &(cnt->cnt), sizeof(t_topo_cnt));
  for (i = 0; (i < topo_cnt->nb_tot_eth) && (i < MAX_ETH_VM); i++)
    topo_cnt->eth_table[i].endp_type = snf_shown(topo_cnt->name, i,
                                         topo_cnt->eth_table[i].endp_type);
  fill_vwif_endp(topo_cnt->nb_tot_nb_vwif, topo_cnt->vwif_air,
                 topo_cnt->vwif_endp_type);
}

static void fill_topo_kvm(t_topo_kvm *kvm, t_vm *vm)
{
  int i;
  memcpy(kvm, &(vm->kvm), sizeof(t_topo_kvm));
  for (i = 0; (i < kvm->nb_tot_eth) && (i < MAX_ETH_VM); i++)
    kvm->eth_table[i].endp_type = snf_shown(kvm->name, i,
                                    kvm->eth_table[i].endp_type);
  fill_vwif_endp(kvm->nb_tot_nb_vwif, kvm->vwif_air, kvm->vwif_endp_type);
}

static void fill_topo_nat(t_topo_nat *topo_nat, t_nat *nat)
{
  strncpy(topo_nat->name, nat->name, MAX_NAME_LEN-1);
  topo_nat->endp_type = snf_shown(nat->name, 0, nat->endp_type);
}

static void fill_topo_a2b(t_topo_a2b *topo_a2b, t_a2b *a2b)
{
  strncpy(topo_a2b->name, a2b->name, MAX_NAME_LEN-1);
  topo_a2b->endp_type0 = snf_shown(a2b->name, 0, a2b->side[0].endp_type);
  topo_a2b->endp_type1 = snf_shown(a2b->name, 1, a2b->side[1].endp_type);
}

static void fill_topo_sat(t_topo_sat *topo_sat, t_a2b *sat)
{
  int i;
  strncpy(topo_sat->name, sat->name, MAX_NAME_LEN-1);
  topo_sat->gw = sat->sat->gw;
  topo_sat->st = sat->sat->st;
  for (i = 0; i < sat->nb_side; i++)
    topo_sat->endp_type[i] = snf_shown(sat->name, i,
                                           sat->side[i].endp_type);
  topo_sat->sky = sat->sat->sky.on;
}

static void fill_topo_lte(t_topo_lte *topo_lte, t_a2b *lte)
{
  int i;
  strncpy(topo_lte->name, lte->name, MAX_NAME_LEN-1);
  topo_lte->enb = lte->lte->enb;
  topo_lte->pdn = lte->lte->pdn;
  topo_lte->ue = lte->lte->ue;
  for (i = 0; i < lte->nb_side; i++)
    topo_lte->endp_type[i] = snf_shown(lte->name, i,
                                           lte->side[i].endp_type);
  topo_lte->sky = lte->lte->sky.on;
  topo_lte->nr = lte->lte->nr;
  topo_lte->gnb = lte->lte->gnb;
}

static void fill_topo_c2c(t_topo_c2c *topo_c2c, t_c2c *c2c)
{
  memcpy(topo_c2c, &(c2c->topo), sizeof(t_topo_c2c));
  topo_c2c->endp_type = snf_shown(c2c->topo.name, 0, c2c->topo.endp_type);
}

static void fill_topo_tap(t_topo_tap *topo_tap, t_tap *tap)
{
  strncpy(topo_tap->name, tap->name, MAX_NAME_LEN-1);
  topo_tap->endp_type = snf_shown(tap->name, 0, tap->endp_type);
}

static void fill_topo_phy(t_topo_phy *topo_phy, t_phy *phy)
{
  strncpy(topo_phy->name, phy->leg.vhost, MAX_NAME_LEN-1);
  topo_phy->endp_type = snf_shown(phy->leg.vhost, 0, phy->endp_type);
}

static void fill_topo_bt(t_topo_bt *topo_bt, t_a2b *bt)
{
  strncpy(topo_bt->name, bt->name, MAX_NAME_LEN-1);
  topo_bt->sky = bt->bt->sky.on;
  map_bt_kvms(bt->name, topo_bt->kvms, sizeof(topo_bt->kvms));
}

static void *room(int nb, int size)
{
  void *ptr = NULL;
  if (nb)
    {
    ptr = clownix_malloc(nb * size, 3);
    memset(ptr, 0, nb * size);
    }
  return ptr;
}

/* Endpoint collector: each object module pushes its cabled endpoints here */
/* through cfg_topo_endp_push, cfg_produce_topo_info then takes the array. */
static t_topo_endp *g_endp;
static int g_nb_endp;
static int g_max_endp;

void cfg_topo_endp_push(char *name, int num, int type, char *lan)
{
  t_topo_endp *e, *grown;
  int len = sizeof(t_lan_group_item);
  if (g_nb_endp == g_max_endp)
    {
    g_max_endp = 2 * g_max_endp + 64;
    grown = (t_topo_endp *)clownix_malloc(g_max_endp*sizeof(t_topo_endp), 8);
    memset(grown, 0, g_max_endp * sizeof(t_topo_endp));
    if (g_endp)
      {
      memcpy(grown, g_endp, g_nb_endp * sizeof(t_topo_endp));
      clownix_free(g_endp, __FUNCTION__);
      }
    g_endp = grown;
    }
  e = &(g_endp[g_nb_endp]);
  memset(e, 0, sizeof(t_topo_endp));
  e->lan.lan = (t_lan_group_item *) clownix_malloc(len, 30);
  memset(e->lan.lan, 0, len);
  strncpy(e->name, name, MAX_NAME_LEN-1);
  e->num = num;
  e->type = type;
  if (strlen(lan))
    {
    strncpy(e->lan.lan[0].lan, lan, MAX_NAME_LEN-1);
    e->lan.nb_lan = 1;
    }
  g_nb_endp += 1;
}

/* The lan.lan of each entry moves with the entry, only the array is freed. */
static int collect_topo_endp(t_topo_endp **endp)
{
  int nb;
  g_nb_endp = 0;
  kvm_topo_endp_push();
  cnt_topo_endp_push();
  tap_topo_endp_push();
  phy_topo_endp_push();
  nat_topo_endp_push();
  a2b_topo_endp_push();
  c2c_topo_endp_push();
  nb = g_nb_endp;
  *endp = NULL;
  if (nb)
    {
    *endp = (t_topo_endp *)clownix_malloc(nb * sizeof(t_topo_endp), 3);
    memcpy(*endp, g_endp, nb * sizeof(t_topo_endp));
    }
  return nb;
}

t_topo_info *cfg_produce_topo_info(void)
{
  int i, j, nb_tap, nb_phy, nb_c2c, nb_nat, nb, nb_vm, nb_cnt;
  int nb_a2b = 0, nb_sat = 0, nb_lte = 0, nb_bt = 0, k, b;
  t_vm  *vm  = cfg_get_first_vm(&nb_vm);
  t_cnt *cnt = cnt_get_first_cnt(&nb_cnt);
  t_topo_info_phy *info_phy;
  t_topo_endp *endp;
  int nb_endp = collect_topo_endp(&endp);
  t_nat *nat = nat_get_first(&nb_nat);
  t_a2b *a2b, *first = a2b_get_first(&nb);
  t_c2c *c2c = c2c_get_first(&nb_c2c);
  t_tap *tap = tap_get_first(&nb_tap);
  t_phy *phy = phy_get_first(&nb_phy);
  int nb_info_phy = suid_power_get_topo_info_phy(&info_phy);
  t_topo_info *topo;
  /* the helper records: the a2bs, the sats, the ltes, the bts */
  for (a2b = first; a2b; a2b = a2b->next)
    {
    if (a2b->sat)
      nb_sat += 1;
    else if (a2b->lte)
      nb_lte += 1;
    else if (a2b->bt)
      nb_bt += 1;
    else
      nb_a2b += 1;
    }
  topo = (t_topo_info *) room(1, sizeof(t_topo_info));
  topo->nb_cnt = nb_cnt;
  topo->nb_kvm = nb_vm;
  topo->nb_nat = nb_nat;
  topo->nb_a2b = nb_a2b;
  topo->nb_sat = nb_sat;
  topo->nb_lte = nb_lte;
  topo->nb_bt = nb_bt;
  topo->nb_c2c = nb_c2c;
  topo->nb_tap = nb_tap;
  topo->nb_phy = nb_phy;
  topo->nb_endp = nb_endp;
  topo->nb_info_phy = nb_info_phy;
  topo->cnt = room(topo->nb_cnt, sizeof(t_topo_cnt));
  topo->kvm = room(topo->nb_kvm, sizeof(t_topo_kvm));
  topo->nat = room(topo->nb_nat, sizeof(t_topo_nat));
  topo->a2b = room(topo->nb_a2b, sizeof(t_topo_a2b));
  topo->sat = room(topo->nb_sat, sizeof(t_topo_sat));
  topo->lte = room(topo->nb_lte, sizeof(t_topo_lte));
  topo->bt = room(topo->nb_bt, sizeof(t_topo_bt));
  topo->c2c = room(topo->nb_c2c, sizeof(t_topo_c2c));
  topo->tap = room(topo->nb_tap, sizeof(t_topo_tap));
  topo->phy = room(topo->nb_phy, sizeof(t_topo_phy));
  topo->info_phy = room(topo->nb_info_phy, sizeof(t_topo_info_phy));
  topo->endp = endp;
  memcpy(&(topo->clc), &(cfg.clc), sizeof(t_topo_clc));

  topo->conf_rank = get_conf_rank();

  for (i = 0; cnt; cnt = cnt->next)
    fill_topo_cnt(&(topo->cnt[i++]), cnt);

  for (i = 0; vm; vm = vm->next)
    fill_topo_kvm(&(topo->kvm[i++]), vm);

  for (i = 0; nat; nat = nat->next)
    fill_topo_nat(&(topo->nat[i++]), nat);

  for (a2b = first, i = 0, j = 0, k = 0, b = 0; a2b; a2b = a2b->next)
    {
    if (a2b->sat)
      fill_topo_sat(&(topo->sat[j++]), a2b);
    else if (a2b->lte)
      fill_topo_lte(&(topo->lte[k++]), a2b);
    else if (a2b->bt)
      fill_topo_bt(&(topo->bt[b++]), a2b);
    else
      fill_topo_a2b(&(topo->a2b[i++]), a2b);
    }

  for (i = 0; c2c; c2c = c2c->next)
    fill_topo_c2c(&(topo->c2c[i++]), c2c);

  for (i = 0; tap; tap = tap->next)
    fill_topo_tap(&(topo->tap[i++]), tap);

  for (i = 0; phy; phy = phy->next)
    fill_topo_phy(&(topo->phy[i++]), phy);

  if (nb_info_phy)
    memcpy(topo->info_phy, info_phy, nb_info_phy * sizeof(t_topo_info_phy));

  return topo;
}

int cfg_get_vm_locked(t_vm *vm)
{
  return (vm->locked_vm);
}

void cfg_set_vm_locked(t_vm *vm)
{
  vm->locked_vm = 1;
}

void cfg_reset_vm_locked(t_vm *vm)
{
  vm->locked_vm = 0;
}

/* A change is told to the canvas at once, those that follow it together. */
#define TOPO_FIRST_CS 5
#define TOPO_NEXT_MS 500
static long long g_topo_sent_ms;

static void timer_send_topo_info(void *data)
{
  layout_forget_absent();
  event_subscriber_send(sub_evt_topo, cfg_produce_topo_info());
  g_hysteresis_send_topo_info = 0;
  g_topo_sent_ms = stall_now_ms();
}

void cfg_hysteresis_send_topo_info(void)
{
  long long wait_ms;
  if (g_hysteresis_send_topo_info == 0)
    {
    g_hysteresis_send_topo_info = 1;
    wait_ms = g_topo_sent_ms + TOPO_NEXT_MS - stall_now_ms();
    clownix_timeout_add((wait_ms > TOPO_FIRST_CS * 10) ?
                        (int) (wait_ms / 10) : TOPO_FIRST_CS,
                        timer_send_topo_info, NULL, NULL, NULL);
    }
}

void cfg_send_vm_evt_cloonix_ga_ping_ok(char *name)
{
  t_small_evt vm_evt;
  memset(&vm_evt, 0, sizeof(vm_evt));
  strncpy(vm_evt.name, name, MAX_NAME_LEN-1);
  vm_evt.evt = vm_evt_cloonix_ga_ping_ok;
  event_subscriber_send(topo_small_event, (void *) &vm_evt);
}

void cfg_send_vm_evt_cloonix_ga_ping_ko(char *name)
{
  t_small_evt vm_evt;
  memset(&vm_evt, 0, sizeof(vm_evt));
  strncpy(vm_evt.name, name, MAX_NAME_LEN-1);
  vm_evt.evt = vm_evt_cloonix_ga_ping_ko;
  event_subscriber_send(topo_small_event, (void *) &vm_evt);
}

void cfg_send_vm_evt_order_conn_ok(char *name)
{
  t_small_evt vm_evt;
  memset(&vm_evt, 0, sizeof(t_small_evt));
  strncpy(vm_evt.name, name, MAX_NAME_LEN-1);
  vm_evt.evt = vm_evt_order_conn_ok;
  event_subscriber_send(topo_small_event, (void *) &vm_evt);
}

void cfg_init(void)
{
  int i;
  memset(&cfg, 0, sizeof(t_cfg));
  for (i=0; i<MAX_VM; i++)
    vm_id_tab[i] = 0;
  head_zombie = NULL;
  nb_zombie = 0;
  glob_vm_id = 1;;
  g_hysteresis_send_topo_info = 0;
}

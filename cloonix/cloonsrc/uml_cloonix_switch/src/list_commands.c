/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <asm/types.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <string.h>
#include <ctype.h>
#include "io_clownix.h"
#include "commun_daemon.h"
#include "rpc_clownix.h"
#include "cfg_store.h"
#include "lan_to_name.h"
#include "cnt.h"
#include "targz.h"
#include "kvm.h"
#include "c2c.h"
#include "a2b.h"
#include "map.h"
#include "sat.h"
#include "lte.h"
#include "bt.h"
#include "tap.h"
#include "phy.h"
#include "nat.h"
#include "layout_store.h"
#include "wifi_air.h"
#include "c2c_chainlan.h"
#include "snf.h"
#include "utils_cmd_line_maker.h"
#include "pid_clone.h"

#define MAX_LIST_AIRS 32

static int can_increment_index(int val)
{
  int result = 1;
  if (val >= MAX_LIST_COMMANDS_QTY)
    {
    KERR("ERROR dump commands: too many commands, the list is cut");
    result = 0;
    }
  return result;
}

static int cmd_append(t_list_commands *list, int len, char *format, ...)
{
  int written, room = MAX_LIST_COMMANDS_LEN - len;
  va_list ap;
  if (room <= 1)
    return len;
  va_start(ap, format);
  written = vsnprintf(list->cmd + len, room, format, ap);
  va_end(ap);
  if ((written < 0) || (written >= room))
    {
    KERR("WARNING dump commands: a line over %d chars is cut: %.60s...",
         MAX_LIST_COMMANDS_LEN - 1, list->cmd);
    return MAX_LIST_COMMANDS_LEN - 1;
    }
  return len + written;
}

/* one more line for this net, the index after it */
__attribute__((format(printf, 3, 4)))
static int line_add(int idx, t_list_commands *hlist, char *format, ...)
{
  char txt[MAX_LIST_COMMANDS_LEN];
  va_list ap;
  if (!can_increment_index(idx))
    return idx;
  va_start(ap, format);
  vsnprintf(txt, sizeof(txt), format, ap);
  va_end(ap);
  cmd_append(&(hlist[idx]), 0, "cloonix cli %s %s", cfg_get_cloonix_name(),
             txt);
  return idx + 1;
}

/* <key>=<val>, quoted when a shell would read val otherwise */
static int val_append(t_list_commands *list, int len, char *key, char *val)
{
  char word[MAX_LIST_COMMANDS_LEN];
  int i;
  for (i = 0; val[i] && (isalnum((unsigned char) val[i]) ||
                         strchr("_=:/.,+-", val[i])); i++);
  if ((!val[i]) || (utils_shell_quote(word, sizeof(word), val) < 0))
    return cmd_append(list, len, " %s=%s", key, val);
  return cmd_append(list, len, " %s=%s", key, word);
}

/* the macs the user chose */
static int macs_append(t_list_commands *list, int len, int nb_eth,
                       t_eth_table *eth)
{
  int i;
  unsigned char *mc;
  for (i = 0; i < nb_eth; i++)
    {
    mc = eth[i].mac_addr;
    if (eth[i].randmac == 0)
      len = cmd_append(list, len,
                       " mac_addr=eth%d:%02x:%02x:%02x:%02x:%02x:%02x", i,
                       mc[0], mc[1], mc[2], mc[3], mc[4], mc[5]);
    }
  return len;
}

static int snf_line(int idx, t_list_commands *hlist, char *name, char *itf)
{
  return line_add(idx, hlist, "cnf %s%s sniff=on", name, itf);
}

/* the items of one interface, and the two sides of an a2b */
static int snf_items(int result, t_list_commands *hlist)
{
  int i, nb;
  t_tap *tap = tap_get_first(&nb);
  t_phy *phy = phy_get_first(&nb);
  t_nat *nat = nat_get_first(&nb);
  t_c2c *c2c = c2c_get_first(&nb);
  t_a2b *a2b = a2b_get_first(&nb);
  for (; tap; tap = tap->next)
    if (snf_sniffed(tap->endp_type))
      result = snf_line(result, hlist, tap->name, "");
  for (; phy; phy = phy->next)
    if (snf_sniffed(phy->endp_type))
      result = snf_line(result, hlist, phy->leg.vhost, "");
  for (; nat; nat = nat->next)
    if (snf_sniffed(nat->endp_type))
      result = snf_line(result, hlist, nat->name, "");
  for (; c2c; c2c = c2c->next)
    if (snf_sniffed(c2c->topo.endp_type))
      result = snf_line(result, hlist, c2c->name, "");
  char word[MAX_NAME_LEN];
  for (; a2b; a2b = a2b->next)
    {
    for (i = 0; i < a2b->nb_side; i++)
      if (snf_sniffed(a2b->side[i].endp_type))
        {
        snprintf(word, MAX_NAME_LEN-1, " %s",
                 a2b_side_word(a2b->name, i));
        result = snf_line(result, hlist, a2b->name, word);
        }
    /* the sky of a sat, the air of an lte, an nr or a bt, the item */
    if ((a2b->sat && a2b->sat->sky.want) || (a2b->lte && a2b->lte->sky.want) ||
        (a2b->bt && a2b->bt->sky.want))
      result = snf_line(result, hlist, a2b->name, "");
    }
  return result;
}

/* the eths made capturable, and the airs captured */
static int build_snf_cmd(int offset, t_list_commands *hlist)
{
  char airs[MAX_LIST_AIRS][MAX_NAME_LEN];
  char itf[MAX_NAME_LEN];
  int i, nb, result = offset;
  t_vm *vm = cfg_get_first_vm(&nb);
  t_cnt *cnt = cnt_get_first_cnt(&nb);
  for (; vm; vm = vm->next)
    for (i = 0; i < vm->kvm.nb_tot_eth; i++)
      if (vm->kvm.eth_table[i].endp_type == endp_type_eths)
        {
        snprintf(itf, MAX_NAME_LEN, " eth%d", i);
        result = snf_line(result, hlist, vm->kvm.name, itf);
        }
  for (; cnt; cnt = cnt->next)
    for (i = 0; i < cnt->cnt.nb_tot_eth; i++)
      if (cnt->cnt.eth_table[i].endp_type == endp_type_eths)
        {
        snprintf(itf, MAX_NAME_LEN, " eth%d", i);
        result = snf_line(result, hlist, cnt->cnt.name, itf);
        }
  result = snf_items(result, hlist);
  nb = wifi_air_snf_names(airs, MAX_LIST_AIRS);
  for (i = 0; i < nb; i++)
    result = snf_line(result, hlist, airs[i], "");
  return result;
}

static int build_add_vm_cmd(int offset, t_list_commands *hlist, 
                            t_topo_kvm *kvm)
{
  int len = 0;
  int result = offset;
  t_list_commands *list = &(hlist[offset]);
  if (can_increment_index(result))
    {
    len = cmd_append(list, len,
           "cloonix cli %s add kvm %s ram=%d cpu=%d eth=%d",
            cfg_get_cloonix_name(), kvm->name, kvm->mem, kvm->cpu,
            kvm->nb_tot_eth);
    len = cmd_append(list, len, " %s", kvm->rootfs_input);
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_PERSISTENT)
      len = cmd_append(list, len, " --persistent");
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_NO_QEMU_GA)
      len = cmd_append(list, len, " --no_qemu_ga");
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_NO_REBOOT)
      len = cmd_append(list, len, " --no_reboot");
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_ADDED_CDROM)
      len = cmd_append(list, len, " added_cdrom=%s",
                                         kvm->added_cdrom);
    if (kvm->vm_config_flags & VM_CONFIG_FLAG_ADDED_DISK)
      len = cmd_append(list, len, " added_disk=%s",
                                         kvm->added_disk);
    if (kvm->nb_tot_nb_vwif)
      len = cmd_append(list, len, " wlan=%d", kvm->nb_tot_nb_vwif);
    macs_append(list, len, kvm->nb_tot_eth, kvm->eth_table);
    result += 1;
    }
  return result;
}

static int build_add_cnt_cmd(int offset, t_list_commands *hlist,
                             t_topo_cnt *cnt)
{
  int len = 0;
  int result = offset;
  t_list_commands *list = &(hlist[offset]);
  if (can_increment_index(result))
    {
    len = cmd_append(list, len, "cloonix cli %s add cnt %s eth=%d %.*s",
                     cfg_get_cloonix_name(), cnt->name, cnt->nb_tot_eth,
                     targz_name_len(cnt->image), cnt->image);
    if (cnt->is_persistent)
      len = cmd_append(list, len, " --persistent");
    if (strlen(cnt->startup_env))
      len = val_append(list, len, "startup_env", cnt->startup_env);
    if (strlen(cnt->vmount))
      len = val_append(list, len, "vmount", cnt->vmount);
    if (cnt->nb_tot_nb_vwif)
      len = cmd_append(list, len, " wlan=%d", cnt->nb_tot_nb_vwif);
    macs_append(list, len, cnt->nb_tot_eth, cnt->eth_table);
    result += 1;
    }
  return result;
}

/* ports as the nat keeps them, tcp:8080:80,udp:127.0.0.1:53:53, or none */
static int build_add_nat_cmd(int offset, t_list_commands *hlist,
                             t_nat *nat)
{
  char ports[NAT_PORTS_LEN], proto[MAX_NAME_LEN], addr[MAX_NAME_LEN];
  char *tok, *save = NULL;
  int host, guest, len = 0, result = offset;
  t_list_commands *list = &(hlist[offset]);
  if (can_increment_index(result))
    {
    len = cmd_append(list, len, "cloonix cli %s add nat %s",
                     cfg_get_cloonix_name(), nat->name);
    snprintf(ports, NAT_PORTS_LEN, "%s", nat->ports);
    for (tok = strtok_r(ports, ",", &save); tok;
         tok = strtok_r(NULL, ",", &save))
      {
      if (!strcmp(tok, "none"))
        continue;
      if (nat_publish_parse(tok, proto, addr, &host, &guest))
        KERR("ERROR nat %s: %s is no port dump commands can say",
             nat->name, tok);
      else
        len = cmd_append(list, len, " publish=%s%s%d:%d%s", addr,
                         addr[0] ? ":" : "", host, guest,
                         strcmp(proto, "udp") ? "" : "/udp");
      }
    result += 1;
    }
  return result;
}

/* the cables cut, cnf <name> eth<i> link=down */
static int link_lines(int result, t_list_commands *hlist, char *name,
                      int nb_eth, t_eth_table *eth)
{
  int i;
  for (i = 0; i < nb_eth; i++)
    if (eth[i].link_down)
      result = line_add(result, hlist, "cnf %s eth%d link=down", name, i);
  return result;
}

/* the settings of the objects: a2b, sat, lte, cnt caps, stp,
   mac_mangle, the cables cut */
static int build_cnf_cmd(int result, t_list_commands *hlist)
{
  char lans[MAX_LIST_AIRS][MAX_NAME_LEN];
  char *dir_word[2] = { "A2B", "B2A" };
  uint8_t m[6];
  int i, d, nb;
  t_a2b *a2b = a2b_get_first(&nb);
  t_cnt *cnt = cnt_get_first_cnt(&nb);
  t_c2c *c2c = c2c_get_first(&nb);
  t_vm *vm = cfg_get_first_vm(&nb);
  t_cnt *cut;
  t_item_set *set;
  for (; vm; vm = vm->next)
    result = link_lines(result, hlist, vm->kvm.name, vm->kvm.nb_tot_eth,
                        vm->kvm.eth_table);
  for (cut = cnt; cut; cut = cut->next)
    result = link_lines(result, hlist, cut->cnt.name, cut->cnt.nb_tot_eth,
                        cut->cnt.eth_table);
  for (; a2b; a2b = a2b->next)
    {
    set = a2b->sat ? a2b->sat->set : (a2b->lte ? a2b->lte->set :
                                      (a2b->bt ? a2b->bt->set : NULL));
    for (i = 0; (i < ITEM_NB_SET) && set; i++)
      if (set[i].key[0])
        result = line_add(result, hlist, "cnf %s%s%s %s=%s", a2b->name,
                          set[i].iface[0] ? " " : "", set[i].iface,
                          set[i].key, set[i].val);
    for (d = 0; (d < 2) && (!set); d++)
      {
      /* a 0 is shown for qsize and bsize only, 0 being no setting for
         the others */
      for (i = 0; i < A2B_NB_CNF; i++)
        if ((a2b->cnf_set[d][i]) &&
            (a2b->cnf_val[d][i] || (i == 5) || (i == 6)))
          result = line_add(result, hlist, "cnf %s %s %s=%d", a2b->name,
                            dir_word[d], a2b_cnf_word(i), a2b->cnf_val[d][i]);
      if (a2b->cnf_repsrc[d][0])
        result = line_add(result, hlist, "cnf %s %s replace_ipsrc %s",
                          a2b->name, dir_word[d], a2b->cnf_repsrc[d]);
      if (a2b->cnf_repdst[d][0])
        result = line_add(result, hlist, "cnf %s %s replace_ipdst %s",
                          a2b->name, dir_word[d], a2b->cnf_repdst[d]);
      if (a2b->profile[d][0])
        result = line_add(result, hlist, "cnf %s %s profile=%s", a2b->name,
                          dir_word[d], a2b->profile[d]);
      }
    }
  for (; cnt; cnt = cnt->next)
    if (cnt->lim_cpu || cnt->lim_ram)
      result = line_add(result, hlist, "cnf %s cpu=%d ram=%d", cnt->cnt.name,
                        cnt->lim_cpu, cnt->lim_ram);
  nb = lan_stp_names(lans, MAX_LIST_AIRS);
  for (i = 0; i < nb; i++)
    result = line_add(result, hlist, "cnf %s stp=on", lans[i]);
  for (; c2c; c2c = c2c->next)
    if (c2c_chainlan_mac_mangle(c2c->name, m))
      result = line_add(result, hlist, "cnf %s "
                        "mac_mangle=%02X:%02X:%02X:%02X:%02X:%02X", c2c->name,
                        m[0], m[1], m[2], m[3], m[4], m[5]);
  return result;
}

/* the far side of a c2c is made by its master: a comment there */
static int build_add_c2c_cmd(int offset, t_list_commands *hlist,
                             char *name, char *dist_cloon, int master)
{
  if (master)
    return line_add(offset, hlist, "add c2c %s %s", name, dist_cloon);
  if (!can_increment_index(offset))
    return offset;
  cmd_append(&(hlist[offset]), 0, "# cloonix cli %s add c2c %s %s", dist_cloon,
             name, cfg_get_cloonix_name());
  return offset + 1;
}

/* One "plug" line per cabled endpoint; returns the next free index. */
static int add_lan_line(int idx, t_list_commands *hlist,
                        char *name, int num, char *lan)
{
  return line_add(idx, hlist, "plug %s%s %s", name, wifi_air_iface(name, num),
                  lan);
}

/* a radio off the default air of its kind: on another one, or on none */
static int radio_lines(int idx, t_list_commands *hlist, char *name,
                       int nb_eth, int nb_vwif,
                       char airs[MAX_VWIF][MAX_NAME_LEN], char *dflt)
{
  int i;
  for (i = 0; (i < nb_vwif) && (i < MAX_VWIF); i++)
    {
    if ((airs[i][0]) && strcmp(airs[i], dflt))
      idx = add_lan_line(idx, hlist, name, nb_eth + i, airs[i]);
    else if (!airs[i][0])
      idx = line_add(idx, hlist, "unplug %s wlan%d %s", name, i, dflt);
    }
  return idx;
}

static int build_add_lan_kvm_cmd(int offset, t_list_commands *hlist)
{
  t_ethv_cnx *cur = get_first_head_ethv();
  int nb, result = offset;
  t_vm *vm = cfg_get_first_vm(&nb);
  for (; cur; cur = cur->next)
    if (cur->leg.lan[0])
      result = add_lan_line(result, hlist, cur->name, cur->num, cur->leg.lan);
  while (vm)
    {
    result = radio_lines(result, hlist, vm->kvm.name, vm->kvm.nb_tot_eth,
                         vm->kvm.nb_tot_nb_vwif, vm->kvm.vwif_air,
                         KVMWIFI_LAN);
    vm = vm->next;
    }
  return result;
}

static int build_add_lan_cnt_cmd(int offset, t_list_commands *hlist)
{
  int i, nb;
  t_cnt *cur = cnt_get_first_cnt(&nb);
  int result = offset;
  while(cur)
    {
    for (i=0; i<cur->cnt.nb_tot_eth; i++)
      if (cur->leg[i].lan[0])
        result = add_lan_line(result, hlist, cur->cnt.name, i, cur->leg[i].lan);
    result = radio_lines(result, hlist, cur->cnt.name, cur->cnt.nb_tot_eth,
                         cur->cnt.nb_tot_nb_vwif, cur->cnt.vwif_air,
                         CNTWIFI_LAN);
    cur = cur->next;
    }
  return result;
}

/* tap, phy and nat: one lan per item, at num 0. The phy item is
   <interface>_<n>, the plug names the interface (vhost). */
static int build_add_lan_simple_cmd(int offset, t_list_commands *hlist)
{
  int nb, result = offset;
  t_tap *tap = tap_get_first(&nb);
  t_phy *phy = phy_get_first(&nb);
  t_nat *nat = nat_get_first(&nb);
  for (; tap; tap = tap->next)
    if (tap->leg.lan[0])
      result = add_lan_line(result, hlist, tap->name, 0, tap->leg.lan);
  for (; phy; phy = phy->next)
    if (phy->leg.lan[0])
      result = add_lan_line(result, hlist, phy->leg.vhost, 0, phy->leg.lan);
  for (; nat; nat = nat->next)
    if (nat->leg.lan[0])
      result = add_lan_line(result, hlist, nat->name, 0, nat->leg.lan);
  return result;
}

/* The lan asked, not the one attached yet: the attachment follows it on a
   heartbeat, and a peer not connected has none. */
static int build_add_lan_c2c_cmd(int offset, t_list_commands *hlist)
{
  int nb;
  char lan[MAX_NAME_LEN];
  t_c2c *cur = c2c_get_first(&nb);
  int result = offset;
  while(cur)
    {
    if (shadown_lan_exists(cur->name, 0, lan))
      result = add_lan_line(result, hlist, cur->name, 0, lan);
    cur = cur->next;
    }
  return result;
}

static int build_add_lan_a2b_cmd(int offset, t_list_commands *hlist)
{
  int i, nb;
  t_a2b *cur = a2b_get_first(&nb);
  int result = offset;
  while(cur)
    {
    for (i=0; i<cur->nb_side; i++)
      if (cur->side[i].leg.lan[0])
        result = add_lan_line(result, hlist, cur->name, i,
                              cur->side[i].leg.lan);
    cur = cur->next;
    }
  return result;
}

static int build_layout_cmd(int offset, t_list_commands *hlist)
{
  int i, num, nb, result = offset;
  t_layout *cur = layout_get_first(&nb);
  t_list_commands *list;
  for (i=0; i<nb; i++)
    {
    if (cur[i].has_pos)
      result = line_add(result, hlist, "cnf %s x=%d y=%d", cur[i].name,
                        cur[i].x, cur[i].y);
    for (num=0; num<MAX_ETH_VM; num++)
      if (cur[i].eth_set & (1U << num))
        result = line_add(result, hlist, "cnf %s%s angle=%d", cur[i].name,
                          wifi_air_iface(cur[i].name, num),
                          (int) cur[i].eth_deg[num]);
    if (cur[i].note[0] && can_increment_index(result))
      {
      list = &(hlist[result]);
      val_append(list, cmd_append(list, 0, "cloonix cli %s cnf %s",
                                  cfg_get_cloonix_name(), cur[i].name),
                 "note", cur[i].note);
      result += 1;
      }
    }
  return result;
}

/* the places on the map and the settings of the airs */
#define MAX_MAP_COMMANDS 512
static int build_map_cmd(int result, t_list_commands *hlist)
{
  static char lines[MAX_MAP_COMMANDS][MAX_PATH_LEN];
  int i, nb = map_commands(lines, MAX_MAP_COMMANDS);
  for (i = 0; i < nb; i++)
    if (can_increment_index(result))
      {
      cmd_append(&(hlist[result]), 0, "%s", lines[i]);
      result += 1;
      }
  return result;
}

static int build_add_a2b_cmd(int result, t_list_commands *hlist, t_a2b *a2b)
{
  t_lte *lte = a2b->lte;
  if (a2b->sat)
    return line_add(result, hlist, "add sat %s gateways=%d terminals=%d",
                    a2b->name, a2b->sat->gw, a2b->sat->st);
  if (a2b->bt)
    return line_add(result, hlist, "add bt %s", a2b->name);
  if (!lte)
    return line_add(result, hlist, "add a2b %s", a2b->name);
  if (lte->nr)
    return line_add(result, hlist, "add nr %s gnbs=%d dns=%d ues=%d",
                    a2b->name, lte->enb, lte->pdn, lte->ue);
  if (lte->gnb)
    return line_add(result, hlist, "add lte %s enbs=%d gnbs=%d pdns=%d "
                    "ues=%d", a2b->name, lte->enb, lte->gnb, lte->pdn, lte->ue);
  return line_add(result, hlist, "add lte %s enbs=%d pdns=%d ues=%d",
                  a2b->name, lte->enb, lte->pdn, lte->ue);
}

int produce_list_commands(t_list_commands *hlist)
{
  int nb, result = 0;
  t_vm  *vm  = cfg_get_first_vm(&nb);
  t_cnt *cnt = cnt_get_first_cnt(&nb);
  t_nat *nat = nat_get_first(&nb);
  t_a2b *a2b = a2b_get_first(&nb);
  t_c2c *c2c = c2c_get_first(&nb);
  t_tap *tap = tap_get_first(&nb);
  t_phy *phy = phy_get_first(&nb);

  for (; vm; vm = vm->next)
    result = build_add_vm_cmd(result, hlist, &(vm->kvm));
  for (; cnt; cnt = cnt->next)
    result = build_add_cnt_cmd(result, hlist, &(cnt->cnt));
  for (; tap; tap = tap->next)
    result = line_add(result, hlist, "add tap %s", tap->name);
  for (; phy; phy = phy->next)
    result = line_add(result, hlist, "add phy %s%s", phy->name,
                      phy->num_macvlan ? " --macvlan" : "");
  for (; nat; nat = nat->next)
    result = build_add_nat_cmd(result, hlist, nat);
  for (; a2b; a2b = a2b->next)
    result = build_add_a2b_cmd(result, hlist, a2b);
  for (; c2c; c2c = c2c->next)
    result = build_add_c2c_cmd(result, hlist, c2c->topo.name,
                               c2c->topo.dist_cloon,
                               c2c->topo.local_is_master);
  result = build_add_lan_kvm_cmd(result, hlist);
  result = build_add_lan_cnt_cmd(result, hlist);
  result = build_add_lan_simple_cmd(result, hlist);
  result = build_add_lan_a2b_cmd(result, hlist);
  result = build_add_lan_c2c_cmd(result, hlist);
  result = build_snf_cmd(result, hlist);
  result = build_cnf_cmd(result, hlist);
  result = build_map_cmd(result, hlist);
  return build_layout_cmd(result, hlist);
}

/* the net before a del all or a stop, as dump last gives it. Its file, beside
   the work dir which goes, is written by a clone: a rename waits seconds for
   a busy disk, the loop does not. */
static char *g_last;
static int g_last_pid, g_last_newer;

static int last_write(void *data)
{
  char path[MAX_PATH_LEN], part[MAX_PATH_LEN];
  FILE *fp = NULL;
  int fd;
  (void) data;
  snprintf(path, MAX_PATH_LEN, "%s.last", cfg_get_root_work());
  snprintf(part, MAX_PATH_LEN, "%s.last_part", cfg_get_root_work());
  unlink(part);
  fd = open(part, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd >= 0)
    fp = fdopen(fd, "w");
  /* the old one out first: a rename over it waits for the new one's data */
  if ((!fp) || (fputs(g_last, fp) < 0) || fclose(fp) ||
      (unlink(path) && (errno != ENOENT)) || rename(part, path))
    {
    KERR("WARNING %s not written, after the next start dump last is an older "
         "net: %s", path, strerror(errno));
    /* left, it would stop the next user of that net */
    unlink(part);
    }
  return 0;
}

static void last_clone(void);
static void last_written(void *data, int status, char *name)
{
  (void) data;
  (void) status;
  (void) name;
  g_last_pid = 0;
  if (g_last_newer)
    last_clone();
}

static void last_clone(void)
{
  g_last_newer = (g_last_pid != 0);
  if (!g_last_newer)
    g_last_pid = pid_clone_launch(last_write, last_written, NULL, NULL,
                                  "dump_last");
}

/* 0 for an empty net, which does not take the place of the one before */
static int last_text(void)
{
  t_list_commands *list = utils_lines_alloc();
  int i, qty = produce_list_commands(list);
  time_t now = time(NULL);
  char when[32];
  size_t size;
  FILE *fp = NULL;
  if (qty && strstr(list[0].cmd, " add "))
    {
    free(g_last);
    fp = open_memstream(&g_last, &size);
    if (!fp)
      KOUT("ERROR no memory for dump last");
    fprintf(fp, "# %s on %s", cfg_get_cloonix_name(), ctime_r(&now, when));
    for (i = 0; i < qty; i++)
      fprintf(fp, "%s\n", list[i].cmd);
    fclose(fp);
    }
  free(list);
  return (fp != NULL);
}

void last_commands_keep(void)
{
  if (last_text())
    last_clone();
}

/* the server goes: written at once, that of a del all under way too */
void last_commands_stop(int del_all)
{
  int fresh = (!del_all) && last_text();
  g_last_newer = 0;
  if (g_last_pid)
    pid_clone_kill_single(g_last_pid);
  if (fresh || g_last_pid)
    last_write(NULL);
}

/* dump last: its lines, -1 in status when there are none. After a start they
   are in the file; the directory is open to every user: a file of another one
   is not read, sh would run it */
int last_commands_read(t_list_commands *list, int *status)
{
  char path[MAX_PATH_LEN], line[MAX_LIST_COMMANDS_LEN + 1];
  struct stat st;
  int fd, qty = 0;
  FILE *fp;
  snprintf(path, MAX_PATH_LEN, "%s.last", cfg_get_root_work());
  fd = g_last ? -1 : open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (g_last)
    fp = fmemopen(g_last, strlen(g_last), "r");
  else
    fp = (fd >= 0) ? fdopen(fd, "r") : NULL;
  if ((!fp) || ((!g_last) && (fstat(fd, &st) || (st.st_uid != getuid()))))
    {
    *status = -1;
    KERR("WARNING dump last refused: %s: %s", path,
         fp ? "of another user" : strerror(errno));
    qty = utils_line_store(list, 0, "no net of yours was erased or stopped "
                           "here");
    }
  else
    while (fgets(line, sizeof(line), fp))
      {
      line[strcspn(line, "\n")] = 0;
      qty = utils_line_store(list, qty, "%s", line);
      }
  if (fp)
    fclose(fp);
  return qty;
}

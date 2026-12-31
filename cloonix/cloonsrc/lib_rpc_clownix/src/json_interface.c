/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <openssl/evp.h>
#include "io_clownix.h"
#include "lib_topo.h"
#include "json_interface.h"
#include "rpc_clownix.h"
#include "json_min.h"
#include "points.h"

/* A message this side cannot decode: refused, said once; the decoder that
   meets it jumps to its label undecoded, which frees what it took. */
#define UNDECODED(s) do { KERR("ERROR a message it cannot decode, refused: " \
                               "%.200s", s); goto undecoded; } while (0)
/* a count of items off the wire, refused out of its range */
#define BAD_QTY(n) (((n) < 0) || ((n) > 65536))

static char        *sndbuf       = NULL;
static t_llid_tx    g_llid_tx    = NULL;
static t_llid_tx    g_llid_tx_init = NULL;
static t_json_trace g_json_trace = NULL;

static void my_msg_mngt_tx(int llid, int len, char *buf)
{
  if (!g_llid_tx) KOUT("ERROR a message to send before its llid is set");
  json_tx(g_llid_tx, llid, len, buf);
  /* After the tx: the trace reuses sndbuf and goes to the transmitter of init. */
  if (g_json_trace)
    {
    t_llid_tx tx = g_llid_tx;
    g_llid_tx = g_llid_tx_init;
    g_json_trace(llid, 1, buf, len);
    g_llid_tx = tx;
    }
}

static unsigned int unum(char *buf, char *key)
{
  unsigned int val = 0;
  json_get_uint(buf, key, &val);
  return val;
}

static int emit_eth_table(char *dst, t_eth_table *eth, int nb)
{
  int i, len = 0;
  len += sprintf(dst+len, "\"eth_table\":[");
  for (i = 0; i < nb; i++) {
    char *ifn = eth[i].vhost_ifname;
    if (!strlen(ifn)) ifn = "noname";
    len += sprintf(dst+len,
      "%s{\"endp_type\":%d,\"randmac\":%d,\"ifname\":\"%s\","
      "\"mac\":[%d,%d,%d,%d,%d,%d],\"link_down\":%d}",
      i ? "," : "",
      eth[i].endp_type, eth[i].randmac, ifn,
      eth[i].mac_addr[0], eth[i].mac_addr[1], eth[i].mac_addr[2],
      eth[i].mac_addr[3], eth[i].mac_addr[4], eth[i].mac_addr[5],
      eth[i].link_down);
  }
  len += sprintf(dst+len, "]");
  return len;
}

static int parse_eth_table(char *pp, int nb, t_eth_table *eth)
{
  int i, j;
  char *p = strchr(pp, '[');
  if (!p) UNDECODED(pp);
  /* The count comes from the wire and the table has MAX_ETH_VM slots: the
     caller keeps the count asked and refuses it, the parse stays in bounds. */
  if (nb > MAX_ETH_VM)
    nb = MAX_ETH_VM;
  for (i = 0; i < nb; i++) {
    char *obj = strchr(p, '{');
    if (!obj) UNDECODED(pp);
    json_get_int(obj, "endp_type", &eth[i].endp_type);
    json_get_int(obj, "randmac",   &eth[i].randmac);
    json_get_str(obj, "ifname", eth[i].vhost_ifname, MAX_NAME_LEN);
    if (!strcmp(eth[i].vhost_ifname, "noname"))
      memset(eth[i].vhost_ifname, 0, MAX_NAME_LEN);
    char *mac_p = strstr(obj, "\"mac\"");
    if (mac_p) {
      mac_p = strchr(mac_p, '[');
      if (mac_p) {
        int vals[6] = {0};
        char *cur = mac_p + 1;
        for (j = 0; j < 6; j++) {
          while (*cur == ' ' || *cur == ',') cur++;
          vals[j] = (int)strtol(cur, &cur, 10);
        }
        for (j = 0; j < 6; j++)
          eth[i].mac_addr[j] = (unsigned char)(vals[j] & 0xFF);
      }
    }
    p = strchr(obj, '}');
    if (!p) UNDECODED(pp);
    /* in this object only: a peer before 84 sends none */
    char *ld = json_find_key(obj, "link_down");
    if (ld && (ld < p))
      eth[i].link_down = (int) strtol(ld, NULL, 10);
  }
  return 0;
undecoded:
  return -1;
}

void doors_io_basic_json_init(t_llid_tx llid_tx)
{
  sndbuf    = json_tx_buf();
  g_llid_tx = llid_tx;
  g_llid_tx_init = llid_tx;
}

void doors_io_basic_tx_set(t_llid_tx llid_tx) { g_llid_tx = llid_tx; }

void doors_io_basic_json_trace_set(t_json_trace json_trace)
{ g_json_trace = json_trace; }

char *prop_flags_ascii_get(int prop_flags)
{ static char b[32]; snprintf(b,sizeof(b),"0x%x",prop_flags); return b; }

#define SEND(fmt,...) do{ int _l=sprintf(sndbuf,fmt,##__VA_ARGS__); my_msg_mngt_tx(llid,_l,sndbuf); }while(0)

void send_nat_add(int llid,int tid,char *name,char *ports)
  {SEND("{\"fctident\":\"nat_add\",\"tid\":%d,\"name\":\"%s\","
        "\"ports\":\"%s\"}",tid,name,ports);}
void send_phy_add(int llid,int tid,char *name,int type)
  {SEND("{\"fctident\":\"phy_add\",\"tid\":%d,\"name\":\"%s\",\"type\":%d}",tid,name,type);}
void send_tap_add(int llid,int tid,char *name)
  {SEND("{\"fctident\":\"tap_add\",\"tid\":%d,\"name\":\"%s\"}",tid,name);}
void send_a2b_add(int llid,int tid,char *name)
  {SEND("{\"fctident\":\"a2b_add\",\"tid\":%d,\"name\":\"%s\"}",tid,name);}
void send_sat_add(int llid,int tid,char *name,int gw,int st)
  {SEND("{\"fctident\":\"sat_add\",\"tid\":%d,\"name\":\"%s\",\"gateways\":%d,"
        "\"terminals\":%d}",tid,name,gw,st);}
void send_lte_add(int llid,int tid,char *name,int enb,int pdn,int ue,int nr,
                  int gnb)
  {SEND("{\"fctident\":\"lte_add\",\"tid\":%d,\"name\":\"%s\",\"enbs\":%d,"
        "\"pdns\":%d,\"ues\":%d,\"nr\":%d,\"gnbs\":%d}",tid,name,enb,pdn,ue,
        nr,gnb);}
void send_bt_add(int llid,int tid,char *name)
  {SEND("{\"fctident\":\"bt_add\",\"tid\":%d,\"name\":\"%s\"}",tid,name);}
/* ident of a name and a text of the user, its quotes escaped */
static void send_text(int llid,int tid,char *ident,char *name,char *key,
                      char *txt)
{
  int len=sprintf(sndbuf,"{\"fctident\":\"%s\",\"tid\":%d,"
                  "\"name\":\"%s\",\"%s\":\"",ident,tid,name,key);
  len+=json_escape(sndbuf+len,txt?txt:"",MAX_SIZE_BIGGEST_MSG-len);
  len+=sprintf(sndbuf+len,"\"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}
void send_a2b_cnf(int llid,int tid,char *name,char *cmd)
  {send_text(llid,tid,"a2b_cnf",name,"cmd",cmd);}
void send_sat_cnf(int llid,int tid,char *name,char *cmd)
  {send_text(llid,tid,"sat_cnf",name,"cmd",cmd);}
void send_lte_cnf(int llid,int tid,char *name,char *cmd)
  {send_text(llid,tid,"lte_cnf",name,"cmd",cmd);}
void send_map_cnf(int llid,int tid,char *name,char *cmd)
  {send_text(llid,tid,"map_cnf",name,"cmd",cmd);}
void send_c2c_cnf(int llid,int tid,char *name,char *cmd)
  {SEND("{\"fctident\":\"c2c_cnf\",\"tid\":%d,\"name\":\"%s\",\"cmd\":\"%s\"}",tid,name,cmd);}
void send_nat_cnf(int llid,int tid,char *name,char *cmd)
  {SEND("{\"fctident\":\"nat_cnf\",\"tid\":%d,\"name\":\"%s\",\"cmd\":\"%s\"}",tid,name,cmd);}
void send_cnt_cnf(int llid,int tid,char *name,char *cmd)
  {SEND("{\"fctident\":\"cnt_cnf\",\"tid\":%d,\"name\":\"%s\",\"cmd\":\"%s\"}",tid,name,cmd);}
void send_lan_cnf(int llid,int tid,char *name,char *cmd)
  {SEND("{\"fctident\":\"lan_cnf\",\"tid\":%d,\"name\":\"%s\",\"cmd\":\"%s\"}",tid,name,cmd);}
void send_snf_add(int llid,int tid,char *name,int num,int val)
  {SEND("{\"fctident\":\"snf_add\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"val\":%d}",tid,name,num,val);}
void send_link_cnf(int llid,int tid,char *name,int num,int up)
  {SEND("{\"fctident\":\"link_cnf\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"up\":%d}",tid,name,num,up);}
void send_item_pos(int llid,int tid,char *name,int x,int y)
  {SEND("{\"fctident\":\"item_pos\",\"tid\":%d,\"name\":\"%s\",\"x\":%d,\"y\":%d}",tid,name,x,y);}
void send_item_poseth(int llid,int tid,char *name,int num,int deg)
  {SEND("{\"fctident\":\"item_poseth\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"deg\":%d}",tid,name,num,deg);}
void send_item_note(int llid,int tid,char *name,char *txt)
  {send_text(llid,tid,"item_note",name,"txt",txt);}
void send_status_ok(int llid,int tid,char *txt)
{
  int len=sprintf(sndbuf,"{\"fctident\":\"status_ok\",\"tid\":%d,\"txt\":\"",tid);
  len+=json_escape(sndbuf+len,txt?txt:"",MAX_SIZE_BIGGEST_MSG-len);
  len+=sprintf(sndbuf+len,"\"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}
void send_status_ko(int llid,int tid,char *reason)
{
  int len=sprintf(sndbuf,"{\"fctident\":\"status_ko\",\"tid\":%d,\"reason\":\"",tid);
  len+=json_escape(sndbuf+len,reason?reason:"",MAX_SIZE_BIGGEST_MSG-len);
  len+=sprintf(sndbuf+len,"\"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}
void send_del_name(int llid,int tid,char *name)
  {SEND("{\"fctident\":\"del_name\",\"tid\":%d,\"name\":\"%s\"}",tid,name);}
void send_add_lan_endp(int llid,int tid,char *name,int num,char *lan)
  {SEND("{\"fctident\":\"add_lan_endp\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"lan\":\"%s\"}",tid,name,num,lan);}
void send_del_lan_endp(int llid,int tid,char *name,int num,char *lan)
  {SEND("{\"fctident\":\"del_lan_endp\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"lan\":\"%s\"}",tid,name,num,lan);}
void send_del_all(int llid,int tid)
  {SEND("{\"fctident\":\"del_all\",\"tid\":%d}",tid);}
void send_eventfull_sub(int llid,int tid)
  {SEND("{\"fctident\":\"eventfull_sub\",\"tid\":%d}",tid);}
void send_slowperiodic_sub(int llid,int tid)
  {SEND("{\"fctident\":\"slowperiodic_sub\",\"tid\":%d}",tid);}
void send_list_commands_req(int llid,int tid)
  {SEND("{\"fctident\":\"list_commands_req\",\"tid\":%d}",tid);}
void send_topo_small_event_sub(int llid,int tid)
  {SEND("{\"fctident\":\"topo_small_event_sub\",\"tid\":%d}",tid);}
void send_event_topo_sub(int llid,int tid)
  {SEND("{\"fctident\":\"event_topo_sub\",\"tid\":%d}",tid);}
void send_pcap_traffic(int llid,int tid,char *name,int num,int type,
                       uint32_t pkt_nb,uint32_t sec,uint32_t usec,
                       int caplen,int len,uint8_t *data)
{
  int ln = sprintf(sndbuf,
       "{\"fctident\":\"pcap_traffic\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,"
       "\"type\":%d,\"pkt_nb\":%u,\"sec\":%u,\"usec\":%u,"
       "\"caplen\":%d,\"len\":%d,\"data\":\"",
       tid,name?name:"",num,type,pkt_nb,sec,usec,caplen,len);
  ln += EVP_EncodeBlock((unsigned char *) sndbuf+ln, data, caplen);
  ln += sprintf(sndbuf+ln, "\"}");
  my_msg_mngt_tx(llid,ln,sndbuf);
}

void send_pcap_records(int llid,int tid,char *name,int num,
                       uint32_t pkt_nb,int nb,int len,uint8_t *data)
{
  int ln = sprintf(sndbuf,
       "{\"fctident\":\"pcap_traffic\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,"
       "\"type\":%d,\"pkt_nb\":%u,\"nb\":%d,\"data\":\"",
       tid,name?name:"",num,PCAP_TYPE_RECORDS,pkt_nb,nb);
  ln += EVP_EncodeBlock((unsigned char *) sndbuf+ln, data, len);
  ln += sprintf(sndbuf+ln, "\"}");
  my_msg_mngt_tx(llid,ln,sndbuf);
}

void send_trace(int llid,int tid,int kind,char *name,char *txt)
{
  int len=sprintf(sndbuf,"{\"fctident\":\"trace\",\"tid\":%d,\"kind\":%d,"
                  "\"name\":\"%s\",\"txt\":\"",tid,kind,name?name:"");
  len+=json_escape(sndbuf+len,txt?txt:"",MAX_SIZE_BIGGEST_MSG-len);
  len+=sprintf(sndbuf+len,"\"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}
void send_vmcmd(int llid,int tid,char *name,int vmcmd,int param)
  {SEND("{\"fctident\":\"vmcmd\",\"tid\":%d,\"name\":\"%s\",\"cmd\":%d,\"param\":%d}",tid,name?name:"",vmcmd,param);}
void send_sav_vm(int llid,int tid,char *name,char *path)
  {SEND("{\"fctident\":\"sav_vm\",\"tid\":%d,\"name\":\"%s\",\"path\":\"%s\"}",tid,name,path);}
void send_sync_wireshark_req(int llid,int tid,char *name,int num,int cmd)
  {SEND("{\"fctident\":\"sync_wireshark_req\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"cmd\":%d}",tid,name?name:"",num,cmd);}
void send_sync_wireshark_resp(int llid,int tid,char *name,int num,int status)
  {SEND("{\"fctident\":\"sync_wireshark_resp\",\"tid\":%d,\"name\":\"%s\",\"num\":%d,\"status\":%d}",tid,name?name:"",num,status);}
void send_topo_small_event(int llid,int tid,char *name,
                           char *p1,char *p2,int vm_evt)
  {SEND("{\"fctident\":\"topo_small_event\",\"tid\":%d,\"name\":\"%s\","
        "\"param1\":\"%s\",\"param2\":\"%s\",\"evt\":%d}",
        tid,name?name:"",p1?p1:"",p2?p2:"",vm_evt);}

#undef SEND

void send_list_pid_resp(int llid,int tid,int qty,t_pid_lst *pid)
{
  int i, len;
  len=sprintf(sndbuf,"{\"fctident\":\"list_pid_resp\",\"tid\":%d,\"qty\":%d,\"items\":[",tid,qty);
  for(i=0;i<qty;i++)
    len+=sprintf(sndbuf+len,
                 "%s{\"name\":\"%s\",\"pid\":%d,\"cpu\":%d,\"rss\":%d,"
                 "\"cpu_now\":%d}",
                 i?",":"",pid?pid[i].name:"",pid?pid[i].pid:0,
                 pid?pid[i].cpu_tenth:0,pid?pid[i].rss_kb:0,
                 pid?pid[i].cpu_now:0);
  len+=sprintf(sndbuf+len,"]}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

/* the lines of an answer, escaped and bounded */
static void send_lines(int llid,int len,char *what,int qty,
                       t_list_commands *list)
{
  int i;
  for(i=0;i<qty;i++)
    {
    if (len > MAX_SIZE_BIGGEST_MSG - 2*MAX_LIST_COMMANDS_LEN - 16)
      {
      KERR("WARNING %s cut at %d of %d lines", what, i, qty);
      break;
      }
    len+=sprintf(sndbuf+len,"%s\"",i?",":"");
    len+=json_escape(sndbuf+len,list?list[i].cmd:"",MAX_SIZE_BIGGEST_MSG-len);
    len+=sprintf(sndbuf+len,"\"");
    }
  len+=sprintf(sndbuf+len,"]}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_list_commands_resp(int llid,int tid,int qty,t_list_commands *list)
{
  int len=sprintf(sndbuf,"{\"fctident\":\"list_commands_resp\",\"tid\":%d,"
                  "\"qty\":%d,\"items\":[",tid,qty);
  send_lines(llid,len,"list_commands_resp",qty,list);
}

void send_tool_resp(int llid,int tid,char *tool,int status,int qty,
                       t_list_commands *list)
{
  int len=sprintf(sndbuf,"{\"fctident\":\"ovs_cmd_resp\",\"tid\":%d,"
                  "\"tool\":\"%s\",\"status\":%d,\"qty\":%d,\"items\":[",
                  tid,tool?tool:"",status,qty);
  send_lines(llid,len,tool?tool:"ovs_cmd_resp",qty,list);
}

void send_eventfull(int llid,int tid,int nb_endp,t_eventfull_endp *endp)
{
  int i, len;
  len=sprintf(sndbuf,"{\"fctident\":\"eventfull\",\"tid\":%d,\"nb_endp\":%d,\"items\":[",tid,nb_endp);
  for(i=0;i<nb_endp;i++)
    len+=sprintf(sndbuf+len,
      "%s{\"name\":\"%s\",\"num\":%d,\"type\":%d,\"ram\":%d,\"cpu\":%d,"
      "\"ok\":%d,\"ptx\":%d,\"prx\":%d,\"btx\":%d,\"brx\":%d,\"ms\":%d}",
      i?",":"",
      endp[i].name,endp[i].num,endp[i].type,endp[i].ram,endp[i].cpu,
      endp[i].ok,endp[i].ptx,endp[i].prx,endp[i].btx,endp[i].brx,endp[i].ms);
  len+=sprintf(sndbuf+len,"]}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

static void send_slowp(int llid,int tid,int nb,t_slowperiodic *s,const char *msg)
{
  int i, len;
  len=sprintf(sndbuf,"{\"fctident\":\"%s\",\"tid\":%d,\"nb\":%d,\"items\":[",msg,tid,nb);
  for(i=0;i<nb;i++)
    {
    len+=sprintf(sndbuf+len,"%s\"",i?",":"");
    len+=json_escape(sndbuf+len,s?s[i].name:"",MAX_SIZE_BIGGEST_MSG-len);
    len+=sprintf(sndbuf+len,"\"");
    }
  len+=sprintf(sndbuf+len,"]}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

/* ,"key":"txt": what the user writes, a quote in it ends no string; before
   the tables, a { or a } in it is not taken for one of theirs */
static int emit_text(int len, char *key, char *txt)
{
  len+=sprintf(sndbuf+len,",\"%s\":\"",key);
  len+=json_escape(sndbuf+len,txt,MAX_SIZE_BIGGEST_MSG-len);
  len+=sprintf(sndbuf+len,"\"");
  return len;
}

void send_images_resp(int llid,int tid,char *runner,int qty,t_image_item *it)
{
  int i, len;
  len=sprintf(sndbuf,"{\"fctident\":\"images_resp\",\"tid\":%d,\"qty\":%d",tid,qty);
  len=emit_text(len,"runner",runner);
  len+=sprintf(sndbuf+len,",\"items\":[");
  for(i=0;i<qty;i++)
    {
    len+=sprintf(sndbuf+len,"%s{\"kind\":\"%s\"",i?",":"",it[i].kind);
    len=emit_text(len,"owner",it[i].owner);
    len=emit_text(len,"name",it[i].name);
    len+=sprintf(sndbuf+len,"}");
    }
  len+=sprintf(sndbuf+len,"]}");
  my_msg_mngt_tx(llid,len,sndbuf);
}
void send_slowperiodic_qcow2(int llid,int tid,int nb,t_slowperiodic *s)
  {send_slowp(llid,tid,nb,s,"slowperiodic_qcow2");}
void send_slowperiodic_cnt(int llid,int tid,int nb,t_slowperiodic *s)
  {send_slowp(llid,tid,nb,s,"slowperiodic_cnt");}

static int emit_kvm_paths(int len, t_topo_kvm *kvm)
{
  len=emit_text(len,"added_cdrom",kvm->added_cdrom);
  len=emit_text(len,"added_disk",kvm->added_disk);
  len=emit_text(len,"rootfs_used",kvm->rootfs_used);
  return emit_text(len,"rootfs_backing",kvm->rootfs_backing);
}

static int emit_env_vmount(int len, t_topo_cnt *cnt)
{
  len=emit_text(len,"startup_env",cnt->startup_env);
  return emit_text(len,"vmount",cnt->vmount);
}

void send_add_vm(int llid,int tid,t_topo_kvm *kvm)
{
  int len;
  if (!kvm) { len=sprintf(sndbuf,"{\"fctident\":\"add_vm\",\"tid\":%d}",tid);
              my_msg_mngt_tx(llid,len,sndbuf); return; }
  len=sprintf(sndbuf,
    "{\"fctident\":\"add_vm\",\"tid\":%d,"
    "\"name\":\"%s\",\"vm_id\":%d,"
    "\"vm_config_flags\":%d,"
    "\"mem\":%d,\"cpu\":%d,\"nb_tot_nb_vwif\":%d,\"nb_tot_eth\":%d,",
    tid,kvm->name,kvm->vm_id,
    kvm->vm_config_flags,
    kvm->mem,kvm->cpu,kvm->nb_tot_nb_vwif,kvm->nb_tot_eth);
  len+=emit_eth_table(sndbuf+len,kvm->eth_table,kvm->nb_tot_eth);
  len=emit_text(len,"rootfs_input",kvm->rootfs_input);
  len=emit_kvm_paths(len,kvm);
  len+=sprintf(sndbuf+len,"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

/* the airs of the radios of a cnt or a kvm, "a,b": the empty name is none */
static int emit_vwif_air(char *dst, int nb, char airs[MAX_VWIF][MAX_NAME_LEN])
{
  int i, len = 0;
  len += sprintf(dst+len, ",\"vwif_air\":\"");
  for (i = 0; (i < nb) && (i < MAX_VWIF); i++)
    len += sprintf(dst+len, "%s%s", i ? "," : "", airs[i]);
  len += sprintf(dst+len, "\"");
  return len;
}

static void parse_vwif_air(char *obj, char *name, int nb,
                           char airs[MAX_VWIF][MAX_NAME_LEN])
{
  char all[MAX_VWIF * MAX_NAME_LEN];
  char *p, *q;
  int i;
  memset(airs, 0, MAX_VWIF * MAX_NAME_LEN);
  memset(all, 0, sizeof(all));
  json_get_str(obj, "vwif_air", all, sizeof(all));
  p = all;
  for (i = 0; (i < nb) && (i < MAX_VWIF) && p; i++)
    {
    q = strchr(p, ',');
    if (q)
      *q = 0;
    strncpy(airs[i], p, MAX_NAME_LEN-1);
    p = q ? q + 1 : NULL;
    }
  if ((nb == 0) ? (all[0] != 0) : ((p != NULL) || (i < nb)))
    KERR("WARNING %s: %d radios and the airs \"%s\" do not match",
         name, nb, all);
}

/* the capture of the air of each radio, as the endp_type of an eth:
   "14,15", 0 for a radio on no air */
static int emit_vwif_endp(char *dst, int nb, int *endp)
{
  int i, len = 0;
  len += sprintf(dst+len, ",\"vwif_endp\":\"");
  for (i = 0; (i < nb) && (i < MAX_VWIF); i++)
    len += sprintf(dst+len, "%s%d", i ? "," : "", endp[i]);
  len += sprintf(dst+len, "\"");
  return len;
}

static void parse_vwif_endp(char *obj, int nb, int *endp)
{
  char all[MAX_VWIF * 12];
  char *p;
  int i;
  memset(endp, 0, MAX_VWIF * sizeof(int));
  memset(all, 0, sizeof(all));
  json_get_str(obj, "vwif_endp", all, sizeof(all));
  p = all;
  for (i = 0; (i < nb) && (i < MAX_VWIF) && p && *p; i++)
    {
    endp[i] = atoi(p);
    p = strchr(p, ',');
    if (p)
      p++;
    }
}

void send_cnt_add(int llid,int tid,t_topo_cnt *cnt)
{
  int len;
  if (!cnt) { len=sprintf(sndbuf,"{\"fctident\":\"cnt_add\",\"tid\":%d}",tid);
              my_msg_mngt_tx(llid,len,sndbuf); return; }
  len=sprintf(sndbuf,
    "{\"fctident\":\"cnt_add\",\"tid\":%d,"
    "\"name\":\"%s\","
    "\"is_persistent\":%d,"
    "\"vm_id\":%d,\"image\":\"%s\","
    "\"ping_ok\":%d,\"nb_tot_nb_vwif\":%d,\"nb_tot_eth\":%d,",
    tid,cnt->name,
    cnt->is_persistent,
    cnt->vm_id,cnt->image,
    cnt->ping_ok,cnt->nb_tot_nb_vwif,cnt->nb_tot_eth);
  len+=emit_eth_table(sndbuf+len,cnt->eth_table,cnt->nb_tot_eth);
  len=emit_env_vmount(len,cnt);
  len+=sprintf(sndbuf+len,"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_work_dir_resp(int llid,int tid,t_topo_clc *clc)
{
  int len;
  if (!clc) { len=sprintf(sndbuf,"{\"fctident\":\"work_dir_resp\",\"tid\":%d}",tid);
              my_msg_mngt_tx(llid,len,sndbuf); return; }
  len=sprintf(sndbuf,
    "{\"fctident\":\"work_dir_resp\",\"tid\":%d,"
    "\"version\":\"%s\",\"network\":\"%s\","
    "\"bin_dir\":\"%s\","
    "\"server_port\":%d,\"web_port\":%d",
    tid,clc->version,clc->network,clc->bin_dir,
    clc->server_port,clc->web_port);
  len=emit_text(len,"username",clc->username);
  len+=sprintf(sndbuf+len,"}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_event_topo(int llid,int tid,t_topo_info *topo)
{
  int i, j, len;
  t_topo_clc *cf;
  if (!topo) {
    len=sprintf(sndbuf,"{\"fctident\":\"event_topo\",\"tid\":%d}",tid);
    my_msg_mngt_tx(llid,len,sndbuf); return;
  }
  cf=&topo->clc;
  len=sprintf(sndbuf,
    "{\"fctident\":\"event_topo\",\"tid\":%d,\"conf_rank\":%d,"
    "\"version\":\"%s\",\"network\":\"%s\","
    "\"bin_dir\":\"%s\","
    "\"server_port\":%d,"
    "\"nb_cnt\":%d,\"nb_kvm\":%d,"
    "\"nb_c2c\":%d,\"nb_tap\":%d,\"nb_phy\":%d,"
    "\"nb_a2b\":%d,\"nb_sat\":%d,\"nb_lte\":%d,\"nb_bt\":%d,"
    "\"nb_nat\":%d,\"nb_endp\":%d,\"nb_info_phy\":%d",
    tid,topo->conf_rank,
    cf->version,cf->network,cf->bin_dir,
    cf->server_port,
    topo->nb_cnt,topo->nb_kvm,
    topo->nb_c2c,topo->nb_tap,topo->nb_phy,
    topo->nb_a2b,topo->nb_sat,topo->nb_lte,topo->nb_bt,topo->nb_nat,
    topo->nb_endp,
    topo->nb_info_phy);
  len=emit_text(len,"username",cf->username);

  len+=sprintf(sndbuf+len,",\"cnt\":[");
  for(i=0;i<topo->nb_cnt;i++){
    t_topo_cnt *c=&topo->cnt[i];
    len+=sprintf(sndbuf+len,
      "%s{\"name\":\"%s\","
      "\"is_persistent\":%d,"
      "\"vm_id\":%d,\"image\":\"%s\","
      "\"ping_ok\":%d,\"nb_tot_nb_vwif\":%d,\"nb_tot_eth\":%d",
      i?",":"",c->name,
      c->is_persistent,
      c->vm_id,c->image,
      c->ping_ok,c->nb_tot_nb_vwif,c->nb_tot_eth);
    len=emit_env_vmount(len,c);
    sndbuf[len++]=',';
    len+=emit_eth_table(sndbuf+len,c->eth_table,c->nb_tot_eth);
    len+=emit_vwif_air(sndbuf+len,c->nb_tot_nb_vwif,c->vwif_air);
    len+=emit_vwif_endp(sndbuf+len,c->nb_tot_nb_vwif,c->vwif_endp_type);
    len+=sprintf(sndbuf+len,"}");
  }
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"kvm\":[");
  for(i=0;i<topo->nb_kvm;i++){
    t_topo_kvm *k=&topo->kvm[i];
    len+=sprintf(sndbuf+len,
      "%s{\"name\":\"%s\",\"vm_id\":%d,"
      "\"vm_config_flags\":%d,"
      "\"mem\":%d,\"cpu\":%d,\"ping_ok\":%d,\"nb_tot_nb_vwif\":%d,"
      "\"nb_tot_eth\":%d",
      i?",":"",k->name,k->vm_id,
      k->vm_config_flags,k->mem,k->cpu,
      k->ping_ok,k->nb_tot_nb_vwif,k->nb_tot_eth);
    len=emit_kvm_paths(len,k);
    sndbuf[len++]=',';
    len+=emit_eth_table(sndbuf+len,k->eth_table,k->nb_tot_eth);
    len+=emit_vwif_air(sndbuf+len,k->nb_tot_nb_vwif,k->vwif_air);
    len+=emit_vwif_endp(sndbuf+len,k->nb_tot_nb_vwif,k->vwif_endp_type);
    len+=sprintf(sndbuf+len,"}");
  }
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"c2c\":[");
  for(i=0;i<topo->nb_c2c;i++){
    t_topo_c2c *c=&topo->c2c[i];
    len+=sprintf(sndbuf+len,
      "%s{\"name\":\"%s\",\"endp_type\":%d,\"dist_cloon\":\"%s\","
      "\"attlan\":\"%s\",\"local_is_master\":%d,"
      "\"dist_tcp_ip\":%u,\"dist_tcp_port\":%u,"
      "\"loc_udp_ip\":%u,\"dist_udp_ip\":%u,"
      "\"loc_udp_port\":%u,\"dist_udp_port\":%u,"
      "\"tcp_connection\":%d,\"udp_connection\":%d}",
      i?",":"",c->name,c->endp_type,c->dist_cloon,
      c->attlan,c->local_is_master,
      c->dist_tcp_ip,c->dist_tcp_port,
      c->loc_udp_ip,c->dist_udp_ip,
      c->loc_udp_port,c->dist_udp_port,
      c->tcp_connection_peered,c->udp_connection_peered);
  }
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"tap\":[");
  for(i=0;i<topo->nb_tap;i++)
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"endp_type\":%d}",
                 i?",":"",topo->tap[i].name,topo->tap[i].endp_type);
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"phy\":[");
  for(i=0;i<topo->nb_phy;i++)
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"endp_type\":%d}",
                 i?",":"",topo->phy[i].name,topo->phy[i].endp_type);
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"a2b\":[");
  for(i=0;i<topo->nb_a2b;i++)
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"endp_type0\":%d,\"endp_type1\":%d}",
                 i?",":"",topo->a2b[i].name,topo->a2b[i].endp_type0,topo->a2b[i].endp_type1);
  len+=sprintf(sndbuf+len,"],");

  /* endp_type: one per attachment, gateways from 0, terminals from
     SAT_MAX_GW */
  len+=sprintf(sndbuf+len,"\"sat\":[");
  for(i=0;i<topo->nb_sat;i++){
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"gateways\":%d,\"terminals\":%d,"
                 "\"sky\":%d,\"endp_type\":\"",i?",":"",topo->sat[i].name,
                 topo->sat[i].gw,topo->sat[i].st,topo->sat[i].sky);
    for(j=0;(j<SAT_MAX_GW+topo->sat[i].st)&&(j<SAT_MAX_SIDE);j++)
      len+=sprintf(sndbuf+len,"%s%d",j?",":"",topo->sat[i].endp_type[j]);
    len+=sprintf(sndbuf+len,"\"}");
  }
  len+=sprintf(sndbuf+len,"],");

  /* endp_type: one per attachment, pdns from 0, ues from LTE_MAX_PDN */
  len+=sprintf(sndbuf+len,"\"lte\":[");
  for(i=0;i<topo->nb_lte;i++){
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"enbs\":%d,\"pdns\":%d,"
                 "\"ues\":%d,\"sky\":%d,\"nr\":%d,\"gnbs\":%d,"
                 "\"endp_type\":\"",
                 i?",":"",topo->lte[i].name,topo->lte[i].enb,
                 topo->lte[i].pdn,topo->lte[i].ue,topo->lte[i].sky,
                 topo->lte[i].nr,topo->lte[i].gnb);
    for(j=0;(j<LTE_MAX_PDN+topo->lte[i].ue)&&(j<LTE_MAX_SIDE);j++)
      len+=sprintf(sndbuf+len,"%s%d",j?",":"",topo->lte[i].endp_type[j]);
    len+=sprintf(sndbuf+len,"\"}");
  }
  len+=sprintf(sndbuf+len,"],");

  /* kvms: the kvm of the air, a space between two */
  len+=sprintf(sndbuf+len,"\"bt\":[");
  for(i=0;i<topo->nb_bt;i++)
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"sky\":%d,\"kvms\":\"%s\"}",
                 i?",":"",topo->bt[i].name,topo->bt[i].sky,topo->bt[i].kvms);
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"nat\":[");
  for(i=0;i<topo->nb_nat;i++)
    len+=sprintf(sndbuf+len,"%s{\"name\":\"%s\",\"endp_type\":%d}",
                 i?",":"",topo->nat[i].name,topo->nat[i].endp_type);
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"endp\":[");
  for(i=0;i<topo->nb_endp;i++){
    t_topo_endp *e=&topo->endp[i];
    len+=sprintf(sndbuf+len,
      "%s{\"name\":\"%s\",\"num\":%d,\"type\":%d,\"nb_lan\":%d,\"lans\":[",
      i?",":"",e->name,e->num,e->type,e->lan.nb_lan);
    for(j=0;j<e->lan.nb_lan;j++)
      len+=sprintf(sndbuf+len,"%s\"%s\"",j?",":"",e->lan.lan[j].lan);
    len+=sprintf(sndbuf+len,"]}");
  }
  len+=sprintf(sndbuf+len,"],");

  len+=sprintf(sndbuf+len,"\"info_phy\":[");
  for(i=0;i<topo->nb_info_phy;i++)
    len+=sprintf(sndbuf+len,"%s\"%s\"",i?",":"",topo->info_phy[i].name);
  len+=sprintf(sndbuf+len,"]}");
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_c2c_add(int llid,int tid,char *c2c_name,
                  uint32_t local_udp_ip,char *slave_cloon,
                  uint32_t ip,uint16_t port,char *passwd,
                  uint32_t udp_ip,uint16_t c2c_udp_port_low)
{
  int len=sprintf(sndbuf,
    "{\"fctident\":\"c2c_add\",\"tid\":%d,\"name\":\"%s\","
    "\"local_udp_ip\":%u,\"slave_net\":\"%s\","
    "\"ip\":%u,\"port\":%u,\"passwd\":\"%s\","
    "\"udp_ip\":%u,\"c2c_udp_port_low\":%u}",
    tid,c2c_name?c2c_name:"",local_udp_ip,slave_cloon?slave_cloon:"",
    ip,(unsigned)port,passwd?passwd:"",udp_ip,(unsigned)c2c_udp_port_low);
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_c2c_peer_create(int llid,int tid,char *c2c_name,int is_ack,
                          char *local_cloon,char *distant_cloon)
{
  int len=sprintf(sndbuf,
    "{\"fctident\":\"c2c_create\",\"tid\":%d,\"name\":\"%s\","
    "\"is_ack\":%d,\"mnet\":\"%s\",\"snet\":\"%s\"}",
    tid,c2c_name?c2c_name:"",is_ack,
    local_cloon?local_cloon:"",distant_cloon?distant_cloon:"");
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_c2c_peer_conf(int llid,int tid,char *c2c_name,int is_ack,
                        char *local_cloon,char *distant_cloon,
                        uint32_t local_udp_ip,uint32_t distant_udp_ip,
                        uint16_t local_udp_port,uint16_t distant_udp_port)
{
  int len=sprintf(sndbuf,
    "{\"fctident\":\"c2c_conf\",\"tid\":%d,\"name\":\"%s\","
    "\"is_ack\":%d,\"mnet\":\"%s\",\"snet\":\"%s\","
    "\"mip\":%u,\"sip\":%u,\"mport\":%u,\"sport\":%u}",
    tid,c2c_name?c2c_name:"",is_ack,
    local_cloon?local_cloon:"",distant_cloon?distant_cloon:"",
    local_udp_ip,distant_udp_ip,
    (unsigned)local_udp_port,(unsigned)distant_udp_port);
  my_msg_mngt_tx(llid,len,sndbuf);
}

void send_c2c_peer_ping(int llid,int tid,char *c2c_name,int status)
{
  int len=sprintf(sndbuf,
    "{\"fctident\":\"c2c_ping\",\"tid\":%d,\"name\":\"%s\",\"status\":%d}",
    tid,c2c_name?c2c_name:"",status);
  my_msg_mngt_tx(llid,len,sndbuf);
}

static int decode_list_commands_resp(int llid, int tid, char *buf)
{
  int qty=0, i; char *p; t_list_commands *list;
  json_get_int(buf,"qty",&qty);
  if(BAD_QTY(qty)) {
    KERR("ERROR a list of %d items, out of range, refused", qty);
    return -1;
  }
  list=(t_list_commands*)clownix_malloc(qty*sizeof(t_list_commands),7);
  memset(list,0,qty*sizeof(t_list_commands));
  p=strstr(buf,"\"items\""); if(!p) UNDECODED(buf);
  p=strchr(p,'[');           if(!p) UNDECODED(buf);
  for(i=0;i<qty;i++){
    p=json_text(strchr(p,'"'),"items",list[i].cmd,MAX_LIST_COMMANDS_LEN);
    if(!p) UNDECODED(buf);
  }
  recv_list_commands_resp(llid,tid,qty,list);
  clownix_free(list,__FUNCTION__);
  return 0;
undecoded:
  clownix_free(list,__FUNCTION__);
  return -1;
}

static int decode_eventfull(int llid, int tid, char *buf)
{
  int nb=0, i; char *p; t_eventfull_endp *endp;
  json_get_int(buf,"nb_endp",&nb);
  if(BAD_QTY(nb)) {
    KERR("ERROR a list of %d items, out of range, refused", nb);
    return -1;
  }
  endp=(t_eventfull_endp*)clownix_malloc(nb*sizeof(t_eventfull_endp),7);
  memset(endp,0,nb*sizeof(t_eventfull_endp));
  p=strstr(buf,"\"items\""); if(!p) UNDECODED(buf);
  p=strchr(p,'[');           if(!p) UNDECODED(buf);
  for(i=0;i<nb;i++){
    char *obj=strchr(p,'{'); if(!obj) UNDECODED(buf);
    json_get_str(obj,"name",endp[i].name,MAX_NAME_LEN);
    json_get_int(obj,"num",&endp[i].num);
    json_get_int(obj,"type",&endp[i].type);
    json_get_int(obj,"ram",&endp[i].ram);
    json_get_int(obj,"cpu",&endp[i].cpu);
    json_get_int(obj,"ok",&endp[i].ok);
    json_get_int(obj,"ptx",&endp[i].ptx);
    json_get_int(obj,"prx",&endp[i].prx);
    json_get_int(obj,"btx",&endp[i].btx);
    json_get_int(obj,"brx",&endp[i].brx);
    json_get_int(obj,"ms",&endp[i].ms);
    p=strchr(obj,'}'); if(!p) UNDECODED(buf);
  }
  recv_eventfull(llid,tid,nb,endp);
  clownix_free(endp,__FUNCTION__);
  return 0;
undecoded:
  clownix_free(endp,__FUNCTION__);
  return -1;
}

static int decode_slowperiodic(int llid, int tid, char *buf,
    void (*recv)(int llid, int tid, int nb, t_slowperiodic *spic))
{
  int nb=0, i; char *p; t_slowperiodic *spic;
  json_get_int(buf,"nb",&nb);
  if(BAD_QTY(nb)) {
    KERR("ERROR a list of %d items, out of range, refused", nb);
    return -1;
  }
  spic=(t_slowperiodic*)clownix_malloc(nb*sizeof(t_slowperiodic),7);
  memset(spic,0,nb*sizeof(t_slowperiodic));
  p=strstr(buf,"\"items\""); if(!p) UNDECODED(buf);
  p=strchr(p,'[');           if(!p) UNDECODED(buf);
  for(i=0;i<nb;i++){
    p=json_text(strchr(p,'"'),"items",spic[i].name,MAX_NAME_LEN);
    if(!p) UNDECODED(buf);
  }
  recv(llid,tid,nb,spic);
  clownix_free(spic,__FUNCTION__);
  return 0;
undecoded:
  clownix_free(spic,__FUNCTION__);
  return -1;
}

static int decode_slowperiodic_qcow2(int llid, int tid, char *buf)
{ return decode_slowperiodic(llid, tid, buf, recv_slowperiodic_qcow2); }

static int decode_slowperiodic_cnt(int llid, int tid, char *buf)
{ return decode_slowperiodic(llid, tid, buf, recv_slowperiodic_cnt); }

static int decode_add_vm(int llid, int tid, char *buf)
{
  t_topo_kvm kvm; int nb_eth=0; char *p;
  memset(&kvm,0,sizeof(kvm));
  json_get_str(buf,"name",kvm.name,MAX_NAME_LEN);
  json_get_int(buf,"vm_id",&kvm.vm_id);
  json_get_int(buf,"vm_config_flags",&kvm.vm_config_flags);
  json_get_int(buf,"mem",&kvm.mem);
  json_get_int(buf,"cpu",&kvm.cpu);
  json_get_int(buf,"nb_tot_nb_vwif",&kvm.nb_tot_nb_vwif);
  json_get_int(buf,"nb_tot_eth",&nb_eth);
  kvm.nb_tot_eth=nb_eth;
  p=strstr(buf,"\"eth_table\"");
  if(p && parse_eth_table(p,nb_eth,kvm.eth_table))
    return -1;
  json_get_str(buf,"rootfs_input",kvm.rootfs_input,MAX_PATH_LEN);
  json_get_str(buf,"added_cdrom",kvm.added_cdrom,MAX_PATH_LEN);
  json_get_str(buf,"added_disk",kvm.added_disk,MAX_PATH_LEN);
  json_get_str(buf,"rootfs_used",kvm.rootfs_used,MAX_PATH_LEN);
  json_get_str(buf,"rootfs_backing",kvm.rootfs_backing,MAX_PATH_LEN);
  recv_add_vm(llid,tid,&kvm);
  return 0;
}

static int decode_cnt_add(int llid, int tid, char *buf)
{
  t_topo_cnt cnt; int nb_eth=0; char *p;
  memset(&cnt,0,sizeof(cnt));
  json_get_str(buf,"name",cnt.name,MAX_NAME_LEN);
  json_get_int(buf,"is_persistent",&cnt.is_persistent);
  json_get_int(buf,"vm_id",&cnt.vm_id);
  json_get_str(buf,"image",cnt.image,MAX_PATH_LEN);
  json_get_int(buf,"ping_ok",&cnt.ping_ok);
  json_get_int(buf,"nb_tot_nb_vwif",&cnt.nb_tot_nb_vwif);
  json_get_int(buf,"nb_tot_eth",&nb_eth);
  cnt.nb_tot_eth=nb_eth;
  p=strstr(buf,"\"eth_table\"");
  if(p && parse_eth_table(p,nb_eth,cnt.eth_table))
    return -1;
  json_get_str(buf,"startup_env",cnt.startup_env,MAX_PATH_LEN);
  json_get_str(buf,"vmount",cnt.vmount,MAX_SIZE_VMOUNT);
  recv_cnt_add(llid,tid,&cnt);
  return 0;
}

/* nb records of size in tab, zeroed: where the array key of buf begins, by
   "<key>":[, which no value of an item name is; NULL when it lacks */
static char *array_at(char *buf, char *key, int nb, int size, void **tab)
{
  char what[MAX_NAME_LEN], *p;
  *tab=clownix_malloc(nb*size,7);
  memset(*tab,0,nb*size);
  snprintf(what,sizeof(what),"\"%s\":[",key);
  p=strstr(buf,what);
  return p?strchr(p,'['):NULL;
}

/* "14,15": one a side */
static int parse_types(char *obj, int *type, int max)
{
  char et[MAX_PATH_LEN], *q, *e;
  int j;
  if(json_get_str(obj,"endp_type",et,MAX_PATH_LEN)==NULL) return -1;
  for(j=0,q=et;(j<max)&&*q;j++){
    type[j]=(int)strtol(q,&e,10);
    if(e==q) return -1;
    q=(*e==',')?e+1:e;
  }
  return 0;
}

#define TAB(key) \
  if(topo->nb_##key && (!(p=array_at(buf,#key,topo->nb_##key, \
     sizeof(*topo->key),(void**)&topo->key)))) UNDECODED(buf)
#define OBJ      obj=strchr(p,'{'); if(!obj) UNDECODED(buf)
#define NEXT(at) p=strchr(at,'}'); if(!p) UNDECODED(buf)
#define SIMPLE_TAB(key) \
  TAB(key); \
  for(i=0;i<topo->nb_##key;i++){ \
    OBJ; \
    json_get_str(obj,"name",topo->key[i].name,MAX_NAME_LEN); \
    json_get_int(obj,"endp_type",&topo->key[i].endp_type); \
    NEXT(obj); \
  }

static int decode_event_topo(int llid, int tid, char *buf)
{
  int i, j; char *p=NULL, *obj; t_topo_info *topo;
  topo=(t_topo_info*)clownix_malloc(sizeof(t_topo_info),7);
  memset(topo,0,sizeof(t_topo_info));
  json_get_int(buf,"conf_rank",&topo->conf_rank);
  json_get_str(buf,"version",topo->clc.version,MAX_NAME_LEN);
  json_get_str(buf,"network",topo->clc.network,MAX_NAME_LEN);
  json_get_str(buf,"username",topo->clc.username,MAX_NAME_LEN);
  json_get_str(buf,"bin_dir",topo->clc.bin_dir,MAX_PATH_LEN);
  json_get_int(buf,"server_port",&topo->clc.server_port);
  json_get_int(buf,"nb_cnt",&topo->nb_cnt);
  json_get_int(buf,"nb_kvm",&topo->nb_kvm);
  json_get_int(buf,"nb_c2c",&topo->nb_c2c);
  json_get_int(buf,"nb_tap",&topo->nb_tap);
  json_get_int(buf,"nb_phy",&topo->nb_phy);
  json_get_int(buf,"nb_a2b",&topo->nb_a2b);
  /* none from a server of before 80 */
  json_get_int(buf,"nb_sat",&topo->nb_sat);
  /* none from a server of before 81 */
  json_get_int(buf,"nb_lte",&topo->nb_lte);
  /* none from a server of before 87 */
  json_get_int(buf,"nb_bt",&topo->nb_bt);
  json_get_int(buf,"nb_nat",&topo->nb_nat);
  json_get_int(buf,"nb_endp",&topo->nb_endp);
  json_get_int(buf,"nb_info_phy",&topo->nb_info_phy);
  if (BAD_QTY(topo->nb_cnt) || BAD_QTY(topo->nb_kvm) || BAD_QTY(topo->nb_c2c) ||
      BAD_QTY(topo->nb_tap) || BAD_QTY(topo->nb_phy) || BAD_QTY(topo->nb_a2b) ||
      BAD_QTY(topo->nb_sat) || BAD_QTY(topo->nb_lte) || BAD_QTY(topo->nb_bt) ||
      BAD_QTY(topo->nb_nat) ||
      BAD_QTY(topo->nb_endp) || BAD_QTY(topo->nb_info_phy))
    {
    /* nothing allocated holds these counts yet */
    memset(topo, 0, sizeof(t_topo_info));
    UNDECODED(buf);
    }

  TAB(cnt);
  for(i=0;i<topo->nb_cnt;i++){
    t_topo_cnt *c=&topo->cnt[i];
    OBJ;
    json_get_str(obj,"name",c->name,MAX_NAME_LEN);
    json_get_int(obj,"is_persistent",&c->is_persistent);
    json_get_int(obj,"vm_id",&c->vm_id);
    json_get_str(obj,"image",c->image,MAX_PATH_LEN);
    json_get_int(obj,"ping_ok",&c->ping_ok);
    json_get_int(obj,"nb_tot_nb_vwif",&c->nb_tot_nb_vwif);
    parse_vwif_air(obj,c->name,c->nb_tot_nb_vwif,c->vwif_air);
    parse_vwif_endp(obj,c->nb_tot_nb_vwif,c->vwif_endp_type);
    json_get_int(obj,"nb_tot_eth",&c->nb_tot_eth);
    p=strstr(obj,"\"eth_table\"");
    if(p && parse_eth_table(p,c->nb_tot_eth,c->eth_table)) goto undecoded;
    json_get_str(obj,"startup_env",c->startup_env,MAX_PATH_LEN);
    json_get_str(obj,"vmount",c->vmount,MAX_SIZE_VMOUNT);
    /* its end is after the table of its eths and its last word; a text of the
       user may hold a } */
    p=p?strstr(p,"\"vwif_endp\""):NULL; if(!p) UNDECODED(buf);
    NEXT(p);
  }

  TAB(kvm);
  for(i=0;i<topo->nb_kvm;i++){
    t_topo_kvm *k=&topo->kvm[i];
    OBJ;
    json_get_str(obj,"name",k->name,MAX_NAME_LEN);
    json_get_int(obj,"vm_id",&k->vm_id);
    json_get_str(obj,"added_cdrom",k->added_cdrom,MAX_PATH_LEN);
    json_get_str(obj,"added_disk",k->added_disk,MAX_PATH_LEN);
    json_get_str(obj,"rootfs_used",k->rootfs_used,MAX_PATH_LEN);
    json_get_str(obj,"rootfs_backing",k->rootfs_backing,MAX_PATH_LEN);
    json_get_int(obj,"vm_config_flags",&k->vm_config_flags);
    json_get_int(obj,"mem",&k->mem);
    json_get_int(obj,"cpu",&k->cpu);
    json_get_int(obj,"ping_ok",&k->ping_ok);
    json_get_int(obj,"nb_tot_nb_vwif",&k->nb_tot_nb_vwif);
    json_get_int(obj,"nb_tot_eth",&k->nb_tot_eth);
    p=strstr(obj,"\"eth_table\"");
    if(p && parse_eth_table(p,k->nb_tot_eth,k->eth_table)) goto undecoded;
    parse_vwif_air(obj,k->name,k->nb_tot_nb_vwif,k->vwif_air);
    parse_vwif_endp(obj,k->nb_tot_nb_vwif,k->vwif_endp_type);
    p=p?strstr(p,"\"vwif_endp\""):NULL; if(!p) UNDECODED(buf);
    NEXT(p);
  }

  TAB(c2c);
  for(i=0;i<topo->nb_c2c;i++){
    t_topo_c2c *c=&topo->c2c[i];
    OBJ;
    json_get_str(obj,"name",c->name,MAX_NAME_LEN);
    json_get_int(obj,"endp_type",&c->endp_type);
    json_get_str(obj,"dist_cloon",c->dist_cloon,MAX_NAME_LEN);
    json_get_str(obj,"attlan",c->attlan,MAX_NAME_LEN);
    json_get_int(obj,"local_is_master",&c->local_is_master);
    c->dist_tcp_ip=unum(obj,"dist_tcp_ip");
    c->dist_tcp_port=unum(obj,"dist_tcp_port");
    c->loc_udp_ip=unum(obj,"loc_udp_ip");
    c->dist_udp_ip=unum(obj,"dist_udp_ip");
    c->loc_udp_port=unum(obj,"loc_udp_port");
    c->dist_udp_port=unum(obj,"dist_udp_port");
    json_get_int(obj,"tcp_connection",&c->tcp_connection_peered);
    json_get_int(obj,"udp_connection",&c->udp_connection_peered);
    NEXT(obj);
  }

  SIMPLE_TAB(tap);
  SIMPLE_TAB(phy);
  SIMPLE_TAB(nat);

  TAB(a2b);
  for(i=0;i<topo->nb_a2b;i++){
    OBJ;
    json_get_str(obj,"name",topo->a2b[i].name,MAX_NAME_LEN);
    json_get_int(obj,"endp_type0",&topo->a2b[i].endp_type0);
    json_get_int(obj,"endp_type1",&topo->a2b[i].endp_type1);
    NEXT(obj);
  }

  TAB(sat);
  for(i=0;i<topo->nb_sat;i++){
    t_topo_sat *t=&topo->sat[i];
    OBJ;
    json_get_str(obj,"name",t->name,MAX_NAME_LEN);
    json_get_int(obj,"gateways",&t->gw);
    json_get_int(obj,"terminals",&t->st);
    /* sky: added after 76, absent from an older sender */
    json_get_int(obj,"sky",&t->sky);
    if((t->gw<1)||(t->gw>SAT_MAX_GW)||(t->st<1)||(t->st>SAT_MAX_ST)||
       parse_types(obj,t->endp_type,SAT_MAX_SIDE))
      UNDECODED(buf);
    NEXT(obj);
  }

  TAB(lte);
  for(i=0;i<topo->nb_lte;i++){
    t_topo_lte *t=&topo->lte[i];
    OBJ;
    json_get_str(obj,"name",t->name,MAX_NAME_LEN);
    json_get_int(obj,"enbs",&t->enb);
    json_get_int(obj,"pdns",&t->pdn);
    json_get_int(obj,"ues",&t->ue);
    json_get_int(obj,"sky",&t->sky);
    json_get_int(obj,"nr",&t->nr);
    json_get_int(obj,"gnbs",&t->gnb);
    if((t->enb<1)||(t->enb>LTE_MAX_ENB)||(t->pdn<1)||(t->pdn>LTE_MAX_PDN)||
       (t->ue<1)||(t->ue>LTE_MAX_UE)||
       parse_types(obj,t->endp_type,LTE_MAX_SIDE))
      UNDECODED(buf);
    NEXT(obj);
  }

  TAB(bt);
  for(i=0;i<topo->nb_bt;i++){
    OBJ;
    json_get_str(obj,"name",topo->bt[i].name,MAX_NAME_LEN);
    json_get_int(obj,"sky",&topo->bt[i].sky);
    json_get_str(obj,"kvms",topo->bt[i].kvms,BT_MAX_KVM*MAX_NAME_LEN);
    NEXT(obj);
  }

  TAB(endp);
  for(i=0;i<topo->nb_endp;i++){
    t_topo_endp *e=&topo->endp[i]; int nb_lan=0;
    OBJ;
    json_get_str(obj,"name",e->name,MAX_NAME_LEN);
    json_get_int(obj,"num",&e->num);
    json_get_int(obj,"type",&e->type);
    json_get_int(obj,"nb_lan",&nb_lan);
    if(BAD_QTY(nb_lan)) UNDECODED(buf);
    p=strstr(obj,"\"lans\"");
    if(nb_lan>0){
      e->lan.nb_lan=nb_lan;
      e->lan.lan=(t_lan_group_item*)clownix_malloc(
                 nb_lan*sizeof(t_lan_group_item),3);
      memset(e->lan.lan,0,nb_lan*sizeof(t_lan_group_item));
      p=p?strchr(p,'['):NULL;
      for(j=0;p&&(j<nb_lan);j++)
        p=json_text(strchr(p,'"'),"lans",e->lan.lan[j].lan,MAX_NAME_LEN);
      if(!p) UNDECODED(buf);
    }
    if(p) p=strchr(p,']');
    NEXT(p?p:obj);
  }

  TAB(info_phy);
  for(i=0;i<topo->nb_info_phy;i++){
    p=json_text(strchr(p,'"'),"info_phy",topo->info_phy[i].name,MAX_NAME_LEN);
    if(!p) UNDECODED(buf);
  }

  recv_event_topo(llid,tid,topo);
  topo_free_topo(topo);
  return 0;
undecoded:
  topo_free_topo(topo);
  return -1;
}

/* The messages of a few fields: the name on the wire, the function that takes
   it, what follows llid and tid. A field that lacks is 0, or as told. */
#define STR(key, max)    str(buf,key,(char[max]){0},max)
#define NAME             STR("name",MAX_NAME_LEN)
#define NUM(key)         num(buf,key,0)
#define NUM_OR(key, def) num(buf,key,def)
#define MESSAGES \
  M("work_dir_req",         recv_work_dir_req) \
  M("kill_uml_clownix",     recv_kill_uml_clownix) \
  M("del_all",              recv_del_all) \
  M("list_pid_req",         recv_list_pid_req) \
  M("images_req",           recv_images_req) \
  M("list_commands_req",    recv_list_commands_req) \
  M("eventfull_sub",        recv_eventfull_sub) \
  M("slowperiodic_sub",     recv_slowperiodic_sub) \
  M("topo_small_event_sub", recv_topo_small_event_sub) \
  M("event_topo_sub",       recv_event_topo_sub) \
  M("trace_sub",   recv_trace_sub, NUM("kind"), NUM("sub_on")) \
  M("ovs_cmd_req", recv_tool_req, STR("tool",MAX_NAME_LEN), \
                   STR("args",MAX_PATH_LEN)) \
  M("status_ok",   recv_status_ok, STR("txt",MAX_RPC_MSG_LEN)) \
  M("status_ko",   recv_status_ko, STR("reason",MAX_RPC_MSG_LEN)) \
  M("del_name",    recv_del_name, NAME) \
  M("nat_add",     recv_nat_add, NAME, STR("ports",NAT_PORTS_LEN)) \
  M("tap_add",     recv_tap_add, NAME) \
  M("a2b_add",     recv_a2b_add, NAME) \
  M("bt_add",      recv_bt_add, NAME) \
  M("phy_add",     recv_phy_add, NAME, NUM("type")) \
  M("sat_add",     recv_sat_add, NAME, NUM("gateways"), NUM("terminals")) \
  M("lte_add",     recv_lte_add, NAME, NUM("enbs"), NUM("pdns"), NUM("ues"), \
                   NUM("nr"), NUM("gnbs")) \
  M("add_lan_endp", recv_add_lan_endp, NAME, NUM("num"), \
                   STR("lan",MAX_NAME_LEN)) \
  M("del_lan_endp", recv_del_lan_endp, NAME, NUM("num"), \
                   STR("lan",MAX_NAME_LEN)) \
  M("a2b_cnf",     recv_a2b_cnf, NAME, STR("cmd",MAX_A2B_CNF_LEN)) \
  M("sat_cnf",     recv_sat_cnf, NAME, STR("cmd",MAX_SAT_CNF_LEN)) \
  M("lte_cnf",     recv_lte_cnf, NAME, STR("cmd",MAX_LTE_CNF_LEN)) \
  M("map_cnf",     recv_map_cnf, NAME, STR("cmd",MAX_SAT_CNF_LEN)) \
  M("nat_cnf",     recv_nat_cnf, NAME, STR("cmd",MAX_PRINT_LEN)) \
  M("cnt_cnf",     recv_cnt_cnf, NAME, STR("cmd",MAX_PRINT_LEN)) \
  M("lan_cnf",     recv_lan_cnf, NAME, STR("cmd",MAX_PRINT_LEN)) \
  M("c2c_cnf",     recv_c2c_cnf, NAME, STR("cmd",MAX_PRINT_LEN)) \
  M("link_cnf",    recv_link_cnf, NAME, NUM_OR("num",-1), NUM_OR("up",-1)) \
  M("snf_add",     recv_snf_add, NAME, NUM("num"), NUM("val")) \
  M("pcap_open",   recv_pcap_open, NAME, NUM("num"), \
                   STR("filter",MAX_PCAP_FILTER_LEN), NUM("batch")) \
  M("pcap_close",  recv_pcap_close, NAME, NUM("num")) \
  M("item_pos",    recv_item_pos, NAME, NUM("x"), NUM("y")) \
  M("item_poseth", recv_item_poseth, NAME, NUM("num"), NUM("deg")) \
  M("item_note",   recv_item_note, NAME, STR("txt",MAX_PRINT_LEN)) \
  M("sav_vm",      recv_sav_vm, NAME, STR("path",MAX_PATH_LEN)) \
  M("vmcmd",       recv_vmcmd, NAME, NUM("cmd"), NUM("param")) \
  M("topo_small_event", recv_topo_small_event, NAME, \
                   STR("param1",MAX_PATH_LEN), STR("param2",MAX_PATH_LEN), \
                   NUM("evt")) \
  M("sync_wireshark_req",  recv_sync_wireshark_req, NAME, NUM("num"), \
                   NUM("cmd")) \
  M("sync_wireshark_resp", recv_sync_wireshark_resp, NAME, NUM("num"), \
                   NUM("status")) \
  M("c2c_add",     recv_c2c_add, NAME, unum(buf,"local_udp_ip"), \
                   STR("slave_net",MAX_NAME_LEN), unum(buf,"ip"), \
                   unum(buf,"port"), STR("passwd",MAX_NAME_LEN), \
                   unum(buf,"udp_ip"), unum(buf,"c2c_udp_port_low")) \
  M("c2c_create",  recv_c2c_peer_create, NAME, NUM("is_ack"), \
                   STR("mnet",MAX_NAME_LEN), STR("snet",MAX_NAME_LEN)) \
  M("c2c_conf",    recv_c2c_peer_conf, NAME, NUM("is_ack"), \
                   STR("mnet",MAX_NAME_LEN), STR("snet",MAX_NAME_LEN), \
                   unum(buf,"mip"), unum(buf,"sip"), unum(buf,"mport"), \
                   unum(buf,"sport")) \
  M("c2c_ping",    recv_c2c_peer_ping, NAME, NUM("status"))

static char *str(char *buf, char *key, char *out, int max)
{
  json_get_str(buf, key, out, max);
  return out;
}

static int num(char *buf, char *key, int val)
{
  json_get_int(buf, key, &val);
  return val;
}

#define M(ident, fct, ...) \
static int d_##fct(int llid, int tid, char *buf) \
{ (void) buf; fct(llid, tid, ##__VA_ARGS__); return 0; }
MESSAGES
#undef M

/* decode: 0, -1 for a message refused */
typedef struct t_msg
{
  char *ident;
  int (*decode)(int llid, int tid, char *buf);
} t_msg;

static const t_msg g_msg[] = {
#define M(ident, fct, ...) { ident, d_##fct },
  MESSAGES
#undef M
  { "list_commands_resp", decode_list_commands_resp },
  { "eventfull",          decode_eventfull },
  { "slowperiodic_qcow2", decode_slowperiodic_qcow2 },
  { "slowperiodic_cnt",   decode_slowperiodic_cnt },
  { "add_vm",             decode_add_vm },
  { "cnt_add",            decode_cnt_add },
  { "event_topo",         decode_event_topo },
  { NULL, NULL } };

static int doors_io_basic_decoder_one(int llid, int len, char *buf)
{
  char bound[MAX_CLOWNIX_BOUND_LEN];
  const t_msg *m = g_msg;
  uint64_t t0 = point_now();
  int rc;
  /* not a message of this layer: the caller tries its next decoder and says
     what none took */
  if ((len < 2) || (buf[0] != '{') || (buf[len-1] != '}') ||
      json_fctident(buf, bound))
    return -1;
  while (m->ident && strcmp(m->ident, bound))
    m++;
  if (!m->ident)
    return -1;
  /* Before the dispatch, so a message and the messages it causes come out in
     that order. */
  if (g_json_trace)
    g_json_trace(llid, 0, buf, len);
  rc = m->decode(llid, num(buf, "tid", 0), buf) ? DECODE_REFUSED : 0;
  channel_cb_label(bound, point_now() - t0);
  return rc;
}

/* a peer net speaks of its c2c, of nothing else of this net */
static int doors_io_c2c_peer_decoder_one(int llid, int len, char *buf)
{
  char bound[MAX_CLOWNIX_BOUND_LEN];
  if (json_fctident(buf, bound) || (strcmp(bound, "c2c_create") &&
      strcmp(bound, "c2c_conf") && strcmp(bound, "c2c_ping")))
    return -1;
  return doors_io_basic_decoder_one(llid, len, buf);
}

static int decode_objects(int llid, int len, char *buf,
                          int (*one)(int llid, int len, char *buf))
{
  int i, depth = 0, start = -1, in_str = 0, esc = 0;
  int rc, result = 0, decoded = 0;

  for (i = 0; i < len; i++)
    {
    char c = buf[i];
    if (in_str)
      {
      if (esc)
        esc = 0;
      else if (c == '\\')
        esc = 1;
      else if (c == '"')
        in_str = 0;
      continue;
      }
    if (c == '"')
      {
      in_str = 1;
      continue;
      }
    if (c == '{')
      {
      if (depth == 0)
        start = i;
      depth++;
      }
    else if (c == '}')
      {
      depth--;
      if ((depth == 0) && (start >= 0))
        {
        int obj_len = i - start + 1;
        char *obj = buf + start;
        if (start + obj_len < len)
          {
          char saved = obj[obj_len];
          obj[obj_len] = 0;
          rc = one(llid, obj_len, obj);
          obj[obj_len] = saved;
          }
        else
          {
          rc = one(llid, obj_len, obj);
          }
        decoded++;
        if (rc && !result)
          result = rc;
        start = -1;
        }
      }
    }
  if (decoded == 0)
    return one(llid, len, buf);
  return result;
}

int doors_io_basic_decoder(int llid, int len, char *buf)
{
  return decode_objects(llid, len, buf, doors_io_basic_decoder_one);
}

int doors_io_c2c_peer_decoder(int llid, int len, char *buf)
{
  return decode_objects(llid, len, buf, doors_io_c2c_peer_decoder_one);
}

/* Weak default for a receiver the linking process does not define. */
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define RECV_DEFAULT(name, args) \
__attribute__((weak)) void name args \
{ \
  static int count = 0; \
  if ((count % 1000) == 0) \
    KERR("WARNING %s reached a process that does not handle it", #name); \
  count += 1; \
}
RECV_DEFAULT(recv_a2b_add, (int llid, int tid, char *name))
RECV_DEFAULT(recv_sat_add, (int llid, int tid, char *name, int gw, int st))
RECV_DEFAULT(recv_a2b_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_sat_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_lte_add, (int llid, int tid, char *name, int enb, int pdn, int ue, int nr, int gnb))
RECV_DEFAULT(recv_lte_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_bt_add, (int llid, int tid, char *name))
RECV_DEFAULT(recv_map_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_add_lan_endp, (int llid, int tid, char *name, int num, char *lan))
RECV_DEFAULT(recv_add_vm, (int llid, int tid, t_topo_kvm *kvm))
RECV_DEFAULT(recv_c2c_add, (int llid, int tid, char *c2c_name, uint32_t local_udp_ip, char *slave_cloon, uint32_t ip, uint16_t port, char *passwd, uint32_t udp_ip, uint16_t c2c_udp_port_low))
RECV_DEFAULT(recv_c2c_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_c2c_peer_conf, (int llid, int tid, char *c2c_name, int is_ack, char *distant_cloon, char *local_cloon, uint32_t distant_udp_ip, uint32_t local_udp_ip, uint16_t distant_udp_port, uint16_t local_udp_port))
RECV_DEFAULT(recv_c2c_peer_create, (int llid, int tid, char *c2c_name, int is_ack, char *distant_cloon, char *local_cloon))
RECV_DEFAULT(recv_c2c_peer_ping, (int llid, int tid, char *c2c_name, int status))
RECV_DEFAULT(recv_cnt_add, (int llid, int tid, t_topo_cnt *cnt))
RECV_DEFAULT(recv_del_all, (int llid, int tid))
RECV_DEFAULT(recv_del_lan_endp, (int llid, int tid, char *name, int num, char *lan))
RECV_DEFAULT(recv_del_name, (int llid, int tid, char *name))
RECV_DEFAULT(recv_event_topo, (int llid, int tid, t_topo_info *topo))
RECV_DEFAULT(recv_event_topo_sub, (int llid, int tid))
RECV_DEFAULT(recv_eventfull, (int llid, int tid, int nb_endp, t_eventfull_endp *endp))
RECV_DEFAULT(recv_eventfull_sub, (int llid, int tid))
RECV_DEFAULT(recv_item_pos, (int llid, int tid, char *name, int x, int y))
RECV_DEFAULT(recv_item_poseth, (int llid, int tid, char *name, int num, int deg))
RECV_DEFAULT(recv_item_note, (int llid, int tid, char *name, char *txt))
RECV_DEFAULT(recv_kill_uml_clownix, (int llid, int tid))
RECV_DEFAULT(recv_cnt_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_images_req, (int llid, int tid))
RECV_DEFAULT(recv_lan_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_list_commands_req, (int llid, int tid))
RECV_DEFAULT(recv_list_commands_resp, (int llid, int tid, int qty, t_list_commands *list))
RECV_DEFAULT(recv_list_pid_req, (int llid, int tid))
RECV_DEFAULT(recv_nat_add, (int llid, int tid, char *name, char *ports))
RECV_DEFAULT(recv_nat_cnf, (int llid, int tid, char *name, char *cmd))
RECV_DEFAULT(recv_tool_req, (int llid, int tid, char *tool, char *args))
RECV_DEFAULT(recv_pcap_close, (int llid, int tid, char *name, int num))
RECV_DEFAULT(recv_pcap_open, (int llid, int tid, char *name, int num, char *filter, int batch))
RECV_DEFAULT(recv_phy_add, (int llid, int tid, char *name, int type))
RECV_DEFAULT(recv_sav_vm, (int llid, int tid, char *name, char *sav_vm_path))
RECV_DEFAULT(recv_slowperiodic_cnt, (int llid, int tid, int nb, t_slowperiodic *spic))
RECV_DEFAULT(recv_slowperiodic_qcow2, (int llid, int tid, int nb, t_slowperiodic *spic))
RECV_DEFAULT(recv_slowperiodic_sub, (int llid, int tid))
RECV_DEFAULT(recv_snf_add, (int llid, int tid, char *name, int num, int val))
RECV_DEFAULT(recv_link_cnf, (int llid, int tid, char *name, int num, int up))
RECV_DEFAULT(recv_status_ko, (int llid, int tid, char *reason))
RECV_DEFAULT(recv_status_ok, (int llid, int tid, char *txt))
RECV_DEFAULT(recv_sync_wireshark_req, (int llid, int tid, char *name, int num, int cmd))
RECV_DEFAULT(recv_sync_wireshark_resp, (int llid,int tid,char *name,int num,int status))
RECV_DEFAULT(recv_tap_add, (int llid, int tid, char *name))
RECV_DEFAULT(recv_topo_small_event, (int llid, int tid, char *name, char *param1, char *param2, int vm_evt))
RECV_DEFAULT(recv_topo_small_event_sub, (int llid, int tid))
RECV_DEFAULT(recv_trace_sub, (int llid, int tid, int kind, int sub_on))
RECV_DEFAULT(recv_vmcmd, (int llid, int tid, char *name, int vmcmd, int param))
RECV_DEFAULT(recv_work_dir_req, (int llid, int tid))

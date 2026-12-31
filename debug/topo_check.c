/* topo_check.c - the topology that the server sends to the canvas, read back by
   json_interface.c as it was written: containers and machines of 0 to 4 eths
   and 0 to 3 radios in a random order, texts of a user with quotes and braces,
   a user of a windows domain. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "io_clownix.h"
#include "lib_topo.h"
#include "rpc_clownix.h"
#include "json_interface.h"

#define ROUNDS 2000
#define NB 5
static t_topo_info g_t;
static t_topo_cnt g_cnt[NB];
static t_topo_kvm g_kvm[NB];
static char g_buf[200000];
static int g_len, g_seen, g_bad;

static void tx(int llid, int len, char *buf)
{
  (void) llid;
  memcpy(g_buf, buf, len);
  g_len = len;
  g_buf[len] = 0;
}

#define SAME(what, ok) do { if (!(ok)) { g_bad += 1; \
  printf("topo_check: %s: %s read otherwise\n", m->name, what); } } while (0)
#define MACHINE \
  SAME("its number", m->vm_id == w->vm_id); \
  SAME("its name", !strcmp(m->name, w->name)); \
  SAME("its eths", (m->nb_tot_eth == w->nb_tot_eth) && \
       (!memcmp(m->eth_table, w->eth_table, sizeof(m->eth_table)))); \
  SAME("its airs", (m->nb_tot_nb_vwif == w->nb_tot_nb_vwif) && \
       (!memcmp(m->vwif_air, w->vwif_air, sizeof(m->vwif_air)))); \
  SAME("their captures", !memcmp(m->vwif_endp_type, w->vwif_endp_type, \
                                 sizeof(m->vwif_endp_type)))

void recv_event_topo(int llid, int tid, t_topo_info *topo)
{
  int i;
  (void) llid;
  (void) tid;
  g_seen += 1;
  if (strcmp(topo->clc.username, g_t.clc.username))
    {
    g_bad += 1;
    printf("topo_check: the user %s read as %s\n", g_t.clc.username,
           topo->clc.username);
    }
  for (i = 0; i < NB; i++)
    {
    t_topo_cnt *m = &(topo->cnt[i]), *w = &(g_cnt[i]);
    MACHINE;
    SAME("its variables", !strcmp(m->startup_env, w->startup_env));
    SAME("its volumes", !strcmp(m->vmount, w->vmount));
    }
  for (i = 0; i < NB; i++)
    {
    t_topo_kvm *m = &(topo->kvm[i]), *w = &(g_kvm[i]);
    MACHINE;
    SAME("its disk", !strcmp(m->rootfs_used, w->rootfs_used));
    }
}

static void machine(char *name, int *eth, int *vwif, t_eth_table *tab,
                    char air[MAX_VWIF][MAX_NAME_LEN], int *endp)
{
  int j, k;
  *eth = rand() % 5;
  *vwif = rand() % 4;
  for (j = 0; j < *eth; j++)
    {
    tab[j].endp_type = rand() % 30;
    tab[j].link_down = rand() % 2;
    for (k = 0; k < 6; k++)
      tab[j].mac_addr[k] = rand();
    snprintf(tab[j].vhost_ifname, MAX_NAME_LEN, "_k_%s_%d", name, j);
    }
  for (j = 0; j < *vwif; j++)
    {
    if (rand() % 4)
      snprintf(air[j], MAX_NAME_LEN, "air%d", rand() % 100);
    endp[j] = rand() % 30;
    }
}

int main(void)
{
  static const char *text[] = { "", "A=1 B=}", "say=\"a } b\"", "{x\\y}" };
  int r, i;
  doors_io_basic_json_init(tx);
  strcpy(g_t.clc.username, "DOMAIN\\nora");
  for (r = 0; (r < ROUNDS) && (!g_bad); r++)
    {
    memset(g_cnt, 0, sizeof(g_cnt));
    memset(g_kvm, 0, sizeof(g_kvm));
    for (i = 0; i < NB; i++)
      {
      t_topo_cnt *c = &(g_cnt[i]);
      t_topo_kvm *k = &(g_kvm[i]);
      snprintf(c->name, MAX_NAME_LEN, "cnt%d", i);
      snprintf(k->name, MAX_NAME_LEN, "kvm%d", i);
      c->vm_id = 1 + i;
      k->vm_id = 100 + i;
      strcpy(c->image, "trixie");
      strcpy(c->startup_env, text[rand() % 4]);
      strcpy(c->vmount, text[rand() % 4]);
      strcpy(k->rootfs_used, "/bulk/trixie.qcow2");
      machine(c->name, &(c->nb_tot_eth), &(c->nb_tot_nb_vwif), c->eth_table,
              c->vwif_air, c->vwif_endp_type);
      machine(k->name, &(k->nb_tot_eth), &(k->nb_tot_nb_vwif), k->eth_table,
              k->vwif_air, k->vwif_endp_type);
      }
    g_t.nb_cnt = g_t.nb_kvm = NB;
    g_t.cnt = g_cnt;
    g_t.kvm = g_kvm;
    send_event_topo(1, 1, &g_t);
    if (doors_io_basic_decoder(1, g_len, g_buf))
      {
      printf("topo_check: a topology refused: %.300s\n", g_buf);
      g_bad += 1;
      }
    }
  if (g_bad || (g_seen != ROUNDS))
    return 1;
  printf("the topology: %d nets read back as they were sent\n", g_seen);
  return 0;
}

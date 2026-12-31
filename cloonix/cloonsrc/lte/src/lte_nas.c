/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* NAS of TS 24.301 byte for byte: attach with authentication and the nas
   security mode, the default bearer of its pdn, its dedicated bearer,
   service request, detach; the ue and its usim on one side, the mme and
   its hss on the other. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

#define PD_ESM 0x02
#define ATTACH_REQ 0x41
#define ATTACH_ACC 0x42
#define ATTACH_CMP 0x43
#define ATTACH_REJ 0x44
#define DETACH_REQ 0x45
#define DETACH_ACC 0x46
#define SERVICE_REJ 0x4e
#define AUTH_REQ 0x52
#define AUTH_RESP 0x53
#define AUTH_REJ 0x54
#define AUTH_FAIL 0x5c
#define SMC 0x5d
#define SMC_CMP 0x5e
#define PDN_CONN_REQ 0xd0
#define ACT_DEF_REQ 0xc1
#define ACT_DEF_ACC 0xc2
#define ACT_DED_REQ 0xc5
#define ACT_DED_ACC 0xc6
#define TFT_CREATE 1
#define TFT_BOTH 3
#define KBPS_128 0x48
#define CAUSE_IMSI_UNKNOWN 2
#define CAUSE_IMPLICIT_DETACH 10

/* imsi digits into an eps mobile identity, after its length; the bytes */
static int imsi_put(char *imsi, uint8_t *d)
{
  int n = strlen(imsi), i, k = 2;
  d[1] = (uint8_t) (((imsi[0] - '0') << 4) | ((n & 1) ? 0x08 : 0) | 0x01);
  for (i = 1; i < n; i += 2)
    d[k++] = (uint8_t) ((imsi[i] - '0') |
                        ((i + 1 < n) ? ((imsi[i + 1] - '0') << 4) : 0xf0));
  d[0] = (uint8_t) (k - 1);
  return k;
}

static int imsi_get(uint8_t *d, int len, char *imsi)
{
  int i, k = 0;
  if ((len < 1) || ((d[0] & 0x07) != 0x01) || (len > 8))
    return -1;
  imsi[k++] = (char) ('0' + (d[0] >> 4));
  for (i = 1; i < len; i++)
    {
    imsi[k++] = (char) ('0' + (d[i] & 0x0f));
    if ((d[i] >> 4) != 0x0f)
      imsi[k++] = (char) ('0' + (d[i] >> 4));
    }
  imsi[k] = 0;
  return 0;
}

/* label encoding of TS 23.003 9.1, after its length; the bytes */
int apn_put(char *apn, uint8_t *d)
{
  int n = 0, k = 1, i, len = strlen(apn);
  for (i = 0; i <= len; i++)
    if ((apn[i] == '.') || (!apn[i]))
      {
      d[k] = (uint8_t) n;
      k += n + 1;
      n = 0;
      }
    else
      d[k + 1 + n++] = (uint8_t) apn[i];
  d[0] = (uint8_t) (k - 1);
  return k;
}

/* a temporary identity: its type, the plmn, the core that gave it */
int guti_put(int type, uint32_t core, uint32_t tmsi, uint8_t *d)
{
  int n = 0;
  PUT(d, n, type);
  plmn_bytes(g_lte.mcc, g_lte.mnc, d + n);
  n += 3;
  PUT(d, n, core >> 16, B16(core), B32(tmsi));
  return n;
}

uint32_t tmsi_new(int u)
{
  return 0xc0000000u | ((uint32_t) u << 16) | (rnd() & 0xffff);
}

/* a plain message protected: sht 1 to 4, ciphered by 2 and 4, the counts of
   its direction; BEARER 1 in an nr, the 3gpp access */
int nas_protect(t_nsec *s, int sht, int dl, uint8_t *plain, int len,
                uint8_t *out)
{
  uint32_t *cnt = dl ? &(s->dl) : &(s->ul);
  int h = g_rat_item->nas_hdr;
  if (h == 7)
    {
    out[0] = EPD_MM;
    out[1] = (uint8_t) sht;
    }
  else
    out[0] = (uint8_t) ((sht << 4) | PD_EMM);
  out[h - 1] = (uint8_t) *cnt;
  memcpy(out + h, plain, len);
  if (!(sht & 1))
    eea(s->eea, s->k_enc, *cnt, h - 6, dl, out + h, len);
  eia(s->eia, s->k_int, *cnt, h - 6, dl, out + h - 1, len + 1, out + h - 5);
  *cnt += 1;
  return len + h;
}

/* a received message: plain, or checked and deciphered; its plain bytes
   in out, -1 a mac that fails, -2 protected with no security */
int nas_unprotect(t_nsec *s, int dl, uint8_t *d, int len, uint8_t *out)
{
  uint32_t *cnt = dl ? &(s->dl) : &(s->ul), c;
  uint8_t mac[4];
  int h = g_rat_item->nas_hdr, sht;
  if ((len < h - 4) || (len > LTE_NAS_MAX))
    return -1;
  sht = (h == 6) ? d[0] >> 4 : (d[0] == EPD_MM) ? d[1] & 0x0f :
        (d[0] == EPD_SM) ? 0 : -1;
  if (sht == 0)
    {
    memcpy(out, d, len);
    return len;
    }
  if ((sht < 0) || (sht > 4) || (len < 2 * h - 4))
    return -1;
  if (!s->on)
    return -2;
  c = (*cnt & ~0xffu) | d[h - 1];
  if (c < *cnt)
    c += 0x100;
  eia(s->eia, s->k_int, c, h - 6, dl, d + h - 1, len - h + 1, mac);
  if (memcmp(mac, d + h - 5, 4))
    return -1;
  memcpy(out, d + h, len - h);
  if (!(sht & 1))
    eea(s->eea, s->k_enc, c, h - 6, dl, out, len - h);
  *cnt = c + 1;
  return len - h;
}

/* the cause of a nas message refused by its unprotect, n its return */
const char *nas_why(int n)
{
  if (n == -2)
    return "protected and no security context";
  if (n < 0)
    return "a header or a mac wrong";
  return "too short";
}

/* the nas keys of KASME or KAMF, the integrity of the family of the
   cipher, eia2 or nia2 under the null one */
void nas_keys(t_nsec *s, uint8_t *kasme, int eea)
{
  memcpy(s->kasme, kasme, 32);
  g_rat_item->key_alg(kasme, 1, eea, s->k_enc);
  g_rat_item->key_alg(kasme, 2, eia_of(eea), s->k_int);
  s->eea = eea;
  s->eia = eia_of(eea);
  s->ul = 0;
  s->dl = 0;
  s->on = 1;
}

/* the ue */

void usim_defaults(t_ue *ue, int k)
{
  static const uint8_t key[16] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66,
    0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
  static const uint8_t opc[16] = { 0x63, 0xbf, 0xa5, 0x0e, 0xe6, 0x52, 0x33,
    0x65, 0xff, 0x14, 0xc1, 0xf4, 0x5f, 0x88, 0x73, 0x7d };
  snprintf(ue->imsi, sizeof(ue->imsi), "%03d%02d%010d", g_lte.mcc,
           g_lte.mnc, k);
  memcpy(ue->k, key, 16);
  memcpy(ue->opc, opc, 16);
  ue->usim_k_set = 0;
  ue->sqn = 0;
}

/* a message of the ue or of its core, protected but by an sht of 0 */
static int nas_out(t_nsec *s, int dl, uint8_t *plain, int len, int sht,
                   uint8_t *out)
{
  if (sht)
    return nas_protect(s, sht, dl, plain, len, out);
  memcpy(out, plain, len);
  return len;
}

void ue_send_nas(int u, uint8_t *plain, int len, int sht)
{
  uint8_t out[LTE_NAS_MAX];
  ue_nas_up(u, out, nas_out(&(g_lte.ue[u].nsec), 0, plain, len, sht, out));
}

void core_send_nas(int u, uint8_t *plain, int len, int sht)
{
  t_emm *m = &(g_lte.emm[u]);
  uint8_t out[LTE_NAS_MAX];
  int n = nas_out(&(m->nsec), 1, plain, len, sht, out);
  s1_send(s1_dl_nas, m->enb, 0, u, 0, 0, 0, out, n);
}

/* refused by msg: said by the core as it sent it, tried again later */
void ue_nas_refused(int u, int msg)
{
  t_ue *ue = &(g_lte.ue[u]);
  ev_add(ev_reject, u, ue->cell, msg);
  ue->emm = emm_dereg;
  ue->ip = 0;
  ue->sess = 0;
  memset(&(ue->tft), 0, sizeof(t_tft));
  ue->ip6on = 0;
  ue->guti = 0;
  ue->nsec.on = 0;
  ue->nas_t = g_lte.now + T3411_US;
}

int nas_attach_req(int u, uint8_t *out)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_pdn *p = &(g_lte.pdn[ue->apn]);
  int n = 0, e;
  PUT(out, n, PD_EMM, ATTACH_REQ, 0x71);
  n += imsi_put(ue->imsi, out + n);
  PUT(out, n, 2, 0xa0, 0x20);
  e = n;
  n += 2;
  PUT(out, n, PD_ESM, 0x01, PDN_CONN_REQ, p->v6 ? 0x31 : 0x11, 0x28);
  n += apn_put(p->apn, out + n);
  put16(out + e, n - e - 2);
  ue->nsec.on = 0;
  memset(&(ue->tft), 0, sizeof(t_tft));
  ue->ip6on = 0;
  return n;
}

/* TS 24.301 9.9.3.28: ksi and seq, the short mac of the ul count */
int nas_service_req(int u, uint8_t *out)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t mac[4];
  out[0] = 0xc7;
  out[1] = (uint8_t) (ue->nsec.ul & 0x1f);
  eia(ue->nsec.eia, ue->nsec.k_int, ue->nsec.ul, 0, 0, out, 2, mac);
  out[2] = mac[2];
  out[3] = mac[3];
  ue->nsec.ul += 1;
  return 4;
}

/* switch off, its guti */
int nas_detach_req(int u, uint8_t *out)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[32];
  int n = 0;
  PUT(plain, n, PD_EMM, DETACH_REQ, 0x09, 11);
  n += guti_put(0xf6, 0x011a, ue->mtmsi, plain + n);
  if (!ue->nsec.on)
    {
    memcpy(out, plain, n);
    return n;
    }
  return nas_protect(&(ue->nsec), 2, 0, plain, n, out);
}

static void ue_auth(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t *autn = d + 20, res[8], ck[16], ik[16], out[64], fail[17];
  int f, n = 0;
  if ((len < 36) || (d[19] != 16))
    {
    warn_bound("an authentication request of a bad length, ignored", u);
    return;
    }
  out[n++] = PD_EMM;
  f = aka_usim(u, d + 3, autn, res, ck, ik, fail);
  if (f)
    {
    out[n++] = AUTH_FAIL;
    memcpy(out + n, fail, f);
    ue_send_nas(u, out, n + f, 0);
    return;
    }
  kasme_of(ck, ik, autn, g_lte.mcc, g_lte.mnc, ue->nsec.kasme);
  ue->nsec.on = 0;
  PUT(out, n, AUTH_RESP, 8);
  memcpy(out + n, res, 8);
  n += 8;
  ue->emm = emm_auth;
  ue_send_nas(u, out, n, 0);
}

static void ue_smc(int u, uint8_t *raw, int rlen)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[LTE_NAS_MAX], out[2] = { PD_EMM, SMC_CMP };
  t_nsec s;
  int n, eea;
  if (rlen < 12)
    {
    warn_bound("a security mode command of a bad length, ignored", u);
    return;
    }
  eea = (raw[8] >> 4) & 7;
  memset(&s, 0, sizeof(s));
  nas_keys(&s, ue->nsec.kasme, eea);
  n = nas_unprotect(&s, 1, raw, rlen, plain);
  if (n < 0)
    {
    KERR("WARNING %s %s ue%d: a security mode command of a mac that "
         "fails, ignored", get_item_kind(), get_item_name(), u);
    return;
    }
  ue->nsec = s;
  ue->emm = emm_smc;
  ue_send_nas(u, out, 2, 4);
}

/* the ip of its pdn and its guti from the attach accept */
static void ue_attach_accept(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t out[16], *esm;
  int p = 3, el, i, q, apnl, pal, n = 0;
  if (len < 12)
    goto bad;
  p += 1;
  p += 1 + d[p];
  if (p + 2 > len)
    goto bad;
  el = get16(d + p);
  esm = d + p + 2;
  if ((p + 2 + el > len) || (el < 6) || (esm[2] != ACT_DEF_REQ))
    goto bad;
  q = 3;
  q += 1 + esm[q];
  apnl = esm[q];
  q += 1 + apnl;
  pal = (q < el) ? esm[q] : 0;
  if ((q + 1 + pal > el) || (!(((pal == 5) && ((esm[q + 1] & 7) == 1)) ||
                               ((pal == 13) && ((esm[q + 1] & 7) == 3)))))
    goto bad;
  ue->ip = get32(esm + q + 2 + pal - 5);
  if (pal == 13)
    memcpy(ue->iid, esm + q + 2, 8);
  for (i = p + 2 + el; i + 12 <= len; )
    {
    if (d[i] == 0x50)
      {
      ue->mtmsi = get32(d + i + 9);
      ue->guti = 1;
      break;
      }
    i += 2 + d[i + 1];
    }
  ue->emm = emm_reg;
  ue->nas_try = 0;
  ev_add(ev_attach, u, ue->cell, (int) (ue->ip & 0xff));
  PUT(out, n, PD_EMM, ATTACH_CMP, B16(3), (LTE_EBI << 4) | PD_ESM, 0x01,
      ACT_DEF_ACC);
  ue_send_nas(u, out, n, 2);
  if (pal == 13)
    ip6_ue_attached(u);
  return;
bad:
  warn_bound("an attach accept the ue cannot read, ignored", u);
}

/* nf packet filters into t, one protocol and one range of ports, that of
   the ue or of its peer: those of a tft of TS 24.008 10.5.6.12, a header of
   3 bytes each, or of a qos rule of TS 24.501 9.11.4.13, of 2; the bytes
   read, -1 one the ue cannot read */
int filters_get(uint8_t *d, int len, int nf, int head, t_tft *t)
{
  int f, p = 0, e, ty;
  for (f = 0; f < nf; f++)
    {
    p += head;
    if ((p > len) || (p + d[p - 1] > len))
      return -1;
    for (e = p + d[p - 1]; p < e; )
      {
      ty = d[p++];
      if ((ty == TFT_PROTO) && (p + 1 <= e))
        t->proto = d[p++];
      else if (((ty == TFT_LOCAL) || (ty == TFT_REMOTE)) && (p + 4 <= e))
        {
        t->lo = get16(d + p);
        t->hi = get16(d + p + 2);
        p += 4;
        }
      else if ((ty != TFT_ALL) || (head == 3))
        return -1;
      }
    }
  return p;
}

/* the dedicated bearer of the network: its qci and its tft kept, the
   accept */
static void ue_ded(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_tft t;
  uint8_t out[3] = { (LTE_EBI2 << 4) | PD_ESM, d[1], ACT_DED_ACC };
  int q = 4;
  memset(&t, 0, sizeof(t));
  if ((len < 8) || ((d[0] >> 4) != LTE_EBI2) || ((d[3] & 0x0f) != LTE_EBI) ||
      (q + 1 + d[q] > len) || (d[q] < 1))
    goto bad;
  t.qci = d[q + 1];
  q += 1 + d[q];
  if ((t.qci < 1) || (t.qci > 9) || (d[q] < 1) || (q + 1 + d[q] > len) ||
      ((d[q + 1] & 0xf0) != (TFT_CREATE << 5)) ||
      (filters_get(d + q + 2, d[q] - 1, d[q + 1] & 0x0f, 3, &t) < 1) ||
      (!t.hi))
    goto bad;
  ue->tft = t;
  ue_send_nas(u, out, 3, 2);
  return;
bad:
  warn_bound("an activate dedicated bearer request the ue cannot read, "
             "ignored", u);
}

/* a dl nas message at the ue */
void nas_ue_rx(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[LTE_NAS_MAX];
  int n, sht;
  if ((len < 2) || (len > LTE_NAS_MAX))
    {
    warn_bound("a nas message of a bad length at the ue, ignored", u);
    return;
    }
  sht = d[0] >> 4;
  if (sht == 3)
    {
    ue_smc(u, d, len);
    return;
    }
  n = nas_unprotect(&(ue->nsec), 1, d, len, plain);
  if (n < 2)
    {
    KERR("WARNING %s %s ue%d: a nas message that fails its check, %s, "
         "ignored", get_item_kind(), get_item_name(), u, nas_why(n));
    return;
    }
  if ((plain[0] & 0x0f) == PD_ESM)
    {
    if ((n >= 3) && (plain[2] == ACT_DED_REQ))
      ue_ded(u, plain, n);
    else
      warn_bound("an esm message the ue does not know, ignored", u);
    return;
    }
  switch (plain[1])
    {
    case AUTH_REQ:
      ue_auth(u, plain, n);
      break;
    case ATTACH_ACC:
      ue_attach_accept(u, plain, n);
      break;
    case ATTACH_REJ:
    case AUTH_REJ:
    case SERVICE_REJ:
      ue_nas_refused(u, plain[1]);
      break;
    case DETACH_ACC:
      break;
    default:
      warn_bound("a nas message the ue does not know, ignored", u);
    }
}

/* the mme and the hss */

static void mme_reject(int u, int msg, int cause, const char *why)
{
  uint8_t out[3] = { PD_EMM, (uint8_t) msg, (uint8_t) cause };
  KERR("WARNING %s %s ue%d: the mme refuses it, %s: %s", get_item_kind(),
       get_item_name(), u,
       (msg == AUTH_REJ) ? "an authentication reject" : "an attach reject",
       why);
  core_send_nas(u, out, (msg == AUTH_REJ) ? 2 : 3, 0);
  g_lte.emm[u].state = emm_dereg;
  s1_send(s1_release_cmd, g_lte.emm[u].enb, 0, u, 0, g_lte.emm[u].conn, 0,
          NULL, 0);
}

/* an authentication vector of the subscriber, its request */
static void mme_auth(int u)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t ck[16], ik[16], out[40];
  int n = 0;
  aka_vector(ue, m, ck, ik);
  kasme_of(ck, ik, m->autn, g_lte.mcc, g_lte.mnc, m->kasme);
  PUT(out, n, PD_EMM, AUTH_REQ, 0x00);
  memcpy(out + n, m->rand, 16);
  n += 16;
  out[n++] = 16;
  memcpy(out + n, m->autn, 16);
  n += 16;
  m->state = emm_auth;
  m->nsec.on = 0;
  core_send_nas(u, out, n, 0);
}

/* the hss: a synchronisation failure, the sqn of the usim if its mac-s
   holds */
static void mme_resync(int u, uint8_t *auts)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue = &(g_lte.ue[u]);
  if (aka_resync(ue, m, auts))
    {
    mme_reject(u, AUTH_REJ, 0, "a synchronisation failure of a bad mac-s");
    return;
    }
  mme_auth(u);
}

/* its address: static, or the one of its index in the pool of a pdn */
uint32_t core_ue_ip(int u, int pn)
{
  t_ue *ue = &(g_lte.ue[u]);
  return ue->ip_static ? ue->ip_static : pool_ip(pn, u);
}

/* the attach accept and its default bearer, in the context setup */
static void mme_accept(int c, int u)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue = &(g_lte.ue[u]);
  t_pdn *p = &(g_lte.pdn[ue->apn]);
  uint8_t plain[LTE_NAS_MAX], out[LTE_NAS_MAX + 32], kenb[32];
  int n = 0, e, len;
  m->ip = core_ue_ip(u, ue->apn);
  m->apn = ue->apn;
  m->mtmsi = tmsi_new(u);
  if (!m->teid_ul)
    m->teid_ul = g_lte.teid_next++;
  PUT(plain, n, PD_EMM, ATTACH_ACC, 0x01, 0x21, 6, 0x00);
  plmn_bytes(g_lte.mcc, g_lte.mnc, plain + n);
  n += 3;
  PUT(plain, n, B16(g_lte.tac));
  e = n;
  n += 2;
  PUT(plain, n, (LTE_EBI << 4) | PD_ESM, 0x01, ACT_DEF_REQ, 1, 9);
  n += apn_put(p->apn, plain + n);
  m->v6 = p->v6;
  PUT(plain, n, p->v6 ? 13 : 5, p->v6 ? 0x03 : 0x01);
  if (p->v6)
    {
    ip6_iid(u, plain + n);
    n += 8;
    }
  PUT(plain, n, B32(m->ip), 0x27, 8, 0x80, B16(0x000d), 4, B32(p->dns));
  put16(plain + e, n - e - 2);
  PUT(plain, n, 0x50, 11);
  n += guti_put(0xf6, 0x011a, m->mtmsi, plain + n);
  kenb_of(m->kasme, m->nsec.ul - 1, kenb);
  memcpy(out, kenb, 32);
  len = nas_protect(&(m->nsec), 2, 1, plain, n, out + 32);
  m->state = emm_accept;
  m->enb = c;
  s1_send(s1_ctx_setup, c, 0, u, 1, 0, m->teid_ul, out, len + 32);
}

/* the dedicated bearer of the pdn of a registered and connected ue: its
   qci, 128 kbit/s each way when of a guaranteed bit rate, a tft of two
   filters of its ports, the ue's and its peer's, in an e-rab setup */
static void mme_ded(int u)
{
  t_emm *m = &(g_lte.emm[u]);
  t_tft *t = &(m->tft);
  uint8_t plain[64], out[LTE_NAS_MAX];
  int n = 0, f, len;
  if ((m->state != emm_reg) || (!m->s1) || m->ded ||
      (!g_lte.pdn[m->apn].bearer.qci))
    return;
  if (!m->teid_ul2)
    m->teid_ul2 = g_lte.teid_next++;
  *t = g_lte.pdn[m->apn].bearer;
  m->ded = 1;
  PUT(plain, n, (LTE_EBI2 << 4) | PD_ESM, 0, ACT_DED_REQ, LTE_EBI,
      qci_gbr(t->qci) ? 5 : 1, t->qci);
  if (qci_gbr(t->qci))
    for (f = 0; f < 4; f++)
      plain[n++] = KBPS_128;
  PUT(plain, n, 1 + 2 * (3 + (t->proto ? 2 : 0) + 5), (TFT_CREATE << 5) | 2);
  for (f = 0; f < 2; f++)
    {
    PUT(plain, n, (TFT_BOTH << 4) | (f + 1), f, (t->proto ? 2 : 0) + 5);
    if (t->proto)
      {
      PUT(plain, n, TFT_PROTO, t->proto);
      }
    PUT(plain, n, f ? TFT_REMOTE : TFT_LOCAL, B16(t->lo), B16(t->hi));
    }
  len = nas_protect(&(m->nsec), 2, 1, plain, n, out);
  s1_send(s1_erab_setup, m->enb, 0, u, t->qci, 0, m->teid_ul2, out, len);
}

static void mme_service_refused(int c, int u, int cause, const char *why)
{
  uint8_t out[3] = { PD_EMM, SERVICE_REJ, (uint8_t) cause };
  KERR("WARNING %s %s ue%d: a service request of %s, refused",
       get_item_kind(), get_item_name(), u, why);
  g_lte.emm[u].enb = c;
  core_send_nas(u, out, 3, 0);
  s1_send(s1_release_cmd, c, 0, u, 0, g_lte.emm[u].conn, 0, NULL, 0);
}

static void mme_service(int c, int u, uint8_t *d, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  uint8_t mac[4], kenb[36];
  uint32_t cnt;
  if ((len != 4) || (m->state != emm_reg) || (!m->nsec.on))
    {
    mme_service_refused(c, u, CAUSE_IMPLICIT_DETACH, "no registered context");
    return;
    }
  cnt = (m->nsec.ul & ~0x1fu) | (d[1] & 0x1f);
  if (cnt < m->nsec.ul)
    cnt += 0x20;
  eia(m->nsec.eia, m->nsec.k_int, cnt, 0, 0, d, 2, mac);
  if ((mac[2] != d[2]) || (mac[3] != d[3]))
    {
    mme_service_refused(c, u, 9, "a short mac that fails");
    return;
    }
  m->nsec.ul = cnt + 1;
  core_at(c, u);
  m->paging = 0;
  kenb_of(m->kasme, cnt, kenb);
  ev_add(ev_service, u, c, 0);
  if (m->ded == 2)
    {
    put32(kenb + 32, m->teid_ul2);
    s1_send(s1_ctx_setup, c, 0, u, 0, m->tft.qci, m->teid_ul, kenb, 36);
    }
  else
    s1_send(s1_ctx_setup, c, 0, u, 0, 0, m->teid_ul, kenb, 32);
}

void core_at(int c, int u)
{
  g_lte.emm[u].enb = c;
  g_lte.emm[u].s1 = 1;
}

/* The accept went to the ue and its connection ended before the complete:
   it is in, or it registers again. */
static void complete_lost(t_emm *m)
{
  if (m->state == emm_accept)
    m->state = emm_reg;
}

/* a new connection of a ue, that of another cell released */
void mme_connected(int c, int u, int conn)
{
  t_emm *m = &(g_lte.emm[u]);
  complete_lost(m);
  if (m->s1 && (m->enb != c))
    {
    s1_send(s1_release_cmd, m->enb, 0, u, 0, m->conn, 0, NULL, 0);
    m->s1 = 0;
    }
  m->conn = conn;
}

void core_detach(int u, int notify)
{
  t_emm *m = &(g_lte.emm[u]);
  if (m->state == emm_dereg)
    return;
  ev_add(ev_detach, u, m->enb, 0);
  m->state = emm_dereg;
  m->ip = 0;
  m->v6 = 0;
  m->sess = 0;
  m->teid_dl = 0;
  m->scg = 0;
  m->ded = 0;
  m->teid_dl2 = 0;
  memset(&(m->tft), 0, sizeof(t_tft));
  m->paging = 0;
  m->nsec.on = 0;
  pq_flush(&(m->pagq));
  if (notify && m->s1)
    s1_send(s1_release_cmd, m->enb, 0, u, 1, m->conn, 0, NULL, 0);
  m->s1 = 0;
}

/* the first message of a new s1 connection */
void mme_initial(int c, int u, uint8_t *d, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  char imsi[20];
  int k;
  if (len < 2)
    {
    warn_bound("an initial ue message of no nas, ignored", u);
    return;
    }
  if ((d[0] >> 4) == 12)
    {
    mme_service(c, u, d, len);
    return;
    }
  core_at(c, u);
  if (((d[0] & 0x0f) == PD_EMM) && ((d[0] >> 4) == 0) &&
      (d[1] == ATTACH_REQ) && (len > 4) && (d[3] + 4 <= len) &&
      (!imsi_get(d + 4, d[3], imsi)))
    {
    for (k = 1; k <= g_lte.nb_ue; k++)
      if (!strcmp(imsi, g_lte.ue[k].imsi))
        break;
    if (k != u)
      {
      mme_reject(u, ATTACH_REJ, CAUSE_IMSI_UNKNOWN,
                 "its imsi is not the one of its subscription");
      return;
      }
    if (m->state != emm_dereg)
      core_detach(u, 0);
    m->s1 = 1;
    m->enb = c;
    mme_auth(u);
    return;
    }
  mme_ul_nas(c, u, d, len);
}

/* an uplink nas message of a ue */
void mme_ul_nas(int c, int u, uint8_t *d, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  uint8_t plain[LTE_NAS_MAX], out[48];
  int n, sht = d[0] >> 4, eea = g_lte.eea;
  if ((len < 2) || (len > LTE_NAS_MAX))
    {
    warn_bound("a nas message of a bad length at the mme, ignored", u);
    return;
    }
  if (sht == 12)
    {
    mme_service(c, u, d, len);
    return;
    }
  n = nas_unprotect(&(m->nsec), 0, d, len, plain);
  if (n < 2)
    {
    KERR("WARNING %s %s ue%d: a nas message that fails its check at the "
         "mme, %s, ignored", get_item_kind(), get_item_name(), u,
         nas_why(n));
    return;
    }
  if ((plain[0] & 0x0f) == PD_ESM)
    {
    if ((n >= 3) && (plain[2] == ACT_DED_ACC) && m->ded &&
        ((plain[0] >> 4) == LTE_EBI2))
      m->ded = 2;
    else
      warn_bound("an esm message the mme does not await, ignored", u);
    return;
    }
  switch (plain[1])
    {
    case AUTH_RESP:
      if ((m->state != emm_auth) || (n < 11) || (plain[2] != 8) ||
          memcmp(plain + 3, m->xres, 8))
        {
        mme_reject(u, AUTH_REJ, 0, "an authentication response not the one "
                   "expected");
        break;
        }
      nas_keys(&(m->nsec), m->kasme, eea);
      n = 0;
      PUT(out, n, PD_EMM, SMC, (eea << 4) | eia_of(eea), 0x00, 2, 0xa0, 0x20);
      m->state = emm_smc;
      core_send_nas(u, out, n, 3);
      break;
    case AUTH_FAIL:
      if ((n >= 19) && (plain[2] == CAUSE_SYNCH_FAIL) && (plain[3] == 0x30))
        mme_resync(u, plain + 5);
      else
        mme_reject(u, AUTH_REJ, 0, "the ue failed the authentication");
      break;
    case SMC_CMP:
      if (m->state != emm_smc)
        warn_bound("a security mode complete out of its procedure, "
                   "ignored", u);
      else
        mme_accept(c, u);
      break;
    case ATTACH_CMP:
      if (m->state == emm_accept)
        {
        m->state = emm_reg;
        mme_ded(u);
        }
      else
        warn_bound("an attach complete out of its procedure, ignored", u);
      break;
    case DETACH_REQ:
      core_detach(u, 1);
      break;
    default:
      warn_bound("a nas message the mme does not know, ignored", u);
    }
}

void mme_ctx_setup_resp(int c, int u, uint32_t teid_dl, uint32_t teid_dl2)
{
  t_emm *m = &(g_lte.emm[u]);
  m->dl_enb = c;
  m->teid_dl = teid_dl;
  m->teid_dl2 = teid_dl2;
  m->scg = 0;
  m->s1 = 1;
  sgw_flush_paging(u);
  mme_ded(u);
}

void mme_erab_setup_resp(int c, int u, uint32_t teid_dl2)
{
  t_emm *m = &(g_lte.emm[u]);
  if ((!m->ded) || (m->enb != c))
    {
    warn_bound("an e-rab setup response of no activation under way, "
               "ignored", u);
    return;
    }
  m->teid_dl2 = teid_dl2;
}

/* inactivity or a radio failure at the cell: the ue goes idle */
void mme_release_req(int c, int u, int conn)
{
  t_emm *m = &(g_lte.emm[u]);
  s1_send(s1_release_cmd, c, 0, u, 0, conn, 0, NULL, 0);
  if ((m->enb == c) && (m->conn == conn))
    {
    complete_lost(m);
    m->s1 = 0;
    m->teid_dl = 0;
    m->scg = 0;
    m->teid_dl2 = 0;
    if (m->ded == 1)
      m->ded = 0;
    }
}

/* the tunnels moved to the target, the s1 there even after a release of
   the source; an activation not ended done again */
void mme_path_switch(int c, int u, int conn, uint32_t teid_dl,
                     uint32_t teid_dl2)
{
  t_emm *m = &(g_lte.emm[u]);
  m->conn = conn;
  m->enb = c;
  m->dl_enb = c;
  m->teid_dl = teid_dl;
  m->teid_dl2 = teid_dl2;
  m->scg = 0;
  m->s1 = 1;
  sgw_flush_paging(u);
  s1_send(s1_path_switch_ack, c, 0, u, 0, 0, 0, NULL, 0);
  if (m->ded == 1)
    {
    m->ded = 0;
    mme_ded(u);
    }
}

/* a ue gone without its detach */
void mme_detach_local(int u)
{
  core_detach(u, 1);
}

/* the paging of the ues of data waiting: again after 2 s, then lost */
void mme_tick(void)
{
  t_emm *m;
  int u, c;
  for (u = 1; u <= g_lte.nb_ue; u++)
    {
    m = &(g_lte.emm[u]);
    if ((!m->paging) || (g_lte.now < m->page_t))
      continue;
    if (m->paging > 2)
      {
      m->page_lost += m->pagq.nb;
      if (m->pagq.nb)
        {
        warn_bound("a ue did not answer two pagings, its packets are "
                   "dropped", u);
        lte_lost();
        }
      pq_flush(&(m->pagq));
      m->paging = 0;
      continue;
      }
    m->paging += 1;
    m->paged += 1;
    m->page_t = g_lte.now + 2000000 + S1_US(2);
    ev_add(ev_paging, u, 0, m->paging - 1);
    for (c = 1; c <= g_lte.nb_enb; c++)
      if (!cell_gnb(c))
        s1_send(s1_paging, c, 0, u, 0, 0, 0, NULL, 0);
    }
}

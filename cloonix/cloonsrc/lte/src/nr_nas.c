/* Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later */
/* NAS of TS 24.501 byte for byte: the registration of a SUCI, 5G AKA, the
   nas security mode and its initial message again in a container, the
   pdu session of a data network and a slice in the nas transport, its
   qos rules and flows, the service request, the deregistration; the ue
   and its usim on one side, the amf, the smf, the ausf and the udm on the
   other. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "io_clownix.h"
#include "lte.h"

#define REG_REQ 0x41
#define REG_ACC 0x42
#define REG_CMP 0x43
#define REG_REJ 0x44
#define DEREG_REQ 0x45
#define SERV_REQ 0x4c
#define SERV_REJ 0x4d
#define SERV_ACC 0x4e
#define AUTH_REQ 0x56
#define AUTH_RESP 0x57
#define AUTH_REJ 0x58
#define AUTH_FAIL 0x59
#define SMC 0x5d
#define SMC_CMP 0x5e
#define UL_NAS 0x67
#define DL_NAS 0x68
#define EST_REQ 0xc1
#define EST_ACC 0xc2
#define EST_REJ 0xc3
#define CAUSE_UE_ID 9
#define CAUSE_IMPLICIT 10
#define CAUSE_NO_SLICE 62
#define CAUSE_SM_DNN 27
#define CAUSE_SM_SLICE 70
#define AMF_SET 1
#define AMF_REGION 1

/* the msin of a supi in bcd, the digits after the mcc and the 2 of the mnc */
static int msin_bcd(char *supi, uint8_t *d)
{
  char *m = supi + 5;
  int n = strlen(m), i, k = 0;
  for (i = 0; i < n; i += 2)
    d[k++] = (uint8_t) ((m[i] - '0') |
                        ((i + 1 < n) ? ((m[i + 1] - '0') << 4) : 0xf0));
  return k;
}

/* the home network of a supi, TS 23.003 2.2B: its mcc and its mnc */
static void home_plmn(char *supi, uint8_t *d)
{
  int mcc = 0, mnc = 0, i;
  for (i = 0; i < 3; i++)
    mcc = mcc * 10 + supi[i] - '0';
  for (; i < 5; i++)
    mnc = mnc * 10 + supi[i] - '0';
  plmn_bytes(mcc, mnc, d);
}

/* the supi of the plmn of a suci, 24.008 10.5.1.3, and a msin bcd; -1 a
   bad digit */
static int supi_of(uint8_t *plmn, uint8_t *d, int len, char *supi, int max)
{
  int p[6] = { plmn[0] & 15, plmn[0] >> 4, plmn[1] & 15, plmn[2] & 15,
               plmn[2] >> 4, plmn[1] >> 4 };
  int i, k, lo, hi;
  for (k = 0; k < ((p[5] == 15) ? 5 : 6); k++)
    {
    if (p[k] > 9)
      return -1;
    supi[k] = (char) ('0' + p[k]);
    }
  for (i = 0; (i < len) && (k < max - 3); i++)
    {
    lo = d[i] & 0x0f;
    hi = d[i] >> 4;
    if (lo > 9)
      return -1;
    supi[k++] = (char) ('0' + lo);
    if (hi == 0x0f)
      break;
    if (hi > 9)
      return -1;
    supi[k++] = (char) ('0' + hi);
    }
  supi[k] = 0;
  return 0;
}

/* the bytes of the ie at p of TS 24.007 11.2: half an octet, a tv of a
   fixed length, a tlv-e of 0x7x, a tlv; -1 past len */
static int ie_skip(uint8_t *d, int p, int len)
{
  int iei = d[p], n;
  if (iei >= 0x80)
    n = 1;
  else if ((iei == 0x12) || (iei == 0x56) || (iei == 0x58) || (iei == 0x59))
    n = 2;
  else if (iei == 0x21)
    n = 17;
  else if ((iei & 0xf0) == 0x70)
    n = (p + 3 <= len) ? 3 + get16(d + p + 1) : -1;
  else
    n = (p + 2 <= len) ? 2 + d[p + 1] : -1;
  return ((n < 0) || (p + n > len)) ? -1 : n;
}

static void dnn_get(uint8_t *d, int len, char *dnn, int max)
{
  int i = 0, k = 0, l;
  while ((i < len) && (k < max - 1))
    {
    l = d[i++];
    if (k && (k < max - 1))
      dnn[k++] = '.';
    while (l-- && (i < len) && (k < max - 1))
      dnn[k++] = (char) d[i++];
    }
  dnn[k] = 0;
}

/* an s-nssai, sst, or sst and sd, after its length; the bytes */
static int snssai_put(int sst, int sd, uint8_t *d)
{
  int n = 0;
  if (sd < 0)
    PUT(d, n, 1, sst);
  else
    PUT(d, n, 4, sst, sd >> 16, B16(sd));
  return n;
}

/* 9.11.3.4: the 5g-guti and the 5g-s-tmsi of a 5g-tmsi */
static int nr_guti_put(uint32_t tmsi, uint8_t *d)
{
  return guti_put(0xf2, (AMF_REGION << 16) | (AMF_SET << 6), tmsi, d);
}

static int stmsi_put(uint32_t tmsi, uint8_t *d)
{
  d[0] = 0xf4;
  put16(d + 1, AMF_SET << 6);
  put32(d + 3, tmsi);
  return 7;
}

/* the ue */

/* the suci of its supi by its scheme, 9.11.3.4: imsi, the plmn, the
   routing indicator 0, the scheme, the key of the home network, the
   output of the scheme; its length */
static int suci_put(int u, uint8_t *d)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t msin[16], eph[32];
  int m = msin_bcd(ue->imsi, msin), i;
  d[0] = 0x01;
  home_plmn(ue->imsi, d + 1);
  d[4] = 0xf0;
  d[5] = 0xff;
  d[6] = (uint8_t) ue->suci;
  d[7] = ue->suci ? 1 : 0;
  if (!ue->suci)
    {
    memcpy(d + 8, msin, m);
    return 8 + m;
    }
  for (i = 0; i < 32; i++)
    eph[i] = (uint8_t) rnd();
  return 8 + nr_suci_conceal(ue->suci, eph, msin, m, d + 8);
}

/* the registration request: initial, its follow-on, no key, the suci, the
   security capabilities NEA0 NEA2 NIA2 */
static int reg_req(int u, uint8_t *out)
{
  int n = 0, m;
  PUT(out, n, EPD_MM, 0x00, REG_REQ, 0x79);
  m = suci_put(u, out + n + 2);
  put16(out + n, m);
  n += m + 2;
  PUT(out, n, 0x2e, 2, 0xa0, 0x20);
  return n;
}

/* kept for the container of its security mode complete */
int nr_nas_reg_req(int u, uint8_t *out)
{
  t_ue *ue = &(g_lte.ue[u]);
  ue->nsec.on = 0;
  ue->sess = 0;
  memset(&(ue->tft), 0, sizeof(t_tft));
  ue->ip6on = 0;
  ue->reg_len = reg_req(u, ue->reg);
  memcpy(out, ue->reg, ue->reg_len);
  return ue->reg_len;
}

/* data, or the answer to a paging; integrity protected */
int nr_nas_service_req(int u, uint8_t *out)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[16];
  int n = 0;
  PUT(plain, n, EPD_MM, 0x00, SERV_REQ, (ue->ulq.nb ? 1 : 2) << 4, B16(7));
  n += stmsi_put(ue->mtmsi, plain + n);
  return nas_protect(&(ue->nsec), 1, 0, plain, n, out);
}

/* switch off, its 5g-guti */
int nr_nas_dereg_req(int u, uint8_t *out)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[32];
  int n = 0;
  PUT(plain, n, EPD_MM, 0x00, DEREG_REQ, 0x09, B16(11));
  n += nr_guti_put(ue->mtmsi, plain + n);
  if (!ue->nsec.on)
    {
    memcpy(out, plain, n);
    return n;
    }
  return nas_protect(&(ue->nsec), (ue->rrc == rrc_conn) ? 2 : 1, 0, plain, n,
                 out);
}

/* 5G AKA at the ue: the AUTN of its usim, RES* of A.4 and KAMF */
static void ue_auth(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t *rand = NULL, *autn = NULL, res[8], ck[16], ik[16], out[64];
  uint8_t kausf[32], rs[16], fail[17];
  int i, n = 0, p, f;
  if (len < 7)
    goto bad;
  for (p = 5 + d[4]; (p < len) && ((i = ie_skip(d, p, len)) > 0); p += i)
    if (d[p] == 0x21)
      rand = d + p + 1;
    else if ((d[p] == 0x20) && (d[p + 1] == 16))
      autn = d + p + 2;
  if ((!rand) || (!autn))
    goto bad;
  PUT(out, n, EPD_MM, 0x00);
  f = aka_usim(u, rand, autn, res, ck, ik, fail);
  if (f)
    {
    out[n++] = AUTH_FAIL;
    memcpy(out + n, fail, f);
    ue_send_nas(u, out, n + f, 0);
    return;
    }
  nr_res_star(ck, ik, rand, res, rs);
  nr_kausf(ck, ik, autn, kausf);
  nr_kseaf(kausf, ue->kseaf);
  nr_kamf(ue->kseaf, ue->imsi, ue->nsec.kasme);
  ue->nsec.on = 0;
  PUT(out, n, AUTH_RESP, 0x2d, 16);
  memcpy(out + n, rs, 16);
  n += 16;
  ue->emm = emm_auth;
  ue_send_nas(u, out, n, 0);
  return;
bad:
  warn_bound("an authentication request the ue cannot read, ignored", u);
}

/* the security mode of nas: the keys of KAMF, its registration request
   whole in a container when the amf asks it again */
static void ue_smc(int u, uint8_t *raw, int rlen)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[LTE_NAS_MAX], out[LTE_NAS_MAX];
  t_nsec s;
  int n, eea, p, rinmr = 0, k = 0;
  if (rlen < 7 + 6)
    {
    warn_bound("a security mode command of a bad length, ignored", u);
    return;
    }
  eea = (raw[10] >> 4) & 7;
  memset(&s, 0, sizeof(s));
  nas_keys(&s, ue->nsec.kasme, eea);
  n = nas_unprotect(&s, 1, raw, rlen, plain);
  if ((n < 6) || (plain[2] != SMC))
    {
    KERR("WARNING %s %s ue%d: a security mode command of a mac that "
         "fails, ignored", get_item_kind(), get_item_name(), u);
    return;
    }
  for (p = 6 + plain[5]; (p < n) && ((k = ie_skip(plain, p, n)) > 0); p += k)
    if ((plain[p] == 0x36) && (plain[p + 1] >= 1))
      rinmr = (plain[p + 2] >> 1) & 1;
  k = 0;
  ue->nsec = s;
  ue->emm = emm_smc;
  PUT(out, k, EPD_MM, 0x00, SMC_CMP);
  /* the initial message whole: its requested nssai after it */
  if (rinmr && (ue->reg_len > 0))
    {
    out[k++] = 0x71;
    put16(out + k, ue->reg_len + 4);
    memcpy(out + k + 2, ue->reg, ue->reg_len);
    k += ue->reg_len + 2;
    PUT(out, k, 0x2f, 2, 1, ue->sst);
    }
  ue_send_nas(u, out, k, 4);
}

/* the pdu session of its data network and its slice, ipv4 or ipv4v6 */
static void ue_session_req(int u)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_pdn *p = &(g_lte.pdn[ue->apn]);
  uint8_t sm[16], out[96];
  int n = 0, k = 0;
  PUT(sm, k, EPD_SM, 1, 1, EST_REQ, 0xff, 0xff, p->v6 ? 0x93 : 0x91, 0xa1);
  PUT(out, n, EPD_MM, 0x00, UL_NAS, 0x01, B16(k));
  memcpy(out + n, sm, k);
  n += k;
  PUT(out, n, 0x12, 1, 0x81, 0x22);
  n += snssai_put(ue->sst, -1, out + n);
  out[n++] = 0x25;
  n += apn_put(p->apn, out + n);
  ue->sess = 1;
  ue_send_nas(u, out, n, 2);
}

/* the registration accept: its 5g-guti, then its complete and its pdu
   session */
static void ue_reg_accept(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t out[3] = { EPD_MM, 0x00, REG_CMP };
  int p, n;
  if ((len < 5) || (d[3] < 1))
    goto bad;
  for (p = 4 + d[3]; (p < len) && ((n = ie_skip(d, p, len)) > 0); p += n)
    if ((d[p] == 0x77) && (n == 14) && ((d[p + 3] & 7) == 2))
      {
      ue->mtmsi = get32(d + p + 3 + 7);
      ue->guti = 1;
      }
  if (!ue->guti)
    goto bad;
  ue->emm = emm_reg;
  ue->nas_try = 0;
  ev_add(ev_attach, u, ue->cell, 0);
  ue_send_nas(u, out, 3, 2);
  ue_session_req(u);
  return;
bad:
  warn_bound("a registration accept the ue cannot read, ignored", u);
}

/* the accept of its pdu session: its address, the rule of the second
   flow and the 5qi of its description */
static void ue_session_accept(int u, uint8_t *sm, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  t_tft t;
  int p, rl, q, cl, nf, f, e, n, qfi2 = 0, pa = -1, pl = 0;
  memset(&t, 0, sizeof(t));
  if (len < 10)
    goto bad;
  rl = get16(sm + 5);
  p = 7;
  if (p + rl > len)
    goto bad;
  for (q = p; q + 4 <= p + rl; q += 3 + cl)
    {
    cl = get16(sm + q + 1);
    if ((cl < 3) || (q + 3 + cl > p + rl))
      goto bad;
    if (!(sm[q + 3] & 0x10))
      {
      nf = sm[q + 3] & 0x0f;
      if (filters_get(sm + q + 4, cl - 3, nf, 2, &t) < 0)
        goto bad;
      qfi2 = sm[q + 3 + cl - 1] & 0x3f;
      }
    }
  p += rl;
  if (p + 1 + sm[p] > len)
    goto bad;
  for (p += 1 + sm[p]; p < len; p += n)
    {
    if ((n = ie_skip(sm, p, len)) < 0)
      goto bad;
    if (sm[p] == 0x29)
      {
      pa = p + 2;
      pl = sm[p + 1];
      }
    for (q = p + 3; (sm[p] == 0x79) && qfi2 && (q + 3 <= p + n); q = f)
      for (e = 0, f = q + 3, nf = sm[q + 2] & 0x3f;
           (e < nf) && (f + 2 <= p + n); e++, f += 2 + sm[f + 1])
        if ((sm[f] == 1) && (sm[f + 1] == 1) && ((sm[q] & 0x3f) == qfi2))
          t.qci = sm[f + 2];
    }
  if ((pa < 0) || (!(((pl == 5) && ((sm[pa] & 7) == 1)) ||
                     ((pl == 13) && ((sm[pa] & 7) == 3)))))
    goto bad;
  ue->ip = get32(sm + pa + pl - 4);
  if (pl == 13)
    memcpy(ue->iid, sm + pa + 1, 8);
  if (t.qci && t.hi)
    ue->tft = t;
  ue->sess = 2;
  ev_add(ev_session, u, ue->cell, (int) (ue->ip & 0xff));
  if (pl == 13)
    ip6_ue_attached(u);
  return;
bad:
  warn_bound("a pdu session establishment accept the ue cannot read, "
             "ignored", u);
}

/* a 5gsm message in a dl nas transport */
static void ue_dl_transport(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  int l;
  if ((len < 6) || ((d[3] & 0x0f) != 1))
    goto bad;
  l = get16(d + 4);
  if ((l < 4) || (6 + l > len) || (d[6] != EPD_SM))
    goto bad;
  if (d[9] == EST_ACC)
    ue_session_accept(u, d + 6, l);
  else if (d[9] == EST_REJ)
    {
    ue->sess = 0;
    ev_add(ev_reject, u, ue->cell, (l >= 5) ? d[10] : 0);
    KERR("WARNING %s %s ue%d: its pdu session refused, 5gsm cause %d",
         get_item_kind(), get_item_name(), u, (l >= 5) ? d[10] : 0);
    }
  else
    warn_bound("a 5gsm message the ue does not know, ignored", u);
  return;
bad:
  warn_bound("a dl nas transport the ue cannot read, ignored", u);
}

/* a dl nas message at the ue */
void nr_nas_ue_rx(int u, uint8_t *d, int len)
{
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t plain[LTE_NAS_MAX];
  int n;
  if ((len < 3) || (len > LTE_NAS_MAX))
    {
    warn_bound("a nas message of a bad length at the ue, ignored", u);
    return;
    }
  if ((d[0] == EPD_MM) && ((d[1] & 0x0f) == 3))
    {
    ue_smc(u, d, len);
    return;
    }
  n = nas_unprotect(&(ue->nsec), 1, d, len, plain);
  if ((n < 3) || (plain[0] != EPD_MM))
    {
    KERR("WARNING %s %s ue%d: a nas message that fails its check, %s, "
         "ignored", get_item_kind(), get_item_name(), u,
         (n < 3) ? nas_why(n) : "not of 5GMM");
    return;
    }
  switch (plain[2])
    {
    case AUTH_REQ:
      ue_auth(u, plain, n);
      break;
    case REG_ACC:
      ue_reg_accept(u, plain, n);
      break;
    case DL_NAS:
      ue_dl_transport(u, plain, n);
      break;
    case SERV_ACC:
      break;
    case REG_REJ:
    case AUTH_REJ:
    case SERV_REJ:
      ue_nas_refused(u, plain[2]);
      break;
    default:
      warn_bound("a nas message the ue does not know, ignored", u);
    }
}

/* the amf, the smf, the ausf and the udm */

static void amf_reject(int u, int msg, int cause, const char *why)
{
  uint8_t out[4] = { EPD_MM, 0x00, (uint8_t) msg, (uint8_t) cause };
  KERR("WARNING %s %s ue%d: the amf refuses it, %s: %s", get_item_kind(),
       get_item_name(), u, (msg == AUTH_REJ) ? "an authentication reject" :
       (msg == SERV_REJ) ? "a service reject" : "a registration reject",
       why);
  core_send_nas(u, out, (msg == AUTH_REJ) ? 3 : 4, 0);
  g_lte.emm[u].state = emm_dereg;
  s1_send(s1_release_cmd, g_lte.emm[u].enb, 0, u, 0, g_lte.emm[u].conn, 0,
          NULL, 0);
}

/* the udm and the ausf: a vector of 5G AKA, HXRES* kept by the amf, XRES*
   and KSEAF by the ausf; the authentication request */
static void amf_auth(int u)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue = &(g_lte.ue[u]);
  uint8_t ck[16], ik[16], out[48], kausf[32];
  int n = 0;
  aka_vector(ue, m, ck, ik);
  nr_res_star(ck, ik, m->rand, m->xres, m->xres_star);
  nr_hres_star(m->rand, m->xres_star, m->hxres);
  nr_kausf(ck, ik, m->autn, kausf);
  nr_kseaf(kausf, m->kseaf);
  PUT(out, n, EPD_MM, 0x00, AUTH_REQ, 0x00, 2, 0, 0, 0x21);
  memcpy(out + n, m->rand, 16);
  n += 16;
  PUT(out, n, 0x20, 16);
  memcpy(out + n, m->autn, 16);
  n += 16;
  m->state = emm_auth;
  m->nsec.on = 0;
  core_send_nas(u, out, n, 0);
}

static void amf_resync(int u, uint8_t *auts)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue = &(g_lte.ue[u]);
  if (aka_resync(ue, m, auts))
    {
    amf_reject(u, AUTH_REJ, 0, "a synchronisation failure of a bad mac-s");
    return;
    }
  amf_auth(u);
}

/* the slices the network serves: the sst of each data network, once */
static int allowed_nssai(uint8_t *d)
{
  int k, j, n = 0, seen;
  for (k = 1; k <= g_lte.nb_pdn; k++)
    {
    for (j = 1, seen = 0; j < k; j++)
      if (g_lte.pdn[j].sst == g_lte.pdn[k].sst)
        seen = 1;
    if (seen)
      continue;
    n += snssai_put(g_lte.pdn[k].sst, g_lte.pdn[k].sd, d + n);
    }
  return n;
}

static int sst_served(int sst)
{
  int k;
  for (k = 1; k <= g_lte.nb_pdn; k++)
    if (g_lte.pdn[k].sst == sst)
      return 1;
  return 0;
}

/* the requested nssai of a whole registration request, its first sst; 0
   none */
static int sst_asked(uint8_t *d, int len)
{
  int p;
  if ((len < 6) || (d[2] != REG_REQ))
    return 0;
  for (p = 6 + get16(d + 4); p + 2 <= len; p += 2 + d[p + 1])
    if ((d[p] == 0x2f) && (p + 3 < len) && (d[p + 2] >= 1))
      return d[p + 3];
  return 0;
}

/* the registration accept and the initial context setup of KgNB, no pdu
   session in it */
static void amf_accept(int c, int u)
{
  t_emm *m = &(g_lte.emm[u]);
  uint8_t plain[96], out[LTE_NAS_MAX + 32];
  int n = 0, a, len;
  m->mtmsi = tmsi_new(u);
  PUT(plain, n, EPD_MM, 0x00, REG_ACC, 1, 0x01, 0x77, B16(11));
  n += nr_guti_put(m->mtmsi, plain + n);
  PUT(plain, n, 0x54, 7, 0x00);
  plmn_bytes(g_lte.mcc, g_lte.mnc, plain + n);
  n += 3;
  PUT(plain, n, g_lte.tac >> 16, B16(g_lte.tac & 0xffff), 0x15);
  a = allowed_nssai(plain + n + 1);
  plain[n] = (uint8_t) a;
  n += a + 1;
  nr_kgnb_of(m->nsec.kasme, m->nsec.ul - 1, out);
  len = nas_protect(&(m->nsec), 2, 1, plain, n, out + 32);
  m->state = emm_accept;
  m->enb = c;
  s1_send(s1_ctx_setup, c, 0, u, 1, 0, 0, out, len + 32);
}

/* a qos rule of 9.11.4.13: create, its filters, its precedence, its qfi;
   the default of a match-all filter, the second of two filters of its
   ports, the ue's then its peer's, of one protocol, 0 any */
static int rule_put(uint8_t *d, int id, t_tft *t)
{
  int n = 3, f;
  d[0] = (uint8_t) id;
  if (!t)
    {
    PUT(d, n, 0x20 | 0x10 | 1, 0x31, 1, 0x01, 0xff, 1);
    }
  else
    {
    d[n++] = 0x20 | 2;
    for (f = 0; f < 2; f++)
      {
      PUT(d, n, 0x30 | (f + 1), (t->proto ? 2 : 0) + 5);
      if (t->proto)
        {
        PUT(d, n, TFT_PROTO, t->proto);
        }
      PUT(d, n, f ? TFT_REMOTE : TFT_LOCAL, B16(t->lo), B16(t->hi));
      }
    PUT(d, n, 1, 2);
    }
  put16(d + 1, n - 3);
  return n;
}

/* a qos flow description of 9.11.4.12: its 5qi, 128 kbit/s each way for
   the flows of a guaranteed bit rate */
static int flow_put(uint8_t *d, int qfi, int fqi)
{
  int n = 0, k, gbr = qci_gbr(fqi);
  PUT(d, n, qfi, 0x20, 0x40 | (gbr ? 5 : 1), 0x01, 1, fqi);
  for (k = 2; gbr && (k <= 5); k++)
    {
    PUT(d, n, k, 3, 0x01, B16(128));
    }
  return n;
}

static void smf_reject(int u, int psi, int pti, int cause, const char *why)
{
  uint8_t out[16];
  int n = 0;
  KERR("WARNING %s %s ue%d: the smf refuses its pdu session, %s",
       get_item_kind(), get_item_name(), u, why);
  PUT(out, n, EPD_MM, 0x00, DL_NAS, 0x01, B16(5), EPD_SM, psi, pti, EST_REJ,
      cause, 0x12, psi);
  core_send_nas(u, out, n, 2);
}

/* the smf: the address of the pdu session of the data network and the
   slice asked, its rules and flows, the rules of the upf; the pdu session
   resource setup with its accept */
static void smf_session(int u, uint8_t *d, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue = &(g_lte.ue[u]);
  t_pdn *p;
  uint8_t *sm, acc[LTE_NAS_MAX], out[LTE_NAS_MAX];
  char dnn[64];
  int l, q, n = 0, k = 0, dn = 0, sst = 0, rl, a;
  if ((len < 6) || ((d[3] & 0x0f) != 1))
    goto bad;
  l = get16(d + 4);
  sm = d + 6;
  if ((l < 4) || (6 + l > len) || (sm[0] != EPD_SM) || (sm[3] != EST_REQ))
    goto bad;
  dnn[0] = 0;
  for (q = 6 + l; q < len; q += a)
    {
    if ((a = ie_skip(d, q, len)) < 0)
      goto bad;
    if ((d[q] == 0x22) && (d[q + 1] >= 1))
      sst = d[q + 2];
    if (d[q] == 0x25)
      dnn_get(d + q + 2, d[q + 1], dnn, sizeof(dnn));
    }
  for (k = 1; dnn[0] && (k <= g_lte.nb_pdn); k++)
    if (!strcmp(dnn, g_lte.pdn[k].apn))
      dn = k;
  if (!dnn[0])
    dn = ue->apn;
  if (!dn)
    {
    smf_reject(u, sm[1], sm[2], CAUSE_SM_DNN, "no data network of its dnn");
    return;
    }
  p = &(g_lte.pdn[dn]);
  if (sst && (sst != p->sst))
    {
    smf_reject(u, sm[1], sm[2], CAUSE_SM_SLICE,
               "its data network is not of the slice it asks");
    return;
    }
  m->apn = dn;
  m->ip = core_ue_ip(u, dn);
  m->v6 = p->v6;
  m->psi = sm[1];
  m->sst = p->sst;
  m->sess = 1;
  if (!m->teid_ul)
    m->teid_ul = g_lte.teid_next++;
  memset(&(m->tft), 0, sizeof(t_tft));
  m->ded = 0;
  if (p->bearer.qci)
    {
    m->tft = p->bearer;
    m->ded = 2;
    if (!m->teid_ul2)
      m->teid_ul2 = g_lte.teid_next++;
    }
  PUT(acc, n, EPD_SM, sm[1], sm[2], EST_ACC, p->v6 ? 0x13 : 0x11);
  rl = rule_put(acc + n + 2, 1, NULL);
  if (m->ded)
    rl += rule_put(acc + n + 2 + rl, 2, &(m->tft));
  put16(acc + n, rl);
  n += rl + 2;
  PUT(acc, n, 6, 0x06, B16(1000), 0x06, B16(1000), 0x29, p->v6 ? 13 : 5,
      p->v6 ? 0x03 : 0x01);
  if (p->v6)
    {
    ip6_iid(u, acc + n);
    n += 8;
    }
  PUT(acc, n, B32(m->ip), 0x22);
  n += snssai_put(p->sst, p->sd, acc + n);
  acc[n++] = 0x79;
  a = flow_put(acc + n + 2, 1, 9);
  if (m->ded)
    a += flow_put(acc + n + 2 + a, 2, m->tft.qci);
  put16(acc + n, a);
  n += a + 2;
  acc[n++] = 0x25;
  n += apn_put(p->apn, acc + n);
  k = 0;
  PUT(out, k, EPD_MM, 0x00, DL_NAS, 0x01, B16(n));
  memcpy(out + k, acc, n);
  k += n;
  PUT(out, k, 0x12, sm[1]);
  n = nas_protect(&(m->nsec), 2, 1, out, k, acc);
  s1_send(s1_pdu_setup, m->enb, 0, u, m->ded ? m->tft.qci : 0,
          (int) m->teid_ul2, m->teid_ul, acc, n);
  return;
bad:
  warn_bound("an ul nas transport the smf cannot read, ignored", u);
}

/* a service request checked: its accept in an initial context setup of
   the KgNB of its count, the tunnels of its pdu session */
static void amf_service(int c, int u)
{
  t_emm *m = &(g_lte.emm[u]);
  uint8_t plain[4] = { EPD_MM, 0x00, SERV_ACC, 0 }, out[LTE_NAS_MAX + 40];
  int k, len;
  if (m->state != emm_reg)
    {
    m->enb = c;
    amf_reject(u, SERV_REJ, CAUSE_IMPLICIT, "a service request of no "
               "registered context");
    return;
    }
  core_at(c, u);
  m->paging = 0;
  nr_kgnb_of(m->nsec.kasme, m->nsec.ul - 1, out);
  k = 32;
  if (m->sess && (m->ded == 2))
    {
    put32(out + 32, m->teid_ul2);
    k = 36;
    }
  len = nas_protect(&(m->nsec), 2, 1, plain, 3, out + k);
  ev_add(ev_service, u, c, 0);
  s1_send(s1_ctx_setup, c, 0, u, 0, (k == 36) ? m->tft.qci : 0,
          m->sess ? m->teid_ul : 0, out, k + len);
}

static void amf_rx(int c, int u, uint8_t *d, int len, int initial);

/* the first message of a new n2 connection */
void amf_initial(int c, int u, uint8_t *d, int len)
{
  t_emm *m = &(g_lte.emm[u]);
  t_ue *ue;
  uint8_t msin[16];
  char supi[32];
  int k, il, ml;
  if (len < 3)
    {
    warn_bound("an initial ue message of no nas, ignored", u);
    return;
    }
  core_at(c, u);
  if ((d[0] != EPD_MM) || ((d[1] & 0x0f) != 0) || (d[2] != REG_REQ) ||
      (len < 14))
    {
    amf_rx(c, u, d, len, 1);
    return;
    }
  il = get16(d + 4);
  if ((6 + il > len) || (il < 9) || ((d[6] & 7) != 1) || (d[12] > 2))
    {
    amf_reject(u, REG_REJ, CAUSE_UE_ID, "a registration of no suci");
    return;
    }
  if (d[12] == 0)
    {
    ml = il - 8;
    memcpy(msin, d + 14, (ml > 16) ? 16 : ml);
    }
  else
    ml = nr_suci_reveal(d[12], d + 14, il - 8, msin);
  if ((ml < 1) || (ml > 16) ||
      supi_of(d + 7, msin, ml, supi, sizeof(supi)))
    {
    amf_reject(u, REG_REJ, CAUSE_UE_ID, "a suci the udm cannot open");
    return;
    }
  for (k = 1; k <= g_lte.nb_ue; k++)
    if (!strcmp(supi, g_lte.ue[k].imsi))
      break;
  if (k != u)
    {
    amf_reject(u, REG_REJ, CAUSE_UE_ID, "its suci is not of the supi of its "
               "subscription");
    return;
    }
  ue = &(g_lte.ue[u]);
  if (m->state != emm_dereg)
    core_detach(u, 0);
  m->s1 = 1;
  m->enb = c;
  m->sst = ue->sst;
  amf_auth(u);
}

/* an uplink nas message of a ue */
void amf_ul_nas(int c, int u, uint8_t *d, int len)
{
  amf_rx(c, u, d, len, 0);
}

/* a message that fails its check: ignored, or refused when it opens a
   connection, the ue registering again */
static void amf_rx(int c, int u, uint8_t *d, int len, int initial)
{
  t_emm *m = &(g_lte.emm[u]);
  uint8_t plain[LTE_NAS_MAX], hres[16], out[48], kamf[32];
  int n, eea = g_lte.eea, sst;
  if ((len < 3) || (len > LTE_NAS_MAX))
    {
    warn_bound("a nas message of a bad length at the amf, ignored", u);
    return;
    }
  n = nas_unprotect(&(m->nsec), 0, d, len, plain);
  if (((n < 3) || (plain[0] != EPD_MM)) && initial)
    {
    m->enb = c;
    amf_reject(u, SERV_REJ, CAUSE_UE_ID, "an initial message of a security "
               "context the amf does not have");
    return;
    }
  if ((n < 3) || (plain[0] != EPD_MM))
    {
    KERR("WARNING %s %s ue%d: a nas message that fails its check at the "
         "amf, %s, ignored", get_item_kind(), get_item_name(), u,
         (n < 3) ? nas_why(n) : "not of 5GMM");
    return;
    }
  switch (plain[2])
    {
    case AUTH_RESP:
      if ((m->state != emm_auth) || (n < 21) || (plain[3] != 0x2d) ||
          (plain[4] != 16))
        {
        amf_reject(u, AUTH_REJ, 0, "an authentication response of no "
                   "res*");
        break;
        }
      nr_hres_star(m->rand, plain + 5, hres);
      if (memcmp(hres, m->hxres, 16) || memcmp(plain + 5, m->xres_star, 16))
        {
        amf_reject(u, AUTH_REJ, 0, "a res* not the one expected");
        break;
        }
      nr_kamf(m->kseaf, g_lte.ue[u].imsi, kamf);
      nas_keys(&(m->nsec), kamf, eea);
      n = 0;
      PUT(out, n, EPD_MM, 0x00, SMC, (eea << 4) | eia_of(eea), 0x00, 2, 0xa0,
          0x20, 0x36, 1, 0x02);
      m->state = emm_smc;
      core_send_nas(u, out, n, 3);
      break;
    case AUTH_FAIL:
      if ((n >= 20) && (plain[3] == CAUSE_SYNCH_FAIL) && (plain[4] == 0x30))
        amf_resync(u, plain + 6);
      else
        amf_reject(u, AUTH_REJ, 0, "the ue failed the authentication");
      break;
    case SMC_CMP:
      if (m->state != emm_smc)
        {
        warn_bound("a security mode complete out of its procedure, "
                   "ignored", u);
        break;
        }
      sst = ((n > 6) && (plain[3] == 0x71) && (6 + get16(plain + 4) <= n)) ?
            sst_asked(plain + 6, get16(plain + 4)) : 0;
      if (sst && !sst_served(sst))
        {
        amf_reject(u, REG_REJ, CAUSE_NO_SLICE, "no data network of the "
                   "slice it asks");
        break;
        }
      amf_accept(c, u);
      break;
    case REG_CMP:
      if (m->state == emm_accept)
        m->state = emm_reg;
      else
        warn_bound("a registration complete out of its procedure, ignored",
                   u);
      break;
    case UL_NAS:
      if (m->state == emm_reg)
        smf_session(u, plain, n);
      else
        warn_bound("an ul nas transport of a ue not registered, ignored",
                   u);
      break;
    case SERV_REQ:
      amf_service(c, u);
      break;
    case DEREG_REQ:
      core_detach(u, 1);
      break;
    default:
      warn_bound("a nas message the amf does not know, ignored", u);
    }
}

/* the tunnels of the gnb of a pdu session or of a service request */
void amf_ctx_setup_resp(int c, int u, uint32_t teid_dl, uint32_t teid_dl2)
{
  t_emm *m = &(g_lte.emm[u]);
  m->s1 = 1;
  if ((!m->sess) || (!teid_dl))
    return;
  m->dl_enb = c;
  m->teid_dl = teid_dl;
  m->teid_dl2 = teid_dl2;
  m->sess = 2;
  sgw_flush_paging(u);
}

/* nas_check: the NAS of the lte and of the nr checked by the NAS of
   Open5GS. Each line of stdin the hex of a plain NAS message of EPS or of
   5GS; the ESM container of an attach request, accept or complete decoded
   too, the 5GSM of a payload container, the initial message of the NAS
   message container of a security mode complete. One line out per line
   in: "ok <pd> <type>", or "bad <hex>". Built by open5gs_nas.sh in
   ~/open5gs, never in /usr/libexec/cloonix. */
#include <stdio.h>
#include <string.h>
#include "ogs-nas-eps.h"
#include "ogs-nas-5gs.h"

static int hexin(char *s, uint8_t *d, int max)
{
  int n = 0, v;
  while ((n < max) && (sscanf(s, "%2x", &v) == 1))
    {
    d[n++] = (uint8_t) v;
    s += 2;
    }
  return n;
}

static int esm(uint8_t *d, int len)
{
  ogs_nas_eps_message_t m;
  ogs_pkbuf_t *b;
  int r;
  if (len < 3)
    return OGS_ERROR;
  b = ogs_pkbuf_alloc(NULL, len);
  ogs_pkbuf_put_data(b, d, len);
  r = ogs_nas_esm_decode(&m, b);
  ogs_pkbuf_free(b);
  return r;
}

/* a 5gmm or 5gsm message by its epd, its containers decoded too */
static int fivegs(uint8_t *d, int len)
{
  ogs_nas_5gs_message_t m;
  ogs_nas_5gmm_message_t *g = &m.gmm;
  ogs_pkbuf_t *b;
  int r, sm = (d[0] == OGS_NAS_EXTENDED_PROTOCOL_DISCRIMINATOR_5GSM);
  if (len < (sm ? 4 : 3))
    return OGS_ERROR;
  b = ogs_pkbuf_alloc(NULL, len);
  ogs_pkbuf_put_data(b, d, len);
  r = sm ? ogs_nas_5gsm_decode(&m, b) : ogs_nas_5gmm_decode(&m, b);
  ogs_pkbuf_free(b);
  if ((r != OGS_OK) || sm)
    return r;
  if (d[2] == OGS_NAS_5GS_SECURITY_MODE_COMPLETE)
    {
    if (!(g->security_mode_complete.presencemask &
          OGS_NAS_5GS_SECURITY_MODE_COMPLETE_NAS_MESSAGE_CONTAINER_PRESENT))
      return OGS_ERROR;
    return fivegs(g->security_mode_complete.nas_message_container.buffer,
                  g->security_mode_complete.nas_message_container.length);
    }
  if (d[2] == OGS_NAS_5GS_UL_NAS_TRANSPORT)
    return fivegs(g->ul_nas_transport.payload_container.buffer,
                  g->ul_nas_transport.payload_container.length);
  if (d[2] == OGS_NAS_5GS_DL_NAS_TRANSPORT)
    return fivegs(g->dl_nas_transport.payload_container.buffer,
                  g->dl_nas_transport.payload_container.length);
  return OGS_OK;
}

int main(void)
{
  static char line[8192];
  uint8_t d[4096];
  ogs_nas_eps_message_t m;
  ogs_nas_esm_message_container_t *c;
  ogs_pkbuf_t *b;
  int n, r;
  ogs_core_initialize();
  ogs_log_install_domain(&__ogs_nas_domain, "nas", OGS_LOG_FATAL);
  ogs_log_set_mask_level(NULL, OGS_LOG_FATAL);
  while (fgets(line, sizeof(line), stdin))
    {
    n = hexin(line, d, sizeof(d));
    if (n < 2)
      {
      printf("bad %s", line);
      continue;
      }
    if ((d[0] == OGS_NAS_EXTENDED_PROTOCOL_DISCRIMINATOR_5GMM) ||
        (d[0] == OGS_NAS_EXTENDED_PROTOCOL_DISCRIMINATOR_5GSM))
      {
      r = fivegs(d, n);
      printf("%s %d 0x%02x\n", (r == OGS_OK) ? "ok" : "bad", d[0],
             d[(d[0] == OGS_NAS_EXTENDED_PROTOCOL_DISCRIMINATOR_5GSM) ? 3 :
               2]);
      fflush(stdout);
      continue;
      }
    if ((d[0] & 0x0f) == OGS_NAS_PROTOCOL_DISCRIMINATOR_ESM)
      {
      r = esm(d, n);
      printf("%s 2 0x%02x\n", (r == OGS_OK) ? "ok" : "bad", d[2]);
      fflush(stdout);
      continue;
      }
    b = ogs_pkbuf_alloc(NULL, n);
    ogs_pkbuf_put_data(b, d, n);
    r = ogs_nas_emm_decode(&m, b);
    ogs_pkbuf_free(b);
    c = NULL;
    if ((r == OGS_OK) && (d[1] == OGS_NAS_EPS_ATTACH_REQUEST))
      c = &(m.emm.attach_request.esm_message_container);
    else if ((r == OGS_OK) && (d[1] == OGS_NAS_EPS_ATTACH_ACCEPT))
      c = &(m.emm.attach_accept.esm_message_container);
    else if ((r == OGS_OK) && (d[1] == OGS_NAS_EPS_ATTACH_COMPLETE))
      c = &(m.emm.attach_complete.esm_message_container);
    if (c && (esm((uint8_t *) c->buffer, c->length) != OGS_OK))
      r = OGS_ERROR;
    printf("%s 7 0x%02x\n", (r == OGS_OK) ? "ok" : "bad", d[1]);
    fflush(stdout);
    }
  ogs_core_terminate();
  return 0;
}

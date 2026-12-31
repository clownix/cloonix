/* the json of the exec servers' requests, as cxp_wire.c reads it: the
   fields of a request, the escape of an answer, the relative paths of a
   tree put or got */
/* build: CLOONSRC/glob_include/cxp_wire.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "cxp_wire.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  char *body, out[512], esc[1100];
  if (size > 65536)
    return 0;
  body = malloc(size + 1);
  memcpy(body, data, size);
  body[size] = 0;
  cxp_json_str(body, "path", out, sizeof(out));
  cxp_json_str(body, "cmd", out, 1);
  cxp_json_str(body, "link", out, sizeof(out));
  cxp_json_int(body, "mode", 0644);
  cxp_json_int(body, "code", -1);
  cxp_json_escape(body, esc, sizeof(esc));
  cxp_json_escape(body, esc, 8);
  cxp_safe_rel_path(body);
  free(body);
  return 0;
}

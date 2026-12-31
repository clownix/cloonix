/* a message of a client as the main server decodes it: the rpc of
   json_interface.c, then the doors json of json_doors.c, as
   uml_clownix_switch.c tries them */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "io_clownix.h"
#include "rpc_clownix.h"
#include "doors_rpc.h"

static void stub_tx(int llid, int len, char *buf)
{
  (void) llid; (void) len; (void) buf;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  static int init;
  char *buf;
  if (!init)
    {
    doors_io_basic_json_init(stub_tx);
    doors_json_init();
    init = 1;
    }
  if ((size < 1) || (size > 100000))
    return 0;
  buf = malloc(size + 1);
  memcpy(buf, data, size);
  buf[size] = 0;
  if (doors_io_basic_decoder(1, size, buf))
    doors_json_decoder(1, size, buf);
  free(buf);
  return 0;
}

/* a capture filter as a client writes it, then a frame matched by it: the
   text up to the first newline, the frame after it */
/* build: CLOONSRC/uml_cloonix_switch/src/pcap_filter.c -ICLOONSRC/uml_cloonix_switch/src */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "pcap_filter.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  char text[1024], err[256];
  const uint8_t *nl = memchr(data, '\n', size);
  int tlen = nl ? (int) (nl - data) : (int) size;
  t_pcap_filter *flt;
  if (tlen >= (int) sizeof(text))
    return 0;
  memcpy(text, data, tlen);
  text[tlen] = 0;
  flt = pcap_filter_compile(text, err, sizeof(err));
  if (!flt)
    return 0;
  if (nl)
    pcap_filter_match(flt, nl + 1, size - tlen - 1);
  pcap_filter_text(flt);
  pcap_filter_free(flt);
  return 0;
}

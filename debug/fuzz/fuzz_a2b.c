/* a profile of an a2b as a client gives it (cnf <a2b> profile ...), each
   direction, then the shaping read at a few instants */
/* build: -Dmain=a2b_real_main -ICLOONSRC/a2b/src CLOONSRC/a2b/src/profile.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "profile.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  char *text, err[256];
  if (size > 65536)
    return 0;
  text = malloc(size + 1);
  memcpy(text, data, size);
  text[size] = 0;
  if (!profile_set(size & 1, 1000000, text, err, sizeof(err)))
    {
    profile_rate_max(size & 1);
    profile_off(size & 1);
    }
  free(text);
  return 0;
}

/* crash_info.c
 * What webshark says of a fault, in the syslog of the net.
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 2006 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"

static void say(const char *head, const char *file, const char *func, int line,
                const char *format, va_list ap, const char *note)
{
  const char *net = getenv("CLOONIX_NET"), *base = strrchr(file, '/');
  char text[2048];
  vsnprintf(text, sizeof(text), format, ap);
  syslog(LOG_ERR | LOG_USER, "%s %s %s:%s line:%d %s%s\n", head,
         net ? net : "-", base ? base + 1 : file, func, line, text, note);
}

void ws_kerr(t_kerr_gate *g, const char *file, const char *func, int line,
             const char *format, ...)
{
  char note[64];
  va_list ap;
  if (!kerr_gate(g, note, sizeof(note)))
    return;
  va_start(ap, format);
  say("KERR:", file, func, line, format, ap, note);
  va_end(ap);
}

void ws_kout(const char *file, const char *func, int line,
             const char *format, ...)
{
  va_list ap;
  va_start(ap, format);
  say("KERR KILL", file, func, line, format, ap, "");
  va_end(ap);
  exit(-1);
}

#ifndef __CONFIG_H__
#define __CONFIG_H__


#define PACKAGE "wireshark"
#define VERSION_EXTRA ""
#define VERSION "4.5.0"
#define VERSION_MAJOR 4
#define VERSION_MINOR 5
#define VERSION_MICRO 0
#define VERSION_FLAVOR "Development Build"
#define HAVE_CLOCK_GETTIME 1
#define HAVE_TIMESPEC_GET 1
#define HAVE_LOCALTIME_R 1
#define HAVE_GMTIME_R 1
#define HAVE_TIMEGM 1
#define HAVE_TZSET 1
#define HAVE_IFADDRS_H 1
#define HAVE_GETIFADDRS 1
#define HAVE_GRP_H 1
#define ZLIBNG_VERSION_STRING ""
#define MINIZIP_VERSION ""
#define MINIZIPNG_VERSION ""
#define HAVE_LINUX_SOCKIOS_H 1
#define HAVE_LINUX_IF_BONDING_H 1
#define HAVE_NETDB_H 1
#define HAVE_PWD_H 1
#define HAVE_STRPTIME 1
#define HAVE_MEMMEM 1
#define HAVE_MEMRCHR 1
#define HAVE_STRERRORNAME_NP 1
#define HAVE_VASPRINTF 1
#define HAVE_SYS_UTSNAME_H 1
#define HAVE_STRUCT_TM_TM_GMTOFF 1
#define HAVE_STRUCT_TM_TM_ZONE 1
#define HAVE_TZNAME 1
#define HAVE_SSIZE_T 1


#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <glib.h>

#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include "../../../glob_include/kerr_gate.h"


/* Stamped as KERR of cloonix: net (CLOONIX_NET, set by the gui server and */
/* the main server), file:function, line; one gate per call site. KERR: the */
/* text begins with ERROR or WARNING; ws_error ends the program. */
void ws_kerr(t_kerr_gate *g, const char *file, const char *func, int line,
             const char *format, ...)
     __attribute__((cold, format(printf, 5, 6)));
void ws_kout(const char *file, const char *func, int line,
             const char *format, ...)
     __attribute__((cold, noreturn, format(printf, 4, 5)));

#define ws_error(format, a...) \
    ws_kout(__FILE__, __func__, __LINE__, "" format, ## a)

#define ws_critical ws_error

#define KERR(format, a...)                               \
 do {                                                    \
    static t_kerr_gate _kerr_g;                          \
    ws_kerr(&_kerr_g, __FILE__, __func__, __LINE__, "" format, ## a); \
    } while (0)

/* the logging of the wireshark code: a WARNING */
#define ws_debug(format, a...) KERR("WARNING " format, ## a)

/* below debug in wireshark: a failed filter is told by send_error */
#define ws_noisy(format, a...)                           \
 do {                                                    \
    if (0)                                               \
      KERR("WARNING " format, ## a);                     \
    } while (0)

#define ws_warning ws_debug
#define ws_message ws_debug
/* ws_log(domain, level, fmt, ...) — discard domain and level, pass rest to ws_debug */


#include <ws_log_defs.h>
#endif /* __CONFIG_H__ */

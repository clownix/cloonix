/* ws_diag_control.h
 * Turn compiler diagnostic messages on and off.
 *
 * From FreeRADIUS build.h.
 *
 * @copyright 2013 The FreeRADIUS server project
 *
 * That project is covered by the GPLv2, so:
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __WS_DIAG_CONTROL_H__
#define __WS_DIAG_CONTROL_H__


#define XSTRINGIFY(x) #x
#define DIAG_JOINSTR(x,y) XSTRINGIFY(x ## y)
#define DIAG_DO_PRAGMA(x) _Pragma (#x)

    #define DIAG_PRAGMA(x) DIAG_DO_PRAGMA(GCC diagnostic x)
    #define DIAG_OFF(x) DIAG_PRAGMA(push) DIAG_PRAGMA(ignored DIAG_JOINSTR(-W,x))
    #define DIAG_ON(x) DIAG_PRAGMA(pop)
    #define DIAG_OFF_PEDANTIC DIAG_OFF(pedantic)
    #define DIAG_ON_PEDANTIC DIAG_ON(pedantic)

#  define DIAG_OFF_CLANG(x)
#  define DIAG_ON_CLANG(x)

    #define DIAG_OFF_FLEX() \
      DIAG_OFF(sign-compare) \
      DIAG_OFF(unused-parameter)
    #define DIAG_ON_FLEX() \
      DIAG_ON(unused-parameter) \
      DIAG_ON(sign-compare)

  #define DIAG_OFF_LEMON() \
    DIAG_OFF_CLANG(unreachable-code)
  #define DIAG_ON_LEMON() \
    DIAG_ON_CLANG(unreachable-code)


#endif /* __WS_DIAG_CONTROL_H__ */

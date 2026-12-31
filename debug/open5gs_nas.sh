#!/bin/bash
# The NAS of Open5GS as a check of the NAS of the lte and of the nr:
# ~/open5gs, a clone at its tag, and ~/open5gs/nas_check built from it and
# from nas_check.c; nothing of it goes into /usr/libexec/cloonix. Needs
# git, gcc and the headers of talloc (debian, ubuntu: libtalloc-dev).
#
#   ./open5gs_nas.sh          prints the path of nas_check, built once
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TAG=v2.8.0
DIR=${HOME}/open5gs
BIN=${DIR}/nas_check
if [ -x "${BIN}" ] && [ "${BIN}" -nt "${HERE}/nas_check.c" ]; then
  echo "${BIN}"
  exit 0
fi
if [ ! -d "${DIR}/lib/nas/eps" ]; then
  git clone -q --depth 1 --branch ${TAG} \
      https://github.com/open5gs/open5gs.git "${DIR}" >&2
fi
if [ ! -f /usr/include/talloc.h ]; then
  printf "\n\tERROR: no /usr/include/talloc.h\n\n" >&2
  printf "\tdebian, ubuntu : sudo apt install libtalloc-dev\n\n" >&2
  exit 1
fi
OUT=${DIR}/nas_check_build
rm -rf "${OUT:?}"
mkdir -p "${OUT}/core"
# the two headers the meson of open5gs would write for lib/core on linux
cat > "${OUT}/core/core-config-private.h" << EOF
#define HAVE_CLOCK_GETTIME 1
#define HAVE_EVENTFD 1
#define HAVE_EPOLL 1
#define HAVE_BACKTRACE 1
#define HAVE_PTHREAD_BARRIER 1
#define HAVE_GETENV 1
#define HAVE_UNSETENV 1
#define HAVE_SIGACTION 1
#define HAVE_SIGSUSPEND 1
#define HAVE_SIGWAIT 1
#define HAVE_ARC4RANDOM 1
#define HAVE_ARC4RANDOM_BUF 1
#define HAVE_GETRANDOM 1
#define HAVE_LOCALTIME_R 1
#define HAVE_GETIFADDRS 1
#define HAVE_PUTENV 1
#define HAVE_SETENV 1
#define HAVE_STRERROR_R 1
#define STRERROR_R_CHAR_P 1
#define OGS_DEV_RANDOM "/dev/urandom"
EOF
for h in arpa/inet.h ctype.h errno.h execinfo.h fcntl.h ifaddrs.h netdb.h \
         pthread.h signal.h stdarg.h stddef.h stdio.h stdint.h stdbool.h \
         stdlib.h string.h strings.h time.h sys/time.h unistd.h net/if.h \
         netinet/in.h netinet/in_systm.h netinet/udp.h netinet/tcp.h \
         sys/ioctl.h sys/param.h sys/random.h sys/socket.h sys/stat.h \
         limits.h sys/types.h sys/wait.h sys/uio.h; do
  if [ -f "/usr/include/${h}" ] || \
     [ -f "/usr/include/$(gcc -dumpmachine)/${h}" ]; then
    echo "#define HAVE_$(echo ${h} | tr 'a-z/.' 'A-Z__') 1" \
         >> "${OUT}/core/core-config-private.h"
  fi
done
cat > "${OUT}/core/core-config.h" << EOF
#define _GNU_SOURCE
#define OGS_BIG_ENDIAN 4321
#define OGS_LITTLE_ENDIAN 1234
#define OGS_BYTE_ORDER OGS_LITTLE_ENDIAN
#define OGS_DIR_SEPARATOR '/'
#define OGS_DIR_SEPARATOR_S "/"
EOF
L=${DIR}/lib
# the sources meson takes on linux: not kqueue, arc4random of libc
CORE=$(ls "${L}"/core/*.c | grep -v -e ogs-kqueue.c -e arc4random.c)
gcc -O1 -w -DOGS_CORE_COMPILATION -DOGS_CRYPT_COMPILATION \
    -DOGS_NAS_COMPILATION -I"${OUT}" -I"${OUT}/core" -I"${L}" -I"${L}/core" \
    -I"${L}/nas/common" -I"${L}/nas/eps" -I"${L}/nas/5gs" -I"${L}/crypt" \
    ${CORE} "${L}"/proto/*.c "${L}"/crypt/*.c "${L}"/crypt/openssl/*.c \
    "${L}"/nas/common/*.c "${L}"/nas/eps/*.c "${L}"/nas/5gs/*.c \
    "${HERE}/nas_check.c" \
    -ltalloc -lpthread -lm -o "${BIN}" >&2
echo "${BIN}"

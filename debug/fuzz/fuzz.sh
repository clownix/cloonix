#!/bin/bash
# The readers of what comes from outside, fuzzed with ASan and UBSan:
#   ./fuzz.sh [seconds per target, 60] [target ...]
# Needs clang and its runtime (libclang-rt-dev); builds in /tmp, writes
# nothing in the tree. A target that crashes, leaks, hits undefined
# behaviour or reaches a KOUT stops with its input in /tmp/cloonix_fuzz.
set -e
HERE=$(cd $(dirname $0) && pwd)
CLOONSRC=$(cd ${HERE}/../../cloonix/cloonsrc && pwd)
SECS=${1:-60}
shift || true
TARGETS=${@:-$(cd ${HERE} && ls fuzz_*.c | sed 's/fuzz_\(.*\)\.c/\1/')}
OUT=/tmp/cloonix_fuzz
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined -g -O1"
rm -rf ${OUT}/src
mkdir -p ${OUT}/src
cp -a ${CLOONSRC}/lib_io_clownix ${CLOONSRC}/lib_rpc_clownix \
      ${CLOONSRC}/glob_include ${OUT}/src/
INCS="-I${OUT}/src/glob_include -I${OUT}/src/lib_io_clownix/include \
      -I${OUT}/src/lib_io_clownix/src -I${OUT}/src/lib_rpc_clownix/include \
      -I${OUT}/src/lib_rpc_clownix/src"
# with no make: a test machine has none
for lib in lib_io_clownix lib_rpc_clownix; do
  ( cd ${OUT}/src/${lib}
    rm -rf obj *.a
    mkdir obj
    for f in $(sed -n ':a; /^SRC *=.*\\$/ {N; s/\\\n//; ba}; s/^SRC *=//p' Makefile); do
      [ -e src/${f} ] && echo src/${f} || echo ../glob_include/${f}
    done | xargs -P 4 -I{} sh -c "clang ${SAN} -fsanitize=fuzzer-no-link \
      -fno-strict-aliasing ${INCS} -c {} -o obj/\$(basename {} .c).o" \
      >${OUT}/${lib}.log 2>&1 && ar rcs lib${lib#lib_}.a obj/*.o || \
      { echo "fuzz: ${lib} does not build:"; cat ${OUT}/${lib}.log; exit 1; } )
done
LIBS="${OUT}/src/lib_rpc_clownix/librpc_clownix.a \
      ${OUT}/src/lib_io_clownix/libio_clownix.a -lcrypto -lrt -lm"
# a log of its own: with none there, the lines go to the syslog
export CLOONIX_LOG_SOCKET=${OUT}/log
rm -f ${CLOONIX_LOG_SOCKET}
python3 -c 'import socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
s.bind(sys.argv[1])
while True:
    s.recv(65536)' ${CLOONIX_LOG_SOCKET} &
trap "kill $!" EXIT
# a file left open at each run is seen, whatever the limit here
ulimit -n 1024
export UBSAN_OPTIONS=print_stacktrace=1
fail=0
for t in ${TARGETS}; do
  bin=${OUT}/fuzz_${t}
  extra=$(sed -n 's#^/\* build: \(.*\) \*/$#\1#p' ${HERE}/fuzz_${t}.c \
          | sed "s#CLOONSRC#${CLOONSRC}#g")
  if ! clang ${SAN} -fsanitize=fuzzer ${INCS} ${HERE}/fuzz_${t}.c ${extra} \
             ${LIBS} -o ${bin} >${OUT}/fuzz_${t}.log 2>&1; then
    echo "fuzz ${t}: does not build:"
    grep "error" ${OUT}/fuzz_${t}.log
    fail=1
    continue
  fi
  mkdir -p ${OUT}/corpus_${t}
  rm -f ${OUT}/crash_${t}_*
  if [ -d ${HERE}/seed_${t} ]; then
    cp ${HERE}/seed_${t}/* ${OUT}/corpus_${t}/ 2>/dev/null || true
  fi
  # the settings of the lte, the nr and the sat that the books and the demos give
  if [ ${t} = lte ] || [ ${t} = nr ] || [ ${t} = sat ]; then
    python3 - ${t} ${HERE}/../.. ${OUT}/corpus_${t} << 'PY'
import glob, hashlib, os, re, sys
kind, top, out = sys.argv[1:4]
for f in glob.glob(top + '/httpdoc/**/*.rst', recursive=True) + \
         glob.glob(top + '/demos/**/*.py', recursive=True):
    for m in re.finditer(r"cnf %s[0-9a-z_]* ([^\"'`)\n<\[{]*)" % kind,
                         open(f, errors='replace').read()):
        t = m.group(1).strip()
        if t:
            open(os.path.join(out, hashlib.md5(t.encode()).hexdigest()),
                 'w').write(t)
PY
  fi
  if ${bin} -max_total_time=${SECS} -max_len=65536 -timeout=10 \
       -artifact_prefix=${OUT}/crash_${t}_ ${OUT}/corpus_${t} \
       >${OUT}/fuzz_${t}.log 2>&1; then
    echo "fuzz ${t}: $(grep -o 'Done [0-9]* runs' ${OUT}/fuzz_${t}.log)" \
         "in ${SECS} s, nothing found"
  else
    echo "fuzz ${t}: FOUND, its input and log in ${OUT}:"
    grep -m3 "ERROR\|runtime error\|exited\|KERR KILL" ${OUT}/fuzz_${t}.log
    fail=1
  fi
done
exit ${fail}

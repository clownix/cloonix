#!/bin/bash
# The suites played with daemons that watch their own memory or threads:
#   ./suites_san.sh address|thread <command...>
#   ./suites_san.sh address ./teststorm.py nemo mito
# Run from debug/, the nets stopped: the daemons are compiled in /tmp, put by
# sudo in the place of the installed ones, the nets nemo and mito started,
# the command played, the installed ones put back. Its exit: 1 when the
# command failed or with a report, one file a process in
# /tmp/cloonix_san/reports. The webshark does not start from the page then:
# the page server has the libraries of this machine and allows it those
# alone. A bound on a time may be missed.
set -e
HERE=$(cd $(dirname $0) && pwd)
CLOONSRC=$(cd ${HERE}/../../cloonix/cloonsrc && pwd)
BIN=/usr/libexec/cloonix/cloonfs/bin
OUT=/tmp/cloonix_san
KIND=$1
shift
case "${KIND}" in
  address) SAN="-fsanitize=address,undefined -fno-sanitize=alignment \
-fsanitize-recover=all"; LIBS="-static-libasan -static-libubsan" ;;
  thread) SAN="-fsanitize=thread -Wno-tsan"; LIBS="-static-libtsan" ;;
  *) sed -n '2,14s/^# \?//p' $0; exit 1 ;;
esac
rm -rf ${OUT}/src ${OUT}/reports
mkdir -p ${OUT}/src ${OUT}/reports ${OUT}/was
chmod 1777 ${OUT}/reports
cp -a ${CLOONSRC}/. ${OUT}/src/
for i in asan ubsan tsan; do
  echo "const char *__${i}_default_options(void) { return \"log_path=\
${OUT}/reports/r:log_exe_name=1:halt_on_error=0:exitcode=0:detect_leaks=0:\
print_stacktrace=1:report_signal_unsafe=0:die_after_fork=0\"; }"
done > ${OUT}/opts.c
gcc -c -fPIE -o ${OUT}/opts.o ${OUT}/opts.c
export CFLAGS="-g -O1 -fPIE -fno-omit-frame-pointer ${SAN}"
export LDFLAGS="-pie ${SAN} ${LIBS} ${OUT}/opts.o"
DIRS="proxymous doorways uml_cloonix_switch suid_power box lan snf nat a2b c2c
      sat lte bt_air jscloonix/jscloonix"
for i in lib_io_clownix lib_rpc_clownix ${DIRS}; do
  make -s -C ${OUT}/src/${i} clean > /dev/null 2>&1 || true
  make -s -C ${OUT}/src/${i} CLOONIX_ROOT=${OUT}/src > ${OUT}/build.log 2>&1 \
    || { echo "${i} does not build:"; tail -20 ${OUT}/build.log; exit 1; }
done
put_back()
{
  for i in nemo mito; do cloonix stop ${i} > /dev/null 2>&1 || true; done
  sudo cp -a ${OUT}/was/. ${BIN}/
}
for i in $(cd ${OUT}/src && ls */cloonix-* jscloonix/jscloonix/cloonix-gui-server); do
  at=${i##*/}
  [ ${at} != cloonix-gui-server ] || at=jscloonix/${at}
  [ -x ${OUT}/src/${i} ] && [ -f ${BIN}/${at} ] || continue
  (cd ${BIN} && sudo cp -a --parents ${at} ${OUT}/was/)
  trap put_back EXIT
  sudo rm ${BIN}/${at}
  sudo cp ${OUT}/src/${i} ${BIN}/${at}
done
sudo chmod 4755 ${BIN}/cloonix-suid-power
for i in nemo mito; do cloonix start ${i} > /dev/null; done
rc=0
"$@" || rc=$?
for i in nemo mito; do cloonix stop ${i} > /dev/null 2>&1 || true; done
nb=$(ls ${OUT}/reports | wc -l)
echo "suites_san ${KIND}: $* gave ${rc}, ${nb} process(es) with a report"
grep -h "ERROR: AddressSanitizer\|runtime error\|WARNING: ThreadSanitizer" \
     ${OUT}/reports/* 2>/dev/null | sort | uniq -c | sort -rn | head -40
[ ${nb} = 0 ] && [ ${rc} = 0 ]

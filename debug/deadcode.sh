#!/bin/bash
# What the linker throws away.
set -e
HERE=$(cd $(dirname $0) && pwd)
CLOONSRC=$(cd ${HERE}/../cloonix/cloonsrc && pwd)
OUT=/tmp/cloonix_deadcode
rm -rf ${OUT}
mkdir -p ${OUT}

# after the flags of the Makefiles: their -O2 inlines, a function inlined
# everywhere is not a dead one
GCC=${OUT}/gcc_o0
cat > ${GCC} << "EOF"
#!/bin/bash
exec gcc "$@" -ffunction-sections -fdata-sections -O0 -fno-inline
EOF
chmod 755 ${GCC}
# the functions the headers of glob_include define: a weak or static copy
# in every object, one kept
HDR=$(cat ${CLOONSRC}/glob_include/glob_common.h \
          ${CLOONSRC}/glob_include/kerr_gate.h \
      | awk '/^[a-z]/{sig=$0} /^\{/{print sig}' | grep -oE '[a-z_0-9]+\(' \
      | tr -d '(' | sort -u | paste -sd'|')
GCLD="-Wl,--gc-sections -Wl,--print-gc-sections"
INCS="-I${CLOONSRC}/glob_include -I${CLOONSRC}/lib_io_clownix/include \
      -I${CLOONSRC}/lib_rpc_clownix/include"

# what the linker said, as "<function> <object>" lines
collect()
{
  grep 'removing unused section' \
  | grep -oE "'\.text\.[^']+' in file '[^']+'" \
  | sed "s/'\.text\.//;s/' in file '/ /;s/'//" | sort -u
}

# the two libraries, rebuilt with sections
for i in lib_io_clownix lib_rpc_clownix; do
  ( cd ${CLOONSRC}/${i}
    make clean >/dev/null 2>&1 || true
    make CC="${GCC}" >/dev/null 2>&1 )
done

# the daemons a Makefile builds
for i in uml_cloonix_switch suid_power doorways proxymous cxp_cli box kvm \
         dtach; do
  n=$(basename ${i})
  ( cd ${CLOONSRC}/${i}
    make clean >/dev/null 2>&1 || true
    make CC="${GCC}" LDFLAGS="${GCLD}" 2>&1 | collect > ${OUT}/${n}.txt
    make clean >/dev/null 2>&1 || true )
done

# the agent: dead only if dead in its kvm and in its cnt build
( cd ${CLOONSRC}/insider_agents/cloonix_agent
  for side in kvm cnt; do
    [ ${side} = kvm ] && SIDE="main_kvm.c wifi.c hwsim_nl.c radio_wifi.c bt.c" || \
      SIDE="main_cnt.c wifi_none.c bt_none.c small_ip.c"
    make clean >/dev/null 2>&1 || true
    make CC="${GCC}" LDFLAGS="${GCLD}" SIDE="${SIDE}" 2>&1 | collect \
      > ${OUT}/agent_${side}.lst
  done
  make clean >/dev/null 2>&1 || true
  comm -12 ${OUT}/agent_kvm.lst ${OUT}/agent_cnt.lst > ${OUT}/cloonix_agent.txt )

# the gui server: one translation unit
( cd ${CLOONSRC}/jscloonix/jscloonix
  ${GCC} -g -D_GNU_SOURCE -w ${INCS} cloonix_gui_server.c -o ${OUT}/gui \
    ${GCLD} -Wl,--start-group -L${CLOONSRC}/lib_rpc_clownix -lrpc_clownix \
    -L${CLOONSRC}/lib_io_clownix -lio_clownix -Wl,--end-group \
    -lcrypto -lrt -lutil -lm -lpthread -Wl,--allow-multiple-definition 2>&1 \
    | collect > ${OUT}/jscloonix.txt )

# the helpers: the sources of their Makefile
for i in lan snf a2b sat lte bt_air c2c nat; do
  srcs=$(make -s -C ${CLOONSRC}/${i} sources)
  ( cd ${CLOONSRC}/${i}
    ${GCC} -g -w ${INCS} -iquote ../a2b/src \
      ${srcs} \
      -o ${OUT}/${i} \
      ${GCLD} -L${CLOONSRC}/lib_io_clownix -L${CLOONSRC}/lib_rpc_clownix \
      -lio_clownix -lrpc_clownix -lcrypto -lm -lrt -lpthread 2>&1 \
      | collect > ${OUT}/${i}.txt )
done

for i in lib_io_clownix lib_rpc_clownix; do
  ( cd ${CLOONSRC}/${i}; make clean >/dev/null 2>&1 || true )
done

# cxp_wire.c is in the cxp client and the agent: dead only in both
W="obj/cxp_wire.o"
grep " ${W}$" ${OUT}/cloonix_agent.txt > ${OUT}/cxp_wire_srv.lst || true
grep -v " ${W}$" ${OUT}/cxp_cli.txt > ${OUT}/cxp_cli.lst || true
grep " ${W}$" ${OUT}/cxp_cli.txt | comm -12 - ${OUT}/cxp_wire_srv.lst \
  >> ${OUT}/cxp_cli.lst || true
sort -o ${OUT}/cxp_cli.txt ${OUT}/cxp_cli.lst

echo
echo "unreachable in the binary's own sources (recv_* stubs left out,"
echo "a weak default of the library stands in for each):"
echo
for f in ${OUT}/*.txt; do
  n=$(basename ${f} .txt)
  own=$(grep -v '\.a(' ${f} | awk '{print $1}' | grep -v '^recv_' \
        | grep -v '^pthexec_' | grep -vxE "${HDR}" | sort -u \
        | tr '\n' ' ')
  [ -n "${own}" ] && echo "  ${n}: ${own}"
done

# a binary that does not link the library drops nothing of it
NB=$(grep -l 'libio_clownix' ${OUT}/*.txt | wc -l)
echo
echo "lib_io_clownix, unused by all ${NB} binaries that link it:"
echo
cat ${OUT}/*.txt | grep 'libio_clownix' | grep -vE "^(${HDR}) " \
  | sed -E 's/ .*\.a\(/ /;s/\.o\)//' | sort | uniq -c \
  | awk -v n=${NB} '$1==n{print "  "$3": "$2}' | sort

echo
echo "lib_rpc_clownix, unused by all five daemons that decode the rpc:"
echo
cat ${OUT}/uml_cloonix_switch.txt ${OUT}/suid_power.txt ${OUT}/doorways.txt \
    ${OUT}/proxymous.txt ${OUT}/jscloonix.txt | grep 'librpc_clownix' \
  | sed -E 's/ .*\.a\(/ /;s/\.o\)//' | sort | uniq -c \
  | awk '$1==5{print "  "$3": "$2}' | sort

echo
echo "raw lists in ${OUT}/"

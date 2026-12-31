#!/bin/bash
# tst_max.sh on the toys: top_testitalltoy.sh makes and starts them, its env
# points soak.py at their client, work zones and syslogs. Every step is
# checked. What it says goes to /tmp/eternal_toy.txt too; at its end, ctrl-c
# included, run_report.py puts that, the findings of the soak, the
# init-starter logs of the toys and the faults of the host and of the toys
# with no KERR into the syslog as KERR-RUN lines.
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
OUT=/tmp/eternal_toy.txt
TOYDIR=${TESTITALLTOY_DIR:-${HOME}/testitalltoy}
rm -f ${OUT} /tmp/soak_*.txt
export PYTHONUNBUFFERED=1
exec > >(tee -i ${OUT}) 2>&1
SINCE=$(date +%s)
report() {
  local f sys=""
  trap - EXIT
  trap '' INT
  sleep 1
  for f in ${TOYDIR}/*/rootfs/cloonix/cloonfs/var/log/syslog; do
    [ -f "${f}" ] && sys="${sys} --syslog $(basename ${f%%/rootfs/*}) ${f}"
  done
  python3 ./run_report.py --since ${SINCE} ${sys} ${OUT} \
    --tail 2000 $(ls /tmp/soak_*.txt 2>/dev/null) \
    --tail 200 $(ls ${TOYDIR}/*/rootfs/root/cloonix-init-starter.log 2>/dev/null) || true
}
trap report EXIT
trap 'exit 130' INT TERM
if ! ./top_testitalltoy.sh start; then
  echo
  echo "the toys did not start, so nothing below can be trusted."
  exit 1
fi
eval $(./top_testitalltoy.sh env)

# The sizes are those of the development host; the environment overrides
# them, for a smaller machine.
SOAK_PEER=mito SOAK_AGENT=1 SOAK_MAX_LIVE=${SOAK_MAX_LIVE:-45} SOAK_C2C=2 SOAK_SNF_KILL=300 \
SOAK_WEIGHTS=kvm=20 SOAK_MAX_LIVE_KVM=${SOAK_MAX_LIVE_KVM:-25} \
./soak.py nemo 8
exit
}

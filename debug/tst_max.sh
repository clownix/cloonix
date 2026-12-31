#!/bin/bash
# Every step is checked. What it says goes to /tmp/eternal.txt too; at its
# end, ctrl-c included, run_report.py puts that, the findings of the soak and
# the faults of the host with no KERR into the syslog as KERR-RUN lines.
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
OUT=/tmp/eternal.txt
rm -f ${OUT} /tmp/soak_*.txt
export PYTHONUNBUFFERED=1
exec > >(tee -i ${OUT}) 2>&1
SINCE=$(date +%s)
report() {
  trap - EXIT
  trap '' INT
  sleep 1
  python3 ./run_report.py --since ${SINCE} ${OUT} \
    --tail 2000 $(ls /tmp/soak_*.txt 2>/dev/null) || true
}
trap report EXIT
trap 'exit 130' INT TERM
./fresh_nets.sh || exit 1

# The sizes are those of the development host; the environment overrides
# them, for a smaller machine.
SOAK_PEER=mito SOAK_AGENT=1 SOAK_MAX_LIVE=${SOAK_MAX_LIVE:-45} SOAK_C2C=2 SOAK_SNF_KILL=300 \
SOAK_WEIGHTS=kvm=20 SOAK_MAX_LIVE_KVM=${SOAK_MAX_LIVE_KVM:-25} \
./soak.py nemo 8
exit
}

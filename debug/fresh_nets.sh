#!/bin/bash
# fresh_nets.sh [command...]: nemo and mito cleaned and started, both
# answering a cli, then the command, one of the long suites:
#   ./fresh_nets.sh ./testbigflows.py nemo mito
#   ./fresh_nets.sh ./testfailures.py nemo mito
#   ./fresh_nets.sh ./teststorm.py nemo mito
cd "$(dirname "$0")" || exit 1
for net in nemo mito; do ./clean_net.sh ${net} || exit 1; done
for net in nemo mito; do cloonix start ${net} || exit 1; done
for net in nemo mito; do
  n=0
  until cloonix cli ${net} dump commands >/dev/null 2>&1; do
    n=$((n + 1))
    [ ${n} -lt 150 ] || { echo "${net} started but never answered a cli in 30 seconds."; exit 1; }
    sleep 0.2
  done
done
[ $# -eq 0 ] || exec "$@"

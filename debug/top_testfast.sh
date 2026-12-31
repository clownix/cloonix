#!/bin/bash
# top_testfast.sh - fast non-regression: every item once, short sub tests,
# two demos; a step that fails is recorded and the run goes on, step times
# printed. Starts nemo and mito, except under top_testitalltoy.sh run
# (TESTITALL_TOY).
#   ./top_testfast.sh
#   ./top_testitalltoy.sh start && ./top_testitalltoy.sh run ./top_testfast.sh
# read whole before it runs: replaced on disk meanwhile, it goes on as it was
{
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/steps.sh"
cd "${HERE}"
SUBS="sub_rpc.py sub_web_refusals.py sub_web_ws_topo.py sub_client_exits.py \
sub_position_readback.py sub_item_note.py sub_ftopo_consistency.py sub_snf_corner.py \
sub_sniff_modes.py sub_a2b_replace.py sub_c2c_replug.py sub_c2c_mac_mangle.py \
sub_c2c_udp_garbage.py sub_twonets_samename.py sub_web_ctl.py sub_cntwifi.py \
sub_fail_publish_busy.py sub_fail_bad_images.py sub_userns_container.py \
sub_container_devices.py sub_phy.py sub_toy_first.py \
sub_try.py sub_dhcp.py sub_host_clean.py"
DEMOS="cloonix/cnt.py,cloonix/cntwifi.py"
T0=$(date +%s)

# The table, then on a failure the FAILED lines.
on_exit()
{
  local rc=$?
  trap - EXIT
  steps_times testfast
  echo "  total $(( $(date +%s) - T0 ))s"
  [ "${rc}" -ne 0 ] && failed_lines top_testfast.sh ${rc}
  exit "${rc}"
}
trap on_exit EXIT

echo "=========================================================="
echo "1. the nets"
echo "=========================================================="
if [ -n "${TESTITALL_TOY}" ]; then
  echo "the toys of top_testitalltoy.sh, started already"
else
  step "nemo and mito started" ./top_testitall.sh start
  # nothing runs without them
  [ ${STEP_RC} -eq 0 ] || exit 1
fi

echo
echo "=========================================================="
echo "2. every item, on nemo with mito as the peer"
echo "=========================================================="
step testitall.py python3 ./testitall.py nemo mito

echo
echo "=========================================================="
echo "3. the short sub tests"
echo "=========================================================="
for sub in ${SUBS}; do
  echo
  step ${sub} python3 ./${sub} nemo mito
done

echo
echo "=========================================================="
echo "4. two demos"
echo "=========================================================="
step demos python3 ./demo_test.py nemo mito --only ${DEMOS}

steps_verdict && { echo; echo "TESTFAST OK"; }
exit ${STEP_RC}
}

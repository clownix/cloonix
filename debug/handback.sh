# handback.sh - sourced by top_testitall.sh and top_testitalltoy.sh: what to
# give back after a run to explore a failure, printed at its start and again
# at its failure, each command ready to be cut and pasted; and by baked.sh of
# build_tools/vmbuild, which packs the same files in its kvm.
#   handback top_testitall.sh
#   handback top_testitalltoy.sh <toy directory>

# The KERR lines of the last launch of suite, from every rotation of the
# syslog, oldest first: a run may cross one.
handback_kerr_cmd()
{
  echo "zcat -f \$(ls -tr /var/log/syslog*) </dev/null | grep KERR | tac | sed '/KERR-MARK: CLOONIX-PHASE ${1//./\\.} start/q' | tac"
}

# The files a run bounds, whole: those of the toys when a toy directory is
# given; the counts of a bundle that counts what it runs.
handback_files()
{
  local toys=$2
  if [ -n "${toys}" ]; then
    echo "/tmp/testitalltoy_console.txt /tmp/demo_fails.txt /tmp/demo_skips.txt /tmp/test_skips.txt /tmp/demo_log ${HOME}/cloonix_kerr/*.log ${toys}/*/rootfs/cloonix/cloonfs/var/log/syslog ${toys}/*/worktmp/box.log ${toys}/*/rootfs/root/cloonix-init-starter.log /tmp/testbigflows_max_nemo.txt /tmp/eternal_toy.txt /tmp/soak_*.txt /tmp/points_*.txt /dev/shm/cloonix_count"
  else
    echo "/tmp/testitall_console.txt /tmp/demo_fails.txt /tmp/demo_skips.txt /tmp/test_skips.txt /tmp/demo_log /var/log/syslog /tmp/testbigflows_max_nemo.txt /tmp/eternal.txt /tmp/soak_*.txt /tmp/points_*.txt /tmp/cloonix_fuzz/crash_* /tmp/cloonix_fuzz/*.log /dev/shm/cloonix_count"
  fi
}

handback()
{
  local suite=$1 name=${1%.sh} toys=$2 kerr more who="nemo and mito"
  kerr=/tmp/kerr_${name#top_}.txt
  more=/tmp/handback_${name#top_}.tar.gz
  [ -n "${toys}" ] && who="the toys"
  cat <<EOF

==========================================================
what to give back after this run, failed or not
==========================================================
the one file: every line of this launch with KERR in it, the start and
every phase marked, the KERR of ${who}, what the programs of cloonix
said, then the console, the log of every demo that did not pass and the
faults with no KERR, put there by run_report.py at the end. Made once the
run is over, the syslog left whole during it (no truncate), from all its
rotations, as a run may cross one (a rotated file may be root's only):

sudo $(handback_kerr_cmd ${suite}) > ${kerr}

  ${kerr}, with the sources.tar.gz of the tree tested

asked for more, the files that one bounds, whole, in one tarball:

tar czf ${more} --ignore-failed-read $(handback_files ${suite} ${toys}) 2>/dev/null

EOF
  if [ -n "${toys}" ]; then
    cat <<EOF
  the console, the demos that did not pass and their logs, the skips, the
  KERR of every toy, the syslog, box and init logs of each toy, the
  maximum flows, the endurance: ${more}
==========================================================

EOF
  else
    cat <<EOF
  the console, the demos that did not pass and their logs, the skips, the
  whole syslog, the maximum flows, the endurance: ${more}
==========================================================

EOF
  fi
}

#!/bin/bash
# not_so_top_baked.sh - the quick test of what doitall.sh made alone, the
# first step of top_baked.sh: top_baked.sh with BAKED_QUICK=1, baked.sh in
# four kvm side by side (its parts_of): every sub, every demo, testitall.py,
# testfailures.py, the tree, the maxima of the flows, their floods short, on
# the bundle and on the toy, and one specialised toy, each its turn; beside
# it distro_baked.sh, the six distros but trixie; some 90 minutes with the
# preparation. It waits for a doitall.sh that still builds, then runs in the
# background.
#   ./doitall.sh quick && ./not_so_top_baked.sh
# At its end, the one file to give back:
#   ~/not_so_top_baked.tar.gz   baked_quick_testitall.tar.gz,
#                               baked_quick_testitalltoy.tar.gz,
#                               baked_quick_demos.tar.gz,
#                               baked_quick_items.tar.gz,
#                               autotest.tar.gz (the distros), the log, what
#                               doitall.sh said, the history
export BAKED_QUICK=1
exec "$(cd "$(dirname "$0")" && pwd)/top_baked.sh" "$@"

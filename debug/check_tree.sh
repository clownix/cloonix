#!/bin/bash
# check_tree.sh - the docs and the tree, phase 2 of top_testitall.sh and
# top_testitalltoy.sh: the three books first, since their build writes
# doc/gen, the pages made from the demo lists and their docstrings, then
# every checker on all of it. A checker that fails is told and the next one
# goes on; every failure listed at the end, exit 1.
cd "$(dirname "$0")"
# no __pycache__ left in the tree
export PYTHONDONTWRITEBYTECODE=1
FAILED=()
check()
{
  if ! "$@"; then
    echo "CHECK FAILED: $*, the checks go on"
    FAILED+=("$*")
  fi
}
# a test or a demo erased, its name left in the list of the first ones
lists()
{
  local n rc=0
  for n in $(grep -hv '^#' subs_first subs_load | sed 's/^/.\//') \
           $(grep -hv '^#' demos_first | sed 's/^/..\/demos\//'); do
    [ -f ${n} ] || { echo "listed and not there: ${n}"; rc=1; }
  done
  return ${rc}
}
# a target of the fuzz nobody plays here still has to be one of this code
fuzz_targets()
{
  local src=$(cd ../cloonix/cloonsrc && pwd) t extra rc=0
  for t in fuzz/fuzz_*.c; do
    extra=$(sed -n 's#^/\* build: \(.*\) \*/$#\1#p' ${t} | sed "s#CLOONSRC#${src}#g")
    gcc -w -fsyntax-only -Werror=implicit-function-declaration ${t} ${extra} \
        -I${src}/glob_include -I${src}/lib_io_clownix/include \
        -I${src}/lib_io_clownix/src -I${src}/lib_rpc_clownix/include \
        -I${src}/lib_rpc_clownix/src || rc=1
  done
  return ${rc}
}
if command -v sphinx-build >/dev/null 2>&1; then
  for book in xdoc_user xdoc_dev xdoc_toy; do
    out=$(mktemp -d /tmp/testitall_${book}_XXXX)
    if sphinx-build -q -W -b html ../httpdoc/${book} ${out} \
         >${out}.log 2>&1; then
      echo "${book} builds with no warning"
    else
      echo "${book} does not build clean:"
      cat ${out}.log
      FAILED+=("sphinx-build of ${book}")
    fi
    rm -rf ${out} ${out}.log
  done
else
  echo "(no sphinx-build: the three books are not built, and the pages they"
  echo " make from the demos, doc/gen, are checked only if a build left them)"
fi
check lists
check ./check_docs.sh
check ./check_doc_words.sh
check python3 ./check_cli.py
check python3 ./check_coherence.py
check python3 ./check_host_check.py
check python3 ./check_get.py
check python3 ./check_oci.py
check python3 ./check_public_repo.py
check python3 ./check_apply.py
check python3 ./check_packages.py
check python3 ./check_install.py
check python3 ./check_box.py
check python3 ./check_disk.py
check python3 ./check_kvm.py
check python3 ./check_doc_cli.py
check python3 ./check_site.py
check ./check_wire.sh
check python3 ./check_kerr.py
check python3 ./kerr_triage.py --selftest
check python3 ./check_dissectors.py
check ./check_io.sh
check python3 ./check_demos.py --quiet
if command -v gcc >/dev/null 2>&1 && [ -e /usr/include/openssl/evp.h ]; then
  check fuzz_targets
  check python3 ./check_untar.py
  check python3 ./check_nat_lan.py
else
  echo "(no gcc or no libssl-dev: the targets of the fuzz are not compiled,"
  echo " nor the extraction of the images, nor the dhcp of the nat)"
fi
if command -v node >/dev/null 2>&1; then
  check node ./check_canvas.js
else
  echo "(no node: the drawing of the canvas is not tried)"
fi
if [ ${#FAILED[@]} -ne 0 ]; then
  echo
  echo "${#FAILED[@]} check(s) of the tree failed, the checks going on after each:"
  for f in "${FAILED[@]}"; do
    echo "    ${f}"
  done
  exit 1
fi

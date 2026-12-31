#!/bin/sh
# net_test.sh <lab>: the lab, a directory or a name that cloonix knows, made in a toy of cloonix,
# its tests played, lab.tap written, the exit status that of the tests; no root is needed
set -e
lab=$1
[ ! -e "$1" ] || lab=$(realpath "$1")
tap=${PWD}/lab.tap
cd "${RUNNER_TEMP:-/tmp}"
curl -sfL ${CLOONIX_TOY:-https://clownix.net/downloads/cloonix-toy.tar.xz} | tar xJ
cd cloonix-toy
./setup.sh
trap './nemocmd stop' EXIT
./nemocmd start
./bin/cloonix cli nemo apply "${lab}"
./bin/cloonix cli nemo test "${lab}" > "${tap}" || { cat "${tap}"; exit 1; }

#!/bin/bash
# get_ceos.sh - Arista cEOS-lab as an image for add cnt. Arista gives it to
# whoever has an account on its site, a free one: the file is downloaded by
# hand, this script finds it.
#
# ./get_ceos.sh                               the newest of ~/Downloads, ~, .
# ./get_ceos.sh ~/cEOS64-lab-4.34.2F.tar.xz   that one
#
# add cnt ceos1 eth=3 ceos: eth0 is Ethernet1, eth1 is Ethernet2...
FILE=$1
if [ -z "${FILE}" ]; then
  # the names of that directory in english and in french
  FILE=$(ls -t ~/Downloads/cEOS*-lab-*.tar* \
         ~/T*l*chargements/cEOS*-lab-*.tar* \
         ~/cEOS*-lab-*.tar* ./cEOS*-lab-*.tar* 2>/dev/null | head -1)
fi
if [ ! -f "${FILE}" ]; then
  echo "ERROR: ${FILE:-cEOS64-lab-<release>.tar.xz} not found. To have it:"
  echo "  1 a free account of Arista, made from"
  echo "https://www.arista.com/en/login"
  echo "  2 its download page: EOS, a release of 4.32 or later, cEOS-lab"
  echo "https://www.arista.com/en/support/software-download"
  echo "  3 this script again: it looks in ~/Downloads, in ~ and here"
  exit 1
fi
FILE=$(realpath "${FILE}")
RELEASE=$(basename "${FILE}" | sed -n 's/.*-lab-4\.\([0-9]*\)\..*/\1/p')
if [ -n "${RELEASE}" ] && [ "${RELEASE}" -lt 32 ]; then
  echo "ERROR: $(basename "${FILE}") is of before 4.32, it wants the cgroups v1"
  echo "       that a linux of today has no more: take a later release"
  exit 1
fi
cd "$(dirname "$0")" || exit 1
echo "${FILE}"
cloonix get --again "${FILE}" name=ceos init=./ceos_init.sh || exit 1
echo "about 2 GB of memory a switch; a lab with it:"
echo "$(pwd)/lab_ceos.py nemo"

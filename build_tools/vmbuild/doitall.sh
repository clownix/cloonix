#!/bin/bash
# doitall.sh [<target>...] - the tree built in the builder, what it makes
# brought into ${HOME}: with no target everything, else only what is named.
#   ./doitall.sh             the bundle, the toy, every specialised toy
#   ./doitall.sh bundle      cloonix-bundle.tar.gz, cloonix-debug.tar.gz, the
#                            debug tables of its programs and the selftests of
#                            the radios, sources.tar.gz, this tree, and cloonix_packages/, that bundle as a
#                            .deb, a .rpm, a .pkg.tar.xz and an .apk
#   ./doitall.sh toy         cloonix-toy.tar.xz
#   ./doitall.sh lte frr     cloonix-lte-toy.tar.xz cloonix-frr-toy.tar.xz
#   ./doitall.sh quick       what not_so_top_baked.sh plays: the bundle, the
#                            toy, the specialised toy whose turn it is; no
#                            package
#   COUNT=1 ./doitall.sh     the same, of a bundle that counts the lines of its
#                            C and of its client that run: ./top_baked.sh then
#                            gives what no test ran, read by debug/count/count_report.py.
#                            Slower, its speeds are no measure; not to deliver
# It asks nothing of the local repo nor of internet; the repo not there, it
# says so and builds: the tests that follow stop without it.
# The builder starts blank and a toy is made from the installed bundle: the
# bundle is compiled there whatever the target.
HERE=`pwd`
NET="mito"
QCOW2="seedbuilder_big.qcow2"
NAME="dev"
PARAMS="ram=8000 cpu=4 eth=1"
BULK="/var/lib/cloonix/bulk"
CLOONIX_TREE_ROOT=${HERE}/../..
# Every create_<toy>_toy_targz.sh of toy_targz, its image(s) named in it.
SPECIALS=$(cd ${CLOONIX_TREE_ROOT}/toy_targz && ls create_*_toy_targz.sh | \
           sed 's/^create_\(.*\)_toy_targz\.sh$/\1/')
ALL=$(echo bundle toy ${SPECIALS})
usage()
{
  sed -n '2,22p' "$0"
  echo "targets: ${ALL} quick"
}
case " $* " in *" -h "*|*" --help "*) usage; exit 0 ;; esac
QUICK=""
. ${HERE}/baked_chain.sh
if [ "$*" = "quick" ]; then
  QUICK=1
  set -- bundle toy $(special_next ${SPECIALS})
  echo "quick: $*"
fi
for t in "$@"; do
  case " ${ALL} " in
    *" ${t} "*) ;;
    *) echo "ERROR no target \"${t}\", nothing built"; usage; exit 1 ;;
  esac
done
TARGETS=${*:-${ALL}}
wanted() { case " ${TARGETS} " in *" $1 "*) ;; *) return 1 ;; esac; }
# for the tests alone, said now and not after the build
repo_served || \
  echo "WARNING the local repo is not there: this build does without, the tests after it will not"
packages() { [ -z "${QUICK}" ] && wanted bundle; }
TOYS=""
for t in ${SPECIALS}; do wanted ${t} && TOYS="${TOYS} ${t}"; done
set +e
is_started=$(cloonix cli $NET dump pid |grep cloonix_server)
if [ "x$is_started" == "x" ]; then
  printf "\nServer Not started, launching:"
  printf "\ncloonix start $NET:\n"
  cloonix start $NET
else
  cloonix cli $NET del all
fi
set -e
if [ ! -e ${CLOONIX_TREE_ROOT}/cloonix/cloonix_config.py ]; then
  echo NOT FOUND:
  echo ${CLOONIX_TREE_ROOT}/cloonix/cloonix_config.py
  exit 1
fi
builder_up()
{
  local tries=0
  cloonix cli ${NET} add kvm ${NAME} ${PARAMS} ${QCOW2}
  sleep 3
  while ! cloonix cli ${NET} ssh ${NAME} "echo" 2>/dev/null; do
    tries=$((tries+1))
    [ ${tries} -lt 60 ] || { echo "ERROR ${NAME} never answered"; exit 1; }
    echo ${NAME} not ready, waiting 5 sec
    sleep 5
  done
}
# $1: the bulk of the builder, a name a line. The images of TOYS not in it.
images_missing()
{
  local image
  [ -n "${TOYS}" ] || return 0
  for image in $(${CLOONIX_TREE_ROOT}/toy_targz/lib/toy_images.sh ${TOYS}); do
    echo "$1" | grep -qxF "${image}.tar.gz" || echo -n " ${image}"
  done
}
# Three levels: seedbuilder.sh and builder.sh take from the repo, builder.sh
# the toy images from the bulk of this host too, this one from nothing: the
# build finds all it needs in seedbuilder_big.qcow2, the toy images in its
# bulk.
if [ ! -e ${BULK}/${QCOW2} ]; then
  echo "ERROR ${BULK}/${QCOW2} does not exist: ./builder.sh makes it"
  exit 1
fi
BASE=trixie_base_rootfs.tar.gz
if [ ! -s ${BULK}/${BASE} ]; then
  echo "ERROR ${BULK}/${BASE} does not exist: ./rootfs_targz_store.sh makes it"
  exit 1
fi
builder_up
HAVE=$(cloonix cli ${NET} ssh ${NAME} "ls ${BULK} 2>/dev/null; true")
MISSING=$(images_missing "${HAVE}")
if [ -n "${MISSING}" ]; then
  echo "ERROR ${QCOW2} lacks the toy image(s):${MISSING}"
  echo "./builder.sh makes it again with every toy image, from the bulk of this host"
  exit 1
fi
# a sentence with no clip is a silent step, no more
python3 ${CLOONIX_TREE_ROOT}/debug/demo_voice.py --check || \
  echo "WARNING those above are not spoken, debug/demo_voice.py --missing makes them"
rm -rf /tmp/cloonix_build_tree
mkdir -p /tmp/cloonix_build_tree
cd ${CLOONIX_TREE_ROOT}
./allclean
tar zcvf /tmp/cloonix_build_tree/sources.tar.gz --exclude=./.git .
cloonix cli ${NET} ssh ${NAME} "mkdir -p /root/sources ${BULK}"
cloonix cli ${NET} scp ${BULK}/${BASE} ${NAME}:${BULK}
cloonix cli ${NET} scp /tmp/cloonix_build_tree/sources.tar.gz ${NAME}:/root/sources
cloonix cli ${NET} ssh ${NAME} "cd /root/sources ; tar xvf sources.tar.gz ; rm sources.tar.gz"
if [ -n "${COUNT}" ]; then
  cloonix cli ${NET} ssh ${NAME} "cd /root/sources; cp debug/count/cloonix_count.py cloonix/; \
    sed -i 's/^    import cloonix_client$/    import cloonix_count, cloonix_client/' cloonix/cloonix; \
    PATH=/root/sources/debug/count:\${PATH} ./doitall && cd /root && \
    find cloonix_bundle -name '*.gcno' | tar cJf cloonix-count.tar.xz -T -"
else
  cloonix cli ${NET} ssh ${NAME} "cd /root/sources; ./doitall"
fi
if wanted bundle; then
  # the tests top_baked.sh plays are those of the tree of that bundle,
  # whatever became of this one meanwhile
  cp /tmp/cloonix_build_tree/sources.tar.gz ${HOME}/sources.tar.gz.new
  mv -f ${HOME}/sources.tar.gz.new ${HOME}/sources.tar.gz
  echo "sources.tar.gz made of this tree"
  cloonix cli ${NET} scp ${NAME}:/root/cloonix-bundle.tar.gz ${HOME}
  echo "cloonix-bundle.tar.gz built"
  cloonix cli ${NET} scp ${NAME}:/root/cloonix-debug.tar.gz ${HOME}
  # there: that bundle and its toys count what they run
  rm -f ${HOME}/cloonix-count.tar.xz
  [ -z "${COUNT}" ] || cloonix cli ${NET} scp ${NAME}:/root/cloonix-count.tar.xz ${HOME}
fi
rm -rf /tmp/cloonix_build_tree
if packages; then
  # the bundle just made, its libraries with it: no repository, no compilation
  cloonix cli ${NET} ssh ${NAME} "rm -rf /root/cloonix_packages; python3 /root/sources/build_tools/packages/bundle_packages.py /root/cloonix-bundle /root/cloonix_packages" || \
    echo "WARNING: PACKAGES NOT MADE, see above: the distros are tested with the bundle"
  rm -rf ${HOME:?}/cloonix_packages
  mkdir ${HOME}/cloonix_packages
  for p in $(cloonix cli ${NET} ssh ${NAME} "ls /root/cloonix_packages" | tr -d '\r'); do
    cloonix cli ${NET} scp ${NAME}:/root/cloonix_packages/${p} ${HOME}/cloonix_packages
    echo "cloonix_packages/${p} built"
  done
  # what the test of the distros looks at: packages_made() of autotest_common.sh
  md5sum < ${HOME}/sources.tar.gz > ${HOME}/cloonix_packages/made_with
fi
if wanted toy || [ -n "${TOYS}" ]; then
  cloonix cli ${NET} ssh ${NAME} "cd /root/cloonix-bundle; ./install_cloonfs"
fi
if wanted toy; then
  cloonix cli ${NET} ssh ${NAME} "cd /root/sources/toy_targz; ./create_toy_targz.sh"
  cloonix cli ${NET} scp ${NAME}:/root/cloonix-toy.tar.xz ${HOME}
  echo "cloonix-toy.tar.xz built"
fi
# The specialised toys, their images in seedbuilder_big.qcow2 (builder.sh):
# TOYS_AT_ONCE of them at a time, xz takes one cpu and 700 MB for each; each
# built whatever the others did, what it said in TOYS_LOG, which top_baked.sh
# gives back; the toy of an earlier build removed first, none tested with
# other sources than its own.
TOYS_AT_ONCE=3
TOYS_LOG=${HOME}/cloonix_toys_build.log
: > ${TOYS_LOG}
NOT_BUILT=""
SAID=$(mktemp -d /tmp/cloonix_toys.XXXXXX)
toy_build()
{
  cloonix cli ${NET} ssh ${NAME} "rm -f /root/cloonix-$1-toy.tar.xz; cd /root/sources/toy_targz; ./create_$1_toy_targz.sh 2>&1; echo \"exit \$?\"" > ${SAID}/$1 2>&1
  tail -n 1 ${SAID}/$1 | grep -qx "exit 0" && \
    cloonix cli ${NET} scp ${NAME}:/root/cloonix-$1-toy.tar.xz ${HOME} && \
    touch ${SAID}/$1.built && echo "cloonix-$1-toy.tar.xz built"
}
# a ctrl-c does not reach what runs in the background of a script
trap 'kill $(jobs -p) 2>/dev/null; exit 1' INT TERM
set +e
for TOY in ${TOYS}; do
  while [ $(jobs -rp | wc -l) -ge ${TOYS_AT_ONCE} ]; do wait -n; done
  rm -f ${HOME}/cloonix-${TOY}-toy.tar.xz
  toy_build ${TOY} &
done
wait
trap - INT TERM
for TOY in ${TOYS}; do
  echo "=== create_${TOY}_toy_targz.sh" >> ${TOYS_LOG}
  cat ${SAID}/${TOY} >> ${TOYS_LOG}
  [ -e ${SAID}/${TOY}.built ] && continue
  NOT_BUILT="${NOT_BUILT} ${TOY}"
  echo "cloonix-${TOY}-toy.tar.xz NOT BUILT, the end of what it said:"
  tail -n 15 ${SAID}/${TOY}
done
rm -rf ${SAID}
# cloonix stays light: each tarball against the build before, a growth
# past SIZE_WARN % said here and in TOYS_LOG, which top_baked.sh shows
SIZES=${HOME}/cloonix_sizes.txt
SIZE_WARN=10
touch ${SIZES}
for f in cloonix-bundle.tar.gz cloonix-toy.tar.xz \
         $(for TOY in ${TOYS}; do echo cloonix-${TOY}-toy.tar.xz; done); do
  [ -f ${HOME}/${f} ] || continue
  kb=$(( $(stat -c %s ${HOME}/${f}) / 1024 ))
  prev=$(awk -v f=${f} '$1 == f { print $2 }' ${SIZES})
  if [ -n "${prev}" ] && [ "${prev}" -gt 0 ] && \
     [ $(( (kb - prev) * 100 / prev )) -gt ${SIZE_WARN} ]; then
    echo "WARNING: ${f} grew $(( (kb - prev) * 100 / prev ))% since the build before, ${prev} kB to ${kb} kB" | tee -a ${TOYS_LOG}
  fi
  awk -v f=${f} -v kb=${kb} '$1 != f { print } END { print f, kb }' ${SIZES} > ${SIZES}.new
  mv -f ${SIZES}.new ${SIZES}
done
set -e
# a toy not built is a failed step of the toy suite, not a stop of the
# chain: ./doitall.sh && ./top_baked.sh tests the rest
if [ -n "${NOT_BUILT}" ]; then
  echo "WARNING: toys NOT BUILT:${NOT_BUILT}, what they said in ${TOYS_LOG}"
elif [ -n "${TOYS}" ]; then
  echo "toys built:${TOYS}, what they said in ${TOYS_LOG}"
fi

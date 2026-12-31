#!/bin/bash
# deliver.sh - the web site in one file, once ./doitall.sh, all of it, has
# made in ${HOME} what it gives:
#   ~/cloonix_site.tar.gz   the pages, the three books, and downloads/: the
#                           sources, the bundle, the packages, the toys, their
#                           SHA256SUMS
#   ~/cloonix_site.txt      the lines to type: the old site replaced, the tree
#                           sent to github
# The site is that of the tree the bundle was built from, sources.tar.gz.
# The images of the guests, some 30 GB, are never in it: those of the site stay
# in place. To renew them, vm_create/allbulk.sh --deliver makes
# ~/delivered_allbulk, its four directories uploaded by hand in downloads/.
# Nothing is delivered when a file lacks.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "${HERE}/../.." && pwd)
[ $# = 0 ] || { sed -n '2,13p' "$0"; exit 1; }
set -o pipefail
fatal() { echo "FATAL: $*"; exit 1; }
OUT=${HOME}/cloonix_site.tar.gz
SAID=${HOME}/cloonix_site.txt
MADE="cloonix-bundle.tar.gz cloonix-toy.tar.xz $(cd ${ROOT}/toy_targz && \
      ls create_*_toy_targz.sh | sed 's/^create_\(.*\)_toy_targz\.sh$/cloonix-\1-toy.tar.xz/')"
LACK=""
for f in sources.tar.gz ${MADE}; do
  [ -s ${HOME}/${f} ] || LACK="${LACK} ${f}"
done
[ ! -e ${HOME}/cloonix-count.tar.xz ] || \
  fatal "the bundle of ${HOME} counts what it runs (COUNT=1): ./doitall.sh makes the one to deliver"
[ -z "${LACK}" ] || fatal "not in ${HOME}:${LACK}, ./doitall.sh makes them"
BASE=/var/lib/cloonix/bulk/trixie_base_rootfs.tar.gz
PACKAGES=$(ls ${HOME}/cloonix_packages/cloonix[_-]*.{deb,rpm,pkg.tar.xz,apk}) || \
  fatal "a package is not in ${HOME}/cloonix_packages, ./doitall.sh makes them"
[ "$(cat ${HOME}/cloonix_packages/made_with 2>/dev/null)" = "$(md5sum < ${HOME}/sources.tar.gz)" ] || \
  fatal "the packages of ${HOME}/cloonix_packages are not of the build of sources.tar.gz (a quick build makes none), ./doitall.sh makes them"
[ -s ${BASE} ] || fatal "no ${BASE}, ./rootfs_targz_store.sh makes it"
command -v sphinx-build >/dev/null || \
  fatal "no sphinx-build, the books want it: sudo apt install python3-sphinx"
rm -f ${OUT} ${OUT}.part ${SAID}
# a toy or a bundle of before the sources is of another tree
for f in ${MADE}; do
  [ ${HOME}/${f} -nt ${HOME}/sources.tar.gz ] || \
    echo "WARNING: ${f} is older than sources.tar.gz, of another build ?"
done

WORK=$(mktemp -d ${HOME}/.cloonix_site.XXXXXX) || exit 1
trap 'rm -rf ${WORK} ${OUT}.part' EXIT
trap 'exit 1' INT TERM
mkdir ${WORK}/tree ${WORK}/cloonix_site
tar xzf ${HOME}/sources.tar.gz -C ${WORK}/tree || fatal "sources.tar.gz not read"
NUM=$(sed -n 's/^CLOONIX_VERSION=//p' ${WORK}/tree/cloonix/cloonix_config.py)
SRC=cloonix-source-${NUM}
HTTPDOC=${WORK}/tree/httpdoc
DOWN=${WORK}/downloads
mkdir ${DOWN}
tar czf ${DOWN}/${SRC}.tar.gz -C ${WORK} --owner=0 --group=0 --transform="s,^tree,${SRC}," tree || \
  fatal "the sources not delivered"
cp ${BASE} ${PACKAGES} ${DOWN}/ || fatal "the packages or ${BASE} not copied"
for f in ${MADE}; do cp ${HOME}/${f} ${DOWN}/ || fatal "${f} not copied"; done
( cd ${DOWN} && sha256sum *.tar.* *.deb *.rpm *.apk > SHA256SUMS ) || fatal "no SHA256SUMS"
# the books, the version and the sizes in the pages
mv ${DOWN} ${HTTPDOC}/downloads
echo "the pages and the books..."
${HTTPDOC}/cmd > ${WORK}/books.log 2>&1 || { tail -n 20 ${WORK}/books.log; fatal "the books not built"; }
( cd ${HTTPDOC} && mv *.html style.css img build-user build-toy build-dev downloads ${WORK}/cloonix_site/ ) || \
  fatal "the site not put together"
# what the page of the downloads names and nothing gives, the images apart
LACK=""
for f in $(grep -o 'href="downloads/[^"/]*"' ${WORK}/cloonix_site/downloads.html | \
           sed 's,.*/\(.*\)",\1,' | sort -u); do
  [ -e ${WORK}/cloonix_site/downloads/${f} ] || LACK="${LACK} ${f}"
done
echo "${OUT}..."
tar --owner=0 --group=0 --mode=u=rwX,go=rX -cf - -C ${WORK} cloonix_site | \
  gzip -1 > ${OUT}.part && mv ${OUT}.part ${OUT} || fatal "${OUT} not written"

# the tree with its git, else the last commit of github without its files, and
# these files in their place
if [ -e ${ROOT}/.git ] && git -C ${ROOT} config remote.origin.url >/dev/null; then
  PUSH="cd ${ROOT} && git add -A && git commit -m \"cloonix ${NUM}\" && git push"
  WAY="A push refused by \"fetch first\": git pull --rebase, then git push again."
else
  PUSH="rm -rf ~/cloonix_github && git clone -n --depth 1 git@github.com:clownix/cloonix.git ~/cloonix_github && cd ~/cloonix_github && tar xzf ~/sources.tar.gz --no-same-owner && git add -A && git commit -m \"cloonix ${NUM}\" && git push"
  WAY="It wants your ssh key known by github. With a token, the address is
https://github.com/clownix/cloonix.git, the token typed as the password."
fi
cat > ${SAID} << EOF

THE WEB SITE, cloonix ${NUM}
----------------------------
1. Upload this file, $(du -h ${OUT} | cut -f1), beside the directory www, not in it:

${OUT}

2. There, in the shell of the site, one line:

cd ~ && tar xzf cloonix_site.tar.gz && mkdir www_old && mv www/* www_old/ && mv cloonix_site/* www/ && mv www_old/downloads/*_bulk www/downloads/ && echo DONE

The images of the site, www/downloads/*_bulk, stay in place by this line.

3. Once it has said DONE, look at https://clownix.net, then erase the old site:

cd ~ && rm -rf www_old cloonix_site cloonix_site.tar.gz

The old site back, in the place of 3:

cd ~ && mkdir www_bad && mv www/* www_bad/ && mv www_old/* www/ && mv www_bad/downloads/*_bulk www/downloads/

THE TREE ON GITHUB
------------------
Here, one line:

${PUSH}

${WAY}

These lines are in ${SAID}
EOF
cat ${SAID}
[ -z "${LACK}" ] || echo "WARNING: downloads.html names what is not there:${LACK}"

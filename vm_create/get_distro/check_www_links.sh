#!/bin/bash
# Link /var/www/html/<tree> to each tree of the store, then check through the
# web server every file the builders read. A link to make needs sudo.
#   ./check_www_links.sh            the links, then every file
#   ./check_www_links.sh --links    the links only, the directory of a tree
#                                   not yet mirrored made empty
#   ./check_www_links.sh --served rocky leap
#                                   those trees asked to the web server and
#                                   nothing changed: silent, 0, when all is
#                                   there, else why not and what to do
. "$(dirname "$0")/distro_common.sh"
WWW=/var/www/html
# tree, a file a builder reads in it, the script that mirrors it
NEED=(
  "trixie     dists/trixie/Release                                     get_debian.sh"
  "trixie     dists/trixie-updates/Release                             get_debian.sh"
  "trixie-security dists/trixie-security/Release                       get_debian.sh"
  "resolute   dists/resolute/Release                                   get_ubuntu.sh"
  "resolute   dists/resolute-updates/Release                           get_ubuntu.sh"
  "resolute   dists/resolute-security/Release                          get_ubuntu.sh"
  "rocky      10/BaseOS/x86_64/os/repodata/repomd.xml                  get_rocky.sh"
  "rocky      10/AppStream/x86_64/os/repodata/repomd.xml               get_rocky.sh"
  "fedora     releases/45/Everything/x86_64/os/repodata/repomd.xml     get_fedora.sh"
  "fedora     updates/45/Everything/x86_64/repodata/repomd.xml         get_fedora.sh"
  "alpine     main/x86_64/APKINDEX.tar.gz                              get_alpine.sh"
  "alpine     community/x86_64/APKINDEX.tar.gz                         get_alpine.sh"
  "alpine     releases/x86_64/alpine-minirootfs-latest-x86_64.tar.gz   get_alpine.sh"
  "arch       core/os/x86_64/core.db                                   get_arch.sh"
  "arch       extra/os/x86_64/extra.db                                 get_arch.sh"
  "arch       iso/latest/archlinux-bootstrap-x86_64.tar.zst            get_arch.sh"
  "leap       16.1/repo/oss/repodata/repomd.xml                        get_opensuse.sh"
  "pola       pola_linux_amd64.tar.gz                                  get_sources.sh"
  "asterisk   asterisk.tar.gz                                          get_sources.sh"
  "asterisk   pjproject.tar.bz2                                        get_sources.sh"
  "vanetza    vanetza.tar.gz                                           get_sources.sh"
  "ardupilot  ardupilot.tar.gz                                         get_sources.sh"
)
# why <path>: the server is there and does not give this file of WWW
why()
{
  local real d closed=""
  real=$(readlink -m "$1")
  if [ ! -e "${real}" ] && [ -e "${WWW}/${tree}" ]; then
    echo "  ${tree} lacks it: ${script} mirrors it"
    return
  fi
  if [ ! -e "${real}" ]; then
    d=${real}
    while [ ! -e "$(dirname "${d}")" ]; do d=$(dirname "${d}"); done
    echo "  ${d} is not there: the disk of the mirror, is it plugged and mounted?"
    return
  fi
  d=$(dirname "${real}")
  while [ "${d}" != / ]; do
    case $(stat -c %A "${d}") in *[xt]) ;; *) closed=${d} ;; esac
    d=$(dirname "${d}")
  done
  if [ -n "${closed}" ]; then
    echo "  the web server may not go through ${closed}:"
    echo "sudo chmod o+x ${closed}"
  else
    echo "  it is on the disk: what the web server says of it is in its error.log"
  fi
}

served()
{
  local e tree file script said=""
  wget -q --spider --tries=1 --timeout=5 http://127.0.0.1/
  if [ $? = 4 ]; then
    echo "MISS  no web server answers at http://127.0.0.1"
    return 1
  fi
  for e in "${NEED[@]}"; do
    read -r tree file script <<< "${e}"
    case " $* " in *" ${tree} "*) ;; *) continue ;; esac
    wget -q --spider --tries=1 --timeout=5 http://127.0.0.1/${tree}/${file} && continue
    echo "MISS  http://127.0.0.1/${tree}/${file} (${script})"
    e=$(why "${WWW}/${tree}/${file}")
    [ "${e}" = "${said}" ] || echo "${e}"
    said=${e}
    RC=1
  done
  return ${RC}
}

LINKS=0
case "${1:-}" in
  "") ;;
  --links) LINKS=1 ;;
  --served) shift; served "$@"; exit ;;
  *) echo "usage: ${0##*/} [--links|--served <tree>...]"; exit 1 ;;
esac
SELF=${WWW_SELF:-$(readlink -f "$0")}
[ -d "${WWW}" ] || { echo "FATAL: ${WWW} does not exist"; exit 1; }
[ -d "${STORE}" ] || { echo "FATAL: ${STORE} not mounted"; exit 1; }
prev=""
for e in "${NEED[@]}"; do
  read -r tree file script <<< "${e}"
  if [ "${tree}" != "${prev}" ]; then
    prev=${tree}
    link=${WWW}/${tree}
    cur=$(readlink "${link}")
    [ "${LINKS}" = 0 ] || mkdir -p "${STORE}/${tree}" || RC=1
    if [ ! -d "${STORE}/${tree}" ]; then
      echo "MISS  ${STORE}/${tree} (run ${script})"
      RC=1
    elif [ -L "${link}" ] && [ "${cur%/}" = "${STORE}/${tree}" ]; then
      echo "OK    ${link} -> ${cur}"
    elif [ -e "${link}" ] && [ ! -L "${link}" ]; then
      echo "FAIL  ${link} exists and is not a symlink"
      RC=1
    elif ln -sfn "${STORE}/${tree}" "${link}"; then
      echo "LINK  ${link} -> ${STORE}/${tree}${cur:+, was ${cur}}"
    else
      echo "FAIL  ${link} not made: ${WWW} belongs to root, run:"
      echo "sudo ${SELF}"
      RC=1
    fi
  fi
  [ "${LINKS}" = 0 ] || continue
  url=http://127.0.0.1/${tree}/${file}
  if wget -q --spider "${url}"; then
    echo "OK    ${url}"
  elif [ -e "${WWW}/${tree}/${file}" ]; then
    echo "FAIL  ${url} is on disk, not served"
    RC=1
  elif [ -e "${STORE}/${tree}/${file}" ]; then
    echo "FAIL  ${url}: in ${STORE}/${tree}, ${link} does not lead to it"
    RC=1
  else
    echo "MISS  ${url} (run ${script})"
    RC=1
  fi
done
if [ "${LINKS}" = 1 ]; then
  finish "links of ${WWW}"
fi
finish "links of ${WWW} and files the builders read"

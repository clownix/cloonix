#!/bin/bash
# make_package.sh [--deps] <out>: the package of cloonix for the distro this
# runs on, made by the tools of that distro from the recipe of this
# directory and the tree it is in, put in out. In a cnt or a chroot as root,
# or as any user when what it needs is there.
#   --deps   only installs what the compilation needs, by the manager of the
#            distro: the one step that reads a repository. MANAGER_OPTS
#            of the environment goes to zypper, dnf and apk
set -e
export LC_ALL=C
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "${HERE}/../.." && pwd)
NUM=$(sed -n 's/^CLOONIX_VERSION=//p' ${ROOT}/cloonix/cloonix_config.py)
. /etc/os-release
KIND=""
for id in ${ID} ${ID_LIKE}; do
  case ${id} in
    debian|ubuntu) KIND=deb ;;
    fedora|rhel|centos|suse|opensuse|opensuse-leap) KIND=rpm ;;
    arch|alpine) KIND=${id} ;;
    *) continue ;;
  esac
  break
done
[ -n "${KIND}" ] || { echo "ERROR no recipe for ${ID}"; exit 1; }

deps()
{
  case ${KIND} in
    deb)
      export DEBIAN_FRONTEND=noninteractive
      apt-get update
      apt-get -y --no-install-recommends install dpkg-dev fakeroot gcc make
      (cd ${HERE} && apt-get -y --no-install-recommends build-dep ./) ;;
    rpm)
      if command -v zypper >/dev/null; then
        put="zypper --non-interactive ${MANAGER_OPTS} install --no-recommends"
        # an image made before rpm_one_db of vm_create: zypper and rpm on two
        # databases, rpmbuild would see nothing of what zypper installs
        if [ -d /var/lib/rpm ] && [ ! -L /var/lib/rpm ]; then
          rm -rf /usr/lib/sysimage/rpm
          mkdir -p /usr/lib/sysimage
          mv /var/lib/rpm /usr/lib/sysimage/rpm
          ln -s ../../usr/lib/sysimage/rpm /var/lib/rpm
        fi
      else
        put="dnf -y ${MANAGER_OPTS} install"
      fi
      ${put} rpm-build
      req=$(rpmspec -q --buildrequires ${HERE}/cloonix.spec)
      echo "${req}"
      echo "${req}" | tr '\n' '\0' | xargs -0 ${put}
      missing=""
      while read -r r; do
        rpm -q --whatprovides "${r}" || missing="${missing} ${r}"
      done <<< "${req}"
      [ -z "${missing}" ] || { echo "ERROR not installed:${missing}"; exit 1; } ;;
    arch)
      ( . ${HERE}/arch/PKGBUILD
        pacman -Sy --noconfirm --needed base-devel "${depends[@]}" "${makedepends[@]}" ) ;;
    alpine)
      apk update
      ( pkgname=cloonix; . ${HERE}/alpine/APKBUILD
        apk ${MANAGER_OPTS} add alpine-sdk ${depends} ${makedepends} ) ;;
  esac
}

if [ "$1" = "--deps" ]; then
  deps
  exit 0
fi
OUT=$1
[ -n "${OUT}" ] || { sed -n '2,10p' "$0"; exit 1; }
mkdir -p ${OUT}
OUT=$(cd ${OUT} && pwd)
W=$(mktemp -d /tmp/cloonix_package_XXXXXX)
trap 'rm -rf ${W}' EXIT
SRC=cloonix-source-${NUM}
mkdir ${W}/${SRC}
tar cf - -C ${ROOT} --exclude=./.git --exclude='*.o' --exclude='*.a' . | tar xf - -C ${W}/${SRC}
# makepkg and abuild refuse root
as_user()
{
  if [ "$(id -u)" = "0" ]; then
    id builder >/dev/null 2>&1 || useradd -m builder 2>/dev/null || adduser -D builder
    chown -R builder ${W}
    su builder -s /bin/bash -c "cd ${W} && $1"
  else
    (cd ${W} && eval "$1")
  fi
}
case ${KIND} in
  deb)
    cp -r ${HERE}/debian ${W}/${SRC}/debian
    # the text of the licence is not among those a debian has: at the end
    sed -e 's/^$/./' -e 's/^/ /' ${ROOT}/LICENSE >> ${W}/${SRC}/debian/copyright
    sed -i "1s/(.*)/(${NUM}+${VERSION_CODENAME})/" ${W}/${SRC}/debian/changelog
    # dpkg wants the form of an address there: no address of ours is given
    sed -i 's,<https://clownix.net>,<root@localhost.localdomain>,' \
        ${W}/${SRC}/debian/changelog ${W}/${SRC}/debian/control
    (cd ${W}/${SRC} && dpkg-buildpackage -us -uc -b)
    cp ${W}/cloonix_*.deb ${OUT} ;;
  rpm)
    mkdir -p ${W}/rpm/SOURCES
    tar czf ${W}/rpm/SOURCES/${SRC}.tar.gz -C ${W} ${SRC}
    rpmbuild -bb --define "_topdir ${W}/rpm" ${HERE}/cloonix.spec
    cp ${W}/rpm/RPMS/x86_64/cloonix-${NUM}*.rpm ${OUT} ;;
  arch)
    tar czf ${W}/${SRC}.tar.gz -C ${W} ${SRC}
    rm -rf ${W:?}/${SRC}
    cp ${HERE}/arch/* ${W}
    as_user "makepkg --nodeps --noconfirm"
    cp ${W}/cloonix-*.pkg.tar.* ${OUT} ;;
  alpine)
    tar czf ${W}/${SRC}.tar.gz -C ${W} ${SRC}
    rm -rf ${W:?}/${SRC}
    cp ${HERE}/alpine/* ${W}
    sed -i "s,^source=.*,source=${SRC}.tar.gz," ${W}/APKBUILD
    as_user "export REPODEST=${W}/out SRCDEST=${W}; [ -f ~/.abuild/abuild.conf ] || abuild-keygen -a -n; abuild checksum && abuild -d"
    cp $(find ${W}/out -name "cloonix-${NUM}*.apk") ${OUT} ;;
esac
ls -la ${OUT}

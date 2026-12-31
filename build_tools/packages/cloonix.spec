# cloonix for fedora, rocky and opensuse, compiled with their libraries
%global debug_package %{nil}
%global _libexecdir /usr/libexec
# no lto: the agent and the two static libraries are compiled apart
%global _lto_cflags %{nil}
# the plugin of annobin is not always the one of the gcc that is there
%undefine _annotated_build

Name:           cloonix
Version:        102
Release:        1%{?dist}%{?suse_version:.suse%{suse_version}}
Summary:        Virtual networks of containers and machines on one Linux host
License:        AGPL-3.0-or-later AND GPL-2.0-or-later AND MPL-2.0 AND MIT
URL:            https://clownix.net
Source0:        https://clownix.net/downloads/cloonix-source-%{version}.tar.gz
ExclusiveArch:  x86_64
BuildRequires:  gcc, make, xorriso, python3
# the agent of the guests
%if 0%{?suse_version}
BuildRequires:  glibc-devel-static
%else
BuildRequires:  glibc-static
%endif
BuildRequires:  pkgconfig(openssl)
Requires:       python3

%description
Cloonix builds networks of containers and kvm guests on one Linux host:
lans, nat, shaped cables, Wi-Fi, Bluetooth, satellites, LTE and 5G cells,
with a Python client, a canvas and a packet capture in the browser.

%prep
%setup -q -n cloonix-source-%{version}

%build

%install
build_tools/packages/native.sh %{buildroot}

%pre
S=%{_libexecdir}/cloonix/setup/pre.sh
if [ "$1" -gt 1 ] && [ -f ${S} ]; then
  sh ${S}
else
  # the bundle, when it is there: the package takes its place, no net running
  if ls -l /proc/[0-9]*/exe 2>/dev/null | \
     grep -q "> /usr/libexec/cloonix/cloonfs/bin/cloonix-main-server"; then
    echo "cloonix: nets still run, 'cloonix list' names them, stop them first"
    exit 1
  fi
  if [ ! -d /usr/libexec/cloonix/setup ]; then
    # its demos too, not those of the users
    (cd /usr/libexec/cloonix/cloonfs/share/cloonix/demos 2>/dev/null && find . -type f) | \
      (cd /usr/share/cloonix/demos 2>/dev/null && xargs -r rm -f) || true
    rm -rf /usr/libexec/cloonix
  fi
fi

%post
sh %{_libexecdir}/cloonix/setup/post.sh

%preun
if [ "$1" = 0 ]; then
  sh %{_libexecdir}/cloonix/setup/pre.sh || exit 1
  sh %{_libexecdir}/cloonix/setup/remove.sh
fi

%files
%license LICENSE
%{_mandir}/man1/cloonix.1*
%{_datadir}/applications/cloonix.desktop
%{_datadir}/icons/hicolor/128x128/apps/cloonix.png
%dir %{_sysconfdir}/cloonix
%config(noreplace) %{_sysconfdir}/cloonix/cloonix.cfg
%{_bindir}/cloonix
%{_libexecdir}/cloonix
%{_datadir}/cloonix
%dir %{_localstatedir}/lib/cloonix
%dir %{_localstatedir}/lib/cloonix/bulk

%changelog
* Sat Dec 26 2026 Vincent Perrier and Claude.ai - 102-1
- first package compiled with the libraries of the distribution

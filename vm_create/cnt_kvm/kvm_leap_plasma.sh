#!/bin/bash
# Build an openSUSE Leap KDE Plasma desktop VM from leap.qcow2.
VMNAME="pod"
SRC="leap.qcow2"
QCOW2="leap_plasma.qcow2"
BULK="/var/lib/cloonix/bulk"
ZYPPER="zypper --non-interactive --no-gpg-checks"
LEAN_INST="${ZYPPER} install --no-recommends --auto-agree-with-licenses"
# The pattern holds its display manager and most of the desktop as Recommends.
DESK_INST="${ZYPPER} install --recommends --auto-agree-with-licenses"
. "$(dirname "$0")/desk_common.sh"
desk_start
desk_ssh "no zypper in the base image" "command -v zypper"
# The base image was left pointing at the mirror as a guest sees it.
desk_ssh "/etc/zypp/repos.d of ${SRC} does not name the mirror 10.117.0.1, rebuild ${SRC}" \
  "grep -rq 10.117.0.1 /etc/zypp/repos.d"
desk_ssh "zypper refresh failed" "${ZYPPER} refresh"
# By name: the pattern only recommends sddm-qt6 ('sddm' is both flavours),
# and nothing requires the X server the sddm greeter runs on.
desk_install "the install of the plasma pattern failed" \
  "${DESK_INST} patterns-kde-kde_plasma sddm-qt6 xorg-x11-server"
desk_zypp_mirror_only
desk_session startplasma-wayland startplasma-x11
# display-manager.service is the opensuse one, it starts the sddm alternative.
desk_dm display-manager.service sddm.service plasmalogin.service
desk_opt "console keymap fr not set" "localectl set-keymap fr"
desk_opt "x11 keymap fr not set" "localectl set-x11-keymap fr"
# Browsers, one per engine (firefox gecko, chromium blink, epiphany webkitgtk):
# the canvas behaves per engine.
desk_opt "no firefox in the image" "${LEAN_INST} MozillaFirefox"
desk_opt "no chromium in the image" "${LEAN_INST} chromium"
desk_opt "no epiphany in the image" "${LEAN_INST} epiphany"
desk_ssh "sddm autologin could not be written" \
  "mkdir -p /etc/sddm.conf.d && cat > /etc/sddm.conf.d/autologin.conf << EOF
[Autologin]
User=user
Session=plasma
Relogin=false
EOF"
desk_disable NetworkManager \
             bluetooth.service \
             wpa_supplicant.service \
             remote-fs.target \
             systemd-network-generator.service \
             systemd-networkd-wait-online.service \
             systemd-pstore.service \
             fstrim.timer \
             logrotate.timer \
             btrfs-balance.timer \
             btrfs-scrub.timer \
             snapper-cleanup.timer \
             snapper-timeline.timer
desk_zypp_mirror_only
desk_ssh "resolv.conf could not be removed" "rm -f /etc/resolv.conf"
desk_stop

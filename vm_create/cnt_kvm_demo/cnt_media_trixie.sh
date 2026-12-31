#!/bin/bash
# media_trixie: ../cnt_kvm/cnt_trixie.sh plus the video and the real time
# of the demos services/hls.py, dash.py and webrtc.py: nginx, ffmpeg,
# GStreamer and its adaptive demuxers, webrtcbin and libnice, coturn,
# nftables; and their programs of this directory in /usr/local/bin:
# mediapack, abrplay, rtcpeer and rtcsignal.
. "$(dirname "$0")/demo_common.sh"
demo_begin media_trixie
# adduser: --variant=minbase has neither adduser nor passwd, and postinsts need them.
LIST="adduser,iputils-ping,net-tools,procps,iproute2,rsyslog,strace,vim,kmod,tcpdump,iw,hostapd,wpasupplicant,"
LIST+="nginx-light,ffmpeg,curl,python3,python3-gi,nftables,conntrack,coturn,"
LIST+="gstreamer1.0-tools,gstreamer1.0-plugins-base,gstreamer1.0-plugins-good,"
LIST+="gstreamer1.0-plugins-bad,gstreamer1.0-libav,gstreamer1.0-nice,"
LIST+="gir1.2-gstreamer-1.0,gir1.2-gst-plugins-base-1.0,gir1.2-gst-plugins-bad-1.0"

EXTRA="netcat-openbsd psmisc"
demo_strap
for b in /usr/sbin/nginx /usr/bin/ffmpeg /usr/bin/turnserver /usr/sbin/nft \
         /usr/bin/gst-launch-1.0; do
  if [ ! -x "${TRIXIE}${b}" ]; then
    echo "ERROR: ${b} is not in ${TRIXIE}, the mirror does not carry it"
    exit 1
  fi
done
demo_apt
D="$(dirname "$0")"
if ! { mkdir -p "${TRIXIE}/usr/local/bin" &&
       install -m 755 "${D}/media_pack.sh" "${TRIXIE}/usr/local/bin/mediapack" &&
       install -m 755 "${D}/media_abrplay.py" "${TRIXIE}/usr/local/bin/abrplay" &&
       install -m 755 "${D}/media_rtcpeer.py" "${TRIXIE}/usr/local/bin/rtcpeer" &&
       install -m 755 "${D}/media_rtcsignal.py" "${TRIXIE}/usr/local/bin/rtcsignal"; }; then
  echo "ERROR: the programs of the demos not installed in ${TRIXIE}"
  exit 1
fi
# nginx serves /var/www/html, its log read by the demos: claimed for the
# root of the guest; coturn starts by hand, no service.
for i in "/var/www" "/var/log/nginx" "/var/lib/nginx" "/etc/nginx" ; do
  if [ -d "${TRIXIE}${i}" ]; then
    fct_unshare_all "chown -R 0:0 ${TRIXIE}${i}"
  fi
done
fct_unshare_chroot "mkdir -p /var/www/html /var/log/nginx /var/lib/nginx"
# the manifest of DASH and the segments, with their types; mime.types has
# the m3u8 of HLS
mime="cat > /etc/nginx/conf.d/media.conf <<EOF
types {
    application/dash+xml mpd;
    video/iso.segment m4s;
}
EOF"
fct_unshare_chroot "${mime}"
# Say what is in the image.
echo "  media_trixie: nginx, ffmpeg, gstreamer, coturn and the programs of the demos in place"
demo_end

#!/bin/sh
# srlinux_start.sh - starts SR Linux in a container of cloonix; get_srlinux.sh
# puts it in the image. What it says is in /var/log/cloonix_start.log.

# port <n>, the eth<n-1> of cloonix, is e1-<n> in the kernel
i=0
while [ ! -d /sys/class/net/eth0 ] && [ $i -lt 50 ]; do
  sleep 0.2
  i=$((i + 1))
done
MAC=$(cat /sys/class/net/eth0/address)
for path in /sys/class/net/eth[0-9]*; do
  [ -d "${path}" ] || continue
  eth=${path##*/}
  port=e1-$((${eth#eth} + 1))
  ip link set dev "${eth}" down
  ip link set dev "${eth}" name "${port}" || exit 1
  ip link set dev "${port}" up
  echo "${eth} is ethernet-1/${port#e1-}"
done

# the hardware: a 7220 IXR-D2L, its macs made from the one of eth0
MAC=${MAC#??:??:??:}
cat > /tmp/topology.yml << EOF
modular: false
chassis_configuration:
  "chassis_type": 72
  "base_mac": "1a:${MAC%:??}:00:00:00"
  "cpm_card_type": 187
slot_configuration:
  1:
    "card_type": 187
    "mda_type": 208
EOF

echo 0 > /proc/sys/net/ipv4/ip_forward
for i in all/disable_ipv6 all/accept_dad default/accept_dad \
         all/autoconf default/autoconf; do
  echo 0 > /proc/sys/net/ipv6/conf/$i
done
touch /.dockerenv
export SRLINUX=1
echo "starting /opt/srlinux/bin/sr_linux"
exec /opt/srlinux/bin/sr_linux

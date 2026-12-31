#!/bin/sh
# ceos_init.sh - the first program of a cEOS in a container of cloonix, which
# becomes its systemd; get_ceos.sh puts it in the image. What it says is in
# /cloonixmnt/tmp/cloonix_sbin_init.log.

# port <n>, the eth<n-1> of cloonix, is eth<n> for EOS: the last one first
i=0
while [ ! -d /sys/class/net/eth0 ] && [ $i -lt 50 ]; do
  sleep 0.2
  i=$((i + 1))
done
MAC=$(cat /sys/class/net/eth0/address)
i=127
while [ $i -ge 0 ]; do
  if [ -d /sys/class/net/eth$i ]; then
    ip link set dev eth$i down
    ip link set dev eth$i name eth$((i + 1))
    ip link set dev eth$((i + 1)) up
    echo "eth$i is Ethernet$((i + 1))"
  fi
  i=$((i - 1))
done

# no zero touch provisioning, a mac of its own, admin with the password admin
mkdir -p /mnt/flash
echo "DISABLE=True" > /mnt/flash/zerotouch-config
echo "00:1c:73:${MAC#??:??:??:}" > /mnt/flash/system_mac_address
if [ ! -s /mnt/flash/startup-config ]; then
  read -r NAME < /proc/sys/kernel/hostname
  cat > /mnt/flash/startup-config << EOF
hostname ${NAME}
username admin privilege 15 secret admin
service routing protocols model multi-agent
ip routing
end
EOF
fi
echo "starting /sbin/init"
exec /sbin/init systemd.setenv=CEOS=1 systemd.setenv=EOS_PLATFORM=ceoslab \
     systemd.setenv=container=docker systemd.setenv=ETBA=1 \
     systemd.setenv=SKIP_ZEROTOUCH_BARRIER_IN_SYSDBINIT=1 \
     systemd.setenv=INTFTYPE=eth

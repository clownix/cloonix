ip link add br0 type bridge
for eth in eth0 eth1 eth2; do ip link set $eth master br0; done
ip link set br0 up

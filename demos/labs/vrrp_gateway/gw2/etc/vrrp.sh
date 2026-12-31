# the port that has the address of the gateway while this router is the master:
# its mac is the one of the group 1, the same in both routers
ip link add vrrp1 link eth0 type macvlan mode bridge
ip link set vrrp1 address 00:00:5e:00:01:01
ip addr add 10.0.1.254/32 dev vrrp1
ip link set vrrp1 up
# eth0 answers for its own address alone, not for the one of vrrp1
sysctl -qw net.ipv4.conf.eth0.arp_ignore=1

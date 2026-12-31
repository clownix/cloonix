sysctl -qw net.ipv4.ip_forward=1
ip route add 10.0.2.0/24 via 10.0.12.2
# the flood of last winter
ip route add blackhole 10.0.2.128/25

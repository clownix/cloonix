sysctl -qw net.ipv4.ip_forward=1
ip route add default via 10.0.12.2

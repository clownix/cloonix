# the labels opened in the kernel, on the interfaces of the core, then LDP
if ! [ -e /proc/sys/net/mpls ]; then
    echo "mpls is not supported by the kernel of the host as it is, there:"
    echo "sudo modprobe -a mpls_router mpls_iptunnel"
    exit 1
fi
sysctl -qw net.mpls.platform_labels=1000
for eth in $*; do sysctl -qw net.mpls.conf.$eth.input=1; done
vtysh -f /etc/frr/ldp.conf

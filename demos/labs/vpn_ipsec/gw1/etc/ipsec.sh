# 10.0.1.0/24 is behind this gateway, 10.0.2.0/24 behind the other
sysctl -qw net.ipv4.ip_forward=1

# a key for each way, the same two in both gateways: AES-GCM, 128 bits and 32
# of salt. The spi, written in each packet, says which one is used.
state() {
    ip xfrm state add src $1 dst $2 proto esp spi $3 mode tunnel \
       aead "rfc4106(gcm(aes))" $4 128 || exit 1
}
state 198.51.100.2 203.0.113.2 0x1001 0x7d1f0c2ab4e85963a0c9f1e27b58d34401020304
state 203.0.113.2 198.51.100.2 0x1002 0x3ae94b06d8127fc55b60d9a3c4e1f8720a0b0c0d

# what goes in the tunnel, and what must have come by it
tunnel="proto esp mode tunnel"
ip xfrm policy add src 10.0.1.0/24 dst 10.0.2.0/24 dir out tmpl src 198.51.100.2 dst 203.0.113.2 $tunnel
ip xfrm policy add src 10.0.2.0/24 dst 10.0.1.0/24 dir fwd tmpl src 203.0.113.2 dst 198.51.100.2 $tunnel
ip xfrm policy add src 10.0.2.0/24 dst 10.0.1.0/24 dir in tmpl src 203.0.113.2 dst 198.51.100.2 $tunnel

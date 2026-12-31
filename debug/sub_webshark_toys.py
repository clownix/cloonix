#!/usr/bin/env python3
"""sub_webshark_toys - the dissectors webshark carries for the toy demos: one
frame per protocol the demos of the frr, bird, strongswan, asterisk, ovs,
suricata and transport toys show, served on the capture socket as in
sub_webshark_voip. Checked on its websocket: the protocol and info columns
of every frame, the trees of four, the display filters the chapter on the
web canvas gives; and no crash. Its faults, a registration on a missing
table included, are KERR in the syslog of the phase.

QUIC is a connection of six datagrams: the Initial of the client, opened by
the keys its destination connection id gives, its ClientHello read; the
Initial of the server, its ServerHello; the keylog datagram of the
transport toy, the two 1-RTT secrets of that client random; a 1-RTT packet
of the client, a PATH_CHALLENGE and a GET; one of the server after a key
update, key phase 1; the client again from a new port, found by its
connection id. Protected by RFC 9001 with those secrets, written by a
second implementation in python, not in the tree.
"""
import socket
import struct
from sublib import *

A, B = "10.0.0.1", "10.0.0.2"
A6, B6 = "2001:db8::1", "2001:db8::2"
MAC = bytes.fromhex("020000000002020000000001")


def eth(etype, payload, dst=None):
    return (dst or MAC[:6]) + MAC[6:] + struct.pack("!H", etype) + payload


def dot3(dst, llc, payload):
    """802.3 with an LLC header: IS-IS and the BPDUs."""
    body = llc + payload
    return dst + MAC[6:] + struct.pack("!H", len(body)) + body


def ip4(proto, payload, src=A, dst=B, ttl=64):
    return struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), 1, 0, ttl,
                       proto, 0, socket.inet_aton(src),
                       socket.inet_aton(dst)) + payload


def ip6(nh, payload, src=A6, dst=B6, hlim=64):
    return (struct.pack("!IHBB", 0x60000000, len(payload), nh, hlim)
            + socket.inet_pton(socket.AF_INET6, src)
            + socket.inet_pton(socket.AF_INET6, dst) + payload)


def udp(sp, dp, payload):
    return struct.pack("!HHHH", sp, dp, 8 + len(payload), 0) + payload


def tcp(sp, dp, payload):
    return struct.pack("!HHIIBBHHH", sp, dp, 1, 1, 0x50, 0x18, 8192, 0,
                       0) + payload


def v4(proto, payload, **kw):
    return eth(0x0800, ip4(proto, payload, **kw))


def v6(nh, payload, **kw):
    return eth(0x86dd, ip6(nh, payload, **kw))


def ike(exch, nxt, body, flags=0x08):
    return (b"12345678" + bytes(8) + struct.pack("!BBBBII", nxt, 0x20, exch,
                                                 flags, 0, 28 + len(body))
            + body)


QUIC = {
    "initial_c": (
        "c500000001088394c8f03e51570808c1c1c1c1c1c1c1c10040bb928e46b4517f"
        "9b7ca386c0a54f94c48b73c6241718f7a15b1b16bf79af7f883514a11a62fc77"
        "5e106b44620827fb17e5e566eb116bd631e3c876a4ddc08b3f691438dd272cd6"
        "9c7befd01e2de87cf13cbd43afb032e49df88852650adf4921a4040086e125c9"
        "6c3e51063c81fd301c6116b2d7ae678384dd0981c908854ac41c375cb55aa8bf"
        "31d63d551e11776b52b4c4a84916ceba4cf37b7302f447aa1c869b025c18aaef"
        "8fa99b040e4bd669c08866023f4d04d7b3f5d6f71d"),
    "initial_s": (
        "c60000000108c1c1c1c1c1c1c1c1085e5e5e5e5e5e5e5e00407522b4aa3039b1"
        "1b5aa9d3a8095fdcec343821b1724dd0bdf1a303bdb4a31e6e1afd0cacb6746b"
        "cacad273828b71e58e7555759c2b5b8186469cc56f744fb70e8bf93a96367c70"
        "0f9ae02ab47ba7bf94b50eaafb2dbad3896180a3eb35081cb34bcbd1df11a66b"
        "e1c679eea5217fc244f81095cb5f7d"),
    "short_c": (
        "485e5e5e5e5e5e5e5e81586632e3362fe0b9922b2ab74516414e7c972be9996c"
        "364b8a396161ca00e10158f7bec71997b84d8a978a19"),
    "short_s": (
        "4ac1c1c1c1c1c1c1c10b96c3212920685b7472cd6b4e840f464a919715c67a36"
        "9ef774704c4fa51b80e554a0e835c7fc353fe1457a523cff878bce069f325fc1"),
    "short_c2": (
        "555e5e5e5e5e5e5e5ed78cbc0f85cd7155658ec254c06ad81e12e5f32eed2ca6"
        "b963575c3848ab13509b0632a98371b877cf821a"),
}
RANDOM = bytes(range(32)).hex()
KEYLOG = ("\x00cloonix keylog\n"
          "CLIENT_TRAFFIC_SECRET_0 %s %s\n"
          "SERVER_TRAFFIC_SECRET_0 %s %s\n"
          % (RANDOM, "11" * 32, RANDOM, "22" * 32)).encode()


def quic(name):
    return bytes.fromhex(QUIC[name])


def frames():
    """(name, frame, protocol column, a piece of the info column)."""
    ping = ip4(1, bytes([8, 0, 0, 0, 0, 1, 0, 1]))
    bfd = struct.pack("!BBBBIIIII", 0x20, 0xc0, 3, 24, 1, 0, 1000000,
                      1000000, 0)
    rip = struct.pack("!BBH", 2, 2, 0) + struct.pack(
        "!HH4s4s4sI", 2, 0, socket.inet_aton("10.1.0.0"),
        socket.inet_aton("255.255.0.0"), bytes(4), 1)
    ripng = struct.pack("!BBH", 2, 1, 0) + socket.inet_pton(
        socket.AF_INET6, "2001:db8:1::") + struct.pack("!HBB", 0, 64, 1)
    ospf = struct.pack("!BBH4s4sHH8s", 2, 1, 44, socket.inet_aton(A), bytes(4),
                       0, 0, bytes(8)) + struct.pack(
        "!4sHBBI4s4s", socket.inet_aton("255.255.255.0"), 10, 2, 1, 40,
        bytes(4), bytes(4))
    ospf3 = struct.pack("!BBH4s4sHBB", 3, 1, 36, socket.inet_aton(A), bytes(4),
                        0, 0, 0) + struct.pack("!IB3sHH4s4s", 1, 1,
                                               b"\x00\x00\x13", 10, 40,
                                               bytes(4), bytes(4))
    bgp = b"\xff" * 16 + struct.pack("!HBBHH4sB", 29, 1, 4, 65001, 90,
                                     socket.inet_aton(A), 0)
    srh = struct.pack("!BBBBBBH", 58, 4, 4, 1, 1, 0, 0) + b"".join(
        socket.inet_pton(socket.AF_INET6, a)
        for a in ("2001:db8::2", "2001:db8::3"))
    ra = bytes([134, 0, 0, 0, 64, 0, 7, 8]) + bytes(8)
    vrrp = struct.pack("!BBBBBBH4s8s", 0x21, 1, 100, 1, 0, 1, 0,
                       socket.inet_aton("10.0.0.254"), bytes(8))
    eigrp = struct.pack("!BBHIIIHH", 2, 5, 0, 0, 0, 0, 0, 10) + struct.pack(
        "!HHBBBBBBH", 1, 12, 1, 0, 1, 0, 0, 0, 15)
    pim = bytes([0x20, 0, 0, 0]) + struct.pack("!HHH", 1, 2, 105)
    vxlan = bytes([8, 0, 0, 0, 0, 0, 100, 0]) + eth(0x0800, ping)
    mpls = struct.pack("!I", (100 << 12) | (1 << 8) | 64) + ping
    ldp = struct.pack("!HH4sHHHIHHHH", 1, 24, socket.inet_aton(A), 0,
                      0x0100, 14, 1, 0x0400, 4, 15, 0)
    isis = bytes([0x83, 20, 1, 0, 17, 1, 0, 0, 1]) + bytes(5) + b"\x01" \
        + struct.pack("!HHB", 30, 20, 1)
    bpdu = struct.pack("!HBBB8sI8sHHHHH", 0, 0, 0, 0,
                       bytes.fromhex("8000020000000001"), 0,
                       bytes.fromhex("8000020000000001"), 0x8001, 0, 5120,
                       512, 3840)
    nhrp = struct.pack("!HH5sBHHHBBBB", 1, 0x0800, bytes(5), 64, 40, 0, 0, 1,
                       1, 4, 0) + struct.pack("!BBHI4s4s4s", 4, 4, 0, 1,
                                              socket.inet_aton(A),
                                              socket.inet_aton(A),
                                              socket.inet_aton(B))
    pcep = bytes([0x20, 1, 0, 12, 1, 0x10, 0, 8, 0x20, 30, 120, 0])
    esp = bytes.fromhex("c0ffee0100000001") + bytes(32)
    iax2 = struct.pack("!HHIBBBB", 0x8001, 0, 0, 0, 0, 6, 1)
    dns = (struct.pack("!HHHHHH", 7, 0x0100, 1, 0, 0, 0)
           + b"\x07example\x03com\x00" + struct.pack("!HH", 1, 1))
    json_body = b'{"qos": [1]}\n'
    http_json = (b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                 b"Content-Length: %d\r\n\r\n" % len(json_body)) + json_body
    ovsdb = (b'{"id":1,"method":"transact","params":["Open_vSwitch",'
             b'{"op":"insert","table":"QoS"}]}')
    return [
        ("icmpv6 ra", eth(0x86dd, ip6(58, ra, src="fe80::1", dst="ff02::1",
                                      hlim=255)),
         "ICMPv6", "Router Advertisement"),
        ("srv6", v6(43, srh + bytes([128, 0, 0, 0, 0, 1, 0, 1])),
         "ICMPv6", "Echo (ping) request"),
        ("ospf", v4(89, ospf, dst="224.0.0.5"), "OSPF", "Hello Packet"),
        ("ospfv3", v6(89, ospf3, src="fe80::1", dst="ff02::5"),
         "OSPF", "Hello Packet"),
        ("bgp", v4(6, tcp(40000, 179, bgp)), "BGP", "OPEN Message"),
        ("bfd", v4(17, udp(49152, 3784, bfd)), "BFD Control", "State: Up"),
        ("bfd multihop", v4(17, udp(49152, 4784, bfd)), "BFD Control",
         "State: Up"),
        ("babel", v4(17, udp(6696, 6696, bytes([42, 2, 0, 8, 4, 6, 0, 0, 0, 1,
                                                1, 0x90]))), "Babel", "hello"),
        ("rip", v4(17, udp(520, 520, rip), dst="224.0.0.9"), "RIPv2",
         "Response"),
        ("rip on 1520", v4(17, udp(1520, 1520, rip), dst="224.0.0.9"),
         "RIPv2", "Response"),
        ("ripng", v6(17, udp(521, 521, ripng), src="fe80::1", dst="ff02::9"),
         "RIPng", "Response"),
        ("vrrp", v4(112, vrrp, dst="224.0.0.18", ttl=255), "VRRP",
         "Announcement"),
        ("eigrp", v4(88, eigrp, dst="224.0.0.10"), "EIGRP", "Hello"),
        ("pim", v4(103, pim, dst="224.0.0.13"), "PIMv2", "Hello"),
        ("vxlan", v4(17, udp(50000, 4789, vxlan)), "ICMP", "Echo"),
        ("mpls", eth(0x8847, mpls), "ICMP", "Echo"),
        ("ldp", v4(17, udp(646, 646, ldp), dst="224.0.0.2"), "LDP",
         "Hello Message"),
        ("isis", dot3(bytes.fromhex("09002b000005"), b"\xfe\xfe\x03", isis),
         "ISIS HELLO", "P2P HELLO"),
        ("bpdu", dot3(bytes.fromhex("0180c2000000"), b"\x42\x42\x03", bpdu),
         "STP", "Conf. Root"),
        ("nhrp", v4(47, struct.pack("!HH", 0, 0x2001) + nhrp), "NHRP",
         "Resolution Request"),
        ("pcep", v4(6, tcp(40000, 4189, pcep)), "PCEP", "Open"),
        ("rpki-rtr", v4(6, tcp(40000, 8282, bytes([1, 2, 0, 0, 0, 0, 0, 8]))),
         "RPKI-RTR", "Reset Query"),
        ("ike", v4(17, udp(500, 500, ike(34, 33, bytes([0, 0, 0, 4])))),
         "ISAKMP", "IKE_SA_INIT"),
        ("ike in nat-t", v4(17, udp(4500, 4500, bytes(4) + ike(
            35, 46, bytes([0, 0, 0, 12]) + bytes(8)))), "ISAKMP", "IKE_AUTH"),
        ("esp in nat-t", v4(17, udp(4500, 4500, esp)), "ESP",
         "SPI=0xc0ffee01"),
        ("nat-t keepalive", v4(17, udp(4500, 4500, b"\xff")), "UDPENCAP",
         "NAT-keepalive"),
        ("esp", v4(50, esp), "ESP", "SPI=0xc0ffee01"),
        ("ipcomp", v4(108, bytes([4, 0, 0, 2]) + bytes(20)), "IPComp",
         "CPI=DEFLATE"),
        ("iax2", v4(17, udp(4569, 4569, iax2)), "IAX2", "NEW"),
        ("ami", v4(6, tcp(40000, 5038, b"Action: Login\r\nUsername: admin"
                                       b"\r\n\r\n")), "TCP", "5038"),
        ("http", v4(6, tcp(40000, 80, b"GET /index.html HTTP/1.1\r\nHost: x"
                                      b"\r\n\r\n")), "HTTP", "GET /index.html"),
        ("os-ken rest", v4(6, tcp(8080, 40000, http_json)), "HTTP/JSON",
         "application/json"),
        ("ovsdb", v4(6, tcp(40000, 6632, ovsdb)), "TCP/JSON", "JSON"),
        ("dns on ipv6", v6(17, udp(40000, 53, dns)), "DNS", "example.com"),
        ("quic initial", v4(17, udp(50000, 443, quic("initial_c"))), "QUIC",
         "Client Hello SNI=www.example ALPN=h3"),
        ("quic initial back", v4(17, udp(443, 50000, quic("initial_s")),
                                 src=B, dst=A), "QUIC",
         "Server Hello TLS_AES_128_GCM_SHA256"),
        ("quic keylog", v4(17, udp(50000, 443, KEYLOG)), "QUIC",
         "Keylog of a demo program, CLIENT_TRAFFIC_SECRET_0"),
        ("quic 1-rtt", v4(17, udp(50000, 443, quic("short_c"))), "QUIC",
         "PKN: 0, PATH_CHALLENGE, STREAM(0)"),
        ("quic key update", v4(17, udp(443, 50000, quic("short_s")), src=B,
                               dst=A), "QUIC",
         "PATH_RESPONSE, NEW_CONNECTION_ID(1)"),
        ("quic new port", v4(17, udp(50001, 443, quic("short_c2"))), "QUIC",
         "PKN: 1, PING"),
    ]


def pcap(fr):
    out = [struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1)]
    for i, (_n, f, _p, _i) in enumerate(fr):
        out.append(struct.pack("<IIII", 1000, i * 1000, len(f), len(f)) + f)
    return b"".join(out)


def num(fr, name):
    return [n for n, (nm, _f, _p, _i) in enumerate(fr, 1) if nm == name][0]


def sub_webshark_toys():
    binary = webshark_bin()
    fr = frames()
    w = Webshark(binary, "wst", pcap(fr))
    try:
        ws = w.client()
        got = dict((r["num"], r["cols"]) for r in rows(ws.read(5)))
        if len(got) != len(fr):
            raise Fail("%d frames listed, %d written" % (len(got), len(fr)))
        for n, (name, _f, proto, info) in enumerate(fr, 1):
            if got[n][4] != proto or info not in got[n][6] \
                    or "Malformed" in got[n][6] or "bug" in got[n][6]:
                raise Fail("%s, frame %d: %s %r, wanted %s %r"
                           % (name, n, got[n][4], got[n][6], proto, info))
        print("      %d frames, each with its protocol" % len(fr))
        for name, want_label in (("ami", "Action: Login\\r\\n"),
                                 ("ipcomp", "IPComp CPI: DEFLATE (0x0002)"),
                                 ("quic initial", "Server Name: www.example"),
                                 ("quic key update",
                                  "PATH_RESPONSE 636c6f6f6e697821")):
            ws.send({"cmd": "select", "frame": num(fr, name)})
            tree = [m for m in ws.read(2, "proto_tree")
                    if m.get("type") == "proto_tree"]
            if not tree or want_label not in labels(tree[0]["tree"]):
                raise Fail("%s: the tree lacks %r" % (name, want_label))
        for expr, names in (("ospf.msg == 1", ["ospf", "ospfv3"]),
                            ("bgp.type == 1", ["bgp"]),
                            ("bfd.sta == 3", ["bfd", "bfd multihop"]),
                            ("icmpv6.type == 134", ["icmpv6 ra"]),
                            ("ipv6.routing.type == 4", ["srv6"]),
                            ("vxlan.vni == 100", ["vxlan"]),
                            ("mpls.label == 100", ["mpls"]),
                            ("stp.root.hw", ["bpdu"]),
                            ("isakmp.exchangetype == 34", ["ike"]),
                            ("esp.spi == 0xc0ffee01",
                             ["esp in nat-t", "esp"]),
                            ("json", ["os-ken rest", "ovsdb"]),
                            ('tls.handshake.extensions_server_name == '
                             '"www.example"', ["quic initial"]),
                            ("quic.frame_type == 0x1a", ["quic 1-rtt"]),
                            ("quic.key_phase == 1",
                             ["quic key update", "quic new port"])):
            ws.send({"cmd": "filter", "expr": expr})
            shown = [r["num"] for r in rows(ws.read(2, "packet_list"))]
            want = [num(fr, n) for n in names]
            if shown != want:
                raise Fail("filter %s: frames %s, wanted %s"
                           % (expr, shown, want))
            print("      filter %s: frames %s" % (expr, shown))
    finally:
        w.close()


if __name__ == "__main__":
    run("webshark toys", sub_webshark_toys)

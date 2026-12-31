#!/usr/bin/env python3
"""sub_webshark_proto - webshark on the protocols of the housekeeping and
transport toys and of the webrtc demo: LLDP of 802.1AB, PTP of IEEE 1588
over ethernet and over UDP, SCTP of RFC 9260, STUN, TURN, the checks of
ICE, DTLS, RTP and RTCP on one port. A pcap of ethernet frames written
here, served on the capture socket webshark subscribes to as a capture
serves it. Checked on its websocket: the protocol column,
the labels of the tree, and the display filters the demos name.

  lldp   an LLDPDU of a chassis MAC, a port name, a TTL and a system name;
         the last one of a host, its TTL 0
  ptp    a Sync and a Follow_Up over ethernet, an Announce on udp 320, a
         Delay_Req on udp 319
  sctp   INIT, INIT_ACK, a DATA on stream 3, a SACK with a gap block, a
         HEARTBEAT
  stun   a Binding of a STUN server and its mapped address; an Allocate of
         TURN refused 401 then given its relayed address; a ChannelBind,
         a ChannelData of RTP on udp 3478; a check of ICE between the two
         public addresses with USE-CANDIDATE, its answer; on that 5-tuple
         a ClientHello of DTLS, its application data, RTP and RTCP
  icmpv6 a Duplicate Address Request, whose EUI-64 ended the webshark that
         opened it
  dhcp   the option 125 of a vendor, by its enterprise number
  mptcp  the join of a second path of Multipath TCP
  isakmp an identification with nothing in it, which hid what follows it
  llc    a snap frame of the oui of HP, which ended the webshark that got it
  ldp    the class of service of a label, which ended it too
"""
import socket
import struct
from sublib import *

MAC_A, MAC_B = bytes.fromhex("020000000001"), bytes.fromhex("020000000002")
CLOCK = bytes.fromhex("0200000000000001")


def rec(f, t):
    return struct.pack("<IIII", int(t), int((t % 1) * 1e6), len(f), len(f)) + f


def ipv4(proto, dst, payload):
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), 1, 0, 64,
                     proto, 0, socket.inet_aton("10.0.0.1"),
                     socket.inet_aton(dst))
    return MAC_A + MAC_B + b"\x08\x00" + ip + payload


def udp4(src, sport, dst, dport, payload):
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 28 + len(payload), 1, 0, 64,
                     17, 0, socket.inet_aton(src), socket.inet_aton(dst))
    return MAC_A + MAC_B + b"\x08\x00" + ip + \
        struct.pack("!HHHH", sport, dport, 8 + len(payload), 0) + payload


COOKIE = 0x2112A442
PC_A, NAT_A, NAT_B, TURN = "10.1.0.2", "198.51.100.1", "198.51.100.2", \
    "198.51.100.10"


def att(kind, value):
    return struct.pack("!HH", kind, len(value)) + value + \
        b"\x00" * (-len(value) % 4)


def xaddr(ip, port):
    x = struct.unpack("!I", socket.inet_aton(ip))[0] ^ COOKIE
    return struct.pack("!BBHI", 0, 1, port ^ (COOKIE >> 16), x)


def stun(method, cls, tid, atts):
    kind = (method & 0xf) | ((method & 0x70) << 1) | \
        ((method & 0xf80) << 2) | ((cls & 1) << 4) | ((cls & 2) << 7)
    body = b"".join(atts)
    return struct.pack("!HHI", kind, len(body), COOKIE) + \
        bytes([tid]) * 12 + body


def rtp(seq):
    return struct.pack("!BBHII", 0x80, 96, seq, 3600 * seq, 0x11223344) + \
        b"\x55" * 40


def stun_frames():
    """13 frames of a call behind a NAT, the numbers the checks expect."""
    mi, fp = att(0x0008, b"\x01" * 20), att(0x8028, b"\x02" * 4)
    hello = struct.pack("!BHHHIH", 22, 0xfeff, 0, 0, 0, 12) + \
        struct.pack("!BBH", 1, 0, 8) + b"\x00" * 8
    sr = struct.pack("!BBHI", 0x80, 200, 6, 0x55667788) + b"\x00" * 20
    return [udp4(PC_A, 50000, TURN, 3478,
                 stun(1, 0, 1, [att(0x8022, b"tisub")])),
            udp4(TURN, 3478, PC_A, 50000,
                 stun(1, 2, 1, [att(0x0020, xaddr(NAT_A, 40000))])),
            udp4(PC_A, 50000, TURN, 3478,
                 stun(3, 0, 2, [att(0x0019, b"\x11\x00\x00\x00")])),
            udp4(TURN, 3478, PC_A, 50000,
                 stun(3, 3, 2, [att(0x0009, b"\x00\x00\x04\x01"
                                    b"Unauthorized"),
                                att(0x0014, b"cloonix"),
                                att(0x0015, b"n0nce")])),
            udp4(TURN, 3478, PC_A, 50000,
                 stun(3, 2, 3, [att(0x0016, xaddr(TURN, 50001)),
                                att(0x0020, xaddr(NAT_A, 40000)),
                                att(0x000d, struct.pack("!I", 600)), mi])),
            udp4(PC_A, 50000, TURN, 3478,
                 stun(9, 0, 4, [att(0x000c, b"\x40\x00\x00\x00"),
                                att(0x0012, xaddr(NAT_B, 41000)), mi])),
            udp4(PC_A, 50000, TURN, 3478,
                 struct.pack("!HH", 0x4000, len(rtp(1))) + rtp(1)),
            udp4(NAT_A, 40000, NAT_B, 41000,
                 stun(1, 0, 5, [att(0x0006, b"rmt:loc"),
                                att(0x0024, struct.pack("!I", 1853824767)),
                                att(0x802a, b"\x03" * 8),
                                att(0x0025, b""), mi, fp])),
            udp4(NAT_B, 41000, NAT_A, 40000,
                 stun(1, 2, 5, [att(0x0020, xaddr(NAT_A, 40000)), mi, fp])),
            udp4(NAT_A, 40000, NAT_B, 41000, hello),
            udp4(NAT_B, 41000, NAT_A, 40000,
                 struct.pack("!BHHHIH", 23, 0xfefd, 1, 0, 1, 4) + b"\x09" * 4),
            udp4(NAT_A, 40000, NAT_B, 41000, rtp(2)),
            udp4(NAT_B, 41000, NAT_A, 40000, sr)]


def lldp(ttl, name):
    def tlv(t, v):
        return struct.pack("!H", (t << 9) | len(v)) + v
    body = tlv(1, b"\x04" + MAC_A) + tlv(2, b"\x05eth0")
    body += tlv(3, struct.pack("!H", ttl))
    if name:
        body += tlv(5, name)
    return bytes.fromhex("0180c200000e") + MAC_A + b"\x88\xcc" + body + \
        tlv(0, b"")


def ptp(kind, seq, extra):
    """A PTP v2 message of messageType kind and its control field."""
    ctrl = {0: 0, 1: 1, 8: 2, 11: 5}[kind]
    head = struct.pack("!BBHBBHQI", kind, 2, 34 + len(extra), 0, 0,
                       0x0200 if kind == 0 else 0, 0, 0)
    return head + CLOCK + struct.pack("!HHBb", 1, seq, ctrl, 0) + extra


def ptp_eth(kind, seq, extra):
    return bytes.fromhex("011b19000000") + MAC_A + b"\x88\xf7" + \
        ptp(kind, seq, extra)


def ptp_udp(port, kind, seq, extra):
    msg = ptp(kind, seq, extra)
    return ipv4(17, "224.0.1.129",
                struct.pack("!HHHH", port, port, 8 + len(msg), 0) + msg)


def ts(sec, ns):
    return struct.pack("!HII", 0, sec, ns)


def crc32c(data):
    crc = 0xffffffff
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0x82f63b78 if crc & 1 else 0)
    return crc ^ 0xffffffff


def sctp(vtag, chunks):
    pkt = bytearray(struct.pack("!HHII", 7001, 7001, vtag, 0) + chunks)
    struct.pack_into("<I", pkt, 8, crc32c(bytes(pkt)))
    return ipv4(132, "10.0.0.2", bytes(pkt))


def chunk(kind, flags, body):
    c = struct.pack("!BBH", kind, flags, 4 + len(body)) + body
    return c + b"\x00" * (-len(c) % 4)


def pcap():
    """30 frames: the numbers the checks below expect."""
    init = struct.pack("!IIHHI", 0x11111111, 65535, 10, 10, 1000)
    announce = ts(0, 0) + struct.pack("!hBBBBHBQHB", 37, 0, 10, 248, 0xfe,
                                      0xffff, 128, 0x0200000000000001, 0,
                                      0xa0)
    frames = [lldp(120, b"tisubsw1"),
              lldp(0, b""),
              ptp_eth(0, 7, ts(0, 0)),
              ptp_eth(8, 7, ts(1734567890, 123456789)),
              ptp_udp(320, 11, 3, announce),
              ptp_udp(319, 1, 9, ts(0, 0)),
              sctp(0, chunk(1, 0, init)),
              sctp(0x11111111, chunk(2, 0, init)),
              sctp(0x11111111, chunk(0, 3, struct.pack("!IHHI", 1000, 3, 0,
                                                       0) + b"tisub")),
              sctp(0x11111111, chunk(3, 0, struct.pack("!IIHHHH", 1000,
                                                       65535, 1, 0, 2, 2))),
              sctp(0x11111111, chunk(4, 0, struct.pack("!HH", 1, 8) +
                                     b"tisu"))] + stun_frames() + [
              MAC_A + MAC_B + b"\x86\xdd" + struct.pack(
                  "!IHBB", 6 << 28, 32, 58, 64) + bytes(15) + b"\1" +
              bytes(15) + b"\2" + struct.pack("!BBHBBH", 157, 0, 0, 0, 0, 60) +
              bytes.fromhex("0011223344556677") + bytes(15) + b"\3",
              udp4("10.0.0.1", 68, "10.0.0.2", 67, struct.pack(
                  "!BBBBI", 1, 1, 6, 0, 7) + bytes(20) + MAC_A + bytes(202) +
                  bytes.fromhex("63825363" "350101" "7d08" "0000a2ed"
                                "03010141" "ff")),
              ipv4(6, "10.0.0.2", struct.pack(
                  "!HHIIBBHHH", 1000, 80, 1, 0, 8 << 4, 2, 65535, 0, 0) +
                  bytes.fromhex("1e0c1102" "01020304" "05060708")),
              udp4("10.0.0.1", 500, "10.0.0.2", 500, bytes(range(16)) +
                   struct.pack("!BBBBII", 5, 0x10, 2, 0, 0, 44) +
                   struct.pack("!BBHBBH", 13, 0, 8, 99, 0, 0) +
                   struct.pack("!BBH4s", 0, 0, 8, b"tisu")),
              MAC_B + MAC_A + struct.pack("!H", 50) + bytes.fromhex(
                  "aaaa03" "00805f" "0002") + bytes(42),
              ipv4(6, "10.0.0.2", struct.pack(
                  "!HHIIBBHHH", 646, 646, 1, 0, 5 << 4, 0x18, 65535, 0, 0) +
                  struct.pack("!HHIHHHI", 1, 22, 0x0a000001, 0, 0x0401, 12,
                              7) + struct.pack("!HHBBH", 0x0901, 4, 0x80, 0,
                                               46 << 10))]
    out = [struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1)]
    out += [rec(f, 1000 + 0.1 * i) for i, f in enumerate(frames)]
    return b"".join(out)


def sub_webshark_proto():
    w = Webshark(webshark_bin(), "wsp", pcap())
    try:
        ws = w.client()
        got = dict((r["num"], r["cols"]) for r in rows(ws.read(4)))
        if len(got) != 30:
            raise Fail("%d frames listed, 30 written" % len(got))
        want = ["LLDP"] * 2 + ["PTPv2"] * 4 + ["SCTP"] * 5 + \
            ["STUN"] * 6 + ["RTP"] + ["STUN"] * 2 + ["DTLSv1.0", "DTLSv1.2",
                                                     "RTP", "RTCP", "ICMPv6",
                                                     "DHCP", "TCP",
                                                     "ISAKMP", "LLC", "LDP"]
        bad = ["frame %d: %s %r, wanted %s" % (num, got[num][4],
                                               got[num][6], proto)
               for num, proto in enumerate(want, 1) if got[num][4] != proto]
        print("      named: %s" % ", ".join(got[n][6].strip()
                                            for n in sorted(got)))
        for num, labels_wanted in (
                (1, ("Chassis Subtype = MAC address", "Port Id: eth0",
                     "Seconds: 120", "System Name = tisubsw1",
                     "End of LLDPDU")),
                (4, ("messageType: Follow_Up Message", "sequenceId: 7",
                     "ClockIdentity: 0x0200000000000001",
                     "preciseOriginTimestamp (seconds): 1734567890")),
                (5, ("messageType: Announce Message", "priority1: 10",
                     "grandmasterClockIdentity: 0x0200000000000001")),
                (9, ("DATA chunk", "Stream identifier: 0x0003",
                     "Transmission sequence number (absolute): 1000")),
                (10, ("SACK chunk", "Gap Acknowledgement for TSN 1002")),
                (13, ("Binding Success Response",
                      "XOR-MAPPED-ADDRESS: 198.51.100.1:40000",
                      "IP: 198.51.100.1", "Port: 40000")),
                (15, ("Error Code: 401", "Realm: cloonix")),
                (16, ("XOR-RELAYED-ADDRESS: 198.51.100.10:50001",
                      "Lifetime: 600")),
                (18, ("ChannelData", "Channel Number: 0x4000",
                      "Synchronization Source identifier: 0x11223344")),
                (19, ("USE-CANDIDATE", "ICE-CONTROLLING",
                      "Username: rmt:loc", "Priority: 1853824767")),
                (21, ("Content Type: Handshake (22)",
                      "Handshake Type: Client Hello (1)")),
                (25, ("EUI-64: 00:11:22:33:44:55:66:77",
                      "Registered Address: ::3")),
                (26, ("Enterprise: 41709",)),
                (27, ("Address ID: 2", "Receiver's Token: 16909060")),
                (28, ("Payload: Vendor ID (13)", "Vendor ID: 74697375")),
                (29, ("DSAP: SNAP", "Data (42 bytes)")),
                (30, ("Label Request Message", "PSC: DSCP 46"))):
            ws.send({"cmd": "select", "frame": num})
            tree = [m for m in ws.read(2, "proto_tree")
                    if m.get("type") == "proto_tree"]
            if not tree:
                bad.append("no tree for frame %d" % num)
                continue
            text = labels(tree[0]["tree"])
            lacks = [l for l in labels_wanted
                     if not any(l in t for t in text)]
            if lacks:
                bad.append("frame %d tree lacks %r:\n    %s"
                           % (num, lacks, "\n    ".join(text)))
        for expr, nums in (("lldp.tlv.system.name == \"tisubsw1\"", [1]),
                           ("lldp.time_to_live == 0", [2]),
                           ("ptp.v2.messagetype == 0x08", [4]),
                           ("ptp.v2.sequenceid == 7", [3, 4]),
                           ("ptp.v2.an.priority1 == 10", [5]),
                           ("ptp.v2.messagetype == 0x01", [6]),
                           ("sctp.chunk_type == 1", [7]),
                           ("sctp.data_sid == 3", [9]),
                           ("sctp.sack_cumulative_tsn_ack_raw == 1000", [10]),
                           ("sctp.sack_gap_block_start", [10]),
                           ("sctp.chunk_type == 4", [11]),
                           ("stun.type.method == 0x0001 && "
                            "stun.type.class == 0x0002", [13, 20]),
                           ("stun.att.ipv4 == 198.51.100.1", [13, 16, 20]),
                           ("stun.att.error == 401", [15]),
                           ("stun.att.type == 0x0016", [16]),
                           ("stun.att.lifetime == 600", [16]),
                           ("stun.att.channelnum == 0x4000", [17]),
                           ("stun.channel == 0x4000", [18]),
                           ("stun.att.type == 0x0025", [19]),
                           ("stun.att.username == \"rmt:loc\"", [19]),
                           ("dtls.handshake.type == 1", [21]),
                           ("dtls.record.content_type == 23", [22]),
                           ("rtp.ssrc == 0x11223344", [18, 23]),
                           ("rtcp", [24]),
                           ("tcp.options.mptcp.subtype == 1", [27]),
                           ('lldp.tlv.system.name matches r"^TI[a-z]+sw\\d$"',
                            [1]),
                           ('stun.att.username matches '
                            'r"^\\w{3}:(rem|l.c)$(?<=(?-i)loc)"', [19]),
                           ('stun.att.username matches r"(?-i)RMT"', []),
                           ('frame matches r"\\x05eth0(?!1)"', [1, 2])):
            ws.send({"cmd": "filter", "expr": expr})
            shown = [r["num"] for r in rows(ws.read(2, "packet_list"))]
            if shown != nums:
                bad.append("filter %s: frames %s, wanted %s"
                           % (expr, shown, nums))
            print("      filter %s: frames %s" % (expr, shown))
        ws.send({"cmd": "filter", "expr": 'frame matches r"(a)\\1"'})
        said = [m["msg"] for m in ws.read(2, "error") if m["type"] == "error"]
        if not said or "back reference" not in said[0]:
            bad.append("a back reference is not refused: %r" % said)
        # its capture gone, as by a sniff=off asked from a shell
        w.done.set()
        said = [m.get("reason") for m in ws.read(3) if m["type"] == "stopped"]
        if said != ["ended"]:
            bad.append("the capture ended: its viewer told %r" % said)
        late = w.client()
        if not any(m["type"] == "stopped" for m in late.read(2)):
            bad.append("a viewer come after the end is not told of it")
        late.close()
        print("      the capture ended: told to the viewer and to a later one")
        if not w.alive():
            bad.append("webshark died")
        if bad:
            raise Fail("%d check(s) failed, each tried:\n  %s"
                       % (len(bad), "\n  ".join(bad)))
    finally:
        w.close()


if __name__ == "__main__":
    run("webshark lldp ptp sctp stun", sub_webshark_proto)

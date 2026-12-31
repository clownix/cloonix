#!/usr/bin/env python3
"""sub_webshark_wifi - webshark on the capture of an air, with no radio: a
pcap of radiotap 802.11 frames, the kinds an air carries, served on the
capture socket webshark subscribes to, <snf>_pcap_sock, as a capture
serves it. Checked on its websocket: the link type 127 sent to the
page (it shows the button Data only), the decoding of each frame (beacon and
SSID, probe, authentication, association, the four EAPOL messages, an
encrypted data frame, ARP and ICMP carried over LLC/SNAP, ACK, deauth,
null), the labels of the tree, and the filters: eapol, ip, and the one of the
button Data only, which keeps the data frames with a payload, clear or
encrypted, and nothing else.
"""
import struct
from sublib import *

# the filter of the button Data only, in webshark.html
DATA_FILTER = ("(wlan.fc.type_subtype == 0x20 || wlan.fc.type_subtype == 0x28)"
               " && !eapol")


def pcap():
    """16 frames: the numbers the checks below expect."""
    def rt():
        return (struct.pack('<BBHI', 0, 0, 14, (1 << 1) | (1 << 2) | (1 << 3))
                + struct.pack('<BBHH', 0, 2, 2412, 0x00a0))
    ap, sta, bc = (bytes.fromhex('020000000000'), bytes.fromhex('020000000100'),
                   b'\xff' * 6)

    def hdr(fc0, flags, a1, a2, a3, qos=None):
        h = struct.pack('<BBH', fc0, flags, 0) + a1 + a2 + a3 + \
            struct.pack('<H', 0x100)
        return h + (struct.pack('<H', qos) if qos is not None else b'')

    def ie(i, d):
        return bytes([i, len(d)]) + d
    rsn = (struct.pack('<H', 1) + b'\x00\x0f\xac\x04' + struct.pack('<H', 1) +
           b'\x00\x0f\xac\x04' + struct.pack('<H', 1) + b'\x00\x0f\xac\x02' +
           b'\x00\x00')
    ies = (ie(0, b'tisubair') + ie(1, bytes([0x82, 0x84, 0x8b, 0x96])) +
           ie(3, b'\x01') + ie(48, rsn))

    def eapol(info, datalen):
        body = (struct.pack('>BHHQ', 2, info, 16, 1) + b'\x11' * 32 +
                b'\x00' * 32 + b'\x22' * 16 + struct.pack('>H', datalen) +
                b'\x33' * datalen)
        return struct.pack('>BBH', 2, 3, len(body)) + body

    def snap(et):
        return b'\xaa\xaa\x03\x00\x00\x00' + struct.pack('>H', et)
    arp = (struct.pack('>HHBBH', 1, 0x0800, 6, 4, 1) + sta +
           bytes([192, 168, 5, 10]) + b'\x00' * 6 + bytes([192, 168, 5, 1]))
    ip = struct.pack('>BBHHHBBH4s4s', 0x45, 0, 28, 1, 0, 64, 1, 0,
                     bytes([192, 168, 5, 10]), bytes([192, 168, 5, 1]))
    frames = [
        hdr(0x80, 0, bc, ap, ap) + struct.pack('<QHH', 1, 100, 0x0411) + ies,
        hdr(0x40, 0, bc, sta, bc) + ie(0, b'') + ie(1, b'\x02\x04'),
        hdr(0xb0, 0, ap, sta, ap) + struct.pack('<HHH', 0, 1, 0),
        hdr(0x00, 0, ap, sta, ap) + struct.pack('<HH', 0x0411, 10) +
        ie(0, b'tisubair'),
        hdr(0x10, 0, sta, ap, ap) + struct.pack('<HHH', 0x0411, 0, 0xc001),
        hdr(0x88, 2, sta, ap, ap, 7) + snap(0x888e) + eapol(0x008a, 0),
        hdr(0x88, 1, ap, sta, ap, 7) + snap(0x888e) + eapol(0x010a, 22),
        hdr(0x88, 2, sta, ap, ap, 7) + snap(0x888e) + eapol(0x13ca, 56),
        hdr(0x88, 1, ap, sta, ap, 7) + snap(0x888e) + eapol(0x030a, 0),
        hdr(0x88, 0x41, ap, sta, bc, 0) + b'\x01\x00\x00\x20\x00\x00\x00\x00' +
        b'\x99' * 40,
        hdr(0x08, 1, ap, sta, bc) + snap(0x0806) + arp,
        hdr(0x88, 1, ap, sta, ap, 0) + snap(0x0800) + ip +
        struct.pack('>BBHHH', 8, 0, 0, 1, 1),
        struct.pack('<BBH', 0xd4, 0, 0) + ap,
        hdr(0xc0, 0, sta, ap, ap) + struct.pack('<H', 3),
        hdr(0x48, 1, ap, sta, ap),
        # an arp with bytes after it, as a wire may pad it
        hdr(0x08, 1, ap, sta, bc) + snap(0x0806) + arp + b'\x5a' * 18]
    out = struct.pack('<IHHiIII', 0xa1b2c3d4, 2, 4, 0, 0, 65535, 127)
    for i, f in enumerate(frames):
        p = rt() + f
        out += struct.pack('<IIII', 1000 + i, 0, len(p), len(p)) + p
    return out


def sub_webshark_wifi():
    binary = webshark_bin()
    w = Webshark(binary, "ws", pcap())
    try:
        ws = w.client()
        msgs = ws.read(4)
        link = [m for m in msgs if m.get("type") == "link"]
        if not link or link[0].get("linktype") != 127:
            raise Fail("no link type 127 for the page: %r" % link)
        got = dict((r["num"], r["cols"]) for r in rows(msgs))
        if len(got) != 16:
            raise Fail("%d frames listed, 16 written" % len(got))
        want = {1: ("802.11", 'Beacon frame'), 2: ("802.11", "Probe Request"),
                3: ("802.11", "Authentication"),
                4: ("802.11", "Association Request"),
                5: ("802.11", "Association Response"),
                6: ("EAPOL", "Message 1 of 4"), 7: ("EAPOL", "Message 2 of 4"),
                8: ("EAPOL", "Message 3 of 4"), 9: ("EAPOL", "Message 4 of 4"),
                10: ("802.11", "(encrypted)"), 11: ("ARP", "Who has"),
                12: ("ICMP", "Echo (ping) request"),
                13: ("802.11", "Acknowledgement"),
                14: ("802.11", "Deauthentication"),
                15: ("802.11", "Null function")}
        for num, (proto, info) in want.items():
            if got[num][4] != proto or info not in got[num][6]:
                raise Fail("frame %d: %s %r, wanted %s %r"
                           % (num, got[num][4], got[num][6], proto, info))
        if 'SSID="tisubair"' not in got[1][6]:
            raise Fail("the beacon names no SSID: %r" % got[1][6])
        ws.send({"cmd": "select", "frame": 1})
        tree = [m for m in ws.read(2, "proto_tree")
                if m.get("type") == "proto_tree"]
        if not tree:
            raise Fail("no tree for frame 1")
        text = labels(tree[0]["tree"])
        for want_label in ("Tag: SSID parameter set: tisubair",
                           "Type/Subtype: Beacon frame (0x08)",
                           "Auth Key Management (AKM) type: PSK (2)"):
            if want_label not in text:
                raise Fail("frame 1 tree lacks %r" % want_label)
        ws.send({"cmd": "select", "frame": 16})
        text = [l for m in ws.read(2, "proto_tree")
                if m.get("type") == "proto_tree" for l in labels(m["tree"])]
        if "Trailer: " + "5a" * 18 not in text or \
           any("Dissector bug" in l for l in text):
            raise Fail("frame 16, an arp padded: %s" % text[-20:])
        for expr, nums in ((DATA_FILTER, [10, 11, 12, 16]), ("eapol", [6, 7, 8, 9]),
                           ("ip", [12])):
            ws.send({"cmd": "filter", "expr": expr})
            shown = [r["num"] for r in rows(ws.read(2, "packet_list"))]
            if shown != nums:
                raise Fail("filter %s: frames %s, wanted %s"
                           % (expr, shown, nums))
            print("      filter %s: frames %s" % (expr, shown))
    finally:
        w.close()


if __name__ == "__main__":
    run("webshark wifi", sub_webshark_wifi)

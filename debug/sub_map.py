#!/usr/bin/env python3
"""sub_map - the map of a net and the radio of its airs. Two cnt radios
and two kvm radios, each pair in an ad hoc cell on an air:

  off        off the map, a pair pings as on a lan
  place      cnf <machine> map x= y=: 10 m apart, cnf <air> show gives the
             distance, the signal 20 dBm less the path loss of the air,
             free space at 1 m then 35 dB a decade indoor, the snr over
             -94 dBm; iw station dump reads the same signal
  reach      200 m apart indoor: out of reach, no ping; env=free on the
             air: in reach again, 20 dB a decade
  height     alt=40 and 30 m along: 50 m in cnf <air> show, the signal of
             50 m, alt=40.0 on its radio line; alt=200: out of reach, no
             ping; back on the ground 10 m apart: the ping again
  motion     speed=72 heading=0: dump map gives it farther each second,
             the ping lost past the reach; speed=0 stops it there
  path       path=<file>: <seconds> <x> <y> lines, loop; dump map moves
             along it, path=off stops it
  commands   dump commands gives the map lines and the settings of the air
  off again  map off: heard by all its air, the ping back at any distance
  ht         hostapd with ieee80211n=1, the other radio its station, 5 m
             apart: a flood of pings takes minstrel to two streams, mcs 12
             and over, past the legacy rates hwsim takes for a frame
             received; every echo still answered
  ocb        802.11p: both radios in OCB on 5890 MHz, 20 MHz wide (at 10
             MHz the host kernel warns for each peer: hwsim has no rate
             of 10 MHz), a channel of the regulatory domain of the
             cloonix radios; on an open air 100 m apart: the signal at
             5890 MHz, a ping; 400 m apart: out of reach
  refusals   values out of range, keys not of the map or of an air, a name
             of nothing; each refused with its reason
  gone       a machine deleted leaves the map; del all empties it
  kvm        the same for two kvm radios, the agent deciding their
             unicasts by the snr the medium told it, ht included
  gps        gps=on, a cnt with no radio and a kvm: every second a GGA and
             an RMC on udp 127.0.0.1:10110 in the guest, their checksums,
             the degrees of the place from lat= lon= of the map, the speed
             in knots and the course from north; dump map and dump
             commands; gps=off: no more; lat= and gps= refused out of range
  follow     follow=on, the same cnt and the kvm: an RMC and a GGA sent by
             a program of the guest to udp 127.0.0.1:10111 place it on the
             map, the knots and the course its speed and heading, a GGA
             alone its place and its altitude; in dump map and dump
             commands; -inf knots and an inf course are none; a manual
             place ends it; follow= refused but on or
             off; a fix of the cnt off the map: dropped, its WARNING
  ais        a second cnt, a ship of mmsi 227006760 at 10 knots: the
             machine with a gps gets its !AIVDM, message 1 decoded: the
             mmsi, the degrees, the knots, the course; ais= again, its
             message 5 at the next second in two sentences, 426 bits,
             its call sign and its name those of the machine; 50 km away
             or ais=off: none; in dump map and dump commands; ais=
             refused but 9 digits
  adsb       the ship an aircraft of icao 4840d6 at alt=3000, the cnt with
             the gps adsb=rx at alt=50: on tcp 127.0.0.1:30001 of the cnt, a
             listener of perl (none in self_rootfs: the squitters skipped,
             the rest checked), the squitters of df 17, their parity, the
             even and the odd position decoded to the degrees of the map
             within 10 m, 9850 ft, the callsign of its name, at 400 km/h
             heading=45 216 knots of track 45; at 850 km/h and climb=10 its
             height growing in dump map, 1984 ft/min and the altitude of the
             squitters within the heights of dump map, climb=10 in dump
             commands; down at 50 m/s from 100 m, on the ground, 0 ft/min and
             0 ft; its GGA alt 50.0 on udp 10110 and no squitter there; past
             its radio horizon at 90 km and 100 m high or adsb=off: none; in
             dump map and dump commands; adsb=, alt= and climb= refused out
             of range
  web        the map panel of the page: a place set, the map shown with
             it, the degrees of x=0 y=0 set, a refusal, each answered on
             the websocket of the canvas
  del all    the cnt, six more with three eths on lans and the kvm
             followed, a program in each giving a fix 5 times a second:
             del all takes them off the map at its start, their last fixes
             until their end no WARNING
  kerr       no KERR of map.c or vwifi.c but its refusals and the
             WARNING of the fix off the map

The cnt radios need mac80211_hwsim of the host: loaded here with sudo,
their part skipped without it.

    ./sub_map.py [net] [peer]          defaults: nemo mito
"""
import json
import math
import os
import re
import tempfile
import time
from sublib import *

A, B = "tisubMa", "tisubMb"
KA, KB = "tisubMk", "tisubMk2"
G, SHIP = "tisubMg", "tisubMs"
# followed at the del all, beside G and the kvm
FOLLOWED = ["tisubMf%d" % i for i in range(1, 7)]
# the WARNING of the fix of G off the map, and when
OFF_FIX, OFF_FIX_AT = [], []
AIR, KAIR = "tisubMair", "tisubMkair"
ADDR = {A: "10.48.0.1", B: "10.48.0.2", KA: "10.48.1.1", KB: "10.48.1.2"}
FREQ = 2412
OCB_FREQ = 5890
EXP = {"indoor": 3.5, "open": 2.7, "free": 2.0}
MAP_SRC = re.compile(rb" (?:map|vwifi)\.c:")
HT_AP = ("interface=wlan0\\ndriver=nl80211\\nssid=tisubht\\nhw_mode=g\\n"
         "channel=1\\nieee80211n=1\\n")
HT_STA = "network={\\n    ssid=\"tisubht\"\\n    key_mgmt=NONE\\n}\\n"
TX_MCS = re.compile(r"tx bitrate:\s+([\d.]+) MBit/s MCS (\d+)")


def loss_db(d, env, freq=FREQ):
    return (20 * math.log10(freq) - 27.55 +
            10 * EXP[env] * math.log10(max(d, 1.0)))


def signal(d, env="indoor", freq=FREQ):
    return 20 - loss_db(d, env, freq)


def place(node, *words):
    must(cli("cnf", node, "map", *words),
         "cnf %s map %s" % (node, " ".join(words)))


def air_set(air, *words):
    must(cli("cnf", air, *words), "cnf %s %s" % (air, " ".join(words)))


def air_text(air):
    return must(cli("cnf", air, "show"), "cnf %s show" % air)


def dump_map():
    return must(cli("dump", "map", quiet=True), "dump map")


def map_x(node):
    for line in dump_map().splitlines():
        f = line.split()
        if f and f[0] == node:
            return float(field(line, "x"))
    return None


def link_line(text, a, b):
    for line in text.splitlines():
        if line.startswith("%s wlan0 to %s wlan0:" % (a, b)):
            return line
    raise Fail("cnf %s show has no link %s to %s:\n%s" % (AIR, a, b, text))


def adhoc(node, cell):
    ssh(node, "iw dev wlan0 set type ibss")
    ssh(node, "ip link set dev wlan0 up")
    ssh(node, "iw dev wlan0 ibss join %s %d" % (cell, FREQ))
    ssh(node, "ip addr add %s/24 dev wlan0" % ADDR[node])


def pings(a, b, secs=60):
    end = time.time() + secs
    while time.time() < end:
        if " 0% packet loss" in ssh(a, "ping -c 3 -W 2 %s" % ADDR[b],
                                    check=False):
            return True
        time.sleep(0.2)
    return False


def lost(a, b):
    return " 0 received" in ssh(a, "ping -c 3 -W 1 %s" % ADDR[b], check=False)


def heard_dbm(node, peer):
    """the signal of the last frame of peer at node, iw station dump"""
    out = ssh(node, "iw dev wlan0 station dump", check=False)
    mac = ssh(peer, "cat /sys/class/net/wlan0/address", check=False).strip()
    m = re.search(r"Station %s.*?signal:\s+(-?\d+)" % re.escape(mac), out,
                  re.S)
    return int(m.group(1)) if m else None


def check_place(a, b, air, d):
    text = air_text(air)
    line = link_line(text, b, a)
    m = re.search(r": (\d+) m, (-?\d+) dBm, snr (-?\d+) dB", line)
    want = signal(d)
    print("      %s" % line)
    if (not m) or int(m.group(1)) != d or abs(int(m.group(2)) - want) > 1 or \
       abs(int(m.group(3)) - (want + 94)) > 1:
        raise Fail("%s to %s at %d m: %.0f dBm and snr %.0f wanted:\n%s"
                   % (b, a, d, want, want + 94, line))
    if not pings(b, a):
        raise Fail("%s does not ping %s at %d m" % (b, a, d))
    got = heard_dbm(a, b)
    print("      iw station dump of %s: %s at %s dBm" % (a, b, got))
    if got is None or abs(got - want) > 3:
        raise Fail("%s hears %s at %s dBm, %.0f wanted" % (a, b, got, want))


def check_reach(a, b, air):
    place(b, "x=200", "y=0")
    line = link_line(air_text(air), b, a)
    print("      200 m indoor: %s" % line.split(": ", 1)[1])
    if "out of reach" not in line or not lost(b, a):
        raise Fail("%s at 200 m indoor reaches %s: %s" % (b, a, line))
    air_set(air, "env=free")
    line = link_line(air_text(air), b, a)
    print("      200 m free: %s" % line.split(": ", 1)[1])
    if "mcs" not in line or not pings(b, a):
        raise Fail("%s at 200 m in free space does not ping %s: %s"
                   % (b, a, line))
    air_set(air, "env=indoor")


def t_off(a, b, air, cell):
    for n in (a, b):
        must(cli("plug", n, "wlan0", air), "plug %s wlan0 %s" % (n, air))
        adhoc(n, cell)
    if not pings(a, b):
        raise Fail("%s does not ping %s off the map on %s" % (a, b, air))
    print("      off the map: %s pings %s" % (a, b))


def t_place(a, b, air):
    place(a, "x=0", "y=0")
    place(b, "x=10", "y=0")
    check_place(a, b, air, 10)


def t_reach(a, b, air):
    check_reach(a, b, air)
    place(b, "x=10", "y=0")
    if not pings(b, a):
        raise Fail("%s back at 10 m does not ping %s" % (b, a))


def t_height(a, b, air):
    place(b, "x=30", "y=0", "alt=40")
    text = air_text(air)
    if not re.search(r"(?m)^%s wlan0 x=30\.0 y=0\.0 alt=40\.0 " % b, text):
        raise Fail("cnf %s show: no alt=40.0 on the radio line of %s:\n%s"
                   % (air, b, text))
    check_place(a, b, air, 50)
    place(b, "alt=200")
    line = link_line(air_text(air), b, a)
    print("      200 m high, 30 m along: %s" % line.split(": ", 1)[1])
    if "out of reach" not in line or not lost(b, a):
        raise Fail("%s 200 m high reaches %s: %s" % (b, a, line))
    place(b, "x=10", "y=0", "alt=0")
    if not pings(b, a):
        raise Fail("%s back on the ground at 10 m does not ping %s" % (b, a))


def t_motion(a, b):
    place(b, "x=10", "y=0", "speed=72", "heading=0")
    x1 = map_x(b)
    time.sleep(3)
    x2 = map_x(b)
    print("      speed=72: x %.1f then %.1f three seconds after" % (x1, x2))
    if x1 is None or x2 is None or not 50 <= x2 - x1 <= 70:
        raise Fail("speed=72 heading=0: x %s then %s, 60 m more wanted"
                   % (x1, x2))
    time.sleep(8)
    if not lost(b, a):
        raise Fail("%s at %.0f m still pings %s" % (b, map_x(b), a))
    place(b, "speed=0")
    x3 = map_x(b)
    time.sleep(2)
    if abs(map_x(b) - x3) > 0.5:
        raise Fail("speed=0: %s still moves, %.1f then %.1f"
                   % (b, x3, map_x(b)))
    place(b, "x=10", "y=0")


def t_path(b):
    with tempfile.NamedTemporaryFile("w", prefix="sub_map_path_",
                                     suffix=".txt", delete=False) as f:
        f.write("0 10 0\n4 300 0\n8 10 0\nloop\n")
        path = f.name
    try:
        place(b, "path=%s" % path)
        if "path=%s" % path not in dump_map():
            raise Fail("dump map lacks path=%s:\n%s" % (path, dump_map()))
        x1 = map_x(b)
        time.sleep(2)
        x2 = map_x(b)
        print("      path: x %.1f then %.1f" % (x1, x2))
        if abs(x2 - x1) < 50:
            raise Fail("on its path %s moved %.1f m in 2 s, 145 wanted"
                       % (b, abs(x2 - x1)))
        place(b, "path=off")
        if "path=" in dump_map():
            raise Fail("path=off and dump map still gives a path")
    finally:
        os.unlink(path)
    place(b, "x=10", "y=0")


def t_commands(a, b, air):
    air_set(air, "env=open", "fading=2")
    listed = dump_list()
    for line in ("cnf %s map x=0 y=0" % a, "cnf %s map x=10 y=0" % b,
                 "cnf %s env=open fading=2" % air):
        if line not in listed:
            raise Fail("dump commands lacks \"%s\":\n%s" % (line, listed))
    air_set(air, "env=indoor", "fading=0")
    print("      dump commands gives the places and the air")


def t_off_again(a, b):
    place(b, "x=5000", "y=0")
    place(b, "off")
    if b in dump_map():
        raise Fail("map off and dump map still gives %s" % b)
    if not pings(b, a):
        raise Fail("%s off the map does not ping %s" % (b, a))
    print("      off the map again: %s pings %s" % (b, a))


def t_ht(ap, sta):
    for n in (ap, sta):
        ssh(n, "ip link set dev wlan0 down")
        ssh(n, "iw dev wlan0 set type managed")
    place(ap, "x=0", "y=0")
    place(sta, "x=5", "y=0")
    ssh(ap, "printf '%s' > /etc/hostapd.conf" % HT_AP)
    ssh(ap, "hostapd /etc/hostapd.conf </dev/null >/tmp/hostapd.log 2>&1 &",
        check=False)
    end = time.time() + 20
    while "AP-ENABLED" not in ssh(ap, "cat /tmp/hostapd.log", check=False,
                                  quiet=True):
        if time.time() > end:
            raise Fail("hostapd of %s did not come up:\n%s"
                       % (ap, ssh(ap, "cat /tmp/hostapd.log", check=False)))
        time.sleep(0.2)
    ssh(sta, "printf '%s' > /etc/wpa_wlan0.conf" % HT_STA)
    ssh(sta, "ip link set dev wlan0 up")
    ssh(sta, "wpa_supplicant -B -i wlan0 -D nl80211 -c /etc/wpa_wlan0.conf "
             "-f /tmp/wpa_wlan0.log", check=False)
    end = time.time() + 40
    while "Connected to" not in ssh(sta, "iw dev wlan0 link", check=False,
                                    quiet=True):
        if time.time() > end:
            raise Fail("%s did not join %s:\n%s" % (sta, ap, ssh(
                sta, "tail -n 20 /tmp/wpa_wlan0.log", check=False)))
        time.sleep(0.2)
    if not pings(sta, ap, 30):
        raise Fail("%s joined %s with ieee80211n=1 and does not ping it"
                   % (sta, ap))
    for _ in range(3):
        ssh(sta, "ping -q -c 400 -i 0.01 -s 1000 -W 1 %s" % ADDR[ap],
            check=False)
        m = TX_MCS.search(ssh(sta, "iw dev wlan0 station dump", check=False))
        if m and int(m.group(2)) >= 12:
            break
    out = ssh(sta, "ping -c 5 -W 2 %s" % ADDR[ap], check=False)
    if " 0% packet loss" not in out:
        raise Fail("%s 5 m from %s after the flood, at %s: not every echo "
                   "answered:\n%s" % (sta, ap, m.group(0) if m else
                                       "no mcs", out))
    if (not m) or int(m.group(2)) < 12:
        raise Fail("minstrel of %s 5 m from %s with ieee80211n=1: mcs 12 and "
                   "over wanted, %s" % (sta, ap, m.group(0) if m else
                                        "no mcs in its station dump"))
    ssh(ap, "pkill hostapd", check=False)
    ssh(sta, "pkill wpa_supplicant", check=False)
    print("      ht 5 m apart: %s, every echo answered" % m.group(0))


def t_ocb(a, b, air):
    for n in (a, b):
        ssh(n, "ip link set dev wlan0 down")
        ssh(n, "iw dev wlan0 set type ocb")
        ssh(n, "ip link set dev wlan0 up")
        ssh(n, "iw dev wlan0 ocb join %d NOHT" % OCB_FREQ)
        info = ssh(n, "iw dev wlan0 info", check=False)
        if ("type outside context of a BSS" not in info or
                "(%d MHz), width: 20 MHz" % OCB_FREQ not in info):
            raise Fail("%s: wlan0 not in OCB on %d MHz 20 MHz wide:\n%s"
                       % (n, OCB_FREQ, info))
    air_set(air, "env=open")
    place(a, "x=0", "y=0")
    place(b, "x=100", "y=0")
    if not pings(b, a):
        raise Fail("%s does not ping %s in OCB at 100 m" % (b, a))
    line = link_line(air_text(air), b, a)
    m = re.search(r": (\d+) m, (-?\d+) dBm", line)
    want = signal(100, "open", OCB_FREQ)
    print("      ocb at 5890 MHz: %s" % line)
    if (not m) or int(m.group(1)) != 100 or abs(int(m.group(2)) - want) > 1:
        raise Fail("%s to %s in OCB at 100 m open: %.0f dBm wanted:\n%s"
                   % (b, a, want, line))
    place(b, "x=400", "y=0")
    line = link_line(air_text(air), b, a)
    if "out of reach" not in line or not lost(b, a):
        raise Fail("%s at 400 m open on 5890 MHz reaches %s: %s"
                   % (b, a, line))
    air_set(air, "env=indoor")
    print("      ocb: a ping at 100 m, out of reach at 400 m")


REFUSED = (
    (("map", "x=abc"), "x=abc: a number of m"),
    (("map", "speed=1200"), "speed=1200: a number of km/h 0..1000"),
    (("map", "heading=400"), "heading=400: a number of degrees 0..360"),
    (("map", "power=31"), "power=31: a whole number of dBm 0..30"),
    (("map", "bogus=1"), "bogus: not a key of the map"),
)


def refused(case):
    name, words, said = case
    r = cli("cnf", name, *words)
    got = (r.stdout + r.stderr).strip()
    if r.returncode == 0 or said not in got:
        raise Fail("cnf %s %s: %r wanted:\n%s"
                   % (name, " ".join(words), said, got))


def t_refusals(b, air):
    each("refusals", [(b, words, said) for words, said in REFUSED] +
         [(air, ("env=water",), "env=water: indoor, open or free"),
          (air, ("fading=30",), "fading=30: a number of dB 0..20"),
          ("tisubMnone", ("map", "x=1"),
           "no machine and no air of that name")], refused)
    print("      %d refusals, each with its reason" % (len(REFUSED) + 3))


def t_gone(b):
    place(b, "x=10", "y=0")
    delete(b)
    end = time.time() + 5
    while b in dump_map():
        if time.time() > end:
            raise Fail("%s deleted and still on the map:\n%s"
                       % (b, dump_map()))
        time.sleep(0.2)
    print("      %s deleted, off the map" % b)


NMEA = re.compile(r"[$!]((GPGGA|GPRMC|AIVDM),[^*\s]*)\*([0-9A-F]{2})")
ADSB = re.compile(r"\*([0-9A-F]{28});")
CHARS = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######"
LISTEN = ("timeout %d perl -MIO::Socket::INET -e '$s=IO::Socket::INET->new("
          "LocalAddr=>q(127.0.0.1),LocalPort=>30001,Listen=>1,ReuseAddr=>1) "
          "or die $!; $c=$s->accept or die; $|=1; print while <$c>' 2>&1")


def fixes(node, secs=5, count=1):
    """the GGA, the RMC and the last AIVDM of count datagrams on udp 10110
    in node"""
    out = ssh(node, "timeout %d tcpdump -i lo -c %d -A -n -l udp port 10110 "
              "2>/dev/null" % (secs, count), check=False)
    got = {}
    for body, kind, cs in NMEA.findall(out):
        x = 0
        for c in body:
            x ^= ord(c)
        if "%02X" % x != cs:
            raise Fail("%s: checksum %s of %s, %02X wanted" % (node, cs, body,
                                                              x))
        got[kind] = body.split(",")
    return got


def degrees(f, hemi):
    """ddmm.mmmmm or dddmm.mmmmm, N E positive"""
    d = int(float(f) / 100)
    v = d + (float(f) - 100 * d) / 60
    return -v if hemi in ("S", "W") else v


def latlon(lat0, lon0, x, y):
    r = 6371008.8
    return (lat0 + y / r * 180 / math.pi,
            lon0 + x / (r * math.cos(math.radians(lat0))) * 180 / math.pi)


def at_place(node, lat0, lon0, x, y):
    got = fixes(node)
    if set(got) != {"GPGGA", "GPRMC"}:
        raise Fail("%s: GGA and RMC wanted on udp 10110, got %s"
                   % (node, sorted(got)))
    gga, rmc = got["GPGGA"], got["GPRMC"]
    lat, lon = latlon(lat0, lon0, x, y)
    for f in (gga[2:6], rmc[3:7]):
        if abs(degrees(f[0], f[1]) - lat) > 1e-5 or \
           abs(degrees(f[2], f[3]) - lon) > 1e-5:
            raise Fail("%s at x=%g y=%g: %s, lat %.6f lon %.6f wanted"
                       % (node, x, y, ",".join(f), lat, lon))
    if gga[6] != "1" or rmc[2] != "A":
        raise Fail("%s: no fix: %s %s" % (node, gga, rmc))
    return rmc


def ais(payload):
    """the fields of an AIS message 1, its 6 bit characters"""
    bits = ""
    for ch in payload:
        v = ord(ch) - 48
        bits += format(v - 8 if v > 40 else v, "06b")

    def u(a, n):
        return int(bits[a:a + n], 2)

    def s(a, n):
        v = u(a, n)
        return v - (1 << n) if v >> (n - 1) else v
    return {"type": u(0, 6), "mmsi": u(8, 30), "sog": u(50, 10) / 10,
            "lon": s(61, 28) / 600000, "lat": s(89, 27) / 600000,
            "cog": u(116, 12) / 10, "bits": len(bits)}


def ais_text(bits, a, n):
    """n characters of the 6 bit ascii of AIS from bit a, '@' and spaces
    off its end"""
    out = ""
    for i in range(n):
        v = int(bits[a + 6 * i:a + 6 * i + 6], 2)
        out += chr(v + 64) if v < 32 else chr(v)
    return out.rstrip("@ ")


def ais_static(node, ship):
    """ais= given again: the static data of ship at the next second, AIS
    message 5 in two sentences of one sequence, its 424 bits and 2 fill
    bits, its call sign and its name those of the machine"""
    ssh(node, "timeout 6 tcpdump -i lo -l -A -n udp port 10110 "
              ">/tmp/ais5.txt 2>/dev/null &", check=False)
    time.sleep(1)
    place(ship, "ais=227006760")
    time.sleep(5)
    out = ssh(node, "cat /tmp/ais5.txt", check=False)
    two = [b.split(",") for b, kind, _ in NMEA.findall(out)
           if kind == "AIVDM" and b.split(",")[1] == "2"]
    if len(two) < 2 or [p[2] for p in two[:2]] != ["1", "2"] or \
       two[0][3] != two[1][3] or two[1][6] != "2":
        raise Fail("%s: no message 5 of %s in two sentences of one sequence "
                   "after ais= again: %s" % (node, ship, two))
    bits = ""
    for ch in two[0][5] + two[1][5]:
        v = ord(ch) - 48
        bits += format(v - 8 if v > 40 else v, "06b")
    name = "".join(c for c in ship if c.isalnum()).upper()
    if len(bits) != 426 or int(bits[0:6], 2) != 5 or \
       int(bits[8:38], 2) != 227006760 or \
       ais_text(bits, 70, 7) != name[:7] or \
       ais_text(bits, 112, 20) != name[:20]:
        raise Fail("%s: message 5 of %s: %d bits, type %d, mmsi %d, %r %r; "
                   "426, 5, 227006760 and %r wanted"
                   % (node, ship, len(bits), int(bits[0:6], 2),
                      int(bits[8:38], 2), ais_text(bits, 70, 7),
                      ais_text(bits, 112, 20), name))


def t_ais(node, ship):
    place(node, "x=0", "y=0", "gps=on")
    place(ship, "x=1000", "y=2000", "speed=18.52", "heading=90",
          "ais=227006760")
    got = fixes(node, 14, 6).get("AIVDM")
    if not got:
        raise Fail("%s: no !AIVDM of %s in 6 datagrams" % (node, ship))
    m = ais(got[5])
    lat, lon = latlon(51.4779, 0.0, 1000, 2000)
    if m["type"] != 1 or m["mmsi"] != 227006760 or m["bits"] != 168 or \
       abs(m["sog"] - 10) > 0.1 or min(m["cog"], 360 - m["cog"]) > 0.2 or \
       abs(m["lon"] - lon) > 1e-3 or abs(m["lat"] - lat) > 3e-3:
        raise Fail("%s: %s, message 1 of 227006760 at %.4f %.4f, 10 knots "
                   "course 0 wanted" % (node, m, lat, lon))
    if "ais=227006760" not in dump_map() or \
       "ais=227006760" not in dump_list():
        raise Fail("ais=227006760 not in dump map and dump commands")
    ais_static(node, ship)
    place(ship, "x=50000", "y=0", "speed=0")
    if fixes(node, 14, 6).get("AIVDM"):
        raise Fail("%s: the AIS of %s 50 km away" % (node, ship))
    place(ship, "x=100", "y=0", "ais=off")
    time.sleep(1)
    if fixes(node, 14, 6).get("AIVDM"):
        raise Fail("%s: the AIS of %s after ais=off" % (node, ship))
    r = cli("cnf", ship, "map", "ais=12345")
    got = (r.stdout + r.stderr).strip()
    if r.returncode == 0 or "ais=12345: an mmsi of 9 digits, or off" \
       not in got:
        raise Fail("cnf %s map ais=12345: %s" % (ship, got))
    place(node, "gps=off")
    place(node, "off")
    place(ship, "off")
    print("      %s a ship at 10 knots: its AIS message 1 to %s, its message "
          "5 of its name, none 50 km away or off" % (ship, node))


def nmea_out(body):
    x = 0
    for c in body:
        x ^= ord(c)
    return "$%s*%02X" % (body, x)


def nmea_deg(v, lat):
    u = round(abs(v) * 6000000)
    return ("%02d%08.5f,%s" if lat else "%03d%08.5f,%s") % (
        u // 6000000, (u % 6000000) / 100000,
        ("S" if v < 0 else "N") if lat else ("W" if v < 0 else "E"))


def give_fix(node, x, y, knots=None, course="", rmc=True, alt=0.0):
    """what a program of node gives the agent: an RMC and a GGA of the place
    x y of the map, in one datagram to udp 127.0.0.1:10111"""
    lat, lon = latlon(51.4779, 0.0, x, y)
    la, lo = nmea_deg(lat, True), nmea_deg(lon, False)
    lines = [nmea_out("GPGGA,120000.00,%s,%s,1,08,0.9,%.1f,M,0.0,M,,"
                      % (la, lo, alt))]
    if rmc:
        lines.insert(0, nmea_out("GPRMC,120000.00,A,%s,%s,%s,%s,291126,,,A"
                                 % (la, lo, "%.1f" % knots, course)))
    ssh(node, "printf '%s' > /tmp/fix.nmea && bash -c 'cat /tmp/fix.nmea > "
        "/dev/udp/127.0.0.1/10111'" % "".join(l + "\\r\\n" for l in lines))


def map_line(node):
    for line in dump_map().splitlines():
        f = line.split()
        if f and f[0] == node:
            return line
    return ""


def placed_by(node, x, y, secs=10):
    """the place of node on the map within 0.5 m of x y"""
    end = time.time() + secs
    while True:
        line = map_line(node)
        if abs(float(field(line, "x") or 1e9) - x) < 0.5 and \
           abs(float(field(line, "y") or 1e9) - y) < 0.5:
            return line
        if time.time() > end:
            raise Fail("%s: map line %r, x=%g y=%g wanted" % (node, line, x, y))
        time.sleep(0.2)


def t_follow(node, off_fix=False):
    """off_fix: a fix of node off the map, its WARNING (once a minute)"""
    place(node, "x=0", "y=0", "follow=on")
    give_fix(node, 300, -200, 0)
    line = placed_by(node, 300, -200)
    if "follow=on" not in line or "speed=" in line:
        raise Fail("%s: %r, follow=on and no speed wanted" % (node, line))
    cmd = [l for l in dump_list().splitlines() if "cnf %s map " % node in l]
    if len(cmd) != 1 or "follow=on" not in cmd[0] or \
       abs(float(field(cmd[0], "x")) - 300) > 0.5 or \
       abs(float(field(cmd[0], "y")) + 200) > 0.5:
        raise Fail("dump commands, one line of %s at x=300 y=-200 with "
                   "follow=on wanted: %s" % (node, cmd))
    give_fix(node, 300, -200, 10, "90.0")
    end = time.time() + 10
    while "speed=18.52 heading=0 " not in map_line(node):
        if time.time() > end:
            raise Fail("%s: %r, 10 knots course 90 as speed=18.52 heading=0 "
                       "wanted" % (node, map_line(node)))
        time.sleep(0.2)
    # numbers strtod takes and no receiver says: as none
    give_fix(node, 40, 50, float("-inf"), "inf")
    line = placed_by(node, 40, 50)
    if "speed=" in line or "nan" in line or "inf" in line:
        raise Fail("%s: %r, no speed of -inf knots wanted" % (node, line))
    give_fix(node, -50, 75, rmc=False, alt=250)
    placed_by(node, -50, 75)
    end = time.time() + 10
    while "alt=250 " not in map_line(node):
        if time.time() > end:
            raise Fail("%s: %r, the alt=250 of its GGA wanted"
                       % (node, map_line(node)))
        time.sleep(0.2)
    place(node, "x=10", "y=10")
    if "follow=on" in map_line(node):
        raise Fail("%s: placed by hand and still followed: %r"
                   % (node, map_line(node)))
    r = cli("cnf", node, "map", "follow=maybe")
    got = (r.stdout + r.stderr).strip()
    if r.returncode == 0 or "follow=maybe: on or off" not in got:
        raise Fail("cnf %s map follow=maybe: %s" % (node, got))
    place(node, "off")
    print("      %s follow=on: the RMC and the GGA of a program of the guest "
          "place it, its knots and course" % node)
    if off_fix:
        mark = ti.syslog_mark()
        give_fix(node, 5, 5, 0)
        OFF_FIX.extend(kerr(mark, "a fix of %s off the map" % node,
                            "map: %s gives a fix on udp 10111, its map "
                            "without follow=on, dropped" % node,
                            where=("map.c:",)))
        OFF_FIX_AT.append(time.time())
        if map_line(node):
            raise Fail("%s off the map, placed by a fix: %r"
                       % (node, map_line(node)))
        print("      %s off the map: its fix dropped, the WARNING of it"
              % node)


def t_del_all(machines):
    """del all, every machine followed, a program in each giving a fix 5
    times a second: off the map at the start of the del all, they give
    their last fixes until their end, none told as a fault. The cnt of
    FOLLOWED with three eths on lans: their lans released first, they live
    on after the start"""
    for n in FOLLOWED:
        add_cnt(n, eth="vvv")
    for n in FOLLOWED:
        wait_answer(n)
        for k in range(3):
            must(cli("plug", n, "eth%d" % k, "tisubMfl%d" % k),
                 "plug %s eth%d tisubMfl%d" % (n, k, k))
    alive = [n for n in list(machines) + FOLLOWED if in_topo(n)]
    for i, n in enumerate(alive):
        place(n, "x=0", "y=0", "follow=on")
        give_fix(n, 20 * (i + 1), -30, 0)
        ssh(n, "nohup bash -c 'while :; do cat /tmp/fix.nmea > "
               "/dev/udp/127.0.0.1/10111; sleep 0.2; done' "
               "</dev/null >/dev/null 2>&1 &")
    for i, n in enumerate(alive):
        placed_by(n, 20 * (i + 1), -30)
    rest = (OFF_FIX_AT[0] + 61 - time.time()) if OFF_FIX_AT else 0
    if rest > 0:
        print("      %.0f s for the once a minute of the WARNING of a fix"
              % rest)
        time.sleep(rest)
    mark = ti.syslog_mark()
    must(cli("del", "all"), "del all")
    end = time.time() + 30
    while "no machine on the map" not in dump_map():
        if time.time() > end:
            raise Fail("del all and the map still holds:\n%s" % dump_map())
        time.sleep(0.2)
    time.sleep(2)
    got = [l for l in ti.syslog_after(mark).splitlines()
           if b"its map without follow=on" in l]
    if got:
        raise Fail("del all of %d machines followed: their last fixes told "
                   "as a fault:\n  %s" % (len(alive), "\n  ".join(
                       l.decode(errors="replace") for l in got[:5])))
    print("      del all, %d machines followed and giving fixes: off the "
          "map, their last fixes no WARNING" % len(alive))


def sq_crc_ok(h):
    """the parity of a squitter of 28 hex digits, generator 0xfff409"""
    b = bytes.fromhex(h)
    r = 0
    for x in b[:11]:
        r ^= x << 16
        for _ in range(8):
            r <<= 1
            if r & 0x1000000:
                r ^= 0x1fff409
    return (r & 0xffffff) == int.from_bytes(b[11:], "big")


def cpr_nl(lat):
    lat = abs(lat)
    if lat < 1e-9:
        return 59
    if lat >= 87:
        return 1 if lat > 87 else 2
    a = 1 - (1 - math.cos(math.pi / 30)) / math.cos(math.radians(lat)) ** 2
    return int(math.floor(2 * math.pi / math.acos(a)))


def squitter(h):
    """the fields of a df 17 squitter, raw"""
    b = bin(int(h, 16))[2:].zfill(112)
    me = b[32:88]
    tc = int(me[0:5], 2)
    d = {"df": int(b[0:5], 2), "icao": h[2:8].lower(), "tc": tc}
    if 1 <= tc <= 4:
        d["call"] = "".join(CHARS[int(me[8 + 6 * i:14 + 6 * i], 2)]
                            for i in range(8)).strip()
    elif 9 <= tc <= 18:
        d["alt_ft"] = int(me[8:15] + me[16:20], 2) * 25 - 1000
        d["odd"] = int(me[21])
        d["cpr"] = (int(me[22:39], 2), int(me[39:56], 2))
    elif tc == 19:
        ve = (int(me[14:24], 2) - 1) * (-1 if me[13] == "1" else 1)
        vn = (int(me[25:35], 2) - 1) * (-1 if me[24] == "1" else 1)
        d["kt"] = math.hypot(ve, vn)
        d["track"] = math.degrees(math.atan2(ve, vn)) % 360
        d["vr"] = (int(me[37:46], 2) - 1) * 64 * (-1 if me[36] == "1" else 1)
    return d


def cpr_global(even, odd):
    """the degrees of an even and an odd position, the odd the latest"""
    j = math.floor((59 * even[0] - 60 * odd[0]) / 131072 + 0.5)
    lat0 = 6.0 * (j % 60 + even[0] / 131072)
    lat1 = 360 / 59 * (j % 59 + odd[0] / 131072)
    lat0, lat1 = [v - 360 if v >= 270 else v for v in (lat0, lat1)]
    nl = cpr_nl(lat1)
    if cpr_nl(lat0) != nl:
        return None
    ni = max(nl - 1, 1)
    m = math.floor((even[1] * (nl - 1) - odd[1] * nl) / 131072 + 0.5)
    lon = 360 / ni * (m % ni + odd[1] / 131072)
    return lat1, lon - 360 if lon >= 180 else lon


def squitters(node, secs):
    """the squitters the agent of node gives tcp 127.0.0.1:30001 in secs,
    each of a good parity"""
    got = ADSB.findall(ssh(node, LISTEN % secs, check=False))
    bad = [h for h in got if not sq_crc_ok(h)]
    if bad:
        raise Fail("%s: squitters of a bad parity: %s" % (node, bad[:3]))
    return [squitter(h) for h in got]


def heard(node, secs, hears):
    """the squitters of a listen of secs; without hears none, after a wait
    as long"""
    if hears:
        return squitters(node, secs)
    time.sleep(secs)
    return []


def t_adsb(node, plane):
    """the squitters checked where node has a perl for their listener, the
    rest everywhere"""
    hears = "perl" in ssh(node, "command -v perl", check=False)
    if not hears:
        ti.skipped("map adsb: the squitters", "no perl in %s for the "
                   "listener of tcp 30001" % CNT_ROOTFS)
    place(node, "x=0", "y=0", "alt=50", "gps=on", "adsb=rx")
    place(plane, "x=20000", "y=10000", "alt=3000", "adsb=4840d6")
    if hears:
        t_squitters(node, plane)
    gga = fixes(node).get("GPGGA")
    if not gga or gga[9] != "50.0":
        raise Fail("%s: its GGA %s, the alt=50 of the map wanted" % (node,
                                                                    gga))
    out = ssh(node, "timeout 3 tcpdump -i lo -c 1 -A -n -l udp port 10110 "
              "2>/dev/null", check=False)
    if ADSB.search(out):
        raise Fail("%s: a squitter on udp 10110:\n%s" % (node, out))
    place(plane, "speed=400", "heading=45")
    if hears:
        vel = [s for s in squitters(node, 4) if s["tc"] == 19]
        if not vel or abs(vel[-1]["kt"] - 400 / 1.852) > 1.5 or \
           abs(vel[-1]["track"] - 45) > 1:
            raise Fail("%s: %s, 216 knots of track 45 wanted"
                       % (node, vel[-1:]))
    t_climb(node, plane, hears)
    place(plane, "x=90000", "y=0", "alt=100", "climb=0", "speed=0")
    if hears and squitters(node, 4):
        raise Fail("%s hears %s at 90 km and 100 m high, past its radio "
                   "horizon" % (node, plane))
    for line in ("cnf %s map x=90000 y=0 alt=100 adsb=4840d6" % plane,
                 "cnf %s map x=0 y=0 alt=50 gps=on adsb=rx" % node):
        if line not in dump_list():
            raise Fail("dump commands lacks \"%s\":\n%s" % (line,
                                                           dump_list()))
    if "adsb=4840d6" not in map_line(plane) or \
       "adsb=rx" not in map_line(node):
        raise Fail("dump map lacks adsb=:\n%s" % dump_map())
    place(plane, "x=1000", "adsb=off")
    if hears and squitters(node, 4):
        raise Fail("%s: the squitters of %s after adsb=off" % (node, plane))
    for words, said in ((("adsb=12345",), "adsb=12345: an icao address of "
                         "6 hex digits, rx, or off"),
                        (("adsb=000000",), "adsb=000000: an icao address "
                         "of 6 hex digits, rx, or off"),
                        (("alt=16000",), "alt=16000: a number of m 0..15000 "
                         "above the ground"),
                        (("climb=200",), "climb=200: a number of m/s "
                         "-100..100, up or down")):
        r = cli("cnf", plane, "map", *words)
        got = (r.stdout + r.stderr).strip()
        if r.returncode == 0 or said not in got:
            raise Fail("cnf %s map %s: %r wanted:\n%s"
                       % (plane, words[0], said, got))
    place(node, "off")
    place(plane, "off")
    print("      %s an aircraft at 3000 m%s: its place, altitude and climb "
          "in dump map and dump commands, its GGA, its refusals"
          % (plane, ", its squitters to %s of adsb=rx: callsign, velocity, "
             "none past the horizon or off" % node if hears else ""))


def t_squitters(node, plane):
    """an even and an odd position, an identification and a velocity of
    plane: its place within 10 m, 9850 ft, its callsign, still"""
    got = squitters(node, 7)
    pos = [s for s in got if s["tc"] == 11]
    even = [s for s in pos if s["odd"] == 0]
    odd = [s for s in pos if s["odd"] == 1]
    idn = [s for s in got if s["tc"] == 4]
    vel = [s for s in got if s["tc"] == 19]
    if not (even and odd and idn and vel) or \
       any(s["df"] != 17 or s["icao"] != "4840d6" for s in got):
        raise Fail("%s: %d squitters, an even and an odd position, an "
                   "identification and a velocity of 4840d6 wanted: %s"
                   % (node, len(got), got[:4]))
    lat, lon = latlon(51.4779, 0.0, 20000, 10000)
    p = cpr_global(even[-1]["cpr"], odd[-1]["cpr"])
    if p is None or abs(p[0] - lat) * 111195 > 10 or \
       abs(p[1] - lon) * 111195 * math.cos(math.radians(lat)) > 10 or \
       any(s["alt_ft"] != 9850 for s in pos) or \
       idn[0]["call"] != plane.upper() or vel[-1]["kt"] > 1 or \
       vel[-1]["vr"] != 0:
        raise Fail("%s: position %s, %s ft, %s, %s; %.5f %.5f, 9850 ft, "
                   "%s, still wanted" % (node, p, pos[0]["alt_ft"],
                                         idn[0]["call"], vel[-1], lat, lon,
                                         plane.upper()))


def map_alt(node):
    """the alt= and the climb= of node in dump map, 0 when absent"""
    line = map_line(node)
    got = [re.search(r"\b%s=(-?[\d.]+)" % k, line) for k in ("alt", "climb")]
    return tuple(float(m.group(1)) if m else 0.0 for m in got)


def t_climb(node, plane, hears):
    """climb=10 from 3000 m: the height grows 10 m a second in dump map,
    the altitude of each position squitter between the heights of dump map
    before and after the listen, each vertical rate 1984 ft/min, 31 steps
    of 64 plus one; dump commands keeps alt= and climb=. Then climb=-50
    from 100 m: on the ground in 2 s, alt= and climb= gone from dump map,
    each squitter after it of 0 ft/min and 0 ft. One listen a stage."""
    place(plane, "speed=850", "climb=10")
    time.sleep(3)
    h0, c0 = map_alt(plane)
    got = heard(node, 4, hears)
    h1, _ = map_alt(plane)
    vel = [s for s in got if s["tc"] == 19]
    alts = [s["alt_ft"] for s in got if s["tc"] == 11]
    lo, hi = h0 / 0.3048 - 25, h1 / 0.3048 + 25
    if c0 != 10 or not 3020 <= h0 <= 3100 or h1 - h0 < 20 or \
       hears and (not vel or not alts) or \
       any(s["vr"] != 1984 or abs(s["kt"] - 850 / 1.852) > 1.5
           for s in vel) or \
       any(not lo <= a <= hi for a in alts):
        raise Fail("%s climbing 10 m/s at 850 km/h from 3000 m: dump map "
                   "alt=%s climb=%s then alt=%s, velocities %s, positions of "
                   "%s ft; 3020 to 3100 m, 20 m more 4 s later, 1984 ft/min "
                   "and 459 knots each, %d to %d ft each wanted"
                   % (plane, h0, c0, h1, vel, alts, lo, hi))
    if "climb=10" not in [ln for ln in dump_list().splitlines()
                          if " %s map " % plane in ln][0]:
        raise Fail("dump commands lacks climb=10 for %s:\n%s"
                   % (plane, dump_list()))
    place(plane, "speed=0", "alt=100", "climb=-50")
    time.sleep(3)
    got = heard(node, 4, hears)
    vel = [s for s in got if s["tc"] == 19]
    alts = [s["alt_ft"] for s in got if s["tc"] == 11]
    if map_alt(plane) != (0.0, 0.0) or hears and (not vel or not alts) or \
       any(s["vr"] != 0 for s in vel) or any(alts):
        raise Fail("%s down 50 m/s from 100 m: dump map %r, velocities %s, "
                   "positions of %s ft; on the ground, no alt= nor climb=, "
                   "0 ft/min and 0 ft each wanted"
                   % (plane, map_line(plane), vel, alts))
    print("      %s climbing at 850 km/h, 10 m/s: %sits height growing; "
          "down at 50 m/s, on the ground"
          % (plane, "1984 ft/min, " if hears else ""))


def map_set(*words):
    must(cli("cnf", "map", *words), "cnf map %s" % " ".join(words))


def t_gps(node):
    place(node, "x=1000", "y=500", "gps=on")
    at_place(node, 51.4779, 0.0, 1000, 500)
    map_set("lat=-33.8568", "lon=151.2153")
    at_place(node, -33.8568, 151.2153, 1000, 500)
    if "x=0 y=0 at lat=-33.856800 lon=151.215300" not in dump_map():
        raise Fail("dump map lacks the degrees of x=0 y=0:\n%s" % dump_map())
    listed = dump_list()
    for line in ("cnf map lat=-33.856800 lon=151.215300",
                 "cnf %s map x=1000 y=500 gps=on" % node):
        if line not in listed:
            raise Fail("dump commands lacks \"%s\":\n%s" % (line, listed))
    place(node, "x=0", "y=0", "speed=36", "heading=90")
    rmc = fixes(node)["GPRMC"]
    if abs(float(rmc[7]) - 36 / 1.852) > 0.1 or \
       min(abs(float(rmc[8])), abs(360 - float(rmc[8]))) > 0.1:
        raise Fail("%s at 36 km/h toward y: %s, 19.4 knots course 0 wanted"
                   % (node, ",".join(rmc)))
    place(node, "speed=0", "gps=off")
    time.sleep(1)
    if fixes(node, 3):
        raise Fail("%s: gps=off and still a fix" % node)
    map_set(*MAP_ORIGIN)
    if "cnf map lat=" in dump_list():
        raise Fail("lat= lon= back to their defaults and still in dump "
                   "commands")
    for words, said in ((("map", "lat=95"), "lat=95: degrees -80..80"),
                        (("map", "lon=200"), "lon=200: degrees -180..180"),
                        ((node, "map", "gps=maybe"), "gps=maybe: on or off")):
        r = cli("cnf", *words)
        got = (r.stdout + r.stderr).strip()
        if r.returncode == 0 or said not in got:
            raise Fail("cnf %s: %r wanted:\n%s" % (" ".join(words), said, got))
    place(node, "off")
    print("      %s gps=on: GGA and RMC each second, its degrees, its knots "
          "and course" % node)


def t_web(node):
    w = Web()
    origin = "https://" + w.host
    ws = w.ws("/topo")

    def answer(name, cmd):
        st, out = w.request("POST", "/ctl/cnf-map", json.dumps(
            {"name": name, "cmd": cmd}), origin)
        if st != 200:
            raise Fail("POST /ctl/cnf-map %s %s: %d %s" % (name, cmd, st,
                                                          out.strip()))
        end = time.time() + 10
        while time.time() < end:
            got = [m for m in ws.read(1) if m.get("type") == "map_answer"]
            if got:
                return got[0]
        raise Fail("cnf-map %s %s: no map_answer in 10 s" % (name, cmd))

    try:
        ws.read(2)
        a = answer(node, "x=12 y=34")
        if a.get("ok") != 1:
            raise Fail("cnf-map %s x=12 y=34: %s" % (node, a))
        a = answer("-", "show")
        if a.get("ok") != 1 or not re.search(
                r"^  %s +x=12\.0 y=34\.0 " % node, a.get("txt", ""), re.M):
            raise Fail("cnf-map - show: %s" % a)
        a = answer("-", "lat=10 lon=20")
        if a.get("ok") != 1 or "x=0 y=0 at lat=10.000000 lon=20.000000" \
           not in dump_map():
            raise Fail("cnf-map - lat=10 lon=20: %s\n%s" % (a, dump_map()))
        a = answer(node, "gps=maybe")
        if a.get("ok") != 0 or "gps=maybe: on or off" not in a.get("txt", ""):
            raise Fail("cnf-map %s gps=maybe: %s" % (node, a))
    finally:
        ws.close()
    map_set(*MAP_ORIGIN)
    place(node, "off")
    print("      the map panel: a place, the map, the degrees, a refusal")


def cnts():
    add_cnt(A, extra=("wlan=1",))
    add_cnt(B, extra=("wlan=1",))
    for n in (A, B):
        wait_answer(n)


def kvms():
    kvm(KA, "wlan=1")
    kvm(KB, "wlan=1")
    for n in (KA, KB):
        end = time.time() + 60
        while "wlan0" not in ssh(n, "iw dev", check=False):
            if time.time() > end:
                raise Fail("no wlan0 in %s" % n)
            time.sleep(0.2)


def gps_cnts():
    add_cnt(G, eth="")
    add_cnt(SHIP, eth="")
    for n in (G, SHIP):
        wait_answer(n)


def kerr_none(mark):
    got = [l for l in ti.syslog_after(mark).splitlines()
           if (b"KERR" in l) and MAP_SRC.search(l) and
           (b"refused" not in l) and (l not in OFF_FIX)]
    if got:
        raise Fail("%d KERR of map.c or vwifi.c, none wanted:\n  %s"
                   % (len(got), "\n  ".join(l.decode(errors="replace")
                                            for l in got[:20])))
    print("      no KERR of map.c or vwifi.c")


def sub_map():
    clean(A, B, KA, KB, G, SHIP, *FOLLOWED)
    map_set(*MAP_ORIGIN)
    mark = ti.syslog_mark()
    todo = []
    if module_loaded():
        todo += [("cnts", cnts),
                 ("off", lambda: t_off(A, B, AIR, "tisubmcell")),
                 ("place", lambda: t_place(A, B, AIR)),
                 ("reach", lambda: t_reach(A, B, AIR)),
                 ("height", lambda: t_height(A, B, AIR)),
                 ("motion", lambda: t_motion(A, B)),
                 ("path", lambda: t_path(B)),
                 ("commands", lambda: t_commands(A, B, AIR)),
                 ("off again", lambda: t_off_again(A, B)),
                 ("ht", lambda: t_ht(A, B)),
                 ("ocb", lambda: t_ocb(A, B, AIR)),
                 ("refusals", lambda: t_refusals(B, AIR)),
                 ("gone", lambda: t_gone(B))]
    else:
        print("      (no mac80211_hwsim on the host: the cnt part skipped)")
    todo += [("gps cnts", gps_cnts),
             ("gps", lambda: t_gps(G)),
             ("follow", lambda: t_follow(G, off_fix=True)),
             ("ais", lambda: t_ais(G, SHIP)),
             ("adsb", lambda: t_adsb(G, SHIP)),
             ("web", lambda: t_web(G))]
    if not no_kvm("the kvm radios: placed, in reach, high, ht, gps, follow"):
        todo += [("kvms", kvms),
                 ("kvm off", lambda: t_off(KA, KB, KAIR, "tisubmkcell")),
                 ("kvm place", lambda: t_place(KA, KB, KAIR)),
                 ("kvm reach", lambda: t_reach(KA, KB, KAIR)),
                 ("kvm height", lambda: t_height(KA, KB, KAIR)),
                 ("kvm ht", lambda: t_ht(KA, KB)),
                 ("kvm gps", lambda: t_gps(KA)),
                 ("kvm follow", lambda: t_follow(KA))]
    todo += [("del all", lambda: t_del_all((G, KA, KB))),
             ("kerr", lambda: kerr_none(mark))]
    try:
        steps(*todo)
    finally:
        clean(A, B, KA, KB, G, SHIP, *FOLLOWED)


if __name__ == "__main__":
    run("map, the radio of the airs", sub_map)

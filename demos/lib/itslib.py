"""itslib - what the demos of the cars share, written once.

A car is a container with one radio, wlan0, in OCB mode on channel 178,
20 MHz wide: hwsim has no rate of 10 MHz, the width of 802.11p;
gpsd reads its place from the map (gps=on), socktap of Vanetza sends its
CAMs and prints in /tmp/its.log the CAMs and the DENMs it receives, read
back by Heard. Standard library only.
"""
import math
import re

from demolib import ssh

ITEM = re.compile(r"Received CAM contains.*?Station ID: (\d+).*?"
                  r"Longitude: (-?\d+).*?Latitude: (-?\d+).*?"
                  r"Heading \[Confidence\]: (\d+).*?"
                  r"Speed \[Confidence\]: (\d+)(?=\D)"
                  r"|Received DENM station (\d+) cause (-?\d+) "
                  r"latitude (-?\d+) longitude (-?\d+)\n", re.S)


class Heard:
    """The CAMs and the DENMs a car printed since the last read: a CAM not
    yet whole is read again the next time."""

    def __init__(self, node):
        self.node = node
        self.off = 0

    def new(self):
        """(cams, denms) received since the last read"""
        out = ssh(self.node, "tail -c +%d /tmp/its.log" % (self.off + 1),
                  check=False)
        cams, denms, end = [], [], 0
        for m in ITEM.finditer(out):
            if m.group(1):
                cams.append({"station": int(m.group(1)),
                             "lon": int(m.group(2)) / 1e7,
                             "lat": int(m.group(3)) / 1e7,
                             "heading": int(m.group(4)) / 10.0,
                             "kmh": int(m.group(5)) * 0.036})
            else:
                denms.append({"station": int(m.group(6)),
                              "cause": int(m.group(7)),
                              "lat": int(m.group(8)) / 1e7,
                              "lon": int(m.group(9)) / 1e7})
            end = m.end()
        self.off += len(out[:end].encode())
        return cams, denms


def metres(a, b):
    """the distance of two places, the earth flat over a few km"""
    k = math.cos(math.radians((a["lat"] + b["lat"]) / 2))
    return 6371000 * math.radians(math.hypot(a["lat"] - b["lat"],
                                             (a["lon"] - b["lon"]) * k))

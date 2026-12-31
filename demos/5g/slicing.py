#!/usr/bin/env python3
r"""slicing - two slices of one cell: eMBB and URLLC, a network each

    ./slicing.py [net]             the net defaults to nemo

One nr, one cell, two data networks and two UEs: dn1, internet, the slice
of SST 1, eMBB; dn2, urllc, the slice of SST 2 and SD 000001, URLLC, a
QoS flow of 5QI 1 for UDP 10000 to 20000 beside its default flow. ue1
asks for the first slice, ue2 for the second; a server on each data
network, a laptop behind each UE::

     srv1 172.17.0.2 --- lan_dn1 --- D1                U1 --- lan_ue1 --- pc1 172.16.0.2
                                        [ nr nr1 ]
     srv2 172.17.1.2 --- lan_dn2 --- D2                U2 --- lan_ue2 --- pc2 172.16.1.3

A slice is a network of its own inside one 5G network: its data network,
its UPF, its addresses, its QoS, chosen by the S-NSSAI a UE asks for. The
AMF tells each UE at its registration the slices it may use; the SMF
opens the PDU session of a UE in the data network of its slice:

  ACT 1  the two slices, and each UE registered in its own: ue1 in the
         eMBB of internet, 172.16.0.2; ue2 in the URLLC of urllc, from
         another pool, 172.16.1.3, its flow of 5QI 1.
  ACT 2  each laptop reaches the server of its slice, through the UPF of
         its data network.
  ACT 3  the PDU session establishment accept of each UE, read on the
         air: its S-NSSAI, its DNN, its QoS flows.

Image: trixie
Size:  4 containers, 4 lans, 1 nr

THE PACKET TO CATCH
-------------------
  The PDU session establishment accept of ue2 in the
  PDUSessionResourceSetupRequest of the AMF, its slice and its two QoS
  rules: in the webshark of nr1, filter

    nas-5gs.mm.sst == 2
"""
import os
import sys
import time

# What every demo shares is in demos/lib/demolib.py, the lte and the nr
# part in demos/lib/ltelib.py.
sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(_d, "lib") for _d in (
    _HERE, os.path.dirname(_HERE),
    os.environ.get("CLOONIX_DEMO_DIR", "/usr/share/cloonix/demos"))]
from demolib import (
    NET, erase_net, failed, field, guarded, hold, median, need_image,
    pings, run, step, story, wait_answer)
from ltelib import air_records, attached

HISTORY = """\
The films of a city and the commands of a factory do not ask the same of a
network, and 4G served them with separate ones. The operators named the answer
in 2015, the network slice: one network cut in several, each with its
addresses and its rules. 5G gave the slices a name on the air in 2018.

Today: operators sell slices to companies, for the cameras of a stadium or the
terminals of a port.
"""

ADDR = {"srv1": "172.17.0.2", "srv2": "172.17.1.2", "pc1": "172.16.0.2",
        "pc2": "172.16.1.3"}


def session_of(rec):
    """The PDU session establishment accept in a PDUSessionResourceSetup
    Request of the capture of an nr, None for another record: the UE of
    the header, then the S-NSSAI, the DNN and the QoS flows of the
    accept. Its NAS after 16 bytes of the message, a security header of 7
    bytes, the DL NAS transport, its payload: the accept, its QoS rules
    and its session AMBR, then its optional parts, IEI and length."""
    if len(rec) < 60 or rec[0] != 0x4E or rec[2] != 5 or rec[32] != 20:
        return None
    nas = rec[48:]
    if nas[1] & 0x0f:
        nas = nas[7:]
    if nas[:3] != b"\x7e\x00\x68":
        return None
    sm = nas[6:6 + ((nas[4] << 8) | nas[5])]
    if len(sm) < 8 or sm[3] != 0xc2:
        return None
    p = 5 + 2 + ((sm[5] << 8) | sm[6])
    p += 1 + sm[p]
    out = {"ue": rec[5], "sst": None, "sd": None, "dnn": "", "flows": []}
    while p + 2 <= len(sm):
        iei = sm[p]
        if iei == 0x79:
            n = (sm[p + 1] << 8) | sm[p + 2]
            v = sm[p + 3:p + 3 + n]
            p += 3 + n
        else:
            n = sm[p + 1]
            v = sm[p + 2:p + 2 + n]
            p += 2 + n
        if iei == 0x22 and v:
            out["sst"] = v[0]
            out["sd"] = v[1:4].hex() if len(v) >= 4 else None
        elif iei == 0x25:
            q = 0
            while q < len(v):
                out["dnn"] += ("." if out["dnn"] else "") + \
                              v[q + 1:q + 1 + v[q]].decode("ascii", "replace")
                q += 1 + v[q]
        elif iei == 0x79:
            q = 0
            while q + 3 <= len(v):
                qfi, nb, fqi = v[q] & 0x3f, v[q + 2] & 0x3f, None
                q += 3
                for _ in range(nb):
                    if v[q] == 1:
                        fqi = v[q + 2]
                    q += 2 + v[q + 1]
                out["flows"].append((qfi, fqi))
    return out


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     srv1 --- lan_dn1 ---           --- lan_ue1 --- pc1
                          [ nr1 ]
     srv2 --- lan_dn2 ---           --- lan_ue2 --- pc2

    One cell, two slices: a data network each, a server each, a phone
    each.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf srv1 x=-320 y=-90
cloonix cli {NET} cnf srv2 x=-320 y=90
cloonix cli {NET} cnf lan_dn1 x=-160 y=-90
cloonix cli {NET} cnf lan_dn2 x=-160 y=90
cloonix cli {NET} cnf nr1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=160 y=-90
cloonix cli {NET} cnf lan_ue2 x=160 y=90
cloonix cli {NET} cnf pc1 x=320 y=-90
cloonix cli {NET} cnf pc2 x=320 y=90
cloonix cli {NET} cnf srv1 eth0 angle=90
cloonix cli {NET} cnf srv2 eth0 angle=90
cloonix cli {NET} cnf nr1 dn1 angle=299
cloonix cli {NET} cnf nr1 dn2 angle=241
cloonix cli {NET} cnf nr1 ue1 angle=61
cloonix cli {NET} cnf nr1 ue2 angle=119
cloonix cli {NET} cnf pc1 eth0 angle=270
cloonix cli {NET} cnf pc2 eth0 angle=270
""")

    step("four containers, the nr, its two slices, their lans")
    run(f"""
cloonix cli {NET} add cnt srv1 eth=1 trixie
cloonix cli {NET} add cnt srv2 eth=1 trixie
cloonix cli {NET} add cnt pc1 eth=1 trixie
cloonix cli {NET} add cnt pc2 eth=1 trixie
cloonix cli {NET} plug srv1 eth0 lan_dn1
cloonix cli {NET} plug srv2 eth0 lan_dn2
cloonix cli {NET} plug pc1 eth0 lan_ue1
cloonix cli {NET} plug pc2 eth0 lan_ue2
""")
    for n in ("srv1", "srv2", "pc1", "pc2"):
        wait_answer(n)
    run(f"""
cloonix cli {NET} ssh srv1 "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh srv2 "ip addr add 172.17.1.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} ssh pc2 "ip addr add 172.16.1.3/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc2 "ip route add default via 172.16.1.1"
cloonix cli {NET} add nr nr1 gnbs=1 dns=2 ues=2
cloonix cli {NET} cnf nr1 ue2 power=off
cloonix cli {NET} cnf nr1 dn2 dnn=urllc sst=2 sd=000001
cloonix cli {NET} cnf nr1 dn2 qos=1:udp:10000-20000
cloonix cli {NET} cnf nr1 ue2 dn=2 sst=2
cloonix cli {NET} plug nr1 dn1 lan_dn1
cloonix cli {NET} plug nr1 dn2 lan_dn2
cloonix cli {NET} plug nr1 ue1 lan_ue1
cloonix cli {NET} plug nr1 ue2 lan_ue2
cloonix cli {NET} cnf nr1 ue2 power=on
""")

    step("act 1: two slices, eMBB and URLLC, a phone in each")
    state = attached("nr1", ("ue1", "ue2"))
    story()
    for w in ("dn1", "dn2"):
        story("      %s dnn=%s sst=%s sd=%s pool=%s qos=%s"
              % (w, field(state[w], "dnn"), field(state[w], "sst"),
                 field(state[w], "sd").replace("?", "none"),
                 field(state[w], "pool"), field(state[w], "qos")))
    for w in ("ue1", "ue2"):
        story("      %s dn=%s sst=%s ip=%s session=%s flow=%s"
              % (w, field(state[w], "dn"), field(state[w], "sst"),
                 field(state[w], "ip"), field(state[w], "session"),
                 field(state[w], "qos").replace("?", "default only")))
    story()
    story("    The registration request of ue2 asked for SST 2: the AMF")
    story("    allowed it, the slice dn2 serves; its PDU session went to")
    story("    the SMF of urllc, which gave it an address of its own pool")
    story("    and a second QoS flow, 5QI 1, the class of the voice and")
    story("    of the commands of machines, served first in the cell.")
    for w, dn, sst, ip in (("ue1", "1", "1", ADDR["pc1"]),
                           ("ue2", "2", "2", ADDR["pc2"])):
        if field(state[w], "dn") != dn or field(state[w], "sst") != sst or \
           field(state[w], "ip") != ip:
            failed("%s in dn%s of sst %s at %s wanted: %s"
                   % (w, dn, sst, ip, state[w]))
    if field(state["ue2"], "qos") != "5qi1":
        failed("ue2 without its flow of 5qi 1: %s" % state["ue2"])
    hold()

    step("act 2: each laptop reaches the server of its slice")
    loss1, rtt1 = pings("pc1", "srv1")
    loss2, rtt2 = pings("pc2", "srv2")
    story("      pc1 to srv1 through the UPF of internet: median %s ms"
          % median(rtt1))
    story("      pc2 to srv2 through the UPF of urllc: median %s ms"
          % median(rtt2))
    story()
    story("    One cell, one air, and two networks behind it: each UPF")
    story("    routes its own pool to its own lan.")
    if loss1 or loss2:
        failed("pc1 to srv1 %s%% lost, pc2 to srv2 %s%% lost"
               % (loss1, loss2))
    hold()

    step("act 3: the PDU session of each phone, read on the air")
    run(f"cloonix cli {NET} cnf nr1 sniff=on")
    def again():
        for w in ("ue1", "ue2"):
            run(f"cloonix cli {NET} cnf nr1 {w} power=off")
            time.sleep(1)
            run(f"cloonix cli {NET} cnf nr1 {w} power=on")
            time.sleep(2)
    got = [s for s in (session_of(r) for r in air_records("nr1", again, 1))
           if s]
    story()
    for s in got:
        story("      the accept of ue%d: SST %s SD %s, DNN %s, QoS flows %s"
              % (s["ue"], s["sst"], s["sd"] or "none", s["dnn"],
                 ", ".join("QFI %d 5QI %s" % f for f in s["flows"])))
    story()
    story("    Each accept names the slice of its session and its data")
    story("    network; ue2 gets two flows, the default one, 5QI 9, and the")
    story("    flow of its UDP, QFI 2, 5QI 1: the QFI rides each packet, in")
    story("    the SDAP header on the air and in GTP-U to the UPF.")
    want = {1: (1, None, "internet", [(1, 9)]),
            2: (2, "000001", "urllc", [(1, 9), (2, 1)])}
    seen = dict((s["ue"], (s["sst"], s["sd"], s["dnn"], s["flows"]))
                for s in got)
    if seen != want:
        failed("the accepts of the two phones: %s, %s wanted"
               % (seen, want))
    attached("nr1", ("ue1", "ue2"))

    story(f"""
The nr is left in place, its air captured. Things to try:

  the accepts in the webshark of nr1, double-click on it, filter:
nas-5gs.mm.sst == 2

  a phone asking for a slice no data network serves, refused at its
  registration, the reason in the syslog:
cloonix cli {NET} cnf nr1 ue1 sst=3 power=off
cloonix cli {NET} cnf nr1 ue1 power=on
""")

if __name__ == "__main__":
    guarded(main, ["srv1", "srv2", "pc1", "pc2", "nr1"])

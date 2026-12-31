#!/usr/bin/env python3
r"""registration - the IMSI of an lte read on the air, the SUPI of 5G hidden

    ./registration.py [net]        the net defaults to nemo

An lte of one cell and one UE beside an nr of one cell and one UE, the
same subscription in both, 001010000000001; behind the UE of the nr a
laptop, a server on its data network::

     [ lte lte1 ]                srv 172.17.0.2 --- lan_dn --- D1 [ nr nr1 ] U1 --- lan_ue1 --- pc1 172.16.0.2
     ue1 001010000000001                                    ue1 001010000000001

A phone tells the network who it is in its first message. The attach
request of LTE carries its IMSI in clear: whoever listens to the air reads
it. The registration request of 5G carries a SUCI instead, the
subscription concealed by the public key of the home network, opened by
its UDM only. The capture of each item shows the bytes:

  ACT 1  ue1 of the lte switched off and on under the capture: its attach
         request, the IMSI 001010000000001 read on the air.
  ACT 2  ue1 of the nr, the profile A of TS 33.501: two registrations, two
         SUCIs, the MSIN ciphered by X25519 and AES, a new key each time;
         registered, its PDU session up, pc1 reaches srv.
  ACT 3  suci=null, the null scheme of the test networks: the MSIN in
         clear in the SUCI, 0000000001.
  ACT 4  suci=b, the profile B: a key of the curve P-256 of NIST, 33 bytes
         compressed; back to the profile A.

Image: trixie
Size:  2 containers, 2 lans, 1 lte, 1 nr

THE PACKET TO CATCH
-------------------
  The registration request in the InitialUEMessage of the cell to the AMF,
  its SUCI: in the webshark of nr1, filter

    nas-5gs.mm.message_type == 0x41

  and the attach request of the lte, its IMSI, in the webshark of lte1:

    nas-eps.nas_msg_emm_type == 0x41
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
    NET, erase_net, failed, guarded, hold, median, need_image, pings, run,
    step, story, wait_answer)
from ltelib import air_records, attached

HISTORY = """\
Before 5G a phone answered the first question of the network, who are you,
with the identity of its SIM in clear. The IMSI catchers, false base stations,
have asked it of every phone around since the 1990s. 5G closed that door in
2018: the identity is ciphered with the public key of the home network,
another way each time.

Today: a phone of a standalone 5G sends its SUCI, and only its home network
opens it; the clear form stays for tests and emergency calls.
"""

ADDR = {"srv": "172.17.0.2", "pc1": "172.16.0.2"}
SUPI = "001010000000001"


def digits(b):
    """The digits of bytes of BCD, the low half first, F the end."""
    out = ""
    for x in b:
        for d in (x & 0x0f, x >> 4):
            if d == 0x0f:
                return out
            out += str(d)
    return out


def plmn_of(b):
    """The mcc and the mnc of a plmn of 3 bytes, TS 24.008 10.5.1.3: the
    digits of the mcc, then those of the mnc, its third F when it has two."""
    mnc = "%d%d" % (b[2] & 0x0f, b[2] >> 4)
    if b[1] >> 4 != 0x0f:
        mnc += str(b[1] >> 4)
    return "%d%d%d" % (b[0] & 0x0f, b[0] >> 4, b[1] & 0x0f) + mnc


def nas_of(rec, magic):
    """The plain NAS of an InitialUEMessage of a capture record, None for
    another record: the header of 32 bytes, the message after 16 bytes of
    its own, a security header of 6 bytes in EPS, of 7 in 5GS, skipped."""
    if len(rec) < 52 or rec[0] != magic or rec[2] != 5 or rec[32] != 1:
        return None
    nas = rec[48:]
    if magic == 0x4C and nas[0] >> 4 in (1, 2):
        nas = nas[6:]
    if magic == 0x4E and nas[1] & 0x0f:
        nas = nas[7:]
    return nas


def imsi_of(records):
    """The IMSI of the first attach request: 07 41, the attach type, the
    length of the identity, its first digit and type 1, the BCD of the
    rest."""
    for rec in records:
        nas = nas_of(rec, 0x4C)
        if nas and nas[:2] == b"\x07\x41" and (nas[4] & 7) == 1:
            ident = nas[4:4 + nas[3]]
            return str(ident[0] >> 4) + digits(ident[1:])
    return None


def sucis_of(records):
    """The SUCIs of the registration requests: 7e 00 41, the type, the
    length of the identity; then 01, the plmn of 3 bytes, the routing
    indicator of 2, the scheme, the key of the home network, its output."""
    out = []
    for rec in records:
        nas = nas_of(rec, 0x4E)
        if not nas or nas[:3] != b"\x7e\x00\x41" or (nas[6] & 7) != 1:
            continue
        ident = nas[6:6 + ((nas[4] << 8) | nas[5])]
        out.append({"plmn": plmn_of(ident[1:4]), "scheme": ident[6],
                    "key": ident[7], "out": ident[8:]})
    return out


def registered_again(n):
    """ue1 of nr1 switched off and on n times under the capture of the air
    of nr1: the SUCIs of its registration requests."""
    def cycles():
        for _ in range(n):
            run(f"cloonix cli {NET} cnf nr1 ue1 power=off")
            time.sleep(1)
            run(f"cloonix cli {NET} cnf nr1 ue1 power=on")
            time.sleep(2)
    got = sucis_of(air_records("nr1", cycles, 1))
    if len(got) < n:
        sys.exit("%d registration requests of a suci captured, %d wanted"
                 % (len(got), n))
    return got[-n:]


def main():
    step("checking the net and the image")
    need_image("trixie")
    story(HISTORY)
    story("""
     [ lte1 ]       srv --- lan_dn --- [ nr1 ] --- lan_ue1 --- pc1

    The same subscription in an lte and in an nr, and what each shows
    of it on the air.
""")

    step("erasing the net, then placing the items")
    erase_net()
    run(f"""
cloonix cli {NET} cnf lte1 x=-360 y=0
cloonix cli {NET} cnf srv x=-200 y=0
cloonix cli {NET} cnf lan_dn x=-100 y=0
cloonix cli {NET} cnf nr1 x=0 y=0
cloonix cli {NET} cnf lan_ue1 x=100 y=0
cloonix cli {NET} cnf pc1 x=200 y=0
cloonix cli {NET} cnf srv eth0 angle=90
cloonix cli {NET} cnf nr1 dn1 angle=270
cloonix cli {NET} cnf nr1 ue1 angle=90
cloonix cli {NET} cnf pc1 eth0 angle=270
""")

    step("an lte, an nr, two containers, their lans")
    run(f"""
cloonix cli {NET} add cnt srv eth=1 trixie
cloonix cli {NET} add cnt pc1 eth=1 trixie
cloonix cli {NET} plug srv eth0 lan_dn
cloonix cli {NET} plug pc1 eth0 lan_ue1
""")
    wait_answer("srv")
    wait_answer("pc1")
    run(f"""
cloonix cli {NET} ssh srv "ip addr add 172.17.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip addr add 172.16.0.2/24 dev eth0 && ip link set dev eth0 up"
cloonix cli {NET} ssh pc1 "ip route add default via 172.16.0.1"
cloonix cli {NET} add lte lte1 enbs=1 pdns=1 ues=1
cloonix cli {NET} add nr nr1 gnbs=1 dns=1 ues=1
cloonix cli {NET} plug nr1 dn1 lan_dn
cloonix cli {NET} plug nr1 ue1 lan_ue1
""")
    attached("lte1", ("ue1",))
    attached("nr1", ("ue1",))

    step("act 1: the lte, ue1 attaches again, its IMSI on the air")
    run(f"cloonix cli {NET} cnf lte1 sniff=on")
    def cycle_lte():
        run(f"cloonix cli {NET} cnf lte1 ue1 power=off")
        time.sleep(1)
        run(f"cloonix cli {NET} cnf lte1 ue1 power=on")
        time.sleep(2)
    imsi = imsi_of(air_records("lte1", cycle_lte, 1))
    run(f"cloonix cli {NET} cnf lte1 sniff=off")
    story()
    story("      the attach request of ue1, its EPS mobile identity:")
    story("      IMSI %s" % imsi)
    story()
    story("    The IMSI of the SIM, in clear: 001 the country, 01 the")
    story("    network, 0000000001 the subscriber. Whoever listens to the")
    story("    air of the cell reads who the phone is.")
    if imsi != SUPI:
        failed("the IMSI of the attach request of lte1: %s, %s wanted"
               % (imsi, SUPI))

    step("act 2: the nr, profile A, two registrations, two SUCIs")
    run(f"cloonix cli {NET} cnf nr1 sniff=on")
    got = registered_again(2)
    story()
    for s in got:
        story("      SUCI of %s, scheme %d, key %d of the home network:"
              % (s["plmn"], s["scheme"], s["key"]))
        story("        ephemeral public key %s" % s["out"][:32].hex())
        story("        MSIN ciphered        %s" % s["out"][32:-8].hex())
        story("        MAC tag              %s" % s["out"][-8:].hex())
    if any(s["scheme"] != 1 or len(s["out"]) != 32 + 5 + 8 for s in got):
        failed("two SUCIs of the profile A wanted: %s" % got)
    else:
        story()
        story("    The country and the network in clear, for the cell to find")
        story("    the home network; the subscriber ciphered: a key of X25519")
        story("    drawn by the phone for this message alone, its secret shared")
        story("    with the key of the home network, AES-128 on the MSIN, an")
        story("    HMAC-SHA-256 over it. A new key at each registration: two")
        story("    SUCIs of one phone are not even alike.")
    if len(got) == 2 and got[0]["out"] == got[1]["out"]:
        failed("two registrations gave the same SUCI")
    attached("nr1", ("ue1",))
    loss, rtts = pings("pc1", "srv")
    story("    The UDM opened the SUCI with its private key: the SUPI")
    story("    001010000000001, its subscription; registered, its PDU")
    story("    session up, pc1 reaches srv: median %s ms." % median(rtts))
    if loss:
        failed("pc1 to srv after the registration: %s%% loss" % loss)
    hold()

    step("act 3: suci=null, the SUPI in clear again")
    run(f"cloonix cli {NET} cnf nr1 ue1 suci=null")
    got = registered_again(1)
    story()
    story("      SUCI of %s, scheme %d: MSIN %s"
          % (got[0]["plmn"], got[0]["scheme"], digits(got[0]["out"])))
    story()
    story("    The null scheme: the MSIN as it is, BCD in a SUCI. The test")
    story("    networks use it, and every phone for an emergency call.")
    if got[0]["scheme"] != 0 or got[0]["plmn"] + digits(got[0]["out"]) != \
       SUPI:
        failed("the null scheme, %s wanted: %s" % (SUPI, got))

    step("act 4: suci=b, the profile B on P-256")
    run(f"cloonix cli {NET} cnf nr1 ue1 suci=b")
    got = registered_again(1)
    story()
    story("      SUCI of %s, scheme %d:" % (got[0]["plmn"], got[0]["scheme"]))
    story("        ephemeral public key %s" % got[0]["out"][:33].hex())
    story("        MSIN ciphered        %s" % got[0]["out"][33:-8].hex())
    story()
    story("    The profile B: a point of the curve P-256 of NIST, 33 bytes,")
    story("    its first 02 or 03 the half of the curve; the cipher after")
    story("    is the one of the profile A.")
    if got[0]["scheme"] != 2 or len(got[0]["out"]) != 33 + 5 + 8 or \
       got[0]["out"][0] not in (2, 3):
        failed("a SUCI of the profile B wanted: %s" % got)
    run(f"cloonix cli {NET} cnf nr1 ue1 suci=a")
    attached("nr1", ("ue1",))

    story(f"""
The lte and the nr are left in place, the air of nr1 captured. Things to
try:

  the registrations in the webshark of nr1, double-click on it, filter:
nas-5gs.mm.message_type == 0x41

  the subscription of ue1, its scheme:
cloonix cli {NET} cnf nr1 show
""")

if __name__ == "__main__":
    guarded(main, ["srv", "pc1", "lte1", "nr1"])

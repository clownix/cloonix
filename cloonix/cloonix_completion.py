# cloonix_completion.py -- the words cloonix accepts, and who may ask for
# them.
import sys
import time
# glob, shlex, threading: where they serve, a tab waits for this file

# the client module, handed over by the loader; it holds the verbs
CL = None

COMPLETE_DUMP = {
    "config":   "dump config",
    "topo":     "the topo in three lines per object",
    "json":     "the whole topo as json, every field of it",
    "drawing":  "the topo drawn",
    "commands": "the commands that would rebuild the net",
    "lab":    "[<file>]: the net as a lab.yml, for apply",
    "last":   "those of the net before its last del all or stop",
    "pid":    "the pid of every process",
    "images": "what bulk holds, cnt directories and qcow2, with owners",
    "map":    "the machines on the map, their places and motion, the airs",
    "ip":     "<nat> <guest>: the address the nat gave the guest",
    "namespaces": "every namespace of the net, and how to enter each",
    "reach":  "which guest answers a ping from which, one table",
    "lans":   "[<lan>]: the ports of every lan, their state, the macs behind",
}

COMPLETE_TRACE = {
    "kvm": "the command line of every kvm created from now on",
    "json_cli": "every json message in and out of the server, from now on",
    "box": "the command line of every container created from now on",
    "nspace": "the namespaces every container gets and gives up",
    "c2c": "the steps of every c2c: peering, udp, lan, silences, end",
    "snf": "the steps of every capture process",
    "lan": "every plug and unplug, every lan made and gone",
}

COMPLETE_TRACE_PROBE = {
    "probe": "where the pipe into a guest breaks: tcp, hmac, leg, agent, "
             "far end",
}

COMPLETE_SNIFF = {"sniff=on": "capturable", "sniff=off": "not capturable"}
COMPLETE_ANGLE = {"angle=90": "its place around the item, 0 top, 90 right"}
COMPLETE_LINK = {"link=down": "cut its cable: no carrier, nothing crosses",
                 "link=up": "mend its cable"}
COMPLETE_ADDR = {"ip=10.0.0.1/24": "its address and mask, set in the guest, or "
                                   "off",
                 "ip=dhcp": "what a nat or a dhcp server of its lan gives",
                 "gw=10.0.0.254": "the default route of the guest, or off"}
COMPLETE_PLACE = {"x=300": "then y=, the item on the canvas, pinned there",
                  "note=gateway": "a comment shown on the canvas, quoted for "
                                  "spaces, note= removes it"}

COMPLETE_MAP = {"map": "its place on the map of the net, then x= y= "
                       "alt= climb= speed= heading= power= gps= follow= "
                       "ais= adsb= path=, or off"}
# after map
COMPLETE_MAP_KEYS = {
    "x=40": "metres toward the east, then y=",
    "y=0": "metres toward the north",
    "alt=3000": "metres above the ground, 0 to 15000",
    "climb=10": "m/s up, negative down, -100 to 100, from the alt= at that "
                "moment",
    "speed=5": "km/h, 0 to 1000",
    "heading=90": "degrees, 0 toward x, 90 toward y",
    "power=20": "dBm of its radios, 0 to 30",
    "path=walk.txt": "a file of <seconds> <x> <y> lines, loop at the end, or "
                     "the track of a .gpx",
    "gps=on": "its place to its programs every second, nmea on udp "
              "127.0.0.1:10110",
    "follow=on": "its place from its programs, nmea on udp "
                 "127.0.0.1:10111",
    "ais=227006760": "a ship, its mmsi: its place to the machines with a "
                     "gps within 40 km",
    "adsb=4840d6": "an aircraft, its icao address: its squitters to the "
                   "machines of adsb=rx in its radio horizon",
    "adsb=rx": "a receiver of 1090 MHz: the squitters raw on tcp "
               "127.0.0.1:30001",
    "off": "off the map: heard by all its air, as on a lan"}

# after cnf map
COMPLETE_MAP_ORIGIN = {
    "lat=51.4779": "degrees north of x=0 y=0, south below 0",
    "lon=0": "degrees east of x=0 y=0, west below 0"}

# cnf <name>, what comes next, by the kind of the name: an interface, a
# direction or a key; no two kinds share a key, an lte and an nr apart,
# one helper.
COMPLETE_CNF = {
    "kvm":  dict({"eth0": "an interface, then sniff=, angle= or link=",
                  "bt=bt1": "its controller on a Bluetooth air, or off"},
                 **COMPLETE_MAP),
    "cnt":  dict({"eth0": "an interface, then sniff=, angle= or link=",
                  "cpu=50": "percent of one core, 0 for no cap",
                  "ram=200": "megabytes, 0 for no cap"}, **COMPLETE_MAP),
    "tap":  dict(COMPLETE_SNIFF, **COMPLETE_ANGLE),
    "phy":  dict(COMPLETE_SNIFF, **COMPLETE_ANGLE),
    "nat":  dict(COMPLETE_SNIFF, **dict(COMPLETE_ANGLE, **{
             "publish=8080:80": "[address:]hostport:guestport[/udp], or "
                                "none"})),
    "c2c":  dict(COMPLETE_SNIFF, **dict(COMPLETE_ANGLE, **{
             "mac_mangle=": "rewrite the source mac of what crosses"})),
    "a2b":  {"A": "side A, then sniff=on|off",
             "B": "side B, then sniff=on|off",
             "A2B": "the a to b direction, then its settings",
             "B2A": "the b to a direction, then its settings",
             "delay=50": "milliseconds added, both ways",
             "loss=100": "packets dropped in 1/10000, both ways",
             "rate=1000": "kilobytes per second, both ways"},
    "sat":  {"gw1": "gateway 1, then a setting of it, or sniff=",
             "st1": "terminal 1, then a setting of it, or sniff=",
             "show": "the state of its gateways and terminals, or show events",
             "sniff=on": "capture its satellite, the frames of the sky",
             "topology=mesh": "star: two terminals through the gateway; mesh: "
                              "straight",
             "fwd_ms=10": "the forward frame tick, ms",
             "rtn_ms=26.5": "the return superframe, ms",
             "sync=1000": "the SAC period, ms: c/n and capacity requests",
             "fwd_margin=0": "dB taken off the c/n before a modcod is chosen",
             "rtn_margin=0": "dB taken off the c/n before a waveform is chosen",
             "isl_delay=10": "ms of the link between two satellites, or a file",
             "rle_crc=on": "RLE ALPDU protected by a CRC-32, off: by a sequence",
             "modcods=default": "a file of <id> <efficiency> <threshold> lines",
             "waveforms=default": "a file of <id> <efficiency> <threshold> "
                                  "lines",
             "delay=125": "ms ground to satellite, every station, or a file",
             "fade_down=3": "dB, onoff:<on>:<off>:<dB>, tri:<period>:<dB>, "
                            "or a file, every station"},
    "bt":   {"show": "its kvm, their controllers and their links",
             "sniff=on": "capture its air, every pdu of BLE",
             "env=indoor": "indoor, open or free: the path loss of its air"},
    "lte":  {"enb1": "cell 1, then a setting of it",
             "pdn1": "pdn 1, then a setting of it, or sniff=",
             "ue1": "ue 1, then a setting of it, or sniff=",
             "show": "the state of its cells, pdns and ues, or show events",
             "sniff=on": "capture its air and its core",
             "sched=pf": "pf proportional fair, or rr round robin",
             "pf=1": "the exponent of the proportional fairness, 0 to 2",
             "seed=1": "the seed of the random draws of the radio",
             "pathloss=urban": "urban rural free, uma rma umi of TR 38.901",
             "shadow=0": "dB of the log normal shadowing, 0 none",
             "s1_ms=2": "ms of the s1 and x2 between the cells and the core",
             "inactivity=30000": "ms with no data before a ue goes idle, 0 "
                                 "never",
             "cipher=eea2": "eea0 none, eea1 snow 3g, eea2 aes, eea3 zuc: "
                            "the ciphering of nas, rrc and user plane",
             "ho=on": "handover on event a3, or off",
             "a3=3": "dB a neighbour is better by for event a3",
             "hyst=0": "dB of hysteresis added to a3, 0 to 15",
             "ttt=480": "ms of the time to trigger of event a3",
             "mcc=001": "the mobile country code of the network, 3 digits",
             "mnc=01": "the mobile network code, 2 digits",
             "tac=7": "the tracking area code of the cells, 0 to 65535",
             "endc=on": "EN-DC of its en-gnbs, on or off: their ues add a "
                        "secondary cell group of the nr",
             "b1=-110": "dBm of rsrp of an en-gnb, the threshold of event "
                        "B1"},
    "nr":   {"gnb1": "cell 1, then a setting of it",
             "dn1": "data network 1, then a setting of it, or sniff=",
             "ue1": "ue 1, then a setting of it, or sniff=",
             "show": "the state of its cells, dns and ues, or show events",
             "sniff=on": "capture its air and its core",
             "scs=30": "kHz of the subcarriers of every cell, 15 or 30 in "
                       "FR1, 60 or 120 in FR2 on n258",
             "ng_ms=2": "ms of the ng, n3 and xn between the cells and the "
                        "core",
             "inactive=0": "ms with no data before RRC_INACTIVE, 0 never",
             "cipher=nea2": "nea0 none, nea1 snow 3g, nea2 aes, nea3 zuc: "
                            "the ciphering of nas, rrc and user plane"},
    "lan":  {"stp=on": "a spanning tree on the lan: no loop through it",
             "stp=off": "none, every port forwards"},
    "air":  dict(COMPLETE_SNIFF, **{
             "env=open": "indoor, open or free: how fast the signal falls",
             "fading=4": "dB of a random fading on each frame, 0 none",
             "show": "its radios, their places, what each hears of the "
                     "others"}),
}

# the keys an nr shares with an lte
COMPLETE_CNF["nr"].update((k, d) for k, d in COMPLETE_CNF["lte"].items()
                          if k.split("=")[0] in (
                              "sched", "pf", "seed", "pathloss", "shadow",
                              "inactivity", "ho", "a3", "hyst", "ttt", "mcc",
                              "mnc", "tac"))

# after enb<k>, pdn<k>, ue<k> of an lte
COMPLETE_LTE_ENB = {
    "power=off": "off: the cell stops, its ues go to another",
    "x=500": "metres, then y=: where the cell is",
    "bw=10": "MHz: 1.4 3 5 10 15 20",
    "tx=46": "dBm of the cell",
    "gain=15": "dBi of the antenna of the cell, 0 to 30",
    "az=120": "degrees the antenna points to, 0 toward x, or off",
    "tilt=8": "degrees the antenna points down, 0 to 30, or off",
    "earfcn=3350": "the downlink channel: band 1 3 7 8 20 28, 40 of TDD",
    "tdd=2": "the configuration 0 to 6 of a cell of band 40",
    "tm=1": "1 one antenna, 2 diversity, 3 two layers",
    "cfi=auto": "auto, or 1 to 3 control symbols",
    "load=50": "percent of its prbs used by other users",
}
COMPLETE_LTE_PDN = {
    "ip=172.17.0.1/24": "the address of the gateway on its lan",
    "gw=172.17.0.254": "the router of its lan, none by default",
    "nat=on": "on: its ues behind its address; off: routed",
    "apn=internet": "the name the ues ask for",
    "pool=172.16.0.0/24": "the addresses of its ues",
    "dns=8.8.8.8": "the dns its ues are given",
    "bearer=1:udp:10000-20000": "a dedicated bearer of its ues: qci, "
                                "protocol, ports, or off",
    "ipv6=on": "on: its ues of ipv4v6, a /64 each; off: ipv4 only",
    "gw6=fd17::fe": "the ipv6 router of its lan, none by default",
}
COMPLETE_LTE_UE = {
    "power=off": "off: detach; on: attach again",
    "x=200": "metres, then y=: where the ue is",
    "speed=50": "km/h, along heading=",
    "heading=90": "degrees, 0 to x, 90 to y",
    "path=": "a file of <seconds> <x> <y> lines, loop a line alone",
    "at=": "a cnt or a kvm of the map it goes with, or off",
    "loss=10": "dB taken off all its links",
    "indoor=low": "in a building, low or high loss walls, or off",
    "fading=eva70": "off, epa5, eva70 or etu300",
    "rlf=10000:2000": "ms with the link, ms without, again, or off",
    "apn=2": "the pdn it attaches to",
    "ip=172.16.0.11": "an address of its own, or dynamic",
    "imsi=001010000000001": "15 digits",
    "k=00112233445566778899aabbccddeeff": "the key of its subscription in "
                                          "the hss, 32 hex digits",
    "opc=63bfa50ee6523365ff14c1f45f88737d": "the opc of its subscription, "
                                            "32 hex digits",
    "usim_k=": "a key of its usim other than the network's, or same",
}

# after gnb<k>, dn<k>, ue<k> of an nr: theirs, then those of an lte they
# share
COMPLETE_NR_GNB = dict({
    "band=n7": "n1, n3, n7 or n28 of FDD, n78 of TDD, n258 of FR2",
    "tdd=DDDSU": "its D, S and U slots on n78 and n258, a period of 0.5 "
                 "to 10 ms",
    "bw=20": "MHz: at 15 kHz 5 to 25, at 30 kHz 10 to 50, at 120 kHz 50 "
             "to 200",
    "beams=8": "its ssb beams: 1, 4 below 3 GHz, 8 on n78, 64 on n258",
    "coreset=auto": "auto, or 1 to 3 symbols of control"},
    **dict((k, d) for k, d in COMPLETE_LTE_ENB.items()
           if k.split("=")[0] not in ("bw", "earfcn", "tm", "cfi")))
COMPLETE_NR_DN = dict({
    "dnn=internet": "the name the ues ask for",
    "sst=1": "its slice: 1 eMBB, 2 URLLC, 3 MIoT, 4 V2X",
    "sd=000001": "the differentiator of its slice, 6 hex digits, or none",
    "qos=1:udp:10000-20000": "a second flow of its sessions: 5qi, "
                             "protocol, ports, or off"},
    **dict((k, d) for k, d in COMPLETE_LTE_PDN.items()
           if k.split("=")[0] not in ("apn", "bearer")))
COMPLETE_NR_UE = dict({
    "suci=a": "null, a or b: how its supi is hidden in its registration",
    "sst=1": "the slice it asks",
    "supi=001010000000001": "15 digits, the imsi of its subscription",
    "dn=2": "the data network of its session"},
    **dict((k, d) for k, d in COMPLETE_LTE_UE.items()
           if k.split("=")[0] not in ("imsi", "apn")))

def parts_with(keys):
    """The word that comes before all these keys: the map of a machine, a part
    of an lte or of an nr."""
    return [part for part, table in (
        ("map", COMPLETE_MAP_KEYS),
        ("enb1", COMPLETE_LTE_ENB), ("pdn1", COMPLETE_LTE_PDN),
        ("ue1", {**COMPLETE_LTE_UE, **COMPLETE_NR_UE}),
        ("gnb1", COMPLETE_NR_GNB), ("dn1", COMPLETE_NR_DN))
        if set(keys) <= {k.split("=")[0] for k in table}]


# after gw<k> of a sat, after st<k>
COMPLETE_SAT_NODE = {
    "up=20": "clear sky c/n of its uplink, dB",
    "down=20": "clear sky c/n of its downlink, dB",
    "fade_up=3": "dB, onoff:<on_ms>:<off_ms>:<dB>, tri:<period_ms>:<dB>, "
                 "or a file of <seconds> <dB> lines",
    "fade_down=3": "the same, for its downlink",
    "delay=125": "ms to the satellite, or a file of <seconds> <ms> lines",
    "min_cn=acm": "acm, or a constant c/n in dB: no modcod follows the fade",
    "pcp_map=be,be,af,af,af,ef,sig,nm": "the class of each pcp 0..7",
    "default_pcp=0": "the pcp of a frame with no tag",
    "dscp=on": "a frame with no tag classed by its ip dscp",
    "fifo=1000,3000,1000,2000,6000": "frames in its nm,ef,sig,af,be fifos",
}
COMPLETE_SAT_GW = dict(COMPLETE_SAT_NODE, **{
    "fwd_mode=bbframe": "transparent, bbframe or ip: what the satellite "
                        "regenerates forward",
    "rtn_mode=bbframe": "transparent, bbframe or ip: the same, return",
    "fwd_bw=54000": "forward carrier, kHz",
    "fwd_ro=0.35": "forward roll-off",
    "rtn_bw=48000": "return band, kHz",
    "rtn_ro=0.2": "return roll-off",
    "burst=536": "return burst, 536 or 1616 symbols",
    "fca=0": "free capacity to each terminal, kb/s",
    "fwd_mc=1-28": "the modcods its forward carrier may use",
    "rtn_wf=3-22": "the waveforms its return may use",
    "vcm=4:30:ef": "off, or up to 4 <modcod>:<percent>:<class> carriers",
    "fwd_groups=100": "percent of the forward carrier per group, up to 4",
    "rtn_groups=100": "percent of the return band per group, up to 4",
    "dama_simu=off": "off, <n>:<cra>:<rbdc>:<vbdc>:<mean>:<amplitude> or a "
                     "trace file: terminals that are simulated",
    "aloha_bw=0": "kHz of the return band for Slotted Aloha",
    "aloha=crdsa": "crdsa or dsa",
    "aloha_simu=0": "packets of other terminals in each aloha frame",
    "sa_frame=3": "superframes in an aloha frame",
    "isl=on": "its gateway reached over the inter satellite link",
})
COMPLETE_SAT_ST = dict(COMPLETE_SAT_NODE, **{
    "spot=1": "the gateway it is in the beam of",
    "access=dama": "dama, aloha or scpc",
    "group=1": "its carrier group, 1 to 4",
    "power=off": "off: logged off, on: logs on again",
    "cra=3000": "constant rate assignment, kb/s",
    "rbdc=0": "most it asks as rate, kb/s",
    "vbdc=0": "most it asks as volume per SAC, kb",
    "rbdc_inject=0": "kb/s asked for it once, until its next SAC",
    "fifo_access=rbdc,rbdc,rbdc,rbdc,rbdc": "rbdc, vbdc, cra or aloha for "
                                            "its nm,ef,sig,af,be fifos",
    "msl=23": "minimum scheduling latency, superframes",
    "scpc_bw=2000": "its scpc carrier, kHz",
    "scpc_ms=5": "its scpc frame tick, ms",
    "replicas=2": "aloha copies of each packet, 1 to 3",
    "sa_max=3": "aloha packets in one frame at most",
    "sa_timeout=10": "aloha frames before a packet with no ack is sent again",
    "sa_retry=5": "aloha sendings again before a packet is dropped",
    "backoff=beb": "beb, eied or mimd",
    "cw_max=64": "the largest backoff window, aloha frames",
    "cw_mult=2": "the factor of the backoff window",
})

PARTS = {
    ("lte", "enb"): COMPLETE_LTE_ENB, ("lte", "gnb"): COMPLETE_NR_GNB,
    ("lte", "pdn"): COMPLETE_LTE_PDN, ("lte", "ue"): COMPLETE_LTE_UE,
    ("nr", "gnb"): COMPLETE_NR_GNB, ("nr", "dn"): COMPLETE_NR_DN,
    ("nr", "ue"): COMPLETE_NR_UE, ("sat", "gw"): COMPLETE_SAT_GW,
    ("sat", "st"): COMPLETE_SAT_ST}

COMPLETE_A2B_CMD = {
    "loss=100":         "packets dropped in 1/10000, 100 is 1%",
    "delay=50":         "milliseconds added",
    "rate=1000":        "kilobytes per second",
    "silentms=200":     "closed n ms, open n ms",
    "jitter=20":        "random extra delay 0 to n ms, order kept",
    "reorder=1":        "1: a packet due passes those of more jitter, 0 off",
    "burstms=500":      "losses in bursts of n ms on average",
    "framems=10":       "packets leave at the start of n ms frames",
    "damams=500":       "an idle direction waits n ms for its grant",
    "profile=geo.prof": "a file of times and settings played in a loop, or off",
    "qsize=":           "queue size (rate sets it by itself)",
    "bsize=":           "burst size (rate sets it by itself)",
    "replace_ipsrc":    "A.B.C.D with A.B.C.D",
    "replace_ipdst":    "A.B.C.D with A.B.C.D",
    "unreplace_ipsrc":  "stop replacing the source",
    "unreplace_ipdst":  "stop replacing the destination",
}

# The options each kind takes after its name.
COMPLETE_OPTS = {
    "kvm": {
        "ram=":            "memory in megabytes, or 2G",
        "cpu=":            "number of processors",
        "eth=":            "interfaces, born not sniffed: sniff=on sniffs one",
        "--persistent":    "the writes survive the shutdown",
        "--no_qemu_ga":    "the guest has no qemu-guest-agent",
        "added_cdrom=":  "add an iso, a read only disk of the guest",
        "added_disk=":   "add a second disk",
        "--no_reboot":     "a reboot of the guest ends it",
        "mac_addr=":     "eth<n>:<6 bytes>, instead of a random one",
        "wlan=":           "number of emulated wlan interfaces",
    },
    "cnt": {
        "eth=":           "interfaces, born not sniffed: sniff=on sniffs one",
        "--persistent":   "the writes survive the stop",
        "startup_env=": "VAR=value for the init",
        # Offered apart: the one value with a cost (a real init per cnt).
        "startup_env=CLOONIX_WITH_SYSTEMD=1":
                          "run a real init: ~5 inotify instances each, "
                          "128 per user by default, so two dozen at most",
        "vmount=":      "an extra mount inside the container",
        "wlan=":          "number of emulated wlan interfaces",
        "mac_addr=":    "eth<n>:<6 bytes>, instead of a random one",
    },
    "sat": {"gateways=1": "1 to 4, a spot each", "terminals=2": "1 to 28"},
    "lte": {"enbs=2": "1 to 8 cells",
            "gnbs=1": "0 to 7 en-gnbs of EN-DC, the 5G of an lte",
            "pdns=1": "1 to 4 pdns, a lan each",
            "ues=3": "1 to 28 ues, a lan each, 14 with en-gnbs"},
    "nr": {"gnbs=2": "1 to 8 cells",
           "dns=1": "1 to 4 data networks, a lan each",
           "ues=3": "1 to 28 ues, a lan each"},
}

COMPLETE_USAGE = [
    (["cli", "*", "plug"],
     "<name> [ethN|wlanN|A|B|gwN|stN|pdnN|dnN|ueN] <lan>    an air for a wlan; "
     "tap, nat, c2c, phy: no interface; in the place of the lan a second name "
     "and its interface: a cable between the two",
     ["cnt1", "eth0", "lan1"]),
    (["cli", "*", "unplug"],
     "<name> [ethN|wlanN|A|B|gwN|stN|pdnN|dnN|ueN] [lan]    the lan it is on "
     "when not given",
     ["cnt1", "eth0", "lan1"]),
    (["cli", "*", "add", "kvm"],
     "<name> [ram=N|NG] [cpu=N] [eth=N] [--persistent] "
     "[--no_qemu_ga] [--no_reboot] [added_cdrom=path] "
     "[added_disk=path] [mac_addr=ethN:xx:xx:xx:xx:xx:xx] [wlan=N] "
     "<rootfs>",
     ["kvm1", "ram=2000", "cpu=2", "eth=1", "trixie.qcow2"]),
    (["cli", "*", "add", "cnt"],
     "<name> [eth=N] [--persistent] "
     "[startup_env=VAR=val] [vmount=spec] [wlan=N] "
     "[mac_addr=ethN:xx:xx:xx:xx:xx:xx] <image>",
     ["cnt1", "eth=1", "trixie"]),
    (["cli", "*", "add", "tap"], "<name>", ["tap1"]),
    (["cli", "*", "add", "nat"],
     "<name> [publish=[address:]hostport:guestport[/tcp|/udp]]", ["nat1"]),
    (["cli", "*", "add", "a2b"], "<name>", ["a2b1"]),
    (["cli", "*", "add", "sat"],
     "<name> [gateways=1..4] [terminals=1..28]",
     ["sat1", "gateways=1", "terminals=2"]),
    (["cli", "*", "add", "lte"],
     "<name> [enbs=1..8] [gnbs=0..7] [pdns=1..4] [ues=1..28]",
     ["lte1", "enbs=2", "ues=3"]),
    (["cli", "*", "add", "nr"],
     "<name> [gnbs=1..8] [dns=1..4] [ues=1..28]",
     ["nr1", "gnbs=2", "ues=3"]),
    (["cli", "*", "add", "bt"], "<name>    then cnf <kvm> bt=<name>",
     ["bt1"]),
    (["cli", "*", "add", "c2c"], "<name> <distant_net>", ["c2c1", "fido"]),
    (["cli", "*", "add", "phy"],
     "<host_interface> [--macvlan]    absorbed by default; tab lists them",
     ["eth0", "--macvlan"]),
    (["cli", "*", "add"],
     "<kvm|cnt|tap|nat|a2b|sat|lte|nr|bt|c2c|phy> ...",
     []),
    (["cli", "*", "del"],      "<name> ...    or all", ["cnt1"]),
    (["cli", "*", "cnf"],
     "<name> [ethN|wlanN|A|B|A2B|B2A|gwN|stN|enbN|gnbN|pdnN|dnN|ueN] "
     "<key=value>    sniff= x= y= angle= note= link= publish= cpu= ram= "
     "stp= mac_mangle= env= fading= bt= tx= ip= gw= delay= loss= rate= "
     "silentms= "
     "jitter= qsize= bsize= burstms= framems= damams= reorder= profile=, the "
     "keys of a sat, an lte or an nr, map, show",
     ["cnt1", "eth0", "sniff=on"]),
    (["cli", "*", "dump", "ip"], "<nat> <guest>", ["nat1", "vm1"]),
    (["cli", "*", "dump", "commands"],
     "[--ip]    the addresses and the default routes of the guests too", []),
    (["cli", "*", "sniff"],
     "<name> [ethN|wlanN|A|B|gwN|stN|pdnN|dnN|ueN] [--dump|--bytes|"
     "--line|--count|--pcap] [filter]    or all [--pcap] [filter]",
     ["cnt1", "eth0", "--dump"]),
    (["cli", "*", "save"], "<name> <path>    of a kvm; <name> <image> of a "
     "container: a new image of bulk for add cnt", ["kvm1", "/tmp/sav"]),
    (["cli", "*", "rpc"],      "'<json>'    one json_interface.c message, verbatim",
     ['{"fctident":"list_pid_req","tid":0}']),
    (["cli", "*", "scp"],  "<guest>:<path> <local>   or the other way round",
     ["cnt1:/root/file", "."]),
    (["cli", "*", "ssh"],  "<guest> [command]    or all command",
     ["cnt1", "ip -br addr"]),
    (["cli", "*", "why"],  "<guest> [<guest>|<address>] [<port>] [--lines]    "
     "where a ping, or a connection to that port, stops, and why; <guest> "
     "alone: its state, its startup, its last warnings",
     ["pc1", "10.0.2.10"]),
    (["cli", "*", "files"],
     "<guest> [<guest>]   two panes, copy between",
     ["cnt1", "cnt2"]),
    (["cli", "*", "open"], "<guest> <port>    or <port here>:<port>",
     ["cnt1", "80"]),
    (["cli", "*", "outage"], "<guest> <address> [cut name ethN]    until "
     "ctrl-c with no cable to cut", ["pc", "10.0.4.2", "cut", "r1", "eth1"]),
    (["cli", "*", "wait"], "<guest> ...    or all", ["all"]),
    (["cli", "*", "apply"], "<file>|<lab>    the net made to be a lab.yml; --dry "
     "says it only, --only deletes the rest, --test plays its tests",
     ["lab.yml"]),
    (["cli", "*", "test"], "<file>    a lab.yml, or <guest> <command> "
     "[within <s>] [says <regex>] [never <regex>] [fails] a line",
     ["lab.txt"]),
    (["cli", "*", "demo"], "[<area>/<demo>.py]    none: the list",
     ["routing/frrmix.py"]),
    (["start"], "<net>", []),
    (["stop"], "<net>", []),
    (["try"], "[<net>]", []),
    (["report"], "[<net>]", []),
    (["learn"], "[<exercise>|list|answer|again]    none: what is next",
     ["list"]),
]

COMPLETE_USAGE += [(["cli", "*", "dump", w], "is the whole command", [])
                   for w in COMPLETE_DUMP
                   if w not in ("lans", "commands", "lab")]
COMPLETE_USAGE += [(["cli", "*", "trace", w],
                    "is the whole command, it waits until ctrl-c", [])
                   for w in COMPLETE_TRACE]
COMPLETE_USAGE += [(["cli", "*", "trace", "probe"],
                    "<guest>    where the pipe into it breaks", ["cnt1"])]
COMPLETE_USAGE += [
    (["cli", "*", "dump", "lans"], "[<lan>]", ["lan1"]),
    (["cli", "*", "dump", "lab"], "[<file>]    the files of the machines go "
     "beside it", ["lab.yml"])]
COMPLETE_USAGE += [
    (["cli", "*", "dump"],
     "<%s>" % "|".join(COMPLETE_DUMP), ["topo"]),
    (["cli", "*", "trace"],
     "<%s>" % "|".join(list(COMPLETE_TRACE) + list(COMPLETE_TRACE_PROBE)),
     ["lan"]),
    (["list"], "[seconds]    every net asked at once, 5 s by default; "
               "0 asks nothing", ["5"]),
    (["check"], "is the whole command", []),
    (["get"], "[<image>...]    none: the list of the images; trixie for a cnt, "
              "trixie.qcow2 for a kvm; docker:nginx, of docker hub, takes "
              "name=<its name>, start=<script> or init=<script>",
     ["trixie"]),
]

def places(syntax):
    """The words of the places, not what is said after them, two spaces on."""
    return syntax.split("  ")[0].split()

def required_places(syntax):
    """The <...> tokens after the pattern, in order."""
    return [t for t in places(syntax) if "<" in t and t[0] != "["]

def places_required(syntax):
    """How many words the syntax still wants after its pattern."""
    return len(required_places(syntax))

def choices(token):
    """The words a <a|b|c> place takes, or [] where it takes anything."""
    return token.strip("<>").split("|") if "|" in token and \
        "<" not in token[1:] else []

def places_repeat(syntax):
    """True when optional words sit BETWEEN two required ones -- add kvm,
    add cnt, where any number of options come before the image. A word that is an option or a key=value fills no
    required place there."""
    toks = places(syntax)
    req = [i for i, t in enumerate(toks) if "<" in t and not t.startswith("[")]
    return bool(req) and any(t.startswith("[") for t in toks[req[0]:req[-1]])

def line_is_command(client, words):
    """True when the line can be run as it stands, no word missing or wrong."""
    global CL
    CL = client
    if len(words) > 2 and words[0] == "cli" and words[2] == "demo":
        return demo_is_named(words)
    # cnf is a command once a setting follows the name
    if len(words) > 2 and words[0] == "cli" and words[2] == "cnf":
        return len(words) > 4 and (words[4] == "show" or
                                   words[4:] == ["map", "off"] or any(
            "=" in w or w.startswith(("replace_", "unreplace_"))
            for w in words[4:]))
    entry = complete_entry(words)
    if entry is None:
        return False
    rest = words[len(entry[0]):]
    if places_repeat(entry[1]):
        rest = [w for w in rest if not w.startswith("-") and "=" not in w]
    if len(rest) < places_required(entry[1]):
        return False
    return all(word in choices(place)
               for place, word in zip(required_places(entry[1]), rest)
               if choices(place))

def trim_to_menu(client, words):
    """The line up to the first word its place does not take. A net or a guest
    is never one: the list of a server proves nothing."""
    global CL
    CL = client
    if words and words[0] not in CL.VERBS:
        return []
    if len(words) > 2 and words[0] == "cli" and words[2] not in CL.CLI_VERBS:
        return words[:2]
    if len(words) > 3 and words[0] == "cli" and words[2] == "demo":
        return words[:3] + demo_kept(words[3:])
    entry = complete_entry(words)
    if entry:
        rest = words[len(entry[0]):]
        for i, place in enumerate(required_places(entry[1])):
            if i < len(rest) and choices(place) and rest[i] not in choices(place):
                return words[:len(entry[0]) + i]
    return words

def complete_entry(words):
    """The COMPLETE_USAGE entry matching the words, or None."""
    for entry in COMPLETE_USAGE:
        pattern = entry[0]
        if len(words) < len(pattern):
            continue
        if all(w == "*" or w == g for w, g in zip(pattern, words)):
            return entry
    return None

def demo_usage(words):
    """The line above a demo choice: <area>, then <demo>, then no more."""
    demo, place = demo_helper(), "<demo>"
    if demo:
        target = demo.demo_target(words[3:])
        place = "is the whole command" if target and demo.demo_find(target) \
            else demo.demo_place(target)
    return "cloonix %s %s" % (" ".join(words), place)

def complete_usage(words):
    """The syntax of the command being typed, or ""."""
    if len(words) > 2 and words[0] == "cli" and words[2] == "demo":
        return demo_usage(words)
    entry = complete_entry(words)
    if not entry:
        return ""
    pattern = entry[0]
    return "cloonix %s %s" % (" ".join(words[:len(pattern)]), entry[1])

def complete_example(words):
    """One typical value for the place being typed, or "": by its position, or
    where options and a required word mix, the first not on the line."""
    if len(words) > 2 and words[0] == "cli" and words[2] == "demo":
        return ""
    entry = complete_entry(words)
    if not entry:
        return ""
    example = entry[2]
    typed = words[len(entry[0]):]
    if not places_repeat(entry[1]):
        pos = len(typed)
        return example[pos] if pos < len(example) else ""
    if not example:
        return ""
    if not typed:
        return example[0]
    if len([w for w in typed
            if not w.startswith("-") and "=" not in w]) >= places_required(
                entry[1]):
        return ""
    for ex in example[1:]:
        key = ex.split("=", 1)[0]
        if not any(w == ex or w.split("=", 1)[0] == key for w in typed[1:]):
            return ex
    return ""

GUEST_KINDS = ("kvm", "cnt")

def asked(net, nets, what, wait=1.0):
    """What a running net answers to dump <what>, {} for any failure."""
    door = None
    try:
        door = CL.Doorways(*CL.resolve(net, nets, None), 1.0)
        door.sock.settimeout(wait)
        return CL.answer_of(door, CL.DUMP_REQ[what], CL.EXPECT[what]) or {}
    except (Exception, SystemExit):
        return {}
    finally:
        if door:
            door.close()

def objects_of(net, nets):
    """Every object of a running net as {name: kind}."""
    return kinds_of(asked(net, nets, "commands").get("items") or [])

def kinds_of(lines):
    """Of dump commands; the airs a radio starts on are in no plug, its wlan=
    says they exist."""
    found = {}
    for line in lines:
        w = line.split()
        if len(w) < 6 or w[:2] != ["cloonix", "cli"]:
            continue
        if w[3] == "plug":
            found[w[-1]] = "air" if w[5].startswith("wlan") else "lan"
        elif w[3] == "add":
            found[w[5]] = w[4]
            if any(x.startswith("wlan=") for x in w[6:]):
                found[CL.CNTWIFI if w[4] == "cnt" else CL.KVMWIFI] = "air"
    return found

def host_phys(net, nets):
    """The physical interfaces of the server of a net, from its topo."""
    return sorted(asked(net, nets, "topo", 2.5).get("info_phy") or [])

def complete_guests(net, nets, kinds=GUEST_KINDS):
    """The names of a running net of the kinds wanted."""
    return sorted(n for n, kind in objects_of(net, nets).items()
                  if kind in kinds)

def lines_of(names):
    """The table of names with nothing to say of them."""
    return dict.fromkeys(names, "")

# what the nets have to answer, all asked at once
NET_PROBE_TIMEOUT = 0.7

NET_PROBE_FRESH = 10.0

_PROBE = {"nets": None, "answered": None, "threads": None, "t0": 0.0}

def probe_start(nets):
    """Every net asked now, with no wait, so the answers are in before the tab
    that needs them."""
    fresh = (_PROBE["answered"] is not None
             and _PROBE["nets"] is nets
             and time.monotonic() - _PROBE["t0"] < NET_PROBE_FRESH)
    if fresh:
        return
    import threading
    answered = {}

    def ask(name):
        try:
            if CL.probe_net(nets[name], NET_PROBE_TIMEOUT)[0]:
                answered[name] = True
        except Exception:
            pass

    threads = [threading.Thread(target=ask, args=(n,)) for n in nets]
    for t in threads:
        t.daemon = True
        t.start()
    _PROBE.update(nets=nets, answered=answered, threads=threads,
                  t0=time.monotonic())

def nets_running(nets):
    """The nets whose server answers."""
    probe_start(nets)
    left = NET_PROBE_TIMEOUT + 0.2 - (time.monotonic() - _PROBE["t0"])
    for t in _PROBE["threads"]:
        t.join(max(left, 0.0))
    # a late answer still comes in the other
    return dict(_PROBE["answered"])

def demo_helper():
    """cloonix_demo.py, or None when it is not beside the client."""
    return CL.load_sibling("cloonix_demo")

def demo_table(words):
    """What comes next in a demo name, one directory level at a time."""
    demo = demo_helper()
    target = demo.demo_target(words[3:]) if demo else ""
    return {} if not demo or target and demo.demo_find(target) else \
        demo.demo_level(target)

def demo_kept(rest):
    """The demo words as far as they lead to a demo or to some."""
    demo = demo_helper()
    if not demo:
        return list(rest)
    kept = []
    for word in rest:
        target = demo.demo_target(kept + [word])
        if not demo.demo_find(target) and not demo.demo_level(target):
            break
        kept.append(word)
    return kept

def demo_is_named(words):
    """True when the words after the net leave nothing to choose."""
    demo = demo_helper()
    if not demo or len(words) < 4:
        return False
    target = demo.demo_target(words[3:])
    return bool(demo.demo_find(target) or not demo.demo_level(target) and
                demo.demo_about(target))

def net_table(nets, verb=None):
    """The nets this verb can be given, with their address and web ports: for
    start those that do not answer, for the others those that do, all of them
    when none does."""
    show = nets
    if verb in ("start", "stop", "cli", "report"):
        answered = nets_running(nets)
        if verb == "start":
            show = dict((n, nets[n]) for n in nets if n not in answered)
        elif answered:
            show = dict((n, nets[n]) for n in answered)
    doors = dict((n, "%s:%s" % (show[n].get("cloonix_ip", "?"),
                                show[n].get("cloonix_port", "?")))
                 for n in show)
    pad = max([len(d) for d in doors.values()] or [0])
    return dict((name, ("%-*s  https %s" % (
        pad, doors[name], show[name].get("cloonix_web", "-"))).rstrip())
        for name in sorted(show))

def complete_table(words, nets):
    """The candidates for the word after those of the line, each with what it
    is, "" for nothing to say."""
    n = len(words)

    if n == 0:
        return dict(CL.VERBS)

    verb = words[0]
    if verb not in CL.VERBS:
        return {}
    if verb in ("list", "check", "get"):
        return {}

    if verb == "learn":
        lab = CL.load_sibling("cloonix_apply")
        return dict({"list": "each, done or not", "answer": "of the one in "
                     "hand", "again": "the one in hand made anew"}, **dict(
                         (name, "") for name in lab.labs()
                         if name.startswith("fix_"))) if n == 1 else {}

    if n == 1:
        return net_table(nets, verb)

    if verb != "cli":
        return {}

    net = words[1]
    if n == 2:
        return dict(CL.CLI_VERBS)
    return cli_table(words, net, nets)

def cli_table(words, net, nets):
    """The candidates after cli <net> <verb>, m the place from the verb on."""
    verb = words[2]
    if verb not in CL.CLI_VERBS:
        return {}
    m = len(words) - 2

    if verb == "demo":
        return demo_table(words)

    if verb in ("ssh", "scp", "files", "save", "why", "open", "outage"):
        if m != 1 and not (verb in ("files", "why") and m == 2):
            return {}
        return dict(lines_of(complete_guests(net, nets)), **{
            "all": "a command in every guest"} if verb == "ssh" else {})

    if verb in ("apply", "test"):
        import glob
        here = sorted(glob.glob("*.yml") + glob.glob("*/lab.yml"))
        lab = CL.load_sibling("cloonix_apply")
        here = [(f, "") for f in here] + [
            (n, "a lab that comes with cloonix") for n in lab.labs()]
        return dict([h for h in here if m == 1] +
                    [("--dry", "says the lines, does nothing"),
                     ("--only", "deletes what the file has not"),
                     ("--test", "then plays its tests"),
                     ("--image=", "of the machines it gives no image")] *
                    (verb == "apply" and m > 1))

    if verb == "wait":
        return dict([(g, "") for g in complete_guests(net, nets)
                     if g not in words[3:]] + [("all", "")] * (m == 1))

    if verb == "sniff":
        # anything with an interface, and the airs
        return lines_of(complete_guests(net, nets, [
            *CL.ADD_KINDS, "air"]) + ["all"]) if m == 1 else {}

    if verb in ("plug", "unplug"):
        if m == 1:
            return lines_of(complete_guests(net, nets, CL.ADD_KINDS))
        if m in (2, 4):
            lines = [l.split() for l in
                     asked(net, nets, "commands").get("items") or []]
            return dict((i, "on " + lan if lan else "free") for i, lan in
                        CL.cables_of(lines, words[-1]).items())
        if m == 3 and verb == "plug":
            return dict((g, "" if kind == "lan" else "a cable to this %s"
                         % kind) for g, kind in sorted(objects_of(
                             net, nets).items()) if kind != "air")
        return {}

    if verb == "dump":
        if m == 1:
            return dict(COMPLETE_DUMP)
        if words[3] == "ip" and m < 4:
            return lines_of(complete_guests(net, nets, *[("nat",)] * (m == 2)))
        return {}

    if verb == "trace":
        if m == 1:
            return dict(COMPLETE_TRACE, **COMPLETE_TRACE_PROBE)
        return lines_of(complete_guests(net, nets)) if m == 2 and \
            words[3] == "probe" else {}

    if verb == "del":
        out = dict(CL.DEL_KINDS) if m == 1 else {}
        # an air goes with its last radio, it is not deleted
        out.update((g, "") for g, kind in objects_of(net, nets).items()
                   if kind != "air" and g not in words[3:])
        return out

    if verb == "cnf":
        found = objects_of(net, nets)
        if m == 1:
            return dict([(g, found[g]) for g in sorted(found)] +
                        [("map", "the map itself, then lat= lon=")])
        kind = found.get(words[3])
        if m >= 2 and words[3] == "map" and not kind:
            return dict(COMPLETE_MAP_ORIGIN)
        if m == 2 and kind == "bt":
            return dict(dict(COMPLETE_CNF["bt"], **COMPLETE_PLACE),
                        **dict((g, "a kvm, then tx=") for g, k in
                               found.items() if k == "kvm"))
        if m == 2:
            return dict(COMPLETE_CNF.get(kind, {}), **COMPLETE_PLACE)
        if m == 3 and words[4].startswith("x="):
            return {"y=200": "the item on the canvas, pinned there"}
        if m == 3 and kind in ("sat", "lte", "nr") and words[4] == "show":
            return {"events": "the events of its dama, as dama_simu reads "
                    "them" if kind == "sat" else "its attaches or "
                    "registrations, sessions, handovers, paging, failures"}
        part = PARTS.get((kind, words[4].rstrip("0123456789")))
        if m == 3 and part and (CL.is_iface(words[4]) or "nb" in words[4]):
            return dict({} if "nb" in words[4] else COMPLETE_SNIFF, **part)
        # after an interface, its sniff or its angle; after a direction, its
        # setting
        # cnf bt1 kvm1: then tx=
        if m == 3 and kind == "bt" and found.get(words[4]) == "kvm":
            return {"tx=4": "dBm of its controller, -20 to 20"}
        if m == 3 and kind in ("cnt", "kvm") and CL.is_iface(words[4]):
            return dict(COMPLETE_SNIFF, **dict(
                COMPLETE_ANGLE, **dict(COMPLETE_ADDR, **(
                    COMPLETE_LINK if words[4].startswith("eth") else {}))))
        if m == 3 and CL.is_iface(words[4]):
            return dict(COMPLETE_SNIFF, **COMPLETE_ANGLE)
        if m == 3 and words[4] in CL.A2B_DIR:
            return dict(COMPLETE_A2B_CMD)
        if m >= 3 and kind == "a2b" and CL.a2b_ways("", words[4:]):
            have = [w.split("=")[0] for w in words[4:]]
            return dict((k, v) for k, v in COMPLETE_A2B_CMD.items()
                        if "=" in k and k.split("=")[0] not in have)
        if m >= 3 and kind in ("cnt", "kvm") and words[4] == "map":
            return dict(COMPLETE_MAP_KEYS)
        # cnf cnt1 cpu=50, then ram=
        if m == 3 and kind == "cnt" and words[4].startswith("cpu="):
            return {"ram=200": "megabytes, 0 for no cap"}
        return {}

    if verb != "add":
        return {}

    if m == 1:
        return dict(CL.ADD_KINDS)
    kind = words[3]
    if m == 2 and kind != "phy":
        return {}
    if kind == "c2c":
        if m != 3:
            return {}
        far = net_table(nets)
        return dict((x, far[x]) for x in far if x != net)
    if kind == "phy":
        if m == 2:
            return dict((p, "nic of the host") for p in host_phys(net, nets))
        return ({"--macvlan": "the host keeps the interface, absorbed "
                              "without"} if m == 3 else {})
    # the options, in any order, until an image closes the command
    if any(not w.startswith("-") and "=" not in w for w in words[5:]):
        return {}
    given = {w.split("=")[0] for w in words[5:]}
    return dict((o, d) for o, d in COMPLETE_OPTS.get(kind, {}).items()
                if o.split("=")[0] not in given)

def complete(words, nets):
    """The candidate words alone, which is all the shell hook can show."""
    return list(complete_table(words, nets))

HOOK = r"""# zsh is the default shell of macos and has neither complete nor compgen.
# zsh: bashcompinit needs compdef from compinit, run here if nothing ran it
# (-u no prompt, -C no dump rebuild). Dead code in bash.
if [ -n "${ZSH_VERSION}" ]; then
    if ! type compdef >/dev/null 2>&1; then
        autoload -U +X compinit 2>/dev/null && compinit -u -C 2>/dev/null
    fi
    autoload -U +X bashcompinit 2>/dev/null && bashcompinit 2>/dev/null
fi

_cloonix_complete()
{
    # $((...)) for zsh, which reads a bare name there as a history modifier
    local cur cmd candidates usage
    cur="${COMP_WORDS[COMP_CWORD]}"
    cmd="${COMP_WORDS[0]}"
    candidates=$("${cmd}" --complete \
                 "${COMP_WORDS[@]:1:$((COMP_CWORD-1))}" 2>/dev/null)
    COMPREPLY=( $(compgen -W "${candidates}" -- "${cur}") )
    # Nothing completable (a name, a number): show the syntax through COMPREPLY,
    # two entries with an empty one so no common prefix is typed in.
    if [ ${#COMPREPLY[@]} -eq 0 ]; then
        usage=$("${cmd}" --complete-usage \
                "${COMP_WORDS[@]:1:$((COMP_CWORD-1))}" 2>/dev/null)
        if [ -n "${usage}" ]; then
            COMPREPLY=( "${usage}" "" )
        fi
        # readline's ambiguous case: bash lists on the second tab (one with show-all-if-ambiguous).
    fi
    return 0
}
complete -F _cloonix_complete cloonix
"""

PROMPT = "cloonix "
# the beginning of the line, of a libedit, which cannot put it in what is typed
KEPT = [""]

def _libedit(rl):
    return "libedit" in (getattr(rl, "__doc__", "") or "") or \
        getattr(rl, "backend", "") == "editline"

def _readline():
    """The readline module, or None where python has none."""
    try:
        import readline
    except Exception:
        return None
    return readline

def _bind_tab(rl, nets):
    """Tab on our prompt answers out of the same tables the hook uses."""
    if _libedit(rl):
        rl.parse_and_bind("bind ^I rl_complete")
    else:
        rl.parse_and_bind("tab: complete")
    # Only whitespace splits a word, so eth=2 and guest:/path stay whole.
    rl.set_completer_delims(" \t\n")

    def answer(text, state):
        try:
            buf = KEPT[0] + rl.get_line_buffer()[:rl.get_endidx()]
            done = buf.split()
            if buf and not buf.endswith(" "):
                done = done[:-1]
            cands = [c for c in complete(done, nets) if c.startswith(text)]
            if not cands:
                example = complete_example(done)
                if example and example.startswith(text):
                    cands = [example]
            if len(cands) == 1 and cands[0][-1:] not in "=:/":
                cands = [cands[0] + " "]
            return cands[state] if state < len(cands) else None
        except Exception:
            return None

    rl.set_completer(answer)

    def show(substitution, matches, longest):
        try:
            buf = KEPT[0] + rl.get_line_buffer()
            done = buf.split()
            if buf and not buf.endswith(" "):
                done = done[:-1]
            table = complete_table(done, nets)
            sys.stdout.write("\n" + CL.two_columns(
                dict((m, table.get(m, "")) for m in matches))
                + _example(done, table) + "\n" + PROMPT + buf)
            sys.stdout.flush()
        except Exception:
            pass

    if hasattr(rl, "set_completion_display_matches_hook"):
        rl.set_completion_display_matches_hook(show)

def _example(words, table):
    """The example for the place being typed, "" when candidates say enough: not
    for add kvm and cnt, whose line ends with an image."""
    example = complete_example(words)
    if not example:
        return ""
    entry = complete_entry(words)
    if table and not (entry and places_repeat(entry[1])):
        return ""
    return ("\n" if table else "") + "  for example:  %s\n" % example

def _hint(words, nets):
    """The syntax of the place, then every word that fits it, else the verbs."""
    out = ""
    usage = complete_usage(words)
    if usage:
        out += usage + "\n"
    table = complete_table(words, nets)
    if not out and not table:
        table = dict(CL.VERBS)
    return out + CL.two_columns(table) + _example(words, table)

def _ask(rl, line, words, nets):
    """The line back, with whatever the person added to it."""
    start = (line + " ") if line else ""
    if rl and _libedit(rl):
        KEPT[0] = start
    elif rl:
        rl.set_startup_hook(lambda: rl.insert_text(start))
        try:
            return input(PROMPT)
        finally:
            rl.set_startup_hook()
    got = input(PROMPT + start).strip()
    if got:
        got = CL.unabbrev(got, complete(words, nets))
    return ("%s %s" % (line, got)) if got else line

def split(line):
    """The words of a line, quotes honoured, half-typed quotes tolerated."""
    import shlex
    try:
        return shlex.split(line)
    except ValueError:
        return line.split()

def guide(client, nets, words, hinted=False):
    """Ask until the line is a command, and give back its words, None when the
    person added nothing. hinted: the help of the first place is shown."""
    global CL
    CL = client
    probe_start(nets)
    rl = _readline()
    if rl:
        try:
            _bind_tab(rl, nets)
        except Exception:
            rl = None
    import shlex
    line = shlex.join(words)
    while True:
        # Expanded first so a short verb reads as on the command line.
        line = shlex.join(client.expand(split(line)))
        kept = trim_to_menu(client, split(line))
        gone = split(line)[len(kept):]
        if gone:
            sys.stdout.write("'%s' is not one of these, so the line stops "
                             "here:\n" % gone[0])
            hinted = False
        line = shlex.join(kept)
        if line_is_command(client, split(line)):
            break
        if hinted:
            hinted = False
        else:
            sys.stdout.write(_hint(split(line), nets))
        try:
            sys.stdout.write("\n")
            got = _ask(rl, line, split(line), nets).strip()
        except (EOFError, KeyboardInterrupt):
            sys.stdout.write("\n")
            return None
        if got == line:
            return None
        line = got
    return split(line)

def run(client, nets, words, mode):
    """The one entry point. mode is "words", "usage" or "hook".

    Never raises: a completion that fails is a tab that does nothing, and a
    traceback into somebody's prompt is worse than no candidates.
    """
    global CL
    CL = client
    try:
        if mode == "hook":
            # bash and zsh only.
            sys.stdout.write(HOOK)
            return 0
        if mode == "words":
            for cand in complete(words, nets):
                print(cand)
            return 0
        usage = complete_usage(words)
        example = complete_example(words)
        if usage and example:
            print("%s   e.g. %s" % (usage, example))
        elif usage:
            print(usage)
        elif example:
            print("e.g. %s" % example)
    except Exception:
        pass
    return 0

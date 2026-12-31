#!/usr/bin/env python3
"""check_nas - the NAS of the lte and of the nr read by the NAS of Open5GS,
a decoder written apart from them: every NAS message of the captures of
the selftests of the lte and of the nr, the ESM container of each attach,
the 5GSM of each payload container and the initial message of each security
mode complete decoded too, those ciphered by EEA2 or NEA2 left out.

    ./check_nas.py              exit 0 when Open5GS reads them all

open5gs_nas.sh builds the decoder once in ~/open5gs, a clone of Open5GS at
its tag; nothing of it goes into /usr/libexec/cloonix. The selftests are
those of ~/cloonix-debug.tar.gz (selftest of sublib.py), run by an installed
cloonix. Kinds of S1 and of NG that carry NAS: 1 InitialUEMessage, 2
DownlinkNASTransport, 3 UplinkNASTransport, 4 InitialContextSetupRequest
after KeNB or KgNB and the TEID of a second bearer, 18 E-RABSetupRequest,
20 PDUSessionResourceSetupRequest.
"""
import collections
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
from sub_webshark_lte import capture as lte_capture, SK_S1  # noqa: E402
from sub_webshark_nr import capture as nr_capture  # noqa: E402

CIPH_NAS = 0x10
WANT = {"lte": ("7 0x41", "7 0x42", "7 0x43", "7 0x52", "7 0x53", "7 0x5d",
                "7 0x5e", "2 0xc5", "2 0xc6"),
        "nr": ("126 0x41", "126 0x42", "126 0x43", "126 0x56", "126 0x57",
               "126 0x5d", "126 0x5e", "126 0x67", "126 0x68", "126 0x4c",
               "46 0xc1", "46 0xc2")}


def nas_of(r):
    """The plain NAS of an S1 or NG record, [] when it holds none or is
    ciphered; the 5GSM of the payload container of an UL or DL NAS
    transport after its message."""
    k, pl = r["kind_of"], r["pl"]
    d = pl[16:]
    if k == 4:
        d = d[36:] if any(pl[8:12]) else d[32:]
    elif k not in (1, 2, 3, 18, 20):
        return []
    if len(d) < 2:
        return []
    if d[0] == 0x7e:
        sht = d[1] & 0x0f
        if sht and r["cipher"] & CIPH_NAS and sht in (2, 4):
            return []
        d = d[7:] if sht else d
        if len(d) > 6 and d[0] == 0x7e and d[2] in (0x67, 0x68):
            return [d, d[6:6 + ((d[4] << 8) | d[5])]]
        return [d]
    sht = d[0] >> 4
    if sht == 12:
        return [d]
    if sht in (1, 2, 3, 4):
        if r["cipher"] & CIPH_NAS and sht in (2, 4):
            return []
        return [d[6:]]
    return [d] if sht == 0 else []


def check(oracle, rat, recs):
    """The NAS of a capture given to the oracle: its counts by kind."""
    msgs = [m for r in recs if r["kind"] == SK_S1 for m in nas_of(r)]
    out = subprocess.run([oracle], input="".join(m.hex() + "\n"
                                                 for m in msgs),
                         capture_output=True, text=True, timeout=120)
    lines = out.stdout.splitlines()
    if out.returncode or len(lines) != len(msgs):
        sys.exit("nas_check: exit %d, %d lines for %d messages of the %s\n%s"
                 % (out.returncode, len(lines), len(msgs), rat, out.stderr))
    bad = [(m.hex(), l) for m, l in zip(msgs, lines) if not l.startswith("ok")]
    seen = collections.Counter(l[3:] for l in lines)
    missing = [w for w in WANT[rat] if w not in seen]
    if bad or missing:
        sys.exit("Open5GS does not read %d of %d messages of the %s%s:\n%s"
                 % (len(bad), len(msgs), rat,
                    ", none of %s" % ", ".join(missing) if missing else "",
                    "\n".join("%s  %s" % b for b in bad[:20])))
    print("the %d NAS messages of the capture of the %s read by Open5GS: %s"
          % (len(msgs), rat,
             ", ".join("%s %d" % kv for kv in sorted(seen.items()))))


def main():
    built = subprocess.run([os.path.join(HERE, "open5gs_nas.sh")],
                           capture_output=True, text=True)
    if built.returncode:
        sys.exit("the decoder of Open5GS not built:\n%s" % built.stderr)
    oracle = built.stdout.strip().splitlines()[-1]
    for rat, recs, key in (("lte", lte_capture()[0], "s1"),
                           ("nr", nr_capture()[0][0], "ng")):
        for r in recs:
            r["kind_of"] = r[key]
        check(oracle, rat, recs)


if __name__ == "__main__":
    main()

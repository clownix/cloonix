#!/usr/bin/env python3
"""check_dissectors - the dissectors of the webshark know every record and
every message the sat, the lte and the nr write into their capture.

    ./check_dissectors.py

The sat, the lte and the nr write their sky into a pcap of link type 147,
148 and 149, read by packet-sat.c, packet-lte.c and packet-nr.c of
jscloonix/webshark: a kind of record, a link, a verdict, a message of
signalling, an S1 or NG message added on one side and not on the other is
shown as unknown, or as another one. Checked:

  enums      each enum of packet-<x>.c is word for word the enum of the
             same first name in <x>.h of cloonix-<x>; those of
             packet-nr.c the enums of lte.h, ng_ read s1_, xn_ read x2_
  nas        every EMM and ESM message type lte_nas.c defines is named in
             emm_vals or esm_vals of packet-lte.c, every 5GMM and 5GSM
             one of nr_nas.c in mm_vals or sm_vals of packet-nr.c
  tables     every table a source of the Makefile of the webshark adds
             to, of dissectors, of heuristics or of capture dissectors, is
             registered by one of them: one that is not is a KERR "no
             table" at each start of the webshark; every table one looks in
             too: a frame that wants one that is not there ends the webshark

Standard library only. Exit code 0 when all agree.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "cloonix", "cloonsrc")
DIS = os.path.join(SRC, "jscloonix", "jscloonix", "webshark", "epan",
                   "dissectors")
PAIRS = (("sat", os.path.join(SRC, "sat", "src", "sat.h")),
         ("lte", os.path.join(SRC, "lte", "src", "lte.h")),
         ("nr", os.path.join(SRC, "lte", "src", "lte.h")))
BAD = []


def enums(text, words=()):
    """{first name: [names]} of the enums of a C text, each word (a, b) of
    words read b"""
    out = {}
    for m in re.finditer(r"enum\s*\{([^}]*)\}", text):
        names = [w.split("=")[0].strip() for w in m.group(1).split(",")
                 if w.strip()]
        for a, b in words:
            names = [re.sub(r"(^|_)%s(_|$)" % a, r"\g<1>%s\g<2>" % b, n)
                     for n in names]
        if names:
            out[names[0]] = names
    return out


def vals(text, table):
    """the values of a value_string table of a C text"""
    m = re.search(r"%s\[\]\s*=\s*\{(.*?)\{\s*0\s*,\s*NULL\s*\}" % table,
                  text, re.S)
    return set(int(v, 16) for v in re.findall(r"\{\s*(0x[0-9a-fA-F]+)\s*,",
                                              m.group(1))) if m else set()


WS = os.path.join(SRC, "jscloonix", "jscloonix", "webshark")
ADD = (r"dissector_add_uint(?:_with_preference|_range_with_preference|"
       r"_range)?|dissector_add_string|heur_dissector_add|"
       r"dissector_add_for_decode_as(?:_with_preference)?|"
       r"dissector_add_guid|dissector_add_custom_table_handle|"
       r"dissector_add_payload|capture_dissector_add_uint")
REG = (r"register_dissector_table|register_custom_dissector_table|"
       r"register_heur_dissector_list(?:_with_description)?|"
       r"register_capture_dissector_table")


# the http looks whether it is there
MAY_LACK = {"streaming_content_type"}


def tables():
    """the tables added to or looked for and never registered, by the sources
    the webshark is built of: a frame that needs one that is none ends it"""
    mk = open(os.path.join(WS, "Makefile")).read()
    reg, used, asked = set(), {}, {}
    for rel in re.findall(r"^\s*([\w/.-]+\.c)\s*\\?$", mk, re.M):
        path = os.path.join(WS, rel)
        if not os.path.exists(path):
            continue
        text = re.sub(r"/\*.*?\*/", "", open(path, errors="replace").read(),
                      flags=re.S)
        reg.update(re.findall(r'\b(?:%s)\s*\(\s*"([^"]+)"' % REG, text))
        for name in re.findall(r'\b(?:%s)\s*\(\s*"([^"]+)"' % ADD, text):
            used.setdefault(name, rel)
        for name in re.findall(r'\bfind_dissector_table\s*\(\s*"([^"]+)"',
                               text):
            asked.setdefault(name, rel)
    for name in sorted(set(used) - reg):
        BAD.append("%s adds to %s, a table no source registers"
                   % (used[name], name))
    for name in sorted(set(asked) - reg - MAY_LACK):
        BAD.append("%s looks in %s, a table no source registers"
                   % (asked[name], name))


def main():
    for name, header in PAIRS:
        dis = open(os.path.join(DIS, "packet-%s.c" % name)).read()
        ours = enums(open(header).read())
        theirs = enums(dis, (("ng", "s1"), ("xn", "x2")) if name == "nr"
                       else ())
        if not theirs:
            BAD.append("packet-%s.c has no enum" % name)
        for first, names in theirs.items():
            if first not in ours:
                BAD.append("packet-%s.c: enum %s, none of that name in %s"
                           % (name, first, os.path.basename(header)))
            elif ours[first] != names:
                BAD.append("packet-%s.c: enum %s is %s, %s has %s"
                           % (name, first, " ".join(names),
                              os.path.basename(header),
                              " ".join(ours[first])))
    nas = open(os.path.join(SRC, "lte", "src", "lte_nas.c")).read()
    dis = open(os.path.join(DIS, "packet-lte.c")).read()
    emm, esm = vals(dis, "emm_vals"), vals(dis, "esm_vals")
    for define, v in re.findall(r"^#define (\w+) (0x[0-9a-f]{2})$", nas,
                                re.M):
        v = int(v, 16)
        if define.startswith(("PD_", "TFT_")):
            continue
        if 0x40 <= v <= 0x6f and v not in emm:
            BAD.append("lte_nas.c %s 0x%02x not in emm_vals of packet-lte.c"
                       % (define, v))
        elif 0xc0 <= v <= 0xef and v not in esm:
            BAD.append("lte_nas.c %s 0x%02x not in esm_vals of packet-lte.c"
                       % (define, v))
    nas = open(os.path.join(SRC, "lte", "src", "nr_nas.c")).read()
    dis = open(os.path.join(DIS, "packet-nr.c")).read()
    mm, sm = vals(dis, "mm_vals"), vals(dis, "sm_vals")
    for define, v in re.findall(r"^#define (\w+) (0x[0-9a-f]{2})$", nas,
                                re.M):
        v = int(v, 16)
        if define.startswith("EPD_"):
            continue
        if 0x40 <= v <= 0x6f and v not in mm:
            BAD.append("nr_nas.c %s 0x%02x not in mm_vals of packet-nr.c"
                       % (define, v))
        elif 0xc0 <= v <= 0xef and v not in sm:
            BAD.append("nr_nas.c %s 0x%02x not in sm_vals of packet-nr.c"
                       % (define, v))
    tables()
    if BAD:
        for b in BAD:
            print("  %s" % b)
        return 1
    print("the dissectors of the sat, the lte and the nr know every record "
          "and message; every table added to is registered")
    return 0


sys.exit(main())

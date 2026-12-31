#!/usr/bin/env python3
"""doc_speeds - the speeds of the books and of the site from the figures of a
run: the table of speed.rst, its picture, the line of index.html. Of several
files the lower figure is taken.

    python3 debug/doc_speeds.py "27 December 2026" testbigflows_max_nemo.txt...
"""
import os
import re
import sys

BOOK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../httpdoc")
TCP, UDP, SMALL = "tcp 4 streams", "udp 1400B", "64B frames"
KVM = "kvm sniffed > not sniffed"
# a row of the table: its name, its line of testbigflows.py
ROWS = (("cnt > host, tap", "tap cnt > host"),
        ("cnt > kvm, a lan", "cnt > kvm sniffed"),
        ("cnt > cnt, a lan", "cnt lan"), ("host > cnt, tap", "tap host > cnt"),
        ("cnt > host, nat", "nat cnt > host"),
        ("kvm > host, nat", "nat kvm > host"), ("kvm > kvm, a lan", KVM),
        ("host > cnt, nat", "nat host > cnt"),
        ("host > kvm, nat", "nat host > kvm"),
        ("cnt > cnt, an a2b", "a2b clean"), ("cnt > cnt, a c2c", "c2c"),
        ("cnt > cnt, an air", "air cnt>cnt"),
        ("kvm > kvm, an air", "air kvm>kvm"))
# the picture: its groups, the rows of each
GROUPS = (("host and cnt, tap", 0, 3), ("host and kvm, nat", 5, 8),
          ("host and cnt, nat", 4, 7), ("one lan", 1, 2, 6),
          ("a cable, a2b", 9), ("two nets, c2c", 10), ("wifi, one air", 11, 12))


def figures(paths):
    got = {}
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as f:
            for m in re.finditer(r"^ *MAX (.{25}) (.+?) {2,}([\d.]+) ",
                                 f.read(), re.M):
                key = m[1].strip(), m[2]
                got[key] = min(got.get(key, 1e9), float(m[3]))
    return got


def edit(path, changes):
    path = os.path.join(BOOK, path)
    with open(path, encoding="utf-8") as f:
        text = f.read()
    for old, new in changes:
        text, n = re.subn(old, lambda m: new, text, count=1, flags=re.S)
        if not n:
            sys.exit("%s: nothing like %s" % (path, old))
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def table(got):
    lines = []
    for name, key in sorted(ROWS, key=lambda r: -got[r[1], TCP]):
        small = got.get((key, SMALL))
        udp = got.get((key, UDP))
        lines.append(("    %-32s%7.1f%22s%21s" % (
            name, got[key, TCP] / 1000, "%.1f" % (udp / 1000) if udp else "",
            "%.0f" % small if small else "")).rstrip())
    return "\n".join(lines) + "\n\n"


def picture(got, day):
    most = max(got[k, TCP] for _, k in ROWS) / 1000
    step = 551.0 / 120 if most <= 124 else 575.0 / most
    out, y = [], 79
    for title, *rows in GROUPS:
        out.append('<text x="20" y="%d" class="b">%s</text>' % (y, title))
        for name, key in sorted((ROWS[i] for i in rows),
                                key=lambda r: -got[r[1], TCP]):
            v = got[key, TCP] / 1000
            wide = v * step
            r = min(4.0, wide / 2)
            out += ['<text x="252" y="%d" text-anchor="end">%s</text>' % (
                        y, name.split(",")[0].replace(">", "&#8594;")),
                    '<path class="bar" d="M262,%d h%.1f a%.1f,%.1f 0 0 1 %.1f,'
                    '%.1f v%.1f a%.1f,%.1f 0 0 1 -%.1f,%.1f h-%.1f z"/>' % (
                        y - 12, wide - r, r, r, r, r, 16 - 2 * r, r, r, r, r,
                        wide - r),
                    '<text x="%.0f" y="%d" class="v">%.1f</text>' % (
                        262 + wide + 7, y, v)]
            y += 25
        y += 12
    grid = "\n".join('<path class="grid" d="M%.0f,56 V465"/><text x="%.0f" '
                     'y="481" text-anchor="middle" class="s">%d</text>'
                     % (262 + n * step, 262 + n * step, n)
                     for n in range(20, int(most) + 6, 20))
    return ((r'<path class="grid".*(?=<path class="base")', grid + "\n"
             '<text x="262" y="481" text-anchor="middle" class="s">0</text>\n'
             + "\n".join(out) + "\n"),
            (r"testbigflows.py, version 102, .*?<",
             "testbigflows.py, version 102, the lower of two runs of %s<" % day))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    got = figures(sys.argv[2:])
    lack = [k for _, k in ROWS if (k, TCP) not in got]
    if lack:
        sys.exit("no figure of: %s" % ", ".join(lack))
    edit("xdoc_user/doc/speed.rst", (
        (r"    cnt > host, tap .*?\n\n(?=    a sniff)", table(got)),
        (r"a sniff read by a client +.*?\n", "a sniff read by a client        "
         "%6.0f Mbit/s, %d 000 packets a second\n" % (
             got["snf", "sniffed 1400B udp"],
             got["snf", "sniffed 1400B udp"] / 11.2)),
        (r"scp, host to guest .*?\n", "scp, host to guest                "
         "%.0f MB/s to a cnt, %.0f MB/s to a kvm\n" % (
             got["agent cnt", "scp up alone"], got["agent kvm", "scp up"])),
        (r"scp, guest to host .*?\n", "scp, guest to host                "
         "%.0f MB/s from a cnt, %.0f MB/s from a kvm\n" % (
             got["agent cnt", "scp down alone"],
             got["agent kvm", "scp down"]))))
    edit("xdoc_user/svg/flow_speeds.svg", picture(got, sys.argv[1]))
    edit("index.html", ((r'<span class="n">\d+</span> Gbit/s</b>of tcp between '
                         "two virtual", '<span class="n">%.0f</span> Gbit/s</b>'
                         "of tcp between two virtual" % (
                             got[KVM, TCP] / 1000)),))


if __name__ == "__main__":
    main()

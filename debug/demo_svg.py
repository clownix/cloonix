#!/usr/bin/env python3
"""demo_svg - the figure of a demo, drawn from its own LAYOUT, ETHS, WIRING,
for a sat, an lte or an nr, SAT, LTE or NR and ATTACH, its attachments and
their lans, and TAPS, each tap and its lan; for a demo written out, the
same read from the lines of its run() calls: cnf x= y=, angle=, add, plug,
ip addr.

    ./demo_svg.py ../demos/routing/babel.py      writes httpdoc/xdoc_user/svg/demo_babel.svg
    ./demo_svg.py --missing                      every figure a demo chapter names and svg/ lacks

The canvas places the items from the same constants, so the figure of the
book and the canvas of the run are one drawing. Standard library only.
"""
import ast
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.join(HERE, "..")
SVG_DIR = os.path.join(TOP, "httpdoc", "xdoc_user", "svg")


def side_num(k):
    """An interface as a num: "eth<i>", "A"|"B" of an a2b, "gw<k>" k-1 and
    "st<k>" 4+k-1 of a sat, "pdn<k>" k-1 and "ue<k>" 4+k-1 of an lte,
    "dn<k>" k-1 of an nr."""
    if not isinstance(k, str):
        return k
    if k in ("A", "B"):
        return "AB".index(k)
    if k[:2] in ("gw", "st", "ue"):
        return int(k[2:]) - 1 + (0 if k[:2] == "gw" else 4)
    if k[:3] == "pdn":
        return int(k[3:]) - 1
    if k[:2] == "dn":
        return int(k[2:]) - 1
    return int(k[3:])

def eth_numbers(eths):
    """ETHS keyed by (name, interface): by num."""
    return dict(((n, side_num(k)), v) for (n, k), v in eths.items())

def constants(path):
    """The module-level literals of a demo, names resolved, nothing called;
    for a demo written out, the same drawn from its lines."""
    ns = {}
    for node in ast.parse(open(path).read()).body:
        if not isinstance(node, ast.Assign):
            continue
        if any(isinstance(n, (ast.Call, ast.Attribute, ast.Subscript))
               for n in ast.walk(node.value)):
            continue
        try:
            exec(compile(ast.Module([node], []), path, "exec"), {}, ns)
        except Exception:                                # noqa: BLE001
            pass
    if not isinstance(ns.get("LAYOUT"), dict):
        ns.update(written(run_text(path)))
    return ns

def run_text(path):
    """The lines the run() calls of a demo give, {NET} as written: what the
    story says is left out."""
    got = []
    for node in ast.walk(ast.parse(open(path).read())):
        if not (isinstance(node, ast.Call) and isinstance(node.func, ast.Name)
                and node.func.id == "run" and node.args):
            continue
        arg = node.args[0]
        if isinstance(arg, ast.Constant) and isinstance(arg.value, str):
            got.append(arg.value)
        elif isinstance(arg, ast.JoinedStr):
            got.append("".join(
                v.value if isinstance(v, ast.Constant) else
                "{%s}" % v.value.id if isinstance(v.value, ast.Name) else "{?}"
                for v in arg.values))
    return "\n".join(l.strip() for t in got for l in t.split("\n"))

LINE = r"^cloonix cli \{NET\} "

def written(text):
    """LAYOUT, ETHS, WIRING, SAT, LTE or NR and ATTACH, TAPS of the lines a demo
    writes out: cnf x= y=, cnf <item> <side> angle=, add, plug, and the
    addresses of the ip addr add lines."""
    out = {}
    lay = dict((m.group(1), (int(m.group(2)), int(m.group(3))))
               for m in re.finditer(LINE + r"cnf (\S+) x=(-?\d+) y=(-?\d+)$",
                                    text, re.M))
    if not lay:
        return out
    out["LAYOUT"] = lay
    out["ETHS"] = dict(((m.group(1), m.group(2)), int(m.group(3)))
                       for m in re.finditer(LINE + r"cnf (\S+) (\S+) "
                                            r"angle=(\d+)$", text, re.M))
    kind = dict((m.group(2), m.group(1))
                for m in re.finditer(LINE + r"add (\w+) (\S+)", text, re.M))
    addr = {}
    for m in re.finditer(LINE + r"ssh (\S+) [\"'].*?ip addr add "
                         r"(?:dev (eth\d+) (\S+)|(\S+) dev (eth\d+))", text,
                         re.M):
        addr.setdefault((m.group(1), m.group(2) or m.group(5)),
                        m.group(3) or m.group(4))
    wiring, attach, taps = {}, [], {}
    for m in re.finditer(LINE + r"plug (\S+) (\S+)(?: (\S+))?$", text,
                         re.M):
        name, side, lan = m.group(1), m.group(2), m.group(3)
        if kind.get(name) in ("cnt", "kvm") and lan and side.startswith("eth"):
            one = (int(side[3:]), lan, addr.get((name, side), ""))
            if one not in wiring.setdefault(name, []):
                wiring[name].append(one)
        elif kind.get(name) in ("sat", "lte", "nr") and lan:
            out[kind[name].upper()] = name
            if (side, lan) not in attach:
                attach.append((side, lan))
        elif kind.get(name) == "tap" and not lan:
            taps[name] = side
    # an interface of a machine on no lan is drawn, at its side, alone
    for m in re.finditer(LINE + r"add (?:cnt|kvm) (\S+) .*?\beth=(\d+)",
                         text, re.M):
        got = dict((one[0], one) for one in wiring.get(m.group(1), []))
        wiring[m.group(1)] = [got.get(i, (i, None, None))
                              for i in range(int(m.group(2)))]
    out["WIRING"] = wiring
    if attach:
        out["ATTACH"] = tuple(attach)
    # a sat, an lte or an nr with no plug, drawn alone
    alone = dict((n, k) for n, k in kind.items()
                 if k in ("sat", "lte", "nr") and out.get(k.upper()) != n)
    if alone:
        out["ALONE"] = alone
    if taps:
        out["TAPS"] = taps
    return out

def draw(path):
    ns = constants(path)
    layout, eths, wiring = ns["LAYOUT"], ns.get("ETHS", {}), ns["WIRING"]
    eths = eth_numbers(eths)
    xs = [p[0] for p in layout.values()]
    ys = [p[1] for p in layout.values()]
    k = min(1.0, 760.0 / max(1, max(xs) - min(xs)))
    height = int((max(ys) - min(ys)) * k) + 130

    def at(name):
        x, y = layout[name]
        return 70 + (x - min(xs)) * k, 60 + (y - min(ys)) * k

    def eth_at(name, num, r=18):
        x, y = at(name)
        a = math.radians(eths.get((name, num), 90 * num))
        return x + r * math.sin(a), y - r * math.cos(a)

    item = ns.get("SAT") or ns.get("LTE") or ns.get("NR")
    attach = ns.get("ATTACH") or ()
    taps = ns.get("TAPS") or {}
    kind = "sat" if ns.get("SAT") else "nr" if ns.get("NR") else "lte"
    alone = ns.get("ALONE") or {}
    cab, top = [], []

    def cell(x, y, kind, name):
        top.append('<circle cx="%.0f" cy="%.0f" r="18" fill="#f6e58d" '
                   'stroke="#8a6d00" stroke-width="2"/>' % (x, y))
        top.append('<text x="%.0f" y="%.0f" text-anchor="middle" '
                   'class="k">%s</text>' % (x, y + 4, kind))
        top.append('<text x="%.0f" y="%.0f" text-anchor="middle" '
                   'class="m">%s</text>' % (x, y + 48, name))

    for name, (x, y) in ((n, at(n)) for n in layout):
        if name in alone:
            cell(x, y, alone[name], name)
        elif name == item:
            cell(x, y, kind, name)
            for side, lan in attach:
                ex, ey = eth_at(name, side_num(side), 32)
                if lan in layout:
                    cab.append('<path class="cab" d="M%.0f,%.0f L%.0f,%.0f"/>'
                               % ((ex, ey) + at(lan)))
                top.append('<circle cx="%.0f" cy="%.0f" r="8" fill="#8a6d00" '
                           'stroke="#c8a24a" stroke-width="1.5"/>' % (ex, ey))
                top.append('<text x="%.0f" y="%.1f" text-anchor="middle" '
                           'class="w" font-size="8">%s%s</text>'
                           % (ex, ey + 3, side[0].upper().replace("S", "T"),
                              side.lstrip("gwstpdnue")))
        elif name in taps:
            if taps[name] in layout:
                cab.append('<path class="cab" d="M%.0f,%.0f L%.0f,%.0f"/>'
                           % ((x, y) + at(taps[name])))
            top.append('<rect x="%.0f" y="%.0f" width="32" height="32" '
                       'fill="#aee0e6" stroke="#15616d" stroke-width="2"/>'
                       % (x - 16, y - 16))
            top.append('<text x="%.0f" y="%.0f" text-anchor="middle" '
                       'class="k">tap</text>' % (x, y + 4))
            top.append('<text x="%.0f" y="%.0f" text-anchor="middle" '
                       'class="m">%s</text>' % (x, y + 34, name))
        elif name in wiring:
            top.append('<circle cx="%.0f" cy="%.0f" r="18" fill="#6666cc" '
                       'stroke="#9999ff" stroke-width="2"/>' % (x, y))
            # beside the port that is at one end of a long name
            ends = {}
            for num, _, _ in wiring[name] if len(name) > 3 else ():
                ex, ey = eth_at(name, num)
                if abs(ey - y) <= 10:
                    ends[ex > x] = ex
            tx, anchor = x, "middle"
            if len(ends) == 1:
                tx, anchor = ((ends[True] - 9, "end") if True in ends else
                              (ends[False] + 9, "start"))
            top.append('<text x="%.0f" y="%.0f" text-anchor="%s" '
                       'class="w">%s</text>' % (tx, y + 4, anchor, name))
            for num, lan, addr in wiring[name]:
                ex, ey = eth_at(name, num)
                if lan in layout:
                    cab.append('<path class="cab" d="M%.0f,%.0f L%.0f,%.0f"/>'
                               % ((ex, ey) + at(lan)))
                top.append('<circle cx="%.0f" cy="%.0f" r="7" fill="#27ae60" '
                           'stroke="#54ff54" stroke-width="1.5"/>' % (ex, ey))
                top.append('<text x="%.0f" y="%.1f" text-anchor="middle" '
                           'class="w" font-size="9">%d</text>'
                           % (ex, ey + 3.5, num))
            addrs = " ".join(a.split("/")[0] for _, _, a in wiring[name] if a)
            if addrs:
                top.append('<text x="%.0f" y="%.0f" text-anchor="middle" '
                           'class="m">%s</text>' % (x, y + 42, addrs))
        else:
            top.append('<circle cx="%.0f" cy="%.0f" r="14" fill="#555555" '
                       'stroke="#888888" stroke-width="2"/>' % (x, y))
            top.append('<text x="%.0f" y="%.0f" text-anchor="middle" '
                       'class="m">%s</text>' % (x, y - 19, name))
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 900 %d" '
           'width="900" height="%d" font-family="DejaVu Sans, Helvetica, '
           'Arial, sans-serif">' % (height, height),
           '<style>', '.m{font-family:monospace;font-size:11px;fill:#0f3460}',
           '.w{fill:#ffffff;font-size:11px;font-weight:bold}',
           # a name wider than its circle
           '.w:not([font-size]){paint-order:stroke;stroke:#6666cc;'
           'stroke-width:3px;stroke-linejoin:round}',
           '.k{fill:#1a1a2e;font-size:11px;font-weight:bold}',
           '.cab{stroke:#3498db;stroke-width:2.5;fill:none}', '</style>',
           '<rect width="900" height="%d" fill="#ffffff"/>' % height]
    name = "demo_%s.svg" % os.path.basename(path)[:-3]
    with open(os.path.join(SVG_DIR, name), "w") as f:
        f.write("\n".join(out + cab + top + ["</svg>"]) + "\n")
    return name

def missing():
    """The demos whose figure a demo chapter names and svg/ does not hold."""
    doc = os.path.join(TOP, "httpdoc", "xdoc_user", "doc")
    text = "".join(open(os.path.join(doc, f)).read() for f in os.listdir(doc)
                   if re.match(r"^demos(-\w+)?\.rst$", f))
    for fig in sorted(set(re.findall(r"/svg/demo_(\w+)\.svg", text))):
        if os.path.exists(os.path.join(SVG_DIR, "demo_%s.svg" % fig)):
            continue
        for area in sorted(os.listdir(os.path.join(TOP, "demos"))):
            cand = os.path.join(TOP, "demos", area, fig + ".py")
            if os.path.isfile(cand):
                yield cand

if __name__ == "__main__":
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    for demo in (missing() if args == ["--missing"] else args):
        print(draw(demo))

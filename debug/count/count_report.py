#!/usr/bin/env python3
"""count_report - what the tests never ran, from a run of a bundle that
counts (COUNT=1 ./doitall.sh, then ./top_baked.sh, of build_tools/vmbuild).

    ./count_report.py <out> <file>...

<file>: ~/top_baked.tar.gz, any tarball with /dev/shm/cloonix_count in it,
alone or inside another, and cloonix-count.tar.xz, the notes of the compiler
(in top_baked.tar.gz already). For each program and each module of the client
the lines and the functions that ran are printed; <out>/<program>.txt has the
functions never entered and the lines never run of the others. The gcov of the
gcc that built the bundle is needed, that of trixie: GCOV=gcov-14.
"""
import collections
import json
import os
import subprocess
import sys
import tarfile
import tempfile

CLIENT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                      "..", "..", "cloonix")
GCOV = os.environ.get("GCOV", "gcov")
MARK = "cloonix_bundle/"


def taken(path, top, found):
    """The counters and the notes of a tarball, and of those inside it."""
    with tarfile.open(path) as tar:
        for m in tar:
            if not m.isfile():
                continue
            base = os.path.basename(m.name)
            if "cloonix_baked_history" not in m.name and base.endswith(
                    (".tar.gz", ".tar.xz")) and not base.startswith("sources"):
                inner = tempfile.mkstemp(dir=top)[1]
                with open(inner, "wb") as f:
                    f.write(tar.extractfile(m).read())
                taken(inner, top, found)
                os.unlink(inner)
            elif base.endswith((".gcda", ".gcno")) or (
                    "cloonix_count/py/" in m.name and base.endswith(".py")):
                found[os.path.splitext(base)[1] or ".py"].append(
                    (m.name.split(MARK)[-1], tar.extractfile(m).read()))


def lines_of(where, name, runs, calls, places):
    """gcov on a file of counters, or on the notes of one that never ran."""
    r = subprocess.run([GCOV, "--json-format", "--stdout", name], cwd=where,
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    for doc in r.stdout.splitlines():
        try:
            files = json.loads(doc)["files"]
        except (ValueError, KeyError):
            continue
        for f in files:
            src = f["file"]
            if src.startswith("/usr/") or src.endswith("count.h"):
                continue
            here = where.split(MARK)[-1]
            src = os.path.normpath(os.path.join(here, src.split(MARK)[-1]))
            src = src.split("cloonsrc/")[-1].replace("/obj/", "/")
            if src.startswith(("/", "..")):
                continue
            if "glob_include/" in src:
                src = "glob_include/" + src.split("glob_include/")[-1]
            for x in f["lines"]:
                runs[src][x["line_number"]] += x["count"]
            for x in f["functions"]:
                calls[src][x["name"]] += x["execution_count"]
                places[src, x["name"]] = x["start_line"], x["end_line"]


def ranges(numbers):
    out = []
    for n in sorted(numbers):
        if out and n == out[-1][1] + 1:
            out[-1][1] = n
        else:
            out.append([n, n])
    return ", ".join(str(a) if a == b else "%d-%d" % (a, b) for a, b in out)


def programs(found, top, out):
    runs = collections.defaultdict(collections.Counter)
    calls = collections.defaultdict(collections.Counter)
    places, notes = {}, dict(found[".gcno"])
    for i, (name, data) in enumerate(found[".gcda"] + [
            (x[:-5] + ".gcda", None) for x in notes]):
        note = notes.get(name[:-5] + ".gcno")
        if note is None:
            continue
        where = os.path.join(top, str(i), MARK, os.path.dirname(name))
        base = os.path.join(where, os.path.basename(name)[:-5])
        os.makedirs(where)
        for ext, what in ((".gcno", note), (".gcda", data)):
            if what is not None:
                with open(base + ext, "wb") as f:
                    f.write(what)
        lines_of(where, os.path.basename(base) + (
            ".gcda" if data is not None else ".gcno"), runs, calls, places)
    told, total = collections.defaultdict(list), collections.defaultdict(
        lambda: [0, 0, 0, 0])
    for src in sorted(runs):
        prog = src.split("/")[0]
        ran = sum(1 for c in runs[src].values() if c)
        never = sorted((f for f, c in calls[src].items() if not c),
                       key=lambda f: places[src, f])
        for i, n in enumerate((len(runs[src]), ran, len(calls[src]), len(never))):
            total[prog][i] += n
        told[prog].append("== %s: %d of %d lines" % (src, ran, len(runs[src])))
        inside = set()
        for f in never:
            told[prog].append("   never: %s, %d-%d" % ((f,) + places[src, f]))
            inside.update(range(places[src, f][0], places[src, f][1] + 1))
        rest = [n for n, c in runs[src].items() if not c and n not in inside]
        if rest:
            told[prog].append("   lines of the others: " + ranges(rest))
    for prog in sorted(told):
        with open(os.path.join(out, prog + ".txt"), "w") as f:
            f.write("\n".join(told[prog]) + "\n")
        n, ran, fn, never = total[prog]
        print("%-22s %6d lines, %3d%% ran, %4d functions, %4d never" % (
            prog, n, 100 * ran // max(1, n), fn, never))


def codes(code):
    yield code
    for c in code.co_consts:
        if hasattr(c, "co_code"):
            yield from codes(c)


def client(found, out):
    seen = collections.defaultdict(set)
    for name, data in found[".py"]:
        seen[os.path.basename(name)] |= {i for i, b in enumerate(data) if b}
    told = []
    for name in sorted(x for x in os.listdir(CLIENT) if x.endswith(".py")):
        path = os.path.join(CLIENT, name)
        with open(path) as f:
            code = compile(f.read(), path, "exec")
        every, never, gone = set(), [], set()
        for c in codes(code):
            here = {x for _, _, x in c.co_lines() if x} - (
                set() if c.co_name == "<module>" else {c.co_firstlineno})
            every |= here
            if here and not here & seen[name] and "<" not in c.co_name:
                never.append("   never: %s, %d" % (c.co_qualname, c.co_firstlineno))
                gone |= here
        ran = every & seen[name]
        told += ["== %s: %d of %d lines" % (name, len(ran), len(every))] + never
        if every - ran - gone:
            told.append("   lines of the others: " + ranges(every - ran - gone))
        print("%-22s %6d lines, %3d%% ran" % (
            name, len(every), 100 * len(ran) // max(1, len(every))))
    with open(os.path.join(out, "client.txt"), "w") as f:
        f.write("\n".join(told) + "\n")


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out, found = sys.argv[1], collections.defaultdict(list)
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as top:
        for path in sys.argv[2:]:
            taken(path, top, found)
        if not found[".gcda"] or not found[".gcno"]:
            sys.exit("no counters, or no notes of the compiler, in what is given")
        programs(found, top, out)
        client(found, out)


if __name__ == "__main__":
    main()

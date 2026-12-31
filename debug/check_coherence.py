#!/usr/bin/env python3
r"""check_coherence - every kind of item handled the same way in every layer
of the tree, without a server.

    ./check_coherence.py            exit 0 when every check holds

The kinds an add makes: kvm, cnt, tap, nat, a2b, sat, lte, nr, bt, c2c, phy; the two a plug
makes: lan and air. A kind added in one place and forgotten in another is the
fault this file is for.

  the words     the words of an interface the client reads (is_iface) are
                those the server refuses as the name of a lan or an air
                (cfg_name_is_iface), compiled here with cc: eth<i> wlan<i>
                A B gw1..4 st1..28 pdn1..4 dn1..4 ue1..28, and nothing
                else
  one name      cfg_name_is_in_use() knows every kind, and says each
  del           recv_del_name() deletes every kind, refuses a lan and an
                air with the way each goes, and names every kind when it
                finds none
  sniff         recv_snf_add() names every kind when it finds none, and a
                tap, a nat, a phy, a c2c has one interface
  commands      dump commands has an add line for every kind, and names a
                phy by its item, <interface>_<n>, on its plug and sniff
                lines
  client        every add kind has its usage, a cnf of every kind its
                completion, every key of cnf (CNF_KEYS, A2B_SETTINGS,
                SAT_KEYS, LTE_KEYS, NR_KEYS) is offered by the tab and
                written in the user book; the dump and trace kinds of the
                client are those of the tab
  start         a command and a tab begin with no module that costs them
                more than their own work (SLOW), and the short parts that
                stand for json and for the words of the interfaces say what
                json and is_iface do
  web           every add kind has its /ctl/add- of the gui server, and
                the canvas posts it; the settings of every kind are reached
                from the canvas, a panel or the menu of cr-settings.js
  tests         every kind is made by testitall.py or a sub_*.py, and by
                the soak, the phy apart (an interface of the host)
  demos         every kind is made by a demo of demos/cloonix
  docs          the user book writes the add of every kind
  books         every picture and file a book shows is there; every key of
                a lab.yml is in the chapter of the lab as a file; every
                function, file and constant that the developer book names
                is in the tree, the chapters of what is to do apart
  toys          every specialised toy toy_targz makes is named wherever
                the toys are listed and played by top_testitalltoy.sh
  builders      every cnt_<image>.sh and kvm_<image>.sh of vm_create, and
                every create_<toy>_toy_targz.sh, executable: a doitall
                refuses to run one that is not; the *_common.sh sourced

Standard library only; cc for the words, skipped with a word without it.
"""
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))
SRC = os.path.join(ROOT, "cloonix", "cloonsrc")
SWITCH = os.path.join(SRC, "uml_cloonix_switch", "src")
CLIENT = os.path.join(ROOT, "cloonix", "cloonix_client.py")
USER = os.path.join(ROOT, "httpdoc", "xdoc_user")

KINDS = ("kvm", "cnt", "tap", "nat", "a2b", "sat", "lte", "nr", "bt",
         "c2c", "phy")
# the word holder() of cfg_store.c says of each
SAID = {"kvm": "a kvm", "cnt": "a container", "tap": "a tap", "nat": "a nat",
        "a2b": "an a2b", "sat": "a sat", "lte": "an lte", "nr": "an nr",
        "bt": "a bt", "c2c": "a c2c", "phy": "a phy", "lan": "a lan",
        "air": "an air"}
EXISTS = ("find_vm", "cnt_name_exists", "nat_exists",
          "a2b_exists", "c2c_exists", "tap_exists",
          "phy_exists_vhost", "lan_get_with_name", "wifi_air_in_use")
WORDS = ["eth0", "eth12", "eth01", "wlan0", "wlan3", "A", "B", "C", "AB",
         "eth", "wlan", "ethx", "gw0", "gw1", "gw4", "gw5", "gw01", "st0",
         "st1", "st9", "st10", "st19", "st20", "st28", "st29", "st01",
         "pdn1", "pdn4", "pdn5", "ue0", "ue1", "ue28", "ue29", "ue100",
         "dn0", "dn1", "dn4", "dn5", "dn01", "enb1", "gnb1", "lan1", "gw",
         "st", "ue", "pdn", "dn"]

FAILS = []


def a(kind):
    """the kind with its article, as it is said"""
    return ("an " if kind in ("a2b", "air", "lte", "nr") else "a ") + kind


def bad(where, why):
    FAILS.append("%s: %s" % (where, why))


def read(path):
    """the text of a file, "" and a failure when it is missing"""
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        bad(os.path.relpath(path, ROOT), "missing")
        return ""


def c_function(text, name):
    """the body of a C function of text, from its name to its closing brace"""
    m = re.search(r"^[a-z][^\n;]*\b%s\([^;{]*\)\s*\{" % re.escape(name), text,
                  re.M)
    if not m:
        return ""
    depth, i = 0, m.end() - 1
    while i < len(text):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if depth == 0:
            return text[m.start():i + 1]
        i += 1
    return ""


def client():
    sys.path.insert(0, os.path.join(ROOT, "cloonix"))
    import cloonix_client
    import cloonix_completion as comp
    return vars(cloonix_client), comp


def check_words(g):
    """is_iface of the client against cfg_name_is_iface of the server"""
    cc = shutil.which("cc") or shutil.which("gcc")
    if not cc:
        print("(no cc here: the words of an interface are not compared)")
        return
    cfg = read(os.path.join(SWITCH, "cfg_store.c"))
    fn = c_function(cfg, "cfg_name_is_iface")
    helper = c_function(cfg, "word_rank")
    if not fn:
        bad("cfg_store.c", "no cfg_name_is_iface()")
        return
    common = read(os.path.join(SRC, "glob_include", "glob_common.h"))
    defs = "".join("#define %s %s\n" % m for m in re.findall(
        r"^#define ((?:SAT|LTE)_MAX_(?:GW|ST|PDN|UE)) (\d+)", common, re.M))
    prog = ("#include <stdio.h>\n#include <string.h>\n%s%s\n%s\n"
            "int main(int argc, char **argv)\n{\n  int i;\n"
            "  for (i = 1; i < argc; i++)\n"
            "    printf(\"%%s %%d\\n\", argv[i], cfg_name_is_iface(argv[i]));\n"
            "  return 0;\n}\n" % (defs, helper, fn))
    tmp = tempfile.mkdtemp(prefix="check_coherence_")
    try:
        with open(os.path.join(tmp, "w.c"), "w") as f:
            f.write(prog)
        r = subprocess.run([cc, "-o", os.path.join(tmp, "w"),
                            os.path.join(tmp, "w.c")],
                           capture_output=True, text=True)
        if r.returncode:
            bad("cfg_store.c", "cfg_name_is_iface() alone does not compile: "
                "%s" % r.stderr.strip()[:300])
            return
        out = subprocess.run([os.path.join(tmp, "w")] + WORDS,
                             capture_output=True, text=True).stdout.split("\n")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    server = dict((l.split()[0], l.split()[1] == "1") for l in out if l)
    for w in WORDS:
        if bool(g["is_iface"](w)) != server.get(w):
            bad("words", "%s is %san interface for the client and %san "
                "interface for the server" % (w, "" if g["is_iface"](w) else
                                             "not ", "" if server.get(w)
                                             else "not "))


def check_server():
    cfg = read(os.path.join(SWITCH, "cfg_store.c"))
    use = c_function(cfg, "holder")
    for f in EXISTS:
        if f + "(" not in use:
            bad("holder()", "never asks %s()" % f)
    for kind, said in SAID.items():
        if '"%s"' % said not in use:
            bad("holder()", "never says '%s' of %s" % (said, a(kind)))
    rfc = read(os.path.join(SWITCH, "recv_from_client.c"))
    dl = c_function(rfc, "recv_del_name")
    for f in EXISTS[1:]:
        if f != "nat_exists" and f + "(" not in dl:
            bad("recv_del_name()", "never asks %s()" % f)
    if "cfg_get_vm(" not in dl:
        bad("recv_del_name()", "never asks cfg_get_vm()")
    if dl.count("goes away with the unplug") < 2:
        bad("recv_del_name()", "a lan and an air are not refused with the "
            "way each goes away")
    last = dl[dl.rfind("nothing named"):]
    for kind in KINDS:
        if not re.search(r"\b%s\b" % kind, last):
            bad("recv_del_name()", "its refusal of a name it does not find "
                "does not name the %s" % kind)
    snf = c_function(rfc, "snf_no_itf")
    last = snf[snf.rfind("nothing named"):]
    for kind in KINDS + ("air",):
        if not re.search(r"\b%s\b" % kind, last):
            bad("snf_no_itf()", "its refusal of a name it does not find "
                "does not name the %s" % kind)
    for kind in ("tap", "nat", "phy", "c2c"):
        if ("a %s has one interface" not in snf) or ('"%s"' % kind not in snf):
            bad("snf_no_itf()", "%s with another interface than its one "
                "is not refused" % a(kind))
    lc = read(os.path.join(SWITCH, "list_commands.c"))
    for kind in KINDS:
        if not (re.search(r'add %s\b' % kind, lc) or '"%s"' % kind in lc):
            bad("list_commands.c", "dump commands has no add line for %s"
                % a(kind))
    plug = c_function(lc, "build_add_lan_simple_cmd")
    if "phy->leg.vhost" not in plug:
        bad("list_commands.c", "the plug line of a phy does not name its "
            "item <interface>_<n>")
    if "phy->leg.vhost" not in c_function(lc, "snf_items"):
        bad("list_commands.c", "the sniff line of a phy does not name its "
            "item <interface>_<n>")


def check_client(g, comp):
    usage = dict((tuple(w), u) for w, u, _ in comp.COMPLETE_USAGE)
    for kind in g["ADD_KINDS"]:
        if ("cli", "*", "add", kind) not in usage:
            bad("cloonix_completion.py", "add %s has no usage line" % kind)
        if kind not in usage.get(("cli", "*", "add"), ""):
            bad("cloonix_completion.py", "the usage of add does not name %s"
                % kind)
    for kind in KINDS + ("lan", "air"):
        if kind not in comp.COMPLETE_CNF:
            bad("cloonix_completion.py", "a cnf of %s completes nothing"
                % a(kind))
    offered = set()
    for name in dir(comp):
        val = getattr(comp, name)
        if name.startswith("COMPLETE_") and isinstance(val, dict):
            for d in [val] + [v for v in val.values() if isinstance(v, dict)]:
                offered.update(k.split("=")[0] for k in d)
    cnf_usage = usage.get(("cli", "*", "cnf"), "")
    doc = "".join(read(f) for f in glob.glob(os.path.join(
        USER, "**", "*.rst"), recursive=True))
    keys = (set(g["CNF_KEYS"]) | set(g["A2B_SETTINGS"]) | set(g["SAT_KEYS"])
            | set(g["LTE_KEYS"]) | set(g["NR_KEYS"]))
    for key in sorted(keys):
        if key not in offered:
            bad("cloonix_completion.py", "the key %s= is never offered by the "
                "tab" % key)
        if not re.search(r"\b%s=|\*%s\*" % (re.escape(key), re.escape(key)),
                         doc):
            bad("user book", "the key %s= is written nowhere" % key)
    for key in set(g["CNF_KEYS"]) | set(g["A2B_SETTINGS"]):
        if "%s=" % key not in cnf_usage:
            bad("cloonix_completion.py", "the usage of cnf does not name %s="
                % key)
    for kind in g["ADD_KINDS"]:
        if not re.search(r"cloonix cli \w+ add %s\b" % kind, doc):
            bad("user book", "no add %s written" % kind)
    dumps = set(g["DUMP_REQ"]) | set(g["LINE_TOOLS"]) | {"ip",
                                                       "reach", "lab"}
    tab = set(comp.COMPLETE_DUMP)
    if dumps != tab:
        bad("dump", "the client reads %s, the tab offers %s"
            % (" ".join(sorted(dumps - tab)) or "-",
               " ".join(sorted(tab - dumps)) or "-"))
    if set(g["TRACE_KIND"]) != set(comp.COMPLETE_TRACE):
        bad("trace", "the client reads %s, the tab offers %s"
            % (" ".join(sorted(g["TRACE_KIND"])),
               " ".join(sorted(comp.COMPLETE_TRACE))))


# the settings of each kind on the canvas: a panel, or the menu of
# cr-settings.js
WEB_CNF = {"a2b": "cnf-a2b", "sat": "cnf-sat", "lte": "cnf-lte",
           "nr": "cnf-lte",
           "air": "cnf-map", "cnt": "cnf-setting", "nat": "cnf-setting",
           "c2c": "cnf-setting", "lan": "cnf-setting"}


def check_web(g):
    web = os.path.join(SRC, "jscloonix", "jscloonix")
    http = read(os.path.join(web, "web", "web_ctl_post.c"))
    js = "".join(read(f) for f in glob.glob(os.path.join(web, "cr-*.js")))
    settings = read(os.path.join(web, "cr-settings.js"))
    for kind, ctl in WEB_CNF.items():
        if '"%s"' % ctl not in http or "/ctl/%s" % ctl not in js:
            bad("canvas", "the settings of %s, /ctl/%s, are not reachable"
                % (a(kind), ctl))
    for kind in ("cnt", "nat", "c2c"):
        if not re.search(r"^  %s: \{" % kind, settings, re.M):
            bad("cr-settings.js", "no menu of the settings of %s" % a(kind))
    if "stp=on" not in settings:
        bad("cr-settings.js", "no stp of a lan")
    if '"cr-settings.js"' not in read(os.path.join(web, "cloonix.html")):
        bad("cloonix.html", "cr-settings.js is not loaded")
    for kind in g["ADD_KINDS"]:
        ctl = "add-vm" if kind == "kvm" else "add-%s" % kind
        if '"%s"' % ctl not in http:
            bad("web_ctl_post.c", "no /ctl/%s for an add %s" % (ctl, kind))
        if "/ctl/%s" % ctl not in js:
            bad("canvas", "no POST of /ctl/%s for an add %s" % (ctl, kind))


def made(kind, text):
    if kind == "cnt":
        return bool(re.search(r'add_cnt\(|"add", "cnt"', text))
    if kind == "kvm":
        return bool(re.search(r'"add", "kvm"|\bkvm\(', text))
    return '"add", "%s"' % kind in text


def check_tests():
    texts = [read(f) for f in [os.path.join(HERE, "testitall.py")] +
             glob.glob(os.path.join(HERE, "sub_*.py"))]
    for kind in KINDS:
        if not any(made(kind, t) for t in texts):
            bad("tests", "no testitall.py check nor sub_*.py makes %s"
                % a(kind))
    soak = read(os.path.join(HERE, "soak.py"))
    weights = re.search(r"^WEIGHTS = \{(.*?)^\}", soak, re.M | re.S)
    got = set(re.findall(r'"(\w+)":', weights.group(1))) if weights else set()
    for kind in KINDS:
        if kind != "phy" and kind not in got:
            bad("soak.py", "WEIGHTS never makes %s" % a(kind))


def check_demos():
    text = "".join(read(f) for f in glob.glob(os.path.join(
        ROOT, "demos", "cloonix", "*.py")))
    for kind in KINDS:
        if not re.search(r"\badd %s\b|\"add\", \"%s\"" % (kind, kind), text):
            bad("demos/cloonix", "no demo makes %s" % a(kind))


# the places that list every specialised toy
TOY_LISTS = ("README.md", "httpdoc/README.md", "httpdoc/downloads.html",
             "httpdoc/index.html", "httpdoc/xdoc_dev/doc/building.rst",
             "httpdoc/xdoc_user/doc/overview.rst",
             "httpdoc/xdoc_toy/doc/using.rst")


def check_toys():
    """every create_<name>_toy_targz.sh, its toy named wherever the toys are
    listed, and played by top_testitalltoy.sh"""
    toys = sorted(re.sub(r"^create_(.*)_toy_targz\.sh$", r"\1",
                         os.path.basename(f)) for f in glob.glob(os.path.join(
                             ROOT, "toy_targz", "create_*_toy_targz.sh")))
    for rel in TOY_LISTS:
        text = read(os.path.join(ROOT, rel))
        for toy in toys:
            # the first page gives the form of the name once, then a list
            name = r"\b%s\b" if rel == "README.md" else \
                r"cloonix-%s-toy\.tar\.xz"
            if not re.search(name % toy, text):
                bad(rel, "does not name cloonix-%s-toy.tar.xz" % toy)
    run = read(os.path.join(HERE, "top_testitalltoy.sh"))
    m = re.search(r'^SPECIALS="([^"]*)"', run, re.M)
    played = set(m.group(1).split()) if m else set()
    for toy in toys:
        if toy not in played:
            bad("top_testitalltoy.sh", "SPECIALS does not play the %s toy"
                % toy)


def check_books():
    """every picture and file a book shows is there, every key of a lab.yml
    in its chapter"""
    for rst in glob.glob(os.path.join(ROOT, "httpdoc", "xdoc_*", "**",
                                      "*.rst"), recursive=True):
        rel = os.path.relpath(rst, os.path.join(ROOT, "httpdoc"))
        book = os.path.join(ROOT, "httpdoc", rel.split(os.sep)[0])
        for path in re.findall(r"^\s*\.\. (?:literalinclude|image|figure):: +"
                               r"(\S+)", read(rst), re.M):
            here = book + path if path[0] == "/" else os.path.join(
                os.path.dirname(rst), path)
            if not os.path.exists(here) and "/gen/" not in here:
                bad(rel, "%s is not there" % path)
    chapter = read(os.path.join(USER, "doc", "labfile.rst"))
    apply = read(os.path.join(ROOT, "cloonix", "cloonix_apply.py"))
    for name in ("TOP_KEYS", "NODE_KEYS"):
        for key in re.findall(r'"(\w+)"', re.search(
                r"^%s = \((.*?)\)" % name, apply, re.M | re.S)[1]):
            if not re.search(r"\b%s:" % key, chapter):
                bad("labfile.rst", "the key %s: is written nowhere" % key)


# named by the developer book, of the kernel alone
OF_LINUX = {"bt_sock_create"}


def check_names():
    """the names of the developer book: *a_word*, *a_word()*, *aWord*"""
    known = set(OF_LINUX)
    for top in ("cloonix", "build_tools", "vm_create", "toy_targz", "demos",
                "debug"):
        for d, dirs, files in os.walk(os.path.join(ROOT, top)):
            dirs[:] = [x for x in dirs if x != "__pycache__"]
            known.update(dirs, files)
            for f in files:
                if f.endswith((".md", ".ogg", ".png")):
                    continue
                known.update(re.findall(r"[A-Za-z_]\w*",
                                        read(os.path.join(d, f)), re.A))
    for rst in sorted(glob.glob(os.path.join(ROOT, "httpdoc", "xdoc_dev",
                                             "doc", "*.rst"))):
        if os.path.basename(rst).startswith("todo"):
            continue
        for word, call in sorted(set(re.findall(
                r"\*([A-Za-z_]\w{3,})(\(\))?\*", read(rst), re.A))):
            if (call or "_" in word or re.search("[a-z][A-Z]", word)) and \
               not word.endswith("_xxx") and word not in known:
                bad(os.path.basename(rst), "%s%s is nowhere in the tree"
                    % (word, call))


def check_builders():
    """the scripts the doitalls and the toys run, executable"""
    for pat in ("vm_create/cnt_kvm/cnt_*.sh", "vm_create/cnt_kvm/kvm_*.sh",
                "vm_create/cnt_kvm_demo/cnt_*.sh",
                "vm_create/cnt_kvm_demo/kvm_*.sh",
                "toy_targz/create_*_toy_targz.sh"):
        for f in sorted(glob.glob(os.path.join(ROOT, pat))):
            if f.endswith("_common.sh"):
                continue
            if not os.access(f, os.X_OK):
                bad(os.path.relpath(f, ROOT), "is not executable: its "
                    "doitall refuses it, chmod +x")


# milliseconds each, where an empty python takes 9 and a command 8 more
SLOW = ("re", "json", "enum", "socket", "ssl", "hmac", "shlex", "glob",
        "threading", "site")
SAMPLES = ({"a": "\u00e9 \\ \"\n\t\x01/", "b": [1, -2, True, None, 1.5]}, [], {},
           "\U0001f600", {"x": {"y": [[], {"z": ""}]}})


def check_start(g):
    begin = ("import sys; sys.path.insert(0, %r); import cloonix_client as c,"
             " cloonix_completion; c.load_config(); print(*sys.modules)"
             % os.path.dirname(CLIENT))
    held = subprocess.run([sys.executable, "-B", "-S", "-c", begin],
                          capture_output=True, text=True).stdout.split()
    if "cloonix_completion" not in held:
        bad("cloonix_client.py", "does not load alone")
    for name in SLOW:
        if name in held:
            bad("cloonix_client.py", "a command loads %s at its start" % name)
    for one in SAMPLES:
        text = json.dumps(one, separators=(",", ":"))
        if g["json_text"](one) != text or g["json_object"](text) != one:
            bad("cloonix_client.py", "json_text or json_object is not json "
                "for %s" % text)
    for text in ("", "{", "{} x", "[1,]", "nul"):
        try:
            g["json_object"](text)
            bad("cloonix_client.py", "json_object takes %r" % text)
        except ValueError:
            pass
    for kind, most in (("sat", 32), ("lte", 32), ("nr", 32)):
        for num in range(most):
            word = g["attached_word"](kind, num)
            if g["wire_num"](word) != num:
                bad("cloonix_client.py", "%s of a %s is %s, not %d on the "
                    "wire" % (word, kind, g["wire_num"](word), num))


def main():
    g, comp = client()
    check_words(g)
    check_start(g)
    check_server()
    check_client(g, comp)
    check_web(g)
    check_tests()
    check_demos()
    check_toys()
    check_builders()
    check_books()
    check_names()
    for f in FAILS:
        print(f)
    if FAILS:
        print("%d incoherence(s) between the kinds of item, the layers, "
              "the toys and the builders" % len(FAILS))
        sys.exit(1)
    print("every kind of item handled in every layer: client, tab, server, "
          "dump commands, web, tests, soak, demos, user book; every toy "
          "listed and played; every builder executable; every picture of the "
          "books there, every name of the developer book")


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    main()

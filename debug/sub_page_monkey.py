#!/usr/bin/env python3
"""sub_page_monkey - the canvas under a hurried user: at random, by true presses
of the mouse and of the keyboard (browser.py), what sub_page.py does in order.

  crossings  what was seen wrong when two things cross: a lan of the menu that
             gets its first cable stays where it is, one with no cable is
             deleted with no undo; a place that the page alone has is told
             again to the server; an item deleted under the mouse, held by it,
             its cable half drawn; Delete pressed twice, one undo; a name given
             again after a page loaded again; a webshark closed before it is
             there; an item pressed while another places it; an item dragged
             while the canvas is in a selection of the page, or whose release
             is lost; a terminal closed as it writes
  together   two pages that do the same at the same instant: an item dragged, a
             cable, a note, an item deleted; a page frozen while the net
             changes, then awake: both as the server
  left       a page gone with a console and a webshark open: no thread, no
             program of the web server is left of it
  monkey     PAGE_MONKEY_SECS, 60, of bursts of gestures on one page or two:
             the menus, cables drawn and pulled, items dragged, double clicks,
             panels, dialogs, keys, undo, Tidy, notes, Escape in the middle of
             a gesture, a page loaded again, while the command line adds, plugs
             and deletes. After each burst every page holds the items, the
             cables, the places and the notes that the server has. "place told
             again" is a place that the page alone had, put right by itself:
             what the page did before is printed with it

The seed is printed: PAGE_MONKEY_SEED=<seed> plays the same choices again; a
failure says the last gestures. At the end, as in sub_page.py: no exception, no
error in the console. Skipped where there is no chromium.
"""
import collections
import random
from sublib import *
from browser import Browser, CTRL
from sub_page import Play, q, SHELL, TOP, wait_true

SECS = env_i("PAGE_MONKEY_SECS", 60)
SEED = env_i("PAGE_MONKEY_SEED", random.randrange(1, 1000000))
A, B, C = "tisubPc1", "tisubPc2", "tisubPc3"
MOST = 9                # items, then some go
# a refusal of the server is an answer: the item went meanwhile
REFUSED = (r"status of 4\d\d.*/ctl/",)
# a webshark whose machine is deleted, or stopped by swept(), under a page
GONE = r"/ws-sock_\S+ failed: .* 502"
# a tap or a macvlan comes on the host: chromium ends the requests under way
NETWORK = r"net::ERR_NETWORK_CHANGED"
SAID = (GONE, NETWORK) + REFUSED
# Known and left so. A lan that goes and comes back in the half second between
# two topologies: the pages show it at its place, loaded again too, the server
# has forgotten it and a saved lab has not this place. A port turned while its
# item goes: a page shows its angle until it is loaded again.
LOST = re.compile(r"(\S+) is locked at \[(-?\d+), (-?\d+)\] on the page, "
                  "with no place on the server$")
KNOWN = re.compile(LOST.pattern + r"|^(page \d+, )?angles: ")

# what the page holds, as told() says what the server has
HELD = """(() => ({
  items: g_nodes.map(n => n.name + " " + (n.nr ? "nr" : n.type)).sort(),
  cables: g_edges.map(e => `${e.name} ${e.num} ${e.lan}`).sort(),
  lans: g_lans.map(l => l.name).filter(n => !g_pending_lans.includes(n)).sort(),
  places: Object.fromEntries(g_nodes.concat(g_lans).map(it =>
    [it.name, [it.x, it.y, it._locked ? "locked" : "free"]])),
  notes: g_notes, shown: {
    kinds: g_nodes.map(n => [n.name, n.type, n.nb_eth, n.etype, n.down]).sort(),
    airs: [...g_air_snf].sort(), states: Object.entries(g_vm_states).sort(),
    notes: Object.entries(g_notes).sort(),
    angles: g_nodes.map(n => [n.name, g_eth_angles[n.name] || {}]).sort(),
    images: g_images },
  waits: [...g_leaving], pending: [...g_pending_lans].sort(),
  held: dragging ? "something is held by no button" : g_wire &&
        !scene().node.has(g_wire.node.name) ? "a cable drawn from an item gone" :
        g_hover && ![...g_nodes, ...g_lans].includes(g_hover) ?
        "an item gone is under the mouse" : "",
}))()"""
# each place given to an item of the page, and by what, each place sent and its
# answer, each press and release: read after a failure
TRAIL = """(() => {
  if (window.trail) return;
  const t = window.trail = [], was = {};
  const put = (what, name, text) => {
    t.push([Math.round(performance.now()), what, name, text]);
    if (t.length > 6000) t.splice(0, 2000);
  };
  for (const what of ["applyItemPos", "reportItemPos", "startDrag"]) {
    const go = window[what];
    window[what] = (...a) => {
      const it = a[0] && a[0].name ? a[0] : null;
      put(what, it ? it.name : String(a[0]),
          it ? `${it.x} ${it.y}` : a.slice(1).join(" "));
      return go(...a);
    };
  }
  const go = window.send;
  window.send = (url, body) => {
    const place = url === "/ctl/position";
    if (place) put("sent", body.name, `${body.x} ${body.y}`);
    return go(url, body).then(r => {
      if (place) put("answered", body.name, `${body.x} ${body.y}`);
      return r;
    });
  };
  const mouse = e => {
    if (e.type === "mouseleave" && e.target !== canvas) return;
    put(e.type, "the mouse", `button ${e.button} on ${e.target.id ||
        e.target.className || e.target.nodeName}` + (dragging ?
        `, holds ${dragging.name || "a port"}` : ""));
  };
  for (const kind of ["mousedown", "mouseup", "mouseleave", "contextmenu"])
    document.addEventListener(kind, mouse, true);
  const look = () => {
    for (const it of g_nodes.concat(g_lans)) {
      const at = `${Math.round(it.x)} ${Math.round(it.y)}` +
                 (it._locked ? " locked" : "") + (it === dragging ? " held" : "");
      if ((it._locked || it === dragging) && was[it.name] !== at)
        put("is at", it.name, was[it.name] = at);
    }
    requestAnimationFrame(look);
  };
  look();
})()"""
# a point of each kind of thing, in the pixels of the page, seen by the mouse
THINGS = """(() => {
  const r = canvas.getBoundingClientRect(), out = [];
  const put = (kind, name, w) => {
    const p = worldToScreen(w.x, w.y), x = r.left + p.x, y = r.top + p.y;
    if (document.elementFromPoint(x, y) === canvas) out.push([kind, name, x, y]);
  };
  g_nodes.forEach(n => {
    put("item", n.name, n);
    for (let i = 0; i < n.nb_eth; i++)
      if (itemSlot(n, i)) put("port", portName(n, i), ethPos(n, i));
  });
  g_lans.forEach(l => put("lan", l.name, l));
  g_edges.forEach(e => {
    const n = scene().node.get(e.name), l = scene().lan.get(e.lan);
    if (!n || !l) return;
    const p = ethPos(n, e.num);
    put("cable", e.name + " " + e.num, { x: (p.x + l.x) / 2, y: (p.y + l.y) / 2 });
  });
  return out;
})()"""
# the middle of the elements of the page that a press can go to
SEEN = """[...document.querySelectorAll(%s)].filter(e => e.offsetParent ||
  e.closest(".veil,.window,.menu")).map(e => {
    const r = e.getBoundingClientRect();
    return [e.textContent.trim().slice(0, 40), r.left + r.width / 2,
            r.top + r.height / 2];
  }).filter(([t, x, y]) => x > 0 && y > 0 && x < innerWidth && y < innerHeight)"""
# not these: files to give or to take, a kvm, the big ones, the map of a phone
NEVER = re.compile("no image|Virtual|Containers|Other image|Save|c2c|phy|lte|nr|"
                   "tap|bt|sat|Reboot|Unlock|Move to new tab|Desktop|Console|"
                   "Options")
HEADER = ("history", "look", "traffic", "tune", "reach", "map")


def told():
    """what the server has, as the page tells it"""
    t = ftopo()
    items = sorted("%s %s" % (o["name"], "nr" if kind == "lte" and o.get("nr")
                              else kind)
                   for kind in ti._TOPO_KINDS for o in t.get(kind) or ())
    cables = sorted("%s %d %s" % (e["name"], e["num"], lan)
                    for e in t.get("endp") or () for lan in e["lans"])
    text = dump_list()
    return {"items": items, "cables": cables,
            "lans": sorted({c.split()[2] for c in cables}),
            "places": {m[0]: [int(m[1]), int(m[2])] for m in re.findall(
                r"cnf (\S+) x=(-?\d+) y=(-?\d+)", text)},
            "notes": {m[0]: m[1] for m in re.findall(
                r"cnf (\S+) note=(.*)$", text, re.M)}}


def differ(page, server):
    """what is not the same, "" when all is"""
    for what in ("items", "cables", "lans"):
        a, b = page[what], server[what]
        if a != b:
            return "%s: on the page alone %s, on the server alone %s" % (
                what, [x for x in a if x not in b],
                [x for x in b if x not in a])
    for name, (x, y) in server["places"].items():
        at = page["places"].get(name)
        if at and (abs(at[0] - x) > 1.5 or abs(at[1] - y) > 1.5):
            return "%s is at %s on the page, at %s on the server" % (
                name, [round(v) for v in at[:2]] + at[2:], [x, y])
    if set(page["notes"]) != set(server["notes"]):
        return "notes: on the page %s, on the server %s" % (page["notes"],
                                                            server["notes"])
    for name, at in page["places"].items():
        if at[2] == "locked" and name not in server["places"] and \
                name not in page["pending"]:
            return "%s is locked at %s on the page, with no place on the " \
                   "server" % (name, [round(v) for v in at[:2]])
    return page["held"] or (page["waits"] and "%s: asked to go, still there"
                            % page["waits"])


def between(first, page):
    """what two pages show and that is not the same: the kinds, the marks of a
    capture, the colours, the notes, the ports turned, the images"""
    return "; ".join("%s: %s on page 1, %s here" % (
        what, [x for x in a if x not in b], [x for x in b if x not in a])
        for what, a in first["shown"].items()
        for b in [page["shown"][what]] if a != b)


def alike(pages, secs=90):
    """every page as the server, and as the first page, waited for: a cnt
    starts, an undo goes on"""
    end, was = time.time() + secs, None
    while True:
        server = told()
        held = [p.ev(HELD) for p in pages]
        why = ["page %d, %s" % (k, d) for k, d in enumerate((
            differ(h, server) or between(held[0], h) for h in held), 1) if d]
        if not why and server == was:
            return server
        if time.time() > end:
            raise Fail("%d s after the last gesture: %s" % (
                secs, "; ".join(why) or "the net still changes"))
        was = server
        time.sleep(0.3)


def trail(k, p, names):
    """what the page k did of these items and of its mouse"""
    for at, what, name, text in [t for t in p.ev("window.trail || []")
                                 if t[2] in names or t[2] == "the mouse"][-90:]:
        print("      page %d, %d ms: %s %s %s" % (k, at, what, name, text))


class Monkey:
    """one hurried hand on the pages, one on the command line"""

    def __init__(self, play, pages):
        self.play, self.pages, self.p = play, pages, pages[0]
        self.r = random.Random(SEED)
        self.did, self.nb, self.cli = collections.deque(maxlen=40), 0, 0
        self.asked = []

    def say(self, text):
        self.nb += 1
        self.did.append("%d page %d: %s" % (self.nb, self.pages.index(self.p) + 1,
                                            text))

    def things(self, *kinds):
        return [t for t in self.p.ev(THINGS) if t[0] in kinds]

    def one(self, *kinds):
        found = self.things(*kinds)
        return self.r.choice(found) if found else None

    def ground(self):
        wide, high = self.p.ev("[canvas.offsetWidth, canvas.offsetHeight]")
        top = self.p.ev("canvas.getBoundingClientRect().top")
        return [self.r.uniform(80, wide - 80), top + self.r.uniform(60, high - 90)]

    def press_one(self, css, never=None):
        """one of the elements of that kind seen now, "" when there is none"""
        found = [e for e in self.p.ev(SEEN % q(css))
                 if not (never and never.search(e[0]))]
        if not found:
            return ""
        text, x, y = self.r.choice(found)
        self.p.click(x, y)
        return text or css

    # ---- the gestures

    def g_menu(self):
        """a right click, then an entry, the arrows, or Escape"""
        at = self.one("item", "port", "lan", "cable") if self.r.random() < 0.5 \
            else None
        x, y = at[2:] if at else self.ground()
        self.p.click(x, y, button="right")
        what = "right click on %s" % (" ".join(at[:2]) if at else "the ground")
        how = self.r.random()
        if how < 0.8:
            time.sleep(0.05)
            what += ", " + (self.press_one(".menu-item", NEVER) or "no entry")
        elif how < 0.9:
            self.p.key("Escape")
            what += ", Escape"
        self.say(what)

    def g_cable(self):
        a, b = self.one("port"), self.one("port", "item", "lan", "cable")
        if a and b:
            self.p.drag(a[2:], b[2:], steps=self.r.choice((3, 8)))
            self.say("a cable from %s to %s" % (a[1], b[1]))

    def g_taps(self):
        a, b = self.one("port", "lan"), self.one("port", "item", "lan")
        if a and b:
            self.p.click(*a[2:])
            self.p.click(*b[2:])
            self.say("a tap on %s, on %s" % (a[1], b[1]))

    def g_move(self):
        a = self.one("item", "lan", "port")
        if a:
            self.p.drag(a[2:], self.ground(), steps=self.r.choice((2, 6)))
            self.say("%s dragged" % a[1])

    def g_broken(self):
        """a gesture not ended as it should be"""
        a = self.one("item", "port", "lan")
        if not a:
            return
        x, y = self.ground()
        how = self.r.choice(("Escape", "Delete", "right", "out", "wheel", "gone"))
        self.p.move(*a[2:])
        self.p.mouse("mousePressed", *a[2:], "left", 1, "left")
        self.p.move(x, y, held="left")
        if how in ("Escape", "Delete"):
            self.p.key(how)
        elif how == "right":
            self.p.mouse("mousePressed", x, y, "right", 1, "right")
            self.p.mouse("mouseReleased", x, y, "right", 1)
        elif how == "out":
            self.p.move(x, 5, held="left")
            x, y = x, 5
        elif how == "wheel":
            self.p.mouse("mouseWheel", x, y, deltaX=0,
                         deltaY=self.r.choice((-100, 100)))
        else:
            self.line("del", a[1].split()[0])
        self.p.mouse("mouseReleased", x, y, "left", 1)
        self.say("%s dragged, %s meanwhile" % (a[1], how))

    def g_twice(self):
        a = self.one("item", "port", "lan")
        if a:
            self.p.click(*a[2:], twice=True)
            self.say("a double click on %s" % a[1])

    def g_panel(self):
        how = self.press_one(".cross")
        if how:
            self.say("a panel closed")

    def g_header(self):
        name = self.r.choice(HEADER)
        # where it is, under a dialog too
        self.p.click(*self.p.ev("""(r => [r.left + r.width / 2, r.top + 9])(
            document.getElementById("%s-btn").getBoundingClientRect())""" % name))
        self.say("the button %s" % name)

    def g_dialog(self):
        """what a dialog asks, typed, or given up"""
        if not self.p.ev('!!document.querySelector(".veil")'):
            return
        text = self.r.choice(("a note", "<b>x</b> & \"y\"", "1 1", "", "élan ✓"))
        if self.p.ev('!!%s.querySelector("input.field")' % TOP):
            self.p.fill(text)
        said = self.press_one(".veil .btn", re.compile("Delete all|File"))
        self.say("in the dialog %r, %s" % (text, said))

    def g_key(self):
        key = self.r.choice(("Delete", "Delete", "z", "Escape", "ArrowDown",
                             "Enter"))
        at = self.one("item", "lan")
        if at:
            self.p.move(*at[2:])
        self.p.key(key, CTRL if key == "z" else 0)
        if key == "Delete" and self.r.random() < 0.4:
            self.p.key(key)
        self.say("the key %s over %s" % (key, at[1] if at else "nothing"))

    def g_undo(self):
        if self.press_one("#said .btn"):
            self.say("the button beside the line said")

    def g_view(self):
        x, y = self.ground()
        if self.r.random() < 0.5:
            self.p.wheel(x, y, self.r.choice((-200, -100, 100, 200)))
        else:
            self.p.drag((x, y), self.ground(), steps=3)
        self.say("the view")

    def g_again(self):
        self.p.go(self.p.url)
        self.p.ready()
        self.p.ev(TRAIL)
        self.say("the page loaded again")

    def line(self, *words):
        """a line of cloonix, its answer not waited for"""
        self.did.append("   cloonix cli %s %s" % (NET, " ".join(words)))
        self.asked.append(subprocess.Popen(
            CLOONIX + ["cli", NET, *words], stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))

    def g_line(self):
        names = [o.split()[0] for o in self.p.ev(HELD)["items"]]
        how = self.r.choice(("add", "nat", "del", "plug", "unplug", "place",
                             "note"))
        name = self.r.choice(names) if names else "tisubGany"
        self.cli += 1
        self.line(*{
            "add": ("add", "cnt", "tisubGscnt%d" % self.cli, "eth=2", CNT_ROOTFS),
            "nat": ("add", "nat", "tisubGsnat%d" % self.cli),
            "del": ("del", name),
            "plug": ("plug", name, "eth0", "tisubGl%d" % self.r.randrange(3)),
            "unplug": ("unplug", name, "eth0"),
            "place": ("cnf", name, "x=%d" % self.r.randrange(-300, 300),
                      "y=%d" % self.r.randrange(-300, 300)),
            "note": ("cnf", name, "note=line %d" % self.cli)}[how])

    def burst(self):
        self.p = self.r.choice(self.pages)
        some = [(self.g_menu, 6), (self.g_cable, 4), (self.g_taps, 1),
                (self.g_move, 3), (self.g_broken, 3), (self.g_twice, 2),
                (self.g_panel, 2), (self.g_header, 1), (self.g_dialog, 4),
                (self.g_key, 3), (self.g_undo, 1), (self.g_view, 1),
                (self.g_line, 3), (self.g_again, 0.3)]
        gestures, weights = zip(*some)
        for _ in range(self.r.randrange(8, 16)):
            self.r.choices(gestures, weights)[0]()
        for p in self.pages:                    # the hands off
            self.p = p
            for _ in range(8):
                if not p.ev('!!document.querySelector(".veil,.menu")'):
                    break
                p.key("Escape")
            p.move(5, 5)
        for one in self.asked:
            one.wait(120)
        self.asked = []

    def fewer(self):
        items = [o.split()[0] for o in told()["items"]]
        if len(items) > MOST:
            self.did.append("   some items deleted, the net is large")
            for name in self.r.sample(items, len(items) - MOST // 2):
                cli("del", name, quiet=True)


class Crossings:
    """two things that cross, one at a time"""

    def __init__(self, play):
        self.p = play.p

    def machine(self, name, eth="v"):
        add_cnt(name, eth)
        self.p.wait("%s on the canvas" % name, "scene().node.has(%s)" % q(name))
        return self.p.at(name)

    def gone(self, name):
        delete(name)
        self.p.wait("%s off the canvas" % name, "!scene().node.has(%s)" % q(name))

    def quiet(self, what):
        """no box of refusal, the page as the server"""
        alike([self.p], 30)
        said = self.p.ev("(%s || {textContent: ''}).textContent" % TOP)
        if said:
            raise Fail("%s: the page says '%s'" % (what, said))

    def first_cable(self):
        """a lan of the menu, locked, keeps its place at its first cable"""
        p = self.p
        self.machine(A)
        p.ground_menu("lan")
        lan = p.wait("the lan added", "(g_lans[0] || {}).name")
        p.menu(p.at(lan), "Lock into place")
        spot = ("(l => l && [Math.round(l.x), Math.round(l.y), !!l._locked])"
                "(scene().lan.get(%s))" % q(lan))
        was = p.wait("the lan locked", "(s => s && s[2] && s)(%s)" % spot)
        must(cli("plug", A, "eth0", lan), "plug")
        p.wait("the cable on the page", "g_edges.length === 1")
        now = p.ev(spot)
        if now != was:
            raise Fail("%s was at %s, locked; with its first cable it is at %s"
                       % (lan, was, now))
        self.quiet("a first cable")

    def lan_alone(self):
        """a lan with no cable yet deleted: no undo, the text of a net has not
        this lan and an undo would say so in a box"""
        p = self.p
        self.machine(A)
        p.ground_menu("lan")
        lan = p.wait("the lan added", "(g_lans[0] || {}).name")
        was = p.ev("g_undo.length")
        p.move(*p.at(lan))
        p.key("Delete")
        p.wait("the lan gone", "!g_lans.length")
        if p.ev("g_undo.length") != was:
            raise Fail("an undo is offered for a lan that no text of the net has")
        self.quiet("a lan with no cable deleted")

    def place_again(self):
        """a place of this page that the server has not, however it came: told
        again, both have it"""
        p = self.p
        self.machine(A)
        must(cli("cnf", A, "x=300", "y=200"), "cnf x= y=")
        p.wait("its place there", "scene().node.get(%s).x === 300" % q(A), 10)
        p.ev("(scene().node.get(%s).x = 420, 1)" % q(A))
        self.quiet("a place that the server has not")
        at = told()["places"].get(A)
        if at != [420, 200]:
            raise Fail("the page has %s at 420 200, the server at %s" % (A, at))

    def under_the_mouse(self):
        """an item deleted by another, the mouse on it, then the key Delete"""
        p = self.p
        p.move(*self.machine(A))
        p.wait("the item under the mouse", "!!g_hover")
        self.gone(A)
        p.key("Delete")
        self.quiet("Delete on an item gone")

    def held(self):
        """an item deleted by another while it is dragged"""
        p = self.p
        x, y = self.machine(A)
        self.machine(B)
        p.move(x, y)
        p.mouse("mousePressed", x, y, "left", 1, "left")
        p.move(x + 60, y + 40, held="left")
        self.gone(A)
        p.move(x + 90, y + 60, held="left")
        p.mouse("mouseReleased", x + 90, y + 60, "left", 1)
        self.quiet("an item gone let go")
        kept = [l for l in dump_list().splitlines() if A in l]
        if kept:
            raise Fail("%s is gone and the server keeps: %s" % (A, kept))

    def pressed(self):
        """an item placed by another while the mouse presses it, let go at one
        pixel from there: where the other put it, not under the mouse"""
        p = self.p
        x, y = self.machine(A)
        p.move(x, y)
        p.mouse("mousePressed", x, y, "left", 1, "left")
        must(cli("cnf", A, "x=300", "y=200"), "cnf x= y=")
        p.wait("its place there", "scene().node.get(%s).x === 300" % q(A), 10)
        p.move(x + 1, y, held="left")
        p.mouse("mouseReleased", x + 1, y, "left", 1)
        self.quiet("an item pressed and placed by another")

    def selected(self):
        """the canvas in a selection of the page, as a double click leaves it:
        the browser drags no text in place of the item, the release comes"""
        p = self.p
        at = self.machine(A)
        to = p.empty_place()
        p.ev("(getSelection().selectAllChildren(document.body), 1)")
        p.drag(at, to, steps=4)
        p.wait("the item let go", "!dragging", 5)
        p.ev("(getSelection().removeAllRanges(), 1)")
        now = p.at(A)
        if abs(now[0] - to[0]) > 5 or abs(now[1] - to[1]) > 5:
            raise Fail("dragged to %d %d, it is at %d %d" % (*to, *now))
        self.quiet("an item dragged, the canvas selected")

    def release_lost(self):
        """a release the page never had: let go at the next move of the mouse"""
        p = self.p
        x, y = self.machine(A)
        p.move(x, y)
        p.mouse("mousePressed", x, y, "left", 1, "left")
        p.move(x + 60, y + 40, held="left")
        p.move(x + 90, y + 60)
        p.wait("the item let go", "!dragging", 5)
        p.mouse("mouseReleased", x + 90, y + 60, "left", 1)
        self.quiet("an item whose release was lost")

    def half_drawn(self):
        """a port tapped, its machine deleted by another, then another port"""
        p = self.p
        self.machine(A)
        self.machine(B)
        p.click(*p.at(A, 0))
        p.wait("a cable begun", "!!g_wire")
        self.gone(A)
        p.wait("the cable of a machine gone given up", "!g_wire", 5)
        p.click(*p.at(B, 0))
        p.key("Escape")
        self.quiet("a cable from a machine gone")

    def delete_twice(self):
        """the key Delete twice, one undo brings the item back"""
        p = self.p
        p.move(*self.machine(A))
        p.key("Delete")
        p.key("Delete")
        p.wait("the item gone", "!scene().node.has(%s) && !g_leaving.size"
               % q(A))
        self.quiet("Delete twice")
        p.key("z", CTRL)
        p.wait("the item back by one undo", "scene().node.has(%s)" % q(A), 60)
        self.quiet("the undo")

    def placed_in_a_glide(self):
        """a place given while Tidy moves the items is the place it has"""
        p = self.p
        for name in (A, B, C):
            self.machine(name)
        p.ev("(tidy(false), 1)")
        must(cli("cnf", A, "x=700", "y=-500"), "cnf x= y=")
        p.wait("the glide of Tidy over", "g_tidied")
        p.ev("(tidy(false), applyItemPos(%s, 600, -400), 1)" % q(B))
        p.wait("its x there", "scene().node.get(%s).x === 600" % q(B), 10)
        must(cli("cnf", B, "x=600", "y=-400"), "cnf x= y=")
        self.quiet("a place given in a glide")

    def name_again(self):
        """a name deleted then given again: no place nor note of the first"""
        p = self.p
        self.machine(A)
        must(cli("cnf", A, "x=700", "y=-500"), "cnf x= y=")
        must(cli("cnf", A, "note=the first"), "cnf note=")
        p.wait("its place and its note", "g_notes[%s] && scene().node.get(%s).x"
               " === 700" % (q(A), q(A)))
        self.machine(B)
        self.gone(A)
        p.open()
        self.machine(A)
        at = p.ev("(n => [Math.round(n.x), Math.round(n.y), !!n._locked, "
                  "g_notes[n.name] || ''])(scene().node.get(%s))" % q(A))
        if at[2] or at[3]:
            raise Fail("a new %s has the place or the note of the one deleted: "
                       "%s" % (A, at))
        self.quiet("a name again")

    def undo_a_nat(self):
        """what is no machine, alone in its net, comes back by an undo too"""
        p = self.p
        must(cli("add", "nat", "tisubN"), "add nat")
        p.move(*p.at("tisubN"))
        p.key("Delete")
        p.wait("the nat gone", "!g_nodes.length")
        p.button("Undo")
        p.wait("the nat back by the undo", "scene().node.has('tisubN')", 20)
        self.quiet("the undo of a nat alone")

    def console_shut(self):
        """a terminal that still writes as it is closed: no error, the step
        looks at the console of the page"""
        self.p.ev("""(async () => {
          const wait = ms => new Promise(ok => setTimeout(ok, ms));
          for (let k = 0; k < 10; k++) {
            const box = el("div", "width:400px;height:200px");
            const term = new Terminal(TERM_OPTS);
            document.body.append(box);
            term.open(box);
            await wait(60);
            termEnd(term, window);
            term.write("a line\\r\\n".repeat(60));
            await wait(60);
            box.remove();
          }
        })()""")

    def shark_twice(self):
        """two pages open the same capture at once: one webshark runs"""
        p = self.p
        self.machine(A, "s")
        p.ev("""Promise.all([1, 2, 3].map(k => fetch("/ctl/start?sock=sock_%s_0"
                + "&snf_sock=%s_0&page=" + k))).then(() => 1)""" % (A, A))
        for _ in range(20):             # those that are being stopped
            left = pgrep("webshark.*sock_%s_0" % A)
            if len(left) == 1:
                break
            time.sleep(0.5)
        else:
            raise Fail("%d websharks of one capture run: %s" % (len(left), left))
        p.ev("fetch('/ctl/stop?sock=sock_%s_0').then(() => 1)" % A)
        wait_true("no webshark after its stop", lambda: not pgrep(
            "webshark.*sock_%s_0" % A), 10)

    def shark_shut(self):
        """a webshark closed at once: none runs on the server"""
        p = self.p
        self.machine(A, "s")
        # the server is slow to answer: the cross comes before
        p.ev("""(() => { const f = window.fetch, one = window.answered = [];
          window.fetch = (...a) => f(...a).then(r => new Promise(ok =>
            setTimeout(() => { one.push(a[0]); ok(r); }, 1500)));
          return 1; })()""")
        p.click(*p.at(A, 0), twice=True)
        p.press("the cross of the webshark", '(Object.values(g_webshark_panels)'
                '[0] || {panel: document}).panel.querySelector(".cross")')
        p.wait("the capture answered", 'answered.includes('
               '"/ctl/wireshark-start")')
        try:
            p.wait("a webshark started", "answered.some(u => "
                   "u.startsWith('/ctl/start'))", 5)
        except Fail:
            pass                        # not asked, the panel was closed
        for _ in range(20):             # one that is being stopped
            left = pgrep("webshark.*sock_%s_0" % A)
            if not left:
                break
            time.sleep(0.5)
        else:
            raise Fail("a webshark runs for a panel closed: %s" % left)
        self.quiet("a webshark closed at once")


def shut(page):
    """its tab closed: sent to another address, chromium keeps its websockets"""
    page.browser.call("Target.closeTarget", {"targetId": page.target})


def together(play):
    """two pages, the same gesture at the same instant, then one asleep"""
    # names of gestures at random: what the server refuses is a kind known
    a, b, c = "tisubGscnt91", "tisubGscnt92", "tisubGscnt93"
    one, two = pages = play.p, play.window()
    two.open()

    def there(what):
        """the pages as the server, a refusal read and closed"""
        for p in pages:
            p.key("Escape")
        try:
            alike(pages, 40)
        except Fail as err:
            raise Fail("%s by two pages at once: %s" % (what, err))
        for p in pages:
            p.wrong(*REFUSED)

    def both(js):
        for p in pages:
            p.browser.send("Runtime.evaluate", {"expression": js}, p.session)

    try:
        for name in (a, b):
            add_cnt(name, "vv")
        for p in pages:
            p.wait("the machines on the canvas", "g_nodes.length === 2")
        spots = [p.at(a) for p in pages]
        for p, (x, y) in zip(pages, spots):
            p.move(x, y)
            p.mouse("mousePressed", x, y, "left", 1, "left")
        for k in (1, 2, 3):
            for p, (x, y), way in zip(pages, spots, (1, -1)):
                p.move(x + 30 * k * way, y + 25 * k, held="left", steps=1)
        for p in pages:
            p.mouse("mouseReleased", p.x, p.y, "left", 1)
        there("an item dragged")
        both("wireMake({ node: scene().node.get(%s), ethIdx: 0 }, "
             "{ node: scene().node.get(%s), ethIdx: 0 })" % (q(a), q(b)))
        there("a cable")
        for p, text in zip(pages, ("from the first", "from the second")):
            p.browser.send("Runtime.evaluate", {
                "expression": "post('/ctl/note', { name: %s, txt: %s })"
                % (q(a), q(text))}, p.session)
        there("a note")
        both("itemDelete(scene().node.get(%s))" % q(a))
        there("an item deleted")
        two.call("Page.setWebLifecycleState", {"state": "frozen"})
        must(cli("cnf", b, "x=-250", "y=150"), "cnf x= y=")
        must(cli("cnf", b, "note=while it sleeps"), "cnf note=")
        add_cnt(c, "s")
        must(cli("plug", c, "eth0", "tisubGl"), "plug")
        time.sleep(5)
        two.call("Page.setWebLifecycleState", {"state": "active"})
        there("a page awake again")
    finally:
        shut(two)


def left(play):
    """a page that goes with its panels open: the threads and the programs of
    the web server are again what they were, a webshark aside"""
    p, pids = play.p, ti.pids_of("cloonix-gui-server", "/%s/snf " % NET)
    if not pids:
        print("      (the web server is not on this host, not checked)")
        return

    def held():
        with open("/proc/%s/status" % pids[0]) as f:
            nb = int(re.search(r"Threads:\s*(\d+)", f.read()).group(1))
        run = subprocess.run(["ps", "--ppid", pids[0], "-o", "args="],
                             capture_output=True, text=True).stdout
        return nb, sorted(line for line in run.splitlines()
                          if "webshark" not in line)

    add_cnt(A, "s")
    wait_answer(A)
    p.at(A)
    was, seen = held(), ti.web_conns()
    for _ in range(2):
        two = play.window()
        two.open()
        two.click(*two.at(A), twice=True)
        two.ev("openCapture(%s, 0)" % q(A))
        two.wait("a console and a webshark", "Object.keys(g_ssh_panels).length"
                 " && Object.keys(g_webshark_panels).length")
        two.wait("a prompt", '/[#$]\\s*$/.test(%s.querySelector(".xterm-rows")'
                 '.textContent.replace(/\\u00a0/g, " ").trim())' % (SHELL % q(A)))
        full = held()
        if len(full[1]) <= len(was[1]):
            raise Fail("a console open: no program of the web server for it: "
                       "%s" % full[1])
        two.wrong(GONE, *REFUSED)
        shut(two)
    end = time.time() + 60
    while True:
        now = held()
        if now[0] <= was[0] + ti.web_aside(seen) and now[1] == was[1]:
            break
        if time.time() > end:
            raise Fail("60 s after two pages left, the web server has %d "
                       "threads, %d before them; programs: %s, before: %s" % (
                           now[0], was[0], now[1], was[1]))
        time.sleep(0.5)


def settled(pages):
    """alike, or a difference that is known, told: a place given again to the
    server, the pages loaded again, all is alike"""
    try:
        alike(pages)
        return
    except Fail as err:
        what = str(err).split("last gesture: ")[-1]
        if not all(KNOWN.search(w) for w in what.split("; ")):
            raise
    print("      known, put right: %s" % what)
    for name, x, y in sorted({LOST.search(w).groups() for w in
                              what.split("; ") if LOST.search(w)}):
        must(cli("cnf", name, "x=" + x, "y=" + y), "cnf x= y=")
    for p in pages:
        p.go(p.url)
        p.ready()
        p.ev(TRAIL)
    alike(pages)


def monkey(play):
    erase(NET)
    other = play.window()
    other.open()
    m = Monkey(play, [play.p, other])
    for p in m.pages:
        p.ev(TRAIL)
        p.warned = []                   # place_again made one on purpose
    print("      PAGE_MONKEY_SEED=%d" % SEED)
    end, nb = time.time() + SECS, 0
    try:
        while time.time() < end:
            m.burst()
            settled(m.pages)
            nb += 1
            for k, p in enumerate(m.pages, 1):
                again, p.warned = [w for w in p.warned if "told again" in w], []
                for line in again:
                    print("      page %d, %s" % (k, line))
                    trail(k, p, line.split())
            for p in m.pages:
                wrong = p.wrong(*SAID)
                if wrong:
                    raise Fail("%d fault(s) said by the page:\n%s"
                               % (len(wrong), "\n".join(wrong)))
            m.fewer()
    except Fail as err:
        for k, p in enumerate(m.pages, 1):
            p.shot("monkey_%d" % k)
            for line in p.wrong(*SAID):
                print("      said by page %d: %s" % (k, line))
            trail(k, p, re.findall(r"[\w-]+", str(err)))
        raise Fail("%s\nthe seed: PAGE_MONKEY_SEED=%d; the last gestures:\n  %s"
                   % (err, SEED, "\n  ".join(m.did)))
    print("      %d gestures in %d bursts, the pages as the server after each"
          % (m.nb, nb))


def swept(p):
    """what no del all takes: the lans that wait for a cable, the websharks of
    a page loaded again"""
    try:
        erase(NET)
    except Fail:
        print("      an undo of the last burst put the net back meanwhile")
        erase(NET)
    p.ev("Promise.all(g_pending_lans.map(n => send('/ctl/del-lan', { name: n })))"
         ".then(() => 1)")
    run = subprocess.run(["pgrep", "-af", "webshark -f"], capture_output=True,
                         text=True).stdout
    for sock in re.findall(r"/%s/\S*(sock_\S+)" % NET, run):
        p.ev("fetch('/ctl/stop?sock=%s').then(() => 1)" % sock)
    p.wait("an empty canvas", "!g_nodes.length && !g_lans.length")
    wrong = [f for q in list(p.browser.pages.values())
             for f in q.wrong(*SAID)]
    if wrong:
        raise Fail("said by a page at the end:\n%s" % "\n".join(wrong))


def sub_page_monkey():
    browser = Browser()
    try:
        erase(NET)
        play = Play(browser)
        login = play.step("login", play.login, ("status of 401", "CERT",
                                                "Content Security Policy"))
        steps(login)
        one = Crossings(play)
        steps(*[play.step(name, getattr(one, name)) for name in (
            "first_cable", "lan_alone", "place_again", "under_the_mouse",
            "held", "pressed", "selected", "release_lost", "half_drawn",
            "delete_twice", "placed_in_a_glide", "name_again", "undo_a_nat",
            "console_shut", "shark_shut", "shark_twice")],
              play.step("together", lambda: together(play), REFUSED),
              play.step("left", lambda: left(play)),
              ("monkey", lambda: monkey(play)),
              ("swept", lambda: swept(play.p)), mend=play.mend)
    finally:
        browser.close()
        erase(NET)


if __name__ == "__main__":
    run("a hurried user on the canvas", sub_page_monkey)

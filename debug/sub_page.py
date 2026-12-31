#!/usr/bin/env python3
"""sub_page - the canvas and webshark in a true browser, by true presses of its
mouse and its keyboard: a chromium with no window (browser.py), skipped where
there is none. What is done on the page is looked for on the server by the
command line, what is done on the server is looked for on the page.

  login     the certificate refused, then accepted as a user does; a wrong
            password; the net, empty, says how to begin; a script written
            in the page does not run
  build     two containers by the menus and the Options; a cable drawn from
            port to port; a ping refused for want of an address, Give
            addresses in its card: they ping; none again: Reach says it, Give
            addresses beside: its squares are green
  gestures  an item dragged, the view dragged, the wheel, Tidy; the key
            Delete, Ctrl-Z, Undo; a port tapped then a machine; a machine with
            no free port; a port turned; the menu by the arrows
  shell     a double click: a command typed, its output drawn; a word selected
            and pasted; its panel moved, larger, in a tab of its own and back,
            the shell the same; a console by the menu
  webshark  Sniff on in the menu of a port: rows; one opened, its tree, its
            bytes; the arrows, a filter, a wrong one, Clear, Stop, both Saves;
            its program killed: said
  ping      Follow a ping to.., the cable cut: where it dies, why; Reach, its
            red squares, a click on one; mended
  words     a note, Caps, each with a mistake then right, Info, Lock, History
            saved as a script, Tune, light and dark
  rates     Traffic, Plot the rate, PcapRec: a pcap on the server
  items     nat, a2b, lan, tap, sat, lte, nr, bt and c2c by the menu, none out
            of the view: Publish, a slider, a profile, STP, a setting of a sat
            and one refused, Mac mangle, a c2c to no net; the satellite and
            the air of the nr in webshark, their ladder; Delete all
  map       a machine placed by its line, dragged, on a route
  lab       Edit lab, Say it only, Apply, its tests, Check; Save the lab,
            dropped on the page; the picture, svg and png
  demo      Take a first network from the page of an empty net: its tests hold,
            its steps, a line to try, Commands, the comments saved; a ping
            across its slow line; a demo of the list; Stop and delete
  desktop   of a kvm, its screen drawn, its serial line; skipped with no kvm
  two       two windows of one net: an item, a place, a note, a look come
  finger    the page of a phone: a tap, a finger held, one that moves, two
  lost      the net stopped: said, with what starts it; started: the page is
            back by itself, on the net as it is

At the end of each step: no exception, no error in the console, no resource
refused by the browser. PAGE_STEPS="login build" plays those only; PAGE_SHOTS
is a directory for a picture at each; PAGE_COVER a file for the functions of
the pages that no step ran.
"""
from sublib import *
from browser import Browser, Page, CTRL

A, B, C, K = "tisubPc1", "tisubPc2", "tisubPc3", "tisubPk"
SCRIPT = "tisub_page"
q = json.dumps


def wait_true(what, fn, secs=40):
    end = time.time() + secs
    while True:
        got = fn()
        if got:
            return got
        if time.time() > end:
            raise Fail("%s: not in %d s" % (what, secs))
        time.sleep(0.3)


def lans_of(name):
    """{number of the interface: its lan} on the server"""
    return {e["num"]: " ".join(e["lans"]) for e in ftopo().get("endp") or ()
            if e["name"] == name and e["lans"]}


def commands():
    return dump_list()


def address_of(name):
    m = re.search(r"inet (\S+)/", ssh(name, "ip -4 -o addr show dev eth0"))
    if not m:
        raise Fail("%s eth0 has no address" % name)
    return m.group(1)


def on_server(what, words, there=True):
    wait_true("%s: '%s' %sin dump commands" % (what, words,
                                               "" if there else "not "),
              lambda: (words in commands()) == there)


# an item, or a port, where it is on the screen once nothing moves
AT = """(() => {
  const it = scene().node.get(%s) || scene().lan.get(%s), num = %s;
  if (!it || g_fit_anim || g_layout_anim_id !== null) return null;
  const w = num < 0 ? it : ethPos(it, num), p = worldToScreen(w.x, w.y);
  const r = canvas.getBoundingClientRect();
  return [r.left + p.x, r.top + p.y];
})()"""
# the part of the pixels drawn around there
INK = """((x, y, half) => {
  const r = canvas.getBoundingClientRect(), s = 2 * half * g_dpr;
  const d = ctx.getImageData((x - r.left - half) * g_dpr,
                             (y - r.top - half) * g_dpr, s, s).data;
  let n = 0;
  for (let i = 3; i < d.length; i += 4) if (d[i] > 40) n++;
  return n / (d.length / 4);
})(%f, %f, %d)"""
MENU = ('[...document.querySelectorAll(".menu-item")].filter(e => '
        'e.offsetParent).find(e => e.firstChild.textContent.trim()'
        '.startsWith(%s))')
BUTTON = ('[...document.querySelectorAll(".btn")].filter(e => e.offsetParent '
          '|| e.closest(".veil,.window")).reverse().find(e => '
          'e.textContent.trim().startsWith(%s))')
TOP = '[...document.querySelectorAll(".veil")].pop()'
SHELL = ('(Object.values(g_ssh_panels).filter(p => p.vmKey === %s)'
         '.pop() || {}).panel')
SCREEN = '%s.querySelector(".xterm-screen")'
SHARK = ('(Object.values(g_webshark_panels)[0] || {panel: document}).panel'
         '.querySelector("iframe").contentDocument')


class Canvas(Page):
    def open(self):
        """The page of the net, loaded, its net there."""
        self.go(self.url)
        self.ready()

    def ready(self, secs=60):
        self.wait("the page connected to the net", 'typeof g_net !== '
                  '"undefined" && !!g_net && g_topo_ws && '
                  'g_topo_ws.readyState === 1 && !g_cleared && !(g_overlay && '
                  'g_overlay.style.display !== "none")', secs)

    def at(self, name, num=-1):
        """where it is once it is the same twice, a glide being over"""
        js, was = AT % (q(name), q(name), num), None
        while True:
            now = self.wait("%s at rest on the canvas" % name, js)
            if now == was:
                break
            was = now
            time.sleep(0.12)
        if not self.ev("document.elementFromPoint(%f, %f) === canvas"
                       % tuple(now)):
            raise Fail("%s is at %d %d, not where a mouse finds it"
                       % (name, *now))
        return now

    def drawn(self, name, half=8):
        x, y = self.at(name)
        ink = self.ev(INK % (x, y, half))
        if ink < 0.3:
            raise Fail("%s: nothing drawn at %d %d, %.2f" % (name, x, y, ink))

    def empty_place(self):
        """a point of the ground, away from everything"""
        return self.wait("a free place of the ground", """(() => {
          const r = canvas.getBoundingClientRect();
          for (let y = 60; y < r.height - 90; y += 30)
            for (let x = r.width - 60; x > 60; x -= 30) {
              const w = screenToWorld(x, y);
              if (![...g_nodes, ...g_lans].some(it => Math.hypot(it.x - w.x,
                    it.y - w.y) * g_zoom < 110) && !edgeAt(w.x, w.y) &&
                  document.elementFromPoint(r.left + x, r.top + y) === canvas)
                return [r.left + x, r.top + y];
            }
        })()""")

    def pick(self, *labels):
        for label in labels:
            self.press("the menu, %s" % label, MENU % q(label))

    def menu(self, at, *labels):
        """the right button there, then these entries"""
        self.click(*at, button="right")
        self.menu_there()
        self.pick(*labels)

    def menu_there(self):
        self.wait("a menu", '(m => !!m && getComputedStyle(m).visibility === '
                  '"visible")(document.querySelector(".menu"))')

    def ground_menu(self, *labels):
        """what was just added may be drawn there meanwhile: again then"""
        for _ in range(5):
            self.click(*self.empty_place(), button="right")
            self.menu_there()
            if self.ev("!!" + MENU % q(labels[0])):
                break
            self.key("Escape")
            time.sleep(0.5)
        self.pick(*labels)

    def button(self, text, **how):
        self.press("the button %s" % text, BUTTON % q(text), **how)

    def header(self, name):
        self.press("the button %s of the header" % name,
                   'document.getElementById("%s-btn")' % name)

    def ask(self, text, button="OK"):
        """a line typed in the dialog, its button"""
        self.press("the box of the dialog", TOP + '.querySelector("input")')
        self.fill(text)
        self.button(button)

    def asked_no_more(self):
        self.wait("the dialog closed", '!document.querySelector(".veil")')

    def refused(self, words):
        """a box of the page says no, with these words; closed"""
        self.wait("a refusal that says %s" % words, '(%s||{textContent:""})'
                  '.textContent.includes(%s)' % (TOP, q(words)))
        self.button("OK")

    def term(self, name, words, secs=40):
        self.wait("'%s' in the terminal of %s" % (words, name),
                  '%s.querySelector(".xterm-rows").textContent.replace('
                  '/\\u00a0/g, " ").includes(%s)' % (SHELL % q(name),
                                                     q(words)), secs)

    def close_panel(self, js):
        self.press("the cross of the panel",
                   '%s.querySelector(".cross")' % js)


class Play:
    """the steps, on one browser and its first window"""

    def __init__(self, browser):
        self.b, self.w, self.seen = browser, Web(), {}
        self.p = self.window()

    def window(self, target=None):
        if not target:
            target = self.b.call("Target.createTarget", {
                "url": "about:blank", "newWindow": True})["targetId"]
        p = Canvas(self.b, target)
        p.url = "https://%s/" % self.w.host
        return p

    def pair(self):
        """what the step before left when it passed: A and B, their cable,
        their addresses"""
        if not (in_topo(A) and in_topo(B)):
            clean(A, B)
            for k, name in enumerate((A, B), 10):
                add_cnt(name, "vv")
                must(cli("plug", name, "eth0", "tisubPn"), "plug %s" % name)
                wait_answer(name)
                address(name, 0, "10.0.0.%d/24" % k)
        self.p.wait("the two machines on the canvas", "[%s, %s].every(n => "
                    'scene().node.has(n) && g_vm_states[n] === "up")'
                    % (q(A), q(B)), 60)

    def step(self, name, fn, expected=(), pair=False):
        """fn, then what the page says of itself; pair: it stands on A and B,
        an empty net otherwise"""
        def played():
            t = time.time()
            if COVER:
                self.p.cover_start()
            try:
                if pair:
                    self.pair()
                elif self.p.asked:
                    erase(NET)
                    self.p.wait("an empty net", "!g_nodes.length")
                fn()
            except Fail as err:
                self.p.shot(name + "_failed")
                raise Fail("%s\nthe page said: %s" % (
                    err, "; ".join(self.p.wrong(*expected)) or "nothing"))
            self.p.shot(name)
            wrong = self.p.wrong(*expected)
            if COVER:
                self.p.cover(self.seen)
            if wrong:
                raise Fail("%d fault(s) said by the page:\n%s"
                           % (len(wrong), "\n".join(wrong)))
            print("      %.1f s" % (time.time() - t))
        return name, played

    def mend(self):
        """an empty net, the page loaded again"""
        erase(NET)
        if self.p.asked < 3:
            raise Fail("not logged in, no page for the steps after")
        self.p.open()
        self.p.wrong()

    # ------------------------------------------------------------- the steps

    def login(self):
        p = self.p
        why = p.go(p.url)
        if "CERT" not in why:
            raise Fail("the certificate, signed by nobody: %s" % (why or
                       "the browser said nothing"))
        p.call("Fetch.enable", {"handleAuthRequests": True,
                                "patterns": [{"urlPattern": "*"}]})
        p.login = (NET, "tisub-wrong")
        link = 'document.getElementById("proceed-link")'
        try:
            for _ in range(10):         # a page that takes a click late
                p.press("Advanced", 'document.getElementById("details-button")',
                        10)
                time.sleep(0.5)
                if p.ev("!!%s.offsetHeight" % link):
                    break
            p.press("Proceed", link, 10)
        except Fail as err:
            p.shot("certificate")
            raise Fail("%s, %s: %s" % (why, err, " ".join(
                p.ev("document.body.innerText")[:600].split())))
        wait_true("the password asked again after a wrong one",
                  lambda: p.asked >= 2)
        if p.wait("a page", 'document.readyState === "complete" && '
                  '(document.querySelector("canvas") ? 1 : 2)') != 2:
            raise Fail("the canvas came with a wrong password")
        p.login = (NET, self.w.passwd)
        p.go(p.url)
        p.ready()
        if p.asked != 3:
            raise Fail("the password asked %d times, 3 wanted" % p.asked)
        p.call("Fetch.disable")
        p.wait("the net in the header",
               'document.getElementById("status").textContent === %s' % q(NET))
        p.wait("the two buttons of an empty net",
               'document.querySelectorAll("#welcome .btn").length === 2')
        x, y = p.ev("(r => [r.left + r.width / 2, r.top + r.height / 2])"
                    "(canvas.getBoundingClientRect())")
        if p.ev(INK % (x, y - 44, 60)) < 0.02:
            raise Fail("nothing written on the canvas of an empty net")
        # the header of the page keeps a script written in it from running;
        # what the browser refuses is heard here
        p.ev("""(() => {
          const s = document.createElement("script");
          s.textContent = "window.tisub = 1";
          document.body.appendChild(s); })()""")
        if p.ev("!!window.tisub"):
            raise Fail("a script written in the page ran: no more "
                       "Content-Security-Policy")
        wait_true("the refusal of the browser heard", lambda: [
            f for f in p.faults if "Content Security Policy" in f], 10)

    def containers(self, prefix, eths):
        """the menu of the ground proposes containers of the image of the
        tests, of that name, with these ports"""
        p = self.p
        p.click(*p.empty_place(), button="right")
        p.menu_there()
        if p.ev("!!" + MENU % q("Containers instead")):
            p.pick("Containers instead")
        if not p.ev("!!" + MENU % q("Add " + CNT_ROOTFS)):
            p.move(*p.spot("Other image", MENU % q("Other image")))
            p.pick(CNT_ROOTFS)
        p.pick("Options")
        for label, text in (("name", prefix), ("eth", str(eths))):
            p.press("%s of the options" % label, '[...%s.querySelectorAll('
                    '".row")].find(e => e.textContent.startsWith(%s))'
                    '.querySelector("input")' % (TOP, q(label)))
            p.fill(text)
        p.button("OK")
        p.asked_no_more()

    def two(self):
        """A and B, containers of two ports, joined by a cable of eth0"""
        p = self.p
        self.containers("tisubPc", 2)
        for name in (A, B):
            if not in_topo(name):
                p.ground_menu("Add " + CNT_ROOTFS)
                wait_topo(name, True)
        p.wait("their agents answer", "[%s, %s].every(n => scene().node.has(n)"
               ' && g_vm_states[n] === "up")' % (q(A), q(B)), 60)
        p.drag(p.at(A, 0), p.at(B, 0))
        wait_true("the cable on the server", lambda: lans_of(A) and
                  lans_of(A) == lans_of(B))

    def build(self):
        p = self.p
        # on an empty net the left button opens the menu too
        p.click(*p.empty_place())
        p.wait("the menu by the left button",
               '!!document.querySelector(".menu")')
        p.key("Escape")
        p.wait("the menu closed", '!document.querySelector(".menu")')
        self.two()
        want = {0: "%s-%s" % (A, B)}
        if lans_of(A) != want:
            raise Fail("the cable is %s, %s wanted" % (lans_of(A), want))
        p.drawn(A)
        p.drawn(B)
        # a ping of two machines just cabled: the card says why, and repairs it
        p.spot("Give addresses at the foot of the page",
               BUTTON % q("Give addresses"))
        p.menu(p.at(A), "Follow a ping to")
        p.press("the box of the card", 'document.querySelector("#walk input")')
        p.type(B)
        p.key("Enter")
        p.wait("why no ping", '/has no address/.test(document.getElementById('
               '"walk").textContent)', 60)
        p.press("Give addresses of the card", '[...document.querySelectorAll('
                '"#walk .btn")].find(e => e.textContent === "Give addresses")')
        p.wait("the addresses given", '/2 addresses given/.test((g_said || '
               '{}).textContent)', 60)
        ping(A, address_of(B))
        # none again: the table of who reaches whom says it, and gives them
        for name in (A, B):
            ssh(name, "ip addr flush dev eth0")
        p.header("reach")
        p.wait("two machines with no address said", '/^2 of 2 machines have '
               'no address$/.test((g_reach || {said: {}}).said.textContent)',
               60)
        p.press("Give addresses of the table", '[...document.querySelectorAll('
                '"#reach .btn")].find(e => e.textContent === "Give addresses")')
        p.wait("two green squares", 'document.querySelectorAll("#reach td.ok")'
               '.length === 2 && g_reach.give.hidden', 90)
        p.key("Escape")
        p.wait("the table closed", '!document.getElementById("reach")')

    def gestures(self):
        p = self.p
        x, y = p.at(A)
        p.drag((x, y), (x + 90, y - 70))
        x2, y2 = p.at(A)
        if abs(x2 - x - 90) > 3 or abs(y2 - y + 70) > 3:
            raise Fail("dragged by 90 -70, %s went by %d %d"
                       % (A, x2 - x, y2 - y))
        spot = p.ev("(it => `x=${Math.round(it.x)} y=${Math.round(it.y)}`)"
                    "(scene().node.get(%s))" % q(A))
        on_server("the place of the item dragged", "cnf %s %s" % (A, spot))
        # the view: the ground dragged, the wheel where the mouse is
        gx, gy = p.empty_place()
        p.drag((gx, gy), (gx - 40, gy + 30))
        x3, y3 = p.at(A)
        if abs(x3 - x2 + 40) > 3 or abs(y3 - y2 - 30) > 3:
            raise Fail("the ground dragged by -40 30, the view went by %d %d"
                       % (x3 - x2, y3 - y2))
        zoom = p.ev("g_zoom")
        p.wheel(x3, y3, -100)
        p.wait("nearer by the wheel", "g_zoom > %f * 1.1" % zoom)
        x4, y4 = p.at(A)
        if abs(x4 - x3) > 3 or abs(y4 - y3) > 3:
            raise Fail("the wheel moved what is under the mouse by %d %d"
                       % (x4 - x3, y4 - y3))
        p.ground_menu("Fit the view")
        # a cable by taps: a port, then the machine
        p.click(*p.at(A, 1))
        p.wait("the page says what is waited for", "!!wireSays()")
        p.key("Escape")
        p.wait("the cable given up", "!g_wire")
        p.click(*p.at(A, 1))
        p.click(*p.at(B))
        wait_true("a second cable by two taps", lambda: 1 in lans_of(A) and
                  lans_of(A)[1] == lans_of(B).get(1))
        # no port free on A: said, no cable made
        add_cnt(C, "v")
        p.wait("a third machine", "scene().node.has(%s)" % q(C))
        p.drag(p.at(C, 0), p.at(A))
        p.wait("the machine is full, said", '[...document.querySelectorAll('
               '".tip")].some(e => /has no free port/.test(e.textContent))')
        if lans_of(C):
            raise Fail("dropped on a full machine, %s is on %s"
                       % (C, lans_of(C)))
        # along its machine a port turns
        (x, y), (ex, ey) = p.at(C), p.at(C, 0)
        p.drag((ex, ey), (x - (ey - y), y + (ex - x)))
        on_server("the port turned", "cnf %s eth0 angle=" % C)
        clean(C)
        p.wait("it is gone", "!scene().node.has(%s)" % q(C))
        # the menu with no mouse: the last entry but one
        p.click(*p.empty_place(), button="right")
        p.menu_there()
        for key in ("ArrowUp", "ArrowUp", "Enter"):
            p.key(key)
        p.wait("the picture asked by the keys", '/^The picture of/.test((%s ||'
               ' {}).textContent)' % TOP)
        p.key("Escape")
        p.asked_no_more()
        # a cable, by its menu; a machine dragged, its lans stay in the middle
        p.ground_menu("Tidy")
        (x, y), (ax, _) = p.at(B), p.at(A)
        p.drag((x, y), (x + (120 if x > ax else -120), y + 60))
        ax, ay = p.at(A, 1)
        lx, ly = p.at(lans_of(A)[1])
        p.menu(((ax + lx) / 2, (ay + ly) / 2), "Unplug")
        wait_true("the cable unplugged", lambda: 1 not in lans_of(A) or
                  1 not in lans_of(B))
        p.button("Undo")
        wait_true("the cable back by Undo", lambda: 1 in lans_of(A) and
                  lans_of(A)[1] == lans_of(B).get(1), 90)
        p.wait("the undo said", '/undone/.test((g_said || {}).textContent)',
               60)
        # the item under the mouse
        p.move(*p.at(B))
        p.key("Delete")
        wait_topo(B, False)
        p.wait("no more on the canvas", "!scene().node.has(%s)" % q(B))
        p.key("z", CTRL)
        wait_topo(B, True, timeout=90)
        wait_true("its cables with it", lambda: len(lans_of(B)) == 2, 60)
        p.wait("the undo said", '/undone/.test((g_said || {}).textContent)',
               60)
        p.drawn(B)
        wait_answer(B)

    def shell(self):
        p = self.p
        p.click(*p.at(A), twice=True)
        # the prompt, then what is typed and what it says
        p.wait("a prompt", '/[#$]\\s*$/.test(%s.querySelector(".xterm-rows")'
               '.textContent.replace(/\\u00a0/g, " ").trim())' % (SHELL % q(A)))
        p.press("the terminal", SCREEN % (SHELL % q(A)))
        p.type("echo tisub-$((6*7)) | tee /tmp/%s\n" % SCRIPT)
        p.term(A, "tisub-42")
        if "tisub-42" not in ssh(A, "cat /tmp/" + SCRIPT):
            raise Fail("typed in the shell, not done in %s" % A)
        # a word taken by a double click, given by the middle button
        x, y, w = p.wait("the line of its output", """(() => {
          const row = [...%s.querySelector(".xterm-rows").children].find(e =>
            e.textContent.startsWith("tisub-42"));
          const r = row && row.getBoundingClientRect();
          return r && [r.left, r.top + r.height / 2, r.width];
        })()""" % (SHELL % q(A)))
        p.click(x + 12, y, twice=True)
        p.click(x + w / 2, y, button="middle")
        p.key("Enter")
        p.term(A, "tisub-42: ")
        # the panel moved by its bar, larger by its corner
        box = "(r => [r.left, r.top, r.width, r.height])(%s" \
              ".getBoundingClientRect())" % (SHELL % q(A))
        was = p.ev(box)
        x, y = p.spot("its bar", SHELL % q(A) + '.querySelector(".bar b")')
        p.drag((x, y), (x - 70, y + 50))
        x, y = p.spot("its corner", SHELL % q(A) +
                      """.querySelector('[data-rdir="se"]')""")
        p.drag((x, y), (x + 40, y + 30))
        moved = [round(b - a) for a, b in zip(was, p.ev(box))]
        if any(abs(a - b) > 2 for a, b in zip(moved, (-70, 50, 40, 30))):
            raise Fail("the panel moved by -70 50 and larger by 40 30 is by %s"
                       % moved)
        # in a tab of its own, its shell alive, then back
        had = set(p.browser.targets())
        p.press("the bar of the panel", SHELL % q(A) + '.querySelector('
                '".bar b")', button="right")
        p.pick("Move to new tab")
        tab = wait_true("a tab for the terminal", lambda: set(
            p.browser.targets()) - had, 20).pop()
        t = self.window(tab)
        t.wait("the terminal in its tab", '!!document.querySelector('
               '".xterm-rows")')
        t.press("the terminal in its tab",
                'document.querySelector(".xterm-screen")')
        t.type("echo tab-$((7*7))\n")
        t.wait("its output there", 'document.querySelector(".xterm-rows")'
               '.textContent.includes("tab-49")')
        t.shot("shell_tab")
        faults = t.wrong()
        t.press("Back to canvas", '[...document.querySelectorAll("button")]'
                '.find(e => e.textContent === "Back to canvas")', gone=True)
        p.wait("the terminal back", '!!%s.querySelector(".xterm-rows")'
               % (SHELL % q(A)))
        if faults:
            raise Fail("said by the tab of the terminal: %s" % faults)
        p.press("the terminal", SCREEN % (SHELL % q(A)))
        p.type("echo back-$((8*8))\n")
        p.term(A, "back-64")
        p.shot("shell_panel")
        p.close_panel(SHELL % q(A))
        p.wait("the panel gone", "!Object.keys(g_ssh_panels).length")
        p.menu(p.at(B), "Console")
        p.wait("the console of a container, a prompt",
               '/[#$]\\s*$/.test(%s.querySelector(".xterm-rows").textContent'
               '.replace(/\\u00a0/g, " ").trim())' % (SHELL % q(B)))
        p.press("the console", SCREEN % (SHELL % q(B)))
        p.type("echo con-$((9*9))\n")
        p.term(B, "con-81")
        p.close_panel(SHELL % q(B))

    def webshark(self):
        p = self.p
        p.menu(p.at(A, 0), "Sniff on")
        p.wait("webshark connected", SHARK + '.getElementById("conn-status")'
               '.textContent.includes("● connected")', 60)
        rows = SHARK + '.querySelectorAll("#packet-tbody tr")'
        # more rows than the pane shows, the first ones above it
        ssh(A, "ping -c 20 -i 0.05 -W 2 " + address_of(B))
        p.wait("the rows of a ping", '[...%s].filter(r => r.textContent'
               '.includes("ICMP")).length >= 6' % rows)
        p.press("a row", '[...%s].find(r => /Echo \\(ping\\) request/.test('
                'r.textContent))' % rows)
        tree = SHARK + '.getElementById("tree-view")'
        p.wait("its tree", tree + '.textContent.includes("Internet Control")')
        p.wait("its bytes", SHARK + '.querySelectorAll(".hex-row").length > 3')
        fold = '[...%s.querySelectorAll(".tree-label")].find(e => e' \
               '.textContent.includes("Internet Protocol"))' % tree
        p.press("the ip header", fold)
        p.wait("the ip header open", '[...%s.querySelectorAll('
               '".tree-children")].some(e => e.offsetHeight && e.textContent.includes('
               '"Time to Live"))' % tree)
        p.shot("webshark_row")
        num = SHARK + '.querySelector("tr.selected").dataset.num'
        first = p.ev(num)
        p.key("ArrowDown")
        p.wait("the packet after by the arrow", "+%s > %s" % (num, first))
        # / goes in the box of the filter
        p.key("/")
        p.type("icmp.type == 0")
        p.key("Enter")
        p.wait("the answers alone", '(r => r.length >= 3 && r.every(e => '
               '/reply/.test(e.textContent)))([...%s])' % rows)
        kept = p.ev(rows + ".length")
        box = SHARK + '.getElementById("filter-input")'
        p.press("the box of the filter", box)
        p.fill("no.such ==")
        p.key("Enter")
        p.wait("a wrong filter said", SHARK + '.getElementById("flow-bar")'
               '.textContent.includes("filter refused")')
        if p.ev(rows + ".length") < kept:
            raise Fail("a wrong filter took the rows away")
        p.press("Clear", '[...%s.querySelectorAll(".btn")].find(e => '
                'e.textContent === "Clear")' % SHARK)
        p.wait("all of them again", '[...%s].some(r => /request/.test('
               'r.textContent))' % rows)
        p.press("Stop", SHARK + '.getElementById("btn-stop")')
        said = SHARK + '.getElementById("status-msg").textContent'
        p.wait("stopped", "/^Stopped/.test(%s)" % said)
        # Save, on the machine, then to the browser
        save = SHARK + '.getElementById("btn-save")'
        p.press("Save", save)
        path = p.wait("the path proposed", SHARK +
                      '.getElementById("save-path").value')
        p.key("Escape")
        p.press("Save", save)
        p.wait("the path again", SHARK + '.getElementById("save-overlay")'
               '.classList.contains("on")')
        path = os.path.join(os.path.dirname(path), SCRIPT + ".pcap")
        p.press("the path", SHARK + '.getElementById("save-path")')
        p.fill(path)
        p.key("Enter")
        p.wait("saved, said", '/^Saved \\d+ packets on the cloonix machine/'
               '.test(%s)' % said)
        if not TOY:
            self.is_pcap(path)
            os.unlink(path)
        p.press("Save", save)
        p.press("Download", '[...%s.querySelectorAll(".btn")].find(e => '
                '/^Download/.test(e.textContent))' % SHARK)
        self.is_pcap(self.download("capture.pcap"))
        p.close_panel('Object.values(g_webshark_panels)[0].panel')
        p.wait("the panel gone", "!Object.keys(g_webshark_panels).length")
        running = lambda: [i for i in pgrep("cloonix-webshark")
                           if carries(cmdline(i), NET)]
        wait_true("webshark ended with its panel", lambda: not running())
        # by a double click on the port; its program killed: said in its place
        p.click(*p.at(A, 0), twice=True)
        p.wait("webshark again", SHARK + '.getElementById("conn-status")'
               '.textContent.includes("● connected")', 60)
        if not TOY:                     # its processes are not of this host
            for i in wait_true("its program", running):
                os.kill(i, 9)
            p.wait("its end said", "/ended by itself/.test(Object.values("
                   "g_webshark_panels)[0].panel.textContent)")
        p.close_panel('Object.values(g_webshark_panels)[0].panel')

    def is_pcap(self, path):
        with open(path, "rb") as f:
            head = f.read(4)
        if head not in (b"\xd4\xc3\xb2\xa1", b"\x4d\x3c\xb2\xa1") or \
                os.path.getsize(path) < 200:
            raise Fail("%s is no capture: %r, %d bytes"
                       % (path, head, os.path.getsize(path)))

    def downloads(self):
        """the files that the page gives to the browser come in a directory"""
        self.got = os.path.join(self.b.dir, "got")
        os.mkdir(self.got)
        self.b.call("Browser.setDownloadBehavior", {
            "behavior": "allow", "downloadPath": self.got,
            "eventsEnabled": True})

    def download(self, end):
        """the path of the file downloaded whose name ends so"""
        def there():
            return [n for n in os.listdir(self.got) if n.endswith(end)]
        try:
            name = wait_true("a file downloaded, ..%s" % end, there)[0]
        except Fail as err:
            raise Fail("%s, there is %s, chromium said %s" % (
                err, os.listdir(self.got), self.b.files[-6:]))
        return os.path.join(self.got, name)

    def ping(self):
        p = self.p
        told = 'document.getElementById("walk").textContent'
        p.menu(p.at(A), "Follow a ping to")
        p.wait("the card of the ping", '!!document.getElementById("walk")')
        p.click(*p.at(B))
        p.wait("the ping comes back", '/✓/.test(%s)' % told, 60)
        p.shot("ping_back")
        # the cable of B cut, by the menu of its port
        p.menu(p.at(B, 0), "Cut the cable")
        on_server("the cable cut", "cnf %s eth0 link=down" % B)
        p.press("Again", '[...document.querySelectorAll("#walk .btn")].find('
                'e => e.textContent === "Again")')
        p.wait("the ping lost, and the cable cut said", '/✗/.test(%s) && '
               '/cut/.test(%s)' % (told, told), 60)
        p.wait("its cross on the drawing", "!!(g_walk && g_walk.cross)", 20)
        p.key("Escape")
        p.wait("the card closed", '!document.getElementById("walk")')
        p.header("reach")
        cells = '[...document.querySelectorAll("#reach td.%s")]'
        p.wait("two red squares", cells % "bad" + ".length === 2", 60)
        p.shot("ping_reach")
        p.press("a red square", cells % "bad" + "[0]")
        p.wait("its ping followed", '/✗/.test((document.getElementById("walk")'
               ' || {}).textContent)', 60)
        p.button("Close")
        p.menu(p.at(B, 0), "Mend the cable")
        on_server("the cable mended", "cnf %s eth0 link=down" % B, False)
        # the kernel of a machine keeps some seconds that the other one is lost
        for _ in range(8):
            p.press("Again", 'document.querySelector("#reach .btn")')
            p.wait("the table again", "!g_reach.again.disabled", 60)
            if p.ev(cells % "ok.new" + ".length") == 2:
                break
            time.sleep(1)
        else:
            raise Fail("mended, the squares are not two green ones, new")
        p.header("reach")
        p.wait("the table closed", '!document.getElementById("reach")')

    def words(self):
        p = self.p
        p.menu(p.at(A), "Note")
        p.ask("x" * 101)
        p.wait("a note too long is said", TOP + '.textContent.includes('
               '"100 bytes at most")')
        p.fill("the web server <b> é")
        p.key("Enter")
        p.asked_no_more()
        on_server("the note", "the web server <b> é")
        p.wait("the note on the canvas", 'g_notes[%s] === "the web server <b> '
               'é"' % q(A))
        p.menu(p.at(A), "Caps")
        p.ask("cpu=lots")
        p.wait("the mistake said", TOP + '.textContent.includes("cpu=<percent'
               '")')
        p.ask("cpu=50 ram=300")
        # a host with no cpu.max for this user, a toy, refuses in a box
        said = wait_true("the caps, or why not", lambda: "cpu=50" in commands()
                         and "taken" or p.ev("(%s || {}).textContent" % TOP))
        if said != "taken":
            print("      no caps here: %s" % said)
            p.refused("refused")
        p.asked_no_more()
        p.menu(p.at(A), "Info")
        p.wait("what it is, its cable", '[%s, "eth0 on "].every(w => %s'
               '.textContent.includes(w))' % (q(CNT_ROOTFS), TOP))
        p.button("Close")
        for word in ("Unlock", "Lock into place", "Unlock"):
            if p.ev("!!scene().node.get(%s)._locked" % q(B)) == (word ==
                                                                 "Unlock"):
                p.menu(p.at(B), word)
            if word != "Unlock":
                on_server("the place of the item locked", "cnf %s x=" % B)
        # the history, a line copied, the script of it
        p.header("history")
        p.wait("the lines of what was done", '[...document.querySelectorAll('
               '".lines div")].some(e => e.textContent.startsWith("cloonix '
               'cli %s cnf %s note="))' % (NET, A))
        p.shot("words_history")
        p.button("Save as a script")
        with open(self.download(NET + ".sh")) as f:
            text = f.read()
        if "cnf %s note='the web server <b> é'\n" % A not in text:
            raise Fail("the script of the history:\n%s" % text)
        p.header("history")
        p.header("tune")
        bar = '[...document.querySelectorAll(".window input[type=range]")][5]'
        x, y = p.spot("the length of a cable", bar)
        p.click(x + 60, y)
        p.wait("longer", "g_tune.L0_F > TUNE_DEFAULTS.L0_F * 1.2")
        p.button("Reset")
        p.wait("as it was", "g_tune.L0_F === TUNE_DEFAULTS.L0_F")
        p.header("tune")
        ground = "getComputedStyle(document.body).backgroundColor"
        was = p.ev(ground)
        p.header("look")
        p.wait("the other ground", "%s !== %s" % (ground, q(was)))
        p.drawn(A)
        p.shot("words_light")
        p.header("look")

    def rates(self):
        p = self.p
        p.header("pcaprec")
        if p.ev('/^Every port/.test((document.querySelector("#said .btn") || '
                '{}).textContent)'):
            p.button("Every port")
        p.wait("a green port", "ports(true).length >= 1")
        p.button("Record")
        p.press("the top of the directories", TOP +
                '.querySelector("code span")')
        p.press("the directory pcap", '[...%s.querySelectorAll(".pick")]'
                '.find(e => /pcap$/.test(e.textContent))' % TOP)
        p.wait("in it", '/pcap$/.test(%s.querySelector("code").textContent)'
               % TOP)
        p.button("Use this directory")
        panel = "g_demo_panels.pcaprec.panel"
        p.wait("recording", panel + '.textContent.includes("recording")')
        name = p.wait("the name of the file", "(%s.textContent.match("
                      "/%s_eth0_\\d+\\.pcap/) || [])[0]" % (panel, A))
        p.header("traffic")
        p.menu(p.at(A, 0), "Plot the rate")
        ssh(A, "ping -c 30 -i 0.1 -s 1200 %s" % address_of(B))
        p.wait("the rate of the cable", "cableRate(%s, 0) > 1000" % q(A))
        p.wait("the plot drawn", """(() => {
          const c = Object.values(g_traffic_panels)[0].panel
                          .querySelector("canvas");
          const d = c.getContext("2d").getImageData(0, 0, c.width, c.height);
          return new Set(new Uint32Array(d.data.buffer)).size > 20;
        })()""")
        p.wait("the packets counted", "+[...%s.querySelectorAll('b')].find("
               "e => /^[1-9]/.test(e.textContent)).textContent >= 30" % panel)
        p.shot("rates_plot")
        p.press("Stop", '[...%s.querySelectorAll(".btn")].find(e => '
                'e.textContent === "Stop")' % panel)
        p.wait("saved", '/saved|stopped/.test(%s.textContent)' % panel)
        if not TOY:
            path = "/usr/share/cloonix/pcap/" + name
            self.is_pcap(path)
            os.unlink(path)
        p.close_panel(panel)
        p.close_panel("Object.values(g_traffic_panels)[0].panel")
        p.header("traffic")
        p.menu(p.at(A, 0), "Sniff off")
        p.wait("no more green", "scene().node.get(%s).etype[0] === 'ethv'"
               % q(A))

    def items(self):
        p = self.p
        made = {}
        for kind, ask in (("nat", None), ("a2b", None), ("tap", None),
                          ("bt", None), ("sat", "1 2"), ("lte", "1 1 2"),
                          ("nr", "1 1 1"), ("c2c", PEER)):
            had = topo_names()
            p.ground_menu(kind)
            if ask:
                p.ask(ask)
                p.asked_no_more()
            made[kind] = wait_true("a %s on the server" % kind,
                                   lambda: topo_names() - had).pop()
            p.wait("the %s on the canvas" % kind, "scene().node.has(%s)"
                   % q(made[kind]))
        p.ground_menu("Tidy")
        for name in made.values():
            p.drawn(name)
        p.shot("items_all")
        out = p.ev("g_nodes.filter(outOfView).map(it => it.name)")
        if out:
            raise Fail("Tidy leaves %s out of the view" % out)
        # a lan selected by its menu, then a port and a port
        p.ground_menu("lan")
        lan = p.wait("the lan", "g_pending_lans[0]")
        nat, a2b = made["nat"], made["a2b"]
        for name in (nat, a2b):
            if name == a2b:             # the lan may rest against the nat
                p.ground_menu("Tidy")
            p.menu(p.at(lan), "Select")
            p.click(*p.at(name, 0))
            wait_true("%s on %s" % (name, lan),
                      lambda: lans_of(name).get(0) == lan)
        # what a new item pushes away does not leave the view
        p.at(lan)
        out = p.ev("g_nodes.filter(outOfView).map(it => it.name)")
        if out:
            raise Fail("a lan and two cables more, %s out of the view" % out)
        p.ground_menu("Tidy")
        p.menu(p.at(lan), "STP on")
        on_server("the stp of the lan", "cnf %s stp=on" % lan)
        p.menu(p.at(nat), "Publish")
        p.ask("8080")
        p.wait("the mistake said", TOP + '.textContent.includes('
               '"hostport:guestport")')
        port = host_port_free()
        p.ask("127.0.0.1:%d:80" % port)
        p.asked_no_more()
        on_server("the port published", "publish=127.0.0.1:%d:80" % port)
        # the a2b: a slider dragged, then all of them back
        p.menu(p.at(a2b), "Tune a2b")
        bar = 'document.querySelectorAll("#a2b-panel-%s input[type=range]")' \
              % a2b
        x, y = p.spot("the slider of the delay", bar + "[2]")
        wide = p.ev(bar + "[2].getBoundingClientRect().width")
        p.drag((x - wide / 2 + 8, y), (x, y))
        p.wait("applied", 'document.getElementById("a2b-panel-%s")'
               '.textContent.includes("applied")' % a2b)
        got = wait_true("the delay on the server", lambda: re.search(
            r"cnf %s A2B delay=(\d+)" % a2b, commands()))
        if not 800 <= int(got.group(1)) <= 1200:
            raise Fail("the slider at its middle gives %s" % got.group(0))
        path = os.path.join(self.b.dir, "tisub_profile")
        with open(path, "w") as f:
            f.write("0 delay=10 # a line\n5 delay=20\n")
        panel = 'document.getElementById("a2b-panel-%s")' % a2b
        p.choose("File of the profile", '[...%s.querySelectorAll(".btn")]'
                 '.find(e => e.textContent === "File")' % panel, path)
        p.wait("the profile taken", '/tisub_profile/.test(%s.textContent) && '
               '/applied/.test(%s.textContent)' % (panel, panel))
        p.button("Reset all")
        on_server("the a2b as it was", "cnf %s A2B delay=" % a2b, False)
        p.close_panel('document.getElementById("a2b-panel-%s")' % a2b)
        # the sat: a setting, one refused, its events, its satellite
        sat = made["sat"]
        p.menu(p.at(sat), "Tune sat")
        win = '[...document.querySelectorAll(".window")].pop()'
        p.wait("its state", win + '.querySelector("pre").textContent'
               '.startsWith("sat %s ")' % sat)
        for text, says in (("st1 fade_down=3", '"applied"'),
                           ("st9 fade_down=3", '"st9"')):
            p.press("the line of settings", win + '.querySelector("input")')
            p.fill(text)
            p.key("Enter")
            p.wait("%s, answered" % text, "%s.children[2].textContent"
                   ".includes(%s)" % (win, says))
        on_server("the fade of st1", "fade_down=3")
        p.button("Events")
        p.wait("its events", win + '.querySelector("pre").textContent'
               '.startsWith("# events")')
        p.button("Capture")
        p.wait("the frames of its satellite", SHARK + '.querySelectorAll('
               '"#packet-tbody tr").length > 5', 60)
        p.close_panel(win)
        sky = '[...%s.querySelectorAll("#sky-bar .btn")].find(e => ' \
              'e.textContent === %s)'
        p.press("Signalling", sky % (SHARK, q("Signalling")))
        p.wait("the signalling alone", '(r => r.length > 2 && r.every(e => '
               '/SIG/.test(e.textContent)))([...%s.querySelectorAll('
               '"#packet-tbody tr")])' % SHARK)
        p.press("Ladder", sky % (SHARK, q("Ladder")))
        self.ladder("items_ladder")
        # the cells: one line of the panel, the air by a double click
        lte = made["lte"]
        p.menu(p.at(lte), "Tune lte")
        p.wait("its state", win + '.querySelector("pre").textContent'
               '.startsWith("lte %s ")' % lte)
        p.press("the line of settings", win + '.querySelector("input")')
        p.fill("ue1 x=50 y=20")
        p.key("Enter")
        p.wait("applied", win + '.children[2].textContent.includes("applied")')
        p.shot("items_lte")
        p.close_panel(win)
        p.click(*p.at(made["nr"]), twice=True)
        p.wait("the frames of the air of the nr", SHARK +
               '.querySelectorAll("#packet-tbody tr").length > 5', 60)
        p.press("Ladder", sky % (SHARK, q("Ladder")))
        self.ladder("items_ladder_nr")
        p.menu(p.at(made["c2c"]), "Mac mangle")
        p.ask("02:00:00:00:00:0a")
        p.asked_no_more()
        on_server("the mac of the c2c", "mac_mangle=02:00:00:00:00:0A")
        # a name that no net has is refused, by a box
        p.ground_menu("c2c")
        p.ask("tisub-nowhere")
        p.refused("tisub-nowhere")
        # all of it away, with its question
        p.header("rma")
        p.press("Cancel", TOP + '.querySelectorAll(".btn")[0]')
        if not in_topo(sat):
            raise Fail("Cancel of Delete all deleted")
        p.header("rma")
        p.press("Delete all", TOP + '.querySelectorAll(".btn")[1]')
        wait_true("the net empty", lambda: not topo_names(), 90)
        p.wait("the canvas empty", "!g_nodes.length && !g_lans.length")

    def ladder(self, name):
        """the ladder of the webshark open: a wheel, a click on an arrival
        that opens its packet; the panel closed"""
        p = self.p
        p.wait("the ladder drawn", """(() => {
          const c = %s.getElementById("ladder");
          const d = c.getContext("2d").getImageData(0, 0, c.width, c.height);
          return c.offsetWidth && new Set(new Uint32Array(d.data.buffer))
                                    .size > 10; })()""" % SHARK)
        x, y = p.spot("the ladder", SHARK + '.getElementById("ladder")')
        p.wheel(x, y, 100)
        p.shot(name)
        own = SHARK + ".defaultView.eval(%s)"
        # rows come and the ladder moves: another click when it was missed
        for _ in range(10):
            hit = p.ev(own % q("(h => h && (r => [r.left + h.x, r.top + h.y])"
                               "(document.getElementById('ladder')"
                               ".getBoundingClientRect()))(Sky.hits[Math.floor("
                               "Sky.hits.length / 2)])"))
            at = p.ev("(r => [r.left, r.top])(Object.values(g_webshark_panels)"
                      "[0].panel.querySelector('iframe')"
                      ".getBoundingClientRect())")
            p.click(at[0] + hit[0], at[1] + hit[1])
            time.sleep(0.3)
            if p.ev("!!" + SHARK + '.querySelector("tr.selected")'):
                break
        p.wait("the packet of an arrival", SHARK + '.getElementById("tree-view'
               '").textContent.length > 50')
        p.close_panel('Object.values(g_webshark_panels)[0].panel')

    def map(self):
        p = self.p
        add_cnt(A, "s")
        p.wait("it comes on the canvas", "scene().node.has(%s)" % q(A))
        p.drawn(A)
        p.header("map")
        win = '[...document.querySelectorAll(".window")].pop()'
        p.press("the line of the map", win + '.querySelector("input")')
        p.type("%s x=40 y=10 speed=0" % A)
        p.key("Enter")
        p.wait("applied", win + '.textContent.includes("applied")')

        def where():
            m = re.search(r"%s +x=(\S+) +y=(\S+)" % A,
                          must(cli("dump", "map", quiet=True), "dump map"))
            return m and (float(m.group(1)), float(m.group(2)))
        if wait_true("placed on the server", where) != (40, 10):
            raise Fail("placed at 40 10, dump map says %s" % (where(),))
        p.press("Fit", '[...%s.querySelectorAll(".btn")].find(e => '
                'e.textContent === "Fit")' % win)
        x, y = p.wait("its point on the map", """(() => {
          const s = g_map.state.spots[%s], r = g_map.canvas
                    .getBoundingClientRect(), k = r.width / MAP_W;
          if (!s || !g_map.view) return null;
          const c = mapSpot(g_map.view, s.x, s.y);
          return [r.left + c[0] * k, r.top + c[1] * k]; })()""" % q(A))
        metres = p.ev("g_map.view.mpp / (g_map.canvas.getBoundingClientRect()"
                      ".width / MAP_W)")
        p.drag((x, y), (x + 60, y + 30))
        got = wait_true("dragged, on the server",
                        lambda: where() != (40, 10) and where())
        want = 40 + 60 * metres, 10 - 30 * metres
        if any(abs(g - w) > 2 * metres for g, w in zip(got, want)):
            raise Fail("dragged to %.1f %.1f, dump map says %s"
                       % (want + (got,)))
        p.shot("map_window")
        path = os.path.join(self.b.dir, "tisub_route")
        with open(path, "w") as f:
            f.write("0 200 0\n60 800 0\n")
        p.press("the line of the map", win + '.querySelector("input")')
        p.fill(A)
        p.choose("File of the route", '[...%s.querySelectorAll(".btn")].find('
                 'e => e.textContent === "File")' % win, path)
        p.wait("the file in the line", win + '.querySelector("input").value'
               ' === "%s path=tisub_route"' % A)
        p.button("Apply")
        wait_true("it goes along the route", lambda: where()[0] > 200)
        p.header("map")
        p.wait("the map closed", "!g_map")

    def lab(self):
        p = self.p
        p.header("demo")
        p.button("Edit lab")
        area = TOP + '.querySelector("textarea")'
        p.press("the text of the lab", area)
        text = """about: two machines of the page

nodes:
    tisubPc1: {image: %s}
    tisubPc2: {image: %s}

links:
    tisubPn: [tisubPc1 10.7.0.1/24, tisubPc2 10.7.0.2/24]

tests:
    - tisubPc1  ping -c 1 -W 1 10.7.0.2   within 20
    - tisubPc1  ping -c 1 -W 1 10.7.0.9
""" % (CNT_ROOTFS, CNT_ROOTFS)
        p.key("a", CTRL)
        # a paste: typed, the editor would put spaces of its own
        p.call("Input.insertText", {"text": text})
        p.button("Say it only")
        log = "Object.values(g_demo_panels)[0].panel"
        p.wait("what it would do", log + '.textContent.replace(/\\u00a0/g, '
               '" ").includes("add cnt tisubPc1")')
        p.wait("idle again", "!%s.querySelector('.btn').disabled" % log)
        if topo_names():
            raise Fail("Say it only made %s" % topo_names())
        p.button("Edit lab")
        p.press("the text of the lab again", area)
        if "tisubPn" not in p.ev(area + ".value"):
            raise Fail("Edit lab lost the text given to Say it only")
        p.button("Apply")
        story = "(g_demo_panels[Object.keys(g_demo_panels).find(k => " \
                "/_history$/.test(k))] || {panel: {}}).panel.textContent"
        p.wait("its tests, one holds, one does not",
               '/1 of 2 tests hold/.test(%s)' % story, 90)
        p.shot("lab_tests")
        ping(A, "10.7.0.2")
        ssh(B, "ip addr add 10.7.0.9/24 dev eth0")
        # the kernel keeps some seconds that nobody has that address
        for _ in range(8):
            p.button("Check")
            p.wait("played again", '!/are played/.test(%s)' % story, 60)
            if p.ev('/every test holds/.test(%s)' % story):
                break
            time.sleep(1)
        else:
            raise Fail("the address is there, and its test does not hold")
        p.wait("their machines on the canvas", "g_nodes.length === 2")
        # the net as a file, then this file dropped on the page
        p.button("Save lab")
        path = self.download("_lab.yml")
        with open(path) as f:
            if "tisubPn" not in f.read():
                raise Fail("%s has not its lan" % path)
        for state in list(self.panels()):
            p.close_panel("g_demo_panels[%s].panel" % q(state))
        x, y = p.empty_place()
        for kind in ("dragEnter", "dragOver", "drop"):
            p.call("Input.dispatchDragEvent", {
                "type": kind, "x": x, "y": y, "data": {
                    "items": [], "files": [path], "dragOperationsMask": 1}})
        p.wait("the file dropped, in its box", "(%s || {}).value && "
               "%s.value.includes('tisubPn')" % (
                   TOP.join(("(", ' || document)')) +
                   '.querySelector("textarea")', area))
        p.button("Cancel")
        p.ground_menu("Save the picture")
        p.wait("the picture", TOP + '.querySelector("img").naturalWidth > 100')
        x, y = p.spot("Save svg", BUTTON % q("Save svg"))
        p.wait("the addresses in it", TOP + '.querySelectorAll("input")[1]'
               '.checked', 60)
        p.shot("lab_picture")
        x2, y2 = p.spot("Save svg", BUTTON % q("Save svg"))
        if abs(x2 - x) > 20 or abs(y2 - y) > 12:
            raise Fail("the addresses come: Save svg goes by %d %d, away from "
                       "the mouse" % (x2 - x, y2 - y))
        p.button("Save svg")
        with open(self.download(".svg")) as f:
            text = f.read()
        if A not in text or "10.7.0.2/24" not in text:
            raise Fail("no %s or no address in the picture" % A)
        p.button("Save png")
        with open(self.download(".png"), "rb") as f:
            if f.read(4) != b"\x89PNG":
                raise Fail("the png of the picture is none")
        p.button("Close")
        p.asked_no_more()

    def panels(self):
        return self.p.ev("Object.keys(g_demo_panels)"
                         ".filter(k => !/_history$/.test(k))")

    def demo(self):
        p = self.p
        if TOY:
            p.button("Labs and demos")
            p.wait("the list, or why there is none",
                   TOP + '.querySelectorAll(".list div").length > 0')
            for _ in range(5):          # a list that still grows moves it
                p.button("Cancel")
                time.sleep(0.5)
                if p.ev('!document.querySelector(".veil")'):
                    break
            for state in self.panels():
                p.close_panel("g_demo_panels[%s].panel" % q(state))
            raise Skip("a toy has no lab")
        if "trixie" not in images():
            raise Skip("no trixie in bulk, the image of the first lab")
        p.button("Take a first network")
        story = "g_demo_panels[Object.keys(g_demo_panels).find(k => " \
                "/_history$/.test(k))].panel"
        p.wait("its tests hold", '/every test holds/.test(%s.textContent)'
               % story, 120)
        p.wait("its end", "!%s.querySelector('.btn.main').disabled"
               % "Object.values(g_demo_panels)[0].panel", 30)
        p.wait("the net at rest", "g_nodes.length >= 4 && !g_fit_anim && "
               "g_layout_anim_id === null")
        p.shot("demo_net")
        log = "g_demo_panels[Object.keys(g_demo_panels).find(k => " \
              "/^demo_\\d+$/.test(k))].panel"
        p.button("Commands")
        p.wait("the lines that build it", log + '.querySelector(".xterm-rows")'
               '.textContent.length > 100')
        for name, words in (("About", "two offices"), ("Steps", "")):
            p.press("the tab %s" % name, '[...%s.querySelectorAll("span")]'
                    '.find(e => e.textContent === "%s")' % (story, name))
            p.wait(name, "%s.textContent.includes(%s)" % (story, q(words)))
        p.press("Save of the comments", '[...%s.querySelectorAll("span")]'
                '.find(e => e.textContent === "Save")' % story)
        with open(self.download(".md")) as f:
            if "two offices" not in f.read():
                raise Fail("the comments saved do not say the lab")
        # a blue line: it opens the terminal it names, and runs there
        p.press("the line to try", '[...%s.querySelectorAll("div")].find(e => '
                '/^\\s*terminal of pc1:/.test(e.textContent) && '
                '!e.children.length)' % story)
        p.term("pc1", "bytes from 10.0.2.10")
        p.shot("demo_try")
        p.close_panel(SHELL % q("pc1"))
        # the list of the header, on an open panel
        p.header("demo")
        p.wait("the labs, the exercises and the demos", TOP +
               '.querySelectorAll(".pick").length > 100 && '
               '/Exercises/.test(%s.textContent)' % TOP)
        p.button("Cancel")
        for state in self.panels():
            p.close_panel("g_demo_panels[%s].panel" % q(state))
        # the slow line, 20 ms each way, written beside it
        p.menu(p.at("pc1"), "Follow a ping to")
        p.click(*p.at("srv"))
        p.wait("the line that keeps the ping", '[...((g_walk || {}).slow || '
               'new Map()).values()].flat().some(t => /^2\\d ms/.test(t))', 60)
        p.shot("demo_slow")
        p.key("Escape")
        # a demo of the list, played
        p.header("demo")
        p.header("demo")
        p.press("cloonix/cnt.py", '[...%s.querySelectorAll(".pick")].find(e =>'
                ' e.firstChild.textContent === "cloonix/cnt.py")' % TOP)
        p.wait("it plays", '/playing/.test(%s.textContent)' % log)
        p.wait("its end, well", '/^done/.test([...%s.querySelectorAll("span")]'
               '.map(e => e.textContent).find(t => /^(done|failed) /.test(t))'
               ' || "")' % story, 120)
        p.shot("demo_cnt")
        p.button("Stop and delete")
        wait_true("the net empty", lambda: not topo_names(), 90)
        for state in self.panels():
            p.close_panel("g_demo_panels[%s].panel" % q(state))
        p.wait("the page of an empty net", '!!document.getElementById('
               '"welcome")')

    def desktop(self):
        """a kvm: its screen, its serial line, its shell"""
        p = self.p
        kvm(K, eth="v")
        p.wait("it is up", 'g_vm_states[%s] === "up"' % q(K), 60)
        p.menu(p.at(K), "Desktop")
        screen = 'Object.values(g_vnc_panels)[0].panel.querySelector(' \
                 '"iframe").contentDocument.querySelector("canvas")'
        p.wait("its screen drawn", """(c => {
          const d = c.getContext("2d").getImageData(0, 0, c.width, c.height);
          return c.width > 300 && new Set(new Uint32Array(d.data.buffer))
                                      .size > 1; })(%s)""" % screen, 60)
        p.shot("desktop_screen")
        p.close_panel("Object.values(g_vnc_panels)[0].panel")
        p.menu(p.at(K), "Console")
        p.press("the console", SCREEN % (SHELL % q(K)))
        for _ in range(15):             # its line may open a moment later
            p.key("Enter")
            time.sleep(1)
            if "login:" in p.ev("%s.textContent" % (SHELL % q(K))):
                break
        p.term(K, "login:", 5)
        p.close_panel(SHELL % q(K))
        delete(K)

    def two_pages(self):
        p, o = self.p, self.window()
        o.open()
        if COVER:
            o.cover_start()
        add_cnt(A, "s")
        for one in (p, o):
            one.wait("what the command line adds", "scene().node.has(%s)"
                     % q(A))
        o.drawn(A)
        x, y = p.at(A)
        p.drag((x, y), (x + 120, y + 60))
        o.wait("the place given in the other page", "(it => it._locked)("
               "scene().node.get(%s))" % q(A))
        a, b = [one.ev("(it => [it.x, it.y])(scene().node.get(%s))" % q(A))
                for one in (p, o)]
        if max(abs(a[0] - b[0]), abs(a[1] - b[1])) > 1:
            raise Fail("%s is at %s in one page, at %s in the other"
                       % (A, a, b))
        # far away by the command line: each page goes there
        must(cli("cnf", A, "x=4000", "y=-3000"), "cnf x= y=")
        for one in (p, o):
            one.wait("the item alone in the view after cnf x= y=",
                     "(it => it.x === 4000 && !outOfView(it))(scene().node"
                     ".get(%s))" % q(A), 20)
        o.menu(o.at(A), "Note")
        o.ask("from the other")
        p.wait("the note of the other page", 'g_notes[%s] === "from the '
               'other"' % q(A))
        p.header("look")
        o.wait("the look changed in the other page",
               'document.documentElement.style.colorScheme === "light"')
        p.header("look")
        o.move(*o.at(A))
        o.key("Delete")
        p.wait("the item deleted in the other page", "!g_nodes.length")
        wrong = o.wrong()
        if COVER:
            o.cover(self.seen)
        p.browser.call("Target.closeTarget", {"targetId": o.target})
        if wrong:
            raise Fail("said by the second page:\n%s" % "\n".join(wrong))

    def fingers(self):
        """the page of a phone, turned up"""
        o = self.window()
        o.call("Emulation.setDeviceMetricsOverride", {
            "width": 412, "height": 800, "deviceScaleFactor": 2,
            "mobile": True})
        o.call("Emulation.setTouchEmulationEnabled", {"enabled": True,
                                                      "maxTouchPoints": 2})
        if COVER:
            o.cover_start()
        o.open()
        add_cnt(A, "s")
        o.drawn(A)
        x, y = o.at(A)
        # held: its menu; elsewhere: the menu goes
        o.finger((x, y))
        o.wait("the menu by a finger held", '!!document.querySelector('
               '".menu")', 5)
        o.finger()
        o.shot("finger_menu")
        press = o.spot("Info", MENU % q("Info"))
        o.finger(press)
        o.finger()
        o.wait("Info by a tap", "(%s || {textContent: ''}).textContent"
               ".includes('container')" % TOP)
        press = o.spot("Close", BUTTON % q("Close"))
        o.finger(press)
        o.finger()
        o.asked_no_more()
        # dragged
        x, y = o.at(A)
        o.finger((x, y))
        for k in range(1, 7):
            o.call("Input.dispatchTouchEvent", {"type": "touchMove",
                   "touchPoints": [{"x": x + 10 * k, "y": y + 15 * k}]})
        o.finger()
        x2, y2 = o.at(A)
        if abs(x2 - x - 60) > 12 or abs(y2 - y - 90) > 12:
            raise Fail("a finger moved %s by %d %d, not 60 90"
                       % (A, x2 - x, y2 - y))
        zoom = o.ev("g_zoom")
        o.finger((100, 300), (200, 300))
        for k in range(1, 6):
            o.call("Input.dispatchTouchEvent", {
                "type": "touchMove", "touchPoints": [
                    {"x": 100 - 10 * k, "y": 300},
                    {"x": 200 + 10 * k, "y": 300}]})
        o.finger()
        if o.ev("g_zoom") < zoom * 1.5:
            raise Fail("two fingers apart: the zoom from %s to %s"
                       % (zoom, o.ev("g_zoom")))
        wrong = o.wrong()
        if COVER:
            o.cover(self.seen)
        o.shot("finger_phone")
        o.browser.call("Target.closeTarget", {"targetId": o.target})
        clean(A)
        if wrong:
            raise Fail("said by the page of the phone:\n%s"
                       % "\n".join(wrong))

    def lost(self):
        p = self.p
        add_cnt(A, "s")
        p.drawn(A)
        must(stop_net(), "the net stopped")
        p.wait("the loss said, with what starts the net", '(e => !!e && '
               'e.style.display !== "none" && e.textContent.includes('
               '"cloonix start %s"))(document.getElementById("overlay"))'
               % NET, 30)
        p.shot("lost_said")
        must(ti.net_restart(NET), "the net started")
        p.ready(60)
        if topo_names():
            raise Fail("started again, it has %s" % topo_names())
        p.wait("the page of an empty net", '!!document.getElementById('
               '"welcome")')
        add_cnt(A, "s")
        p.wait("what comes after, on the page", "scene().node.has(%s)" % q(A))
        p.drawn(A)


def topo_names():
    return ti.topo_names()


def stop_net():
    if TOY:
        cmd = [os.path.join(TOY, NET, NET + "cmd"), "stop"]
    else:
        cmd = CLOONIX + ["stop", NET]
    show(" ".join(cmd))
    return subprocess.run(cmd, capture_output=True, text=True, timeout=120)


COVER = os.environ.get("PAGE_COVER", "")


def cover_report(seen):
    """the functions of each script that no step ran, the share of those that
    did"""
    ran = known = 0
    with open(COVER, "w") as f:
        for name in sorted(seen):
            of = {k: n for k, n in seen[name].items() if k[0]}
            never = sorted(k for k, n in of.items() if not n)
            ran += len(of) - len(never)
            known += len(of)
            f.write("%s: %d of %d functions ran\n" % (name, len(of) -
                                                     len(never), len(of)))
            for n, where in never:
                f.write("   never: %s, at %d\n" % (n, where))
        f.write("all: %d of %d\n" % (ran, known))
    print("      %d of the %d functions of the pages ran, %s" % (ran, known,
                                                                COVER))


def sub_page():
    browser = Browser()
    print("      %s" % browser.version)
    try:
        erase(NET)
        play = Play(browser)
        play.downloads()
        todo = [
            play.step("login", play.login, ("status of 401", "CERT",
                                            "Content Security Policy")),
            play.step("build", play.build),
            play.step("gestures", play.gestures, pair=True),
            play.step("shell", play.shell, pair=True),
            play.step("webshark", play.webshark, pair=True),
            play.step("ping", play.ping, pair=True),
            play.step("words", play.words, pair=True),
            play.step("rates", play.rates, pair=True),
            play.step("items", play.items, (r"status of 4\d\d .*/ctl/",)),
            play.step("map", play.map),
            play.step("lab", play.lab),
            play.step("demo", play.demo, ("status of 404",) if TOY else ()),
            play.step("desktop", play.desktop),
            play.step("two", play.two_pages),
            play.step("finger", play.fingers),
            play.step("lost", play.lost, ("net::ERR_", "WebSocket connection",
                                          "status of 50"))]
        asked = os.environ.get("PAGE_STEPS", "").split()
        try:
            steps(*[s for s in todo if not asked or s[0] in asked],
                  mend=play.mend)
        finally:
            if COVER:
                cover_report(play.seen)
    finally:
        browser.close()
        erase(NET)


if __name__ == "__main__":
    run("the canvas in a browser", sub_page)

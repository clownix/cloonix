"""browser - a chromium with no window, driven as a user does: true presses of
the mouse and of the keyboard, by the DevTools protocol on a pipe. The python
standard library alone. What the page says of itself, an exception, an error
of its console, a resource refused, is kept with the page: wrong(). What no
wrong() has read fails the test at close().

Not a test: sub_page.py is.
"""
import base64
import collections
import fcntl
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

from testitall import Fail, Skip

NAMES = ("chromium", "chromium-browser", "google-chrome",
         "google-chrome-stable")
# gstatic.com: it is asked, after a certificate that is refused, if the network
# wants a login first, and a test machine has an internet that answers all
FLAGS = ("--headless=new", "--remote-debugging-pipe", "--no-first-run",
         "--no-default-browser-check", "--disable-background-networking",
         "--disable-component-update", "--disable-sync", "--mute-audio",
         "--disable-dev-shm-usage", "--window-size=1400,900",
         "--host-resolver-rules=MAP *.gstatic.com ~NOTFOUND")
KEYS = {"Enter": 13, "Escape": 27, "Delete": 46, "Backspace": 8, "Tab": 9,
        "ArrowUp": 38, "ArrowDown": 40, "ArrowLeft": 37, "ArrowRight": 39}
BUTTONS = {"left": 1, "right": 2, "middle": 4}
CTRL = 2
SLOW = os.environ.get("PAGE_SLOW")      # tell each wait of over a second
FAULTS = 200                            # of a page, kept; the others counted

# The middle of an element in the pixels of the page, through its frames, and
# what is over it there: a click goes to what is seen.
SPOT = """(e => {
  if (!e) return null;
  // not under the head of a table, that stays when its rows scroll
  const table = e.closest("tbody") && e.closest("table");
  if (table && table.tHead)
    e.style.scrollMarginTop = table.tHead.offsetHeight + "px";
  e.scrollIntoView({ block: "nearest", inline: "nearest" });
  const r = e.getBoundingClientRect();
  let x = r.left + r.width / 2, y = r.top + r.height / 2;
  const at = e.ownerDocument.elementFromPoint(x, y);
  const free = !!at && (at === e || e.contains(at));
  for (let w = e.ownerDocument.defaultView; w.frameElement; w = w.parent) {
    const f = w.frameElement.getBoundingClientRect();
    x += f.left; y += f.top;
  }
  return { x, y, w: r.width, h: r.height, free,
           over: at ? at.outerHTML.slice(0, 120) : "nothing" };
})(%s)"""


def program():
    """The chromium of this machine: TESTITALL_CHROMIUM, or the first found."""
    asked = os.environ.get("TESTITALL_CHROMIUM")
    for name in (asked,) if asked else NAMES:
        path = shutil.which(name)
        if path:
            return path
    raise Skip("no %s in this machine: apt install chromium"
               % (asked or "chromium"))


class Browser:
    """One chromium, its profile in a directory of its own, both gone at
    close()."""

    def __init__(self):
        self.dir = tempfile.mkdtemp(prefix="tisub_browser_")
        self.pages = {}
        self.files = []                 # what is said of the downloads
        path = program()
        # its sandbox is of user namespaces, or a program setuid; root has none
        try:
            self._start([path, *FLAGS] + (["--no-sandbox"]
                                          if os.geteuid() == 0 else []))
        except Fail as err:
            if "sandbox" not in str(err):
                raise
            print("      this machine gives chromium no sandbox: without it")
            self._start([path, "--no-sandbox", *FLAGS])
        self.call("Target.setDiscoverTargets", {"discover": True})

    def _start(self, argv):
        to_read, self.tx = os.pipe()
        self.rx, to_write = os.pipe()
        log = open(os.path.join(self.dir, "stderr"), "w+")

        def pipes():
            ends = [fcntl.fcntl(fd, fcntl.F_DUPFD, 20)
                    for fd in (to_read, to_write)]
            os.dup2(ends[0], 3)
            os.dup2(ends[1], 4)
        self.proc = subprocess.Popen(
            argv + ["--user-data-dir=%s/profile" % self.dir, "about:blank"],
            # what it keeps in a home goes with the profile
            env=dict(os.environ, HOME=self.dir, XDG_CONFIG_HOME=self.dir,
                     XDG_CACHE_HOME=self.dir),
            preexec_fn=pipes, close_fds=False, stdin=subprocess.DEVNULL,
            stdout=log, stderr=log, start_new_session=True)
        os.close(to_read)
        os.close(to_write)
        self.nb, self.answers, self.gone = 0, {}, False
        self.lock, self.news = threading.Lock(), threading.Condition()
        threading.Thread(target=self._read, daemon=True).start()
        try:
            self.version = self.call("Browser.getVersion")["product"]
        except Fail:
            log.seek(0)
            raise Fail("%s did not start:\n%s" % (argv[0], log.read()[-1500:]))

    def _read(self):
        buf = b""
        while True:
            try:
                some = os.read(self.rx, 1 << 20)
            except OSError:
                some = b""
            if not some:
                break
            buf += some
            *whole, buf = buf.split(b"\0")
            for raw in whole:
                m = json.loads(raw)
                if "id" in m:
                    with self.news:
                        self.answers[m["id"]] = m
                        self.news.notify_all()
                    continue
                page = self.pages.get(m.get("sessionId"))
                if m["method"].startswith("Browser.download"):
                    self.files.append(m["params"])
                elif page:
                    page.event(m["method"], m["params"])
        with self.news:
            self.gone = True
            self.news.notify_all()

    def send(self, method, params=None, session=None):
        with self.lock:
            self.nb += 1
            nb, m = self.nb, {"id": self.nb, "method": method,
                              "params": params or {}}
            if session:
                m["sessionId"] = session
            data = json.dumps(m).encode() + b"\0"
            try:
                while data:
                    data = data[os.write(self.tx, data):]
            except OSError:
                raise Fail("chromium is gone")
        return nb

    def call(self, method, params=None, session=None, secs=60):
        nb = self.send(method, params, session)
        with self.news:
            if not self.news.wait_for(lambda: nb in self.answers or self.gone,
                                      secs):
                raise Fail("chromium: no answer to %s in %d s" % (method, secs))
            m = self.answers.pop(nb, None)
        if m is None:
            raise Fail("chromium ended before its answer to %s" % method)
        if "error" in m:
            raise Fail("chromium: %s: %s" % (method, m["error"]["message"]))
        return m["result"]

    def targets(self):
        """The tabs: {id: address}"""
        return {t["targetId"]: t["url"] for t in
                self.call("Target.getTargets")["targetInfos"]
                if t["type"] == "page"}

    def page(self, target=None):
        """A new window, or that tab."""
        if not target:
            target = self.call("Target.createTarget", {
                "url": "about:blank", "newWindow": True})["targetId"]
        return Page(self, target)

    def unread(self):
        """what the pages said and that no wrong() has read"""
        return [f for p in list(self.pages.values()) for f in p.wrong()]

    def close(self):
        """raises what is unread(); told only, under another failure"""
        left = [] if self.gone else self.unread()
        if self.proc.poll() is None:
            try:
                self.send("Browser.close")
            except Fail:
                pass
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                os.killpg(self.proc.pid, 9)
                self.proc.wait()
        # its children write in the profile a moment more
        for _ in range(20):
            shutil.rmtree(self.dir, ignore_errors=True)
            if not os.path.exists(self.dir):
                break
            time.sleep(0.2)
        if left:
            said = "%d fault(s) said by a page and read by no step:\n%s" % (
                len(left), "\n".join(left))
            if sys.exc_info()[0] is None:
                raise Fail(said)
            print("      " + said.replace("\n", "\n      "))


class Page:
    """One tab, attached; x, y: where its mouse is."""

    def __init__(self, browser, target):
        self.browser, self.target = browser, target
        self.x = self.y = 0
        self.chooser = None             # the box of files it has opened
        self.login = None               # what is typed when it is asked
        self.asked = 0
        self.faults, self.more = [], 0
        self.warned = []                # the console.warn of the page
        self.session = browser.call("Target.attachToTarget", {
            "targetId": target, "flatten": True})["sessionId"]
        browser.pages[self.session] = self
        for domain in ("Page", "Runtime", "Log", "Network", "Inspector"):
            self.call(domain + ".enable")

    def call(self, method, params=None):
        return self.browser.call(method, params, self.session)

    def fault(self, text):
        if len(self.faults) < FAULTS:
            self.faults.append(text)
        else:
            self.more += 1

    def event(self, method, p):
        """in the thread that reads: nothing here waits for an answer"""
        if method == "Runtime.exceptionThrown":
            d = p["exceptionDetails"]
            e = d.get("exception", {})
            # "Uncaught (in promise)" is in text; what is thrown may be no Error
            self.fault("exception: %s: %s, %s:%s" % (
                d["text"], e.get("description", e.get("value", "")),
                d.get("url", ""), d["lineNumber"] + 1))
        elif method == "Runtime.consoleAPICalled" and p["type"] == "warning":
            self.warned.append(" ".join(str(a.get("value", ""))
                                        for a in p["args"]))
        elif method == "Runtime.consoleAPICalled" and \
                p["type"] in ("error", "assert"):
            at = (p.get("stackTrace", {}).get("callFrames") or [{}])[0]
            self.fault("console.%s: %s, %s:%s" % (p["type"], " ".join(
                str(a.get("value", a.get("description", ""))) for a in
                p["args"]), at.get("url", ""), at.get("lineNumber", -1) + 1))
        elif method == "Log.entryAdded" and p["entry"]["level"] == "error":
            e = p["entry"]
            self.fault("%s: %s %s" % (e["source"], e["text"],
                                      e.get("url", "")))
        elif method == "Network.loadingFailed" and p.get("blockedReason"):
            self.fault("refused by the browser, %s: %s" % (
                p["blockedReason"], p["type"]))
        elif method == "Inspector.targetCrashed":
            self.fault("the page crashed")
        elif method == "Page.javascriptDialogOpening":
            self.fault("a box of the browser: %s" % p["message"])
            self.browser.send("Page.handleJavaScriptDialog",
                              {"accept": True}, self.session)
        elif method == "Page.fileChooserOpened":
            self.chooser = p["backendNodeId"]
        elif method == "Fetch.requestPaused":
            self.browser.send("Fetch.continueRequest",
                              {"requestId": p["requestId"]}, self.session)
        elif method == "Fetch.authRequired":
            self.asked += 1
            answer = {"response": "CancelAuth"}
            if self.login:
                answer = {"response": "ProvideCredentials",
                          "username": self.login[0],
                          "password": self.login[1]}
                self.login = None
            self.browser.send("Fetch.continueWithAuth", {
                "requestId": p["requestId"],
                "authChallengeResponse": answer}, self.session)

    def wrong(self, *expected):
        """The faults since the last call, but those of a pattern expected."""
        got, self.faults = self.faults, []
        if self.more:
            got.append("%d more faults" % self.more)
            self.more = 0
        return [f for f in got if not any(re.search(e, f) for e in expected)]

    # ---- what it holds

    def ev(self, js):
        """The value of an expression in the page, a promise waited for."""
        r = self.call("Runtime.evaluate", {
            "expression": js, "returnByValue": True, "awaitPromise": True})
        if "exceptionDetails" in r:
            d = r["exceptionDetails"]
            raise Fail("in the page, %s\n  %s" % (js[:300], d.get(
                "exception", {}).get("description", d["text"])))
        return r["result"].get("value")

    def wait(self, what, js, secs=40):
        """The value of js once it is true."""
        end, why = time.time() + secs, ""
        while True:
            try:
                got = self.ev(js)
                if got:
                    if SLOW and time.time() - end + secs > 1:
                        print("      %.1f s: %s" % (time.time() - end + secs,
                                                    what))
                    return got
                why = "it is %s" % json.dumps(got)
            except Fail as err:
                why = str(err)
            if time.time() > end:
                raise Fail("%s: not on the page in %d s, %s" % (what, secs,
                                                                why))
            time.sleep(0.1)

    def go(self, url):
        r = self.call("Page.navigate", {"url": url})
        return r.get("errorText", "")

    def shot(self, name):
        """A picture of the page in PAGE_SHOTS, when it is set."""
        where = os.environ.get("PAGE_SHOTS")
        if where:
            r = self.call("Page.captureScreenshot", {"format": "png"})
            with open(os.path.join(where, "page_%s.png" % name), "wb") as f:
                f.write(base64.b64decode(r["data"]))

    # ---- the mouse

    def mouse(self, kind, x, y, button="none", count=0, held="none", **more):
        self.x, self.y = x, y
        self.call("Input.dispatchMouseEvent", dict({
            "type": kind, "x": x, "y": y, "button": button,
            "buttons": BUTTONS.get(held, 0), "clickCount": count}, **more))

    def move(self, x, y, held="none", steps=4):
        x0, y0 = self.x, self.y
        for k in range(1, steps + 1):
            self.mouse("mouseMoved", x0 + (x - x0) * k / steps,
                       y0 + (y - y0) * k / steps, held, held=held)

    def click(self, x, y, button="left", twice=False, gone=False):
        """gone: the page closes at this click, it answers nothing"""
        self.move(x, y)
        for count in (1, 2) if twice else (1,):
            self.mouse("mousePressed", x, y, button, count, button)
            if not gone:
                self.mouse("mouseReleased", x, y, button, count)
        if gone:
            self.browser.send("Input.dispatchMouseEvent", {
                "type": "mouseReleased", "x": x, "y": y, "button": button,
                "clickCount": 1}, self.session)

    def drag(self, a, b, steps=12):
        self.move(*a)
        self.mouse("mousePressed", *a, "left", 1, "left")
        self.move(*b, held="left", steps=steps)
        self.mouse("mouseReleased", *b, "left", 1)

    def wheel(self, x, y, dy):
        self.move(x, y)
        self.mouse("mouseWheel", x, y, deltaX=0, deltaY=dy)

    def spot(self, what, js, secs=40):
        """The middle of the element js gives, once a click there is for it."""
        end, was = time.time() + secs, None
        while True:
            try:
                at = self.ev(SPOT % js)
            except Fail as err:
                at = {"free": False, "over": str(err)}
            # twice the same: a dialog that has just grown is not missed
            if at and at["free"] and at["w"] and at == was:
                return at["x"], at["y"]
            was = at
            if at and at["free"]:
                time.sleep(0.04)
                continue
            if time.time() > end:
                raise Fail("%s: %s" % (what, "not on the page in %d s" % secs
                                       if not at else
                                       "nothing to click, there is %s over it"
                                       % at["over"]))
            time.sleep(0.1)

    def press(self, what, js, secs=40, **how):
        """A click on the element js gives."""
        self.click(*self.spot(what, js, secs), **how)

    def choose(self, what, js, path):
        """A click on a button that asks for a file: that one is given."""
        self.chooser = None
        self.call("Page.setInterceptFileChooserDialog", {"enabled": True})
        self.press(what, js)
        end = time.time() + 20
        while not self.chooser:
            if time.time() > end:
                raise Fail("%s: no box of files in 20 s" % what)
            time.sleep(0.05)
        self.call("DOM.setFileInputFiles", {"files": [path],
                                            "backendNodeId": self.chooser})
        self.call("Page.setInterceptFileChooserDialog", {"enabled": False})

    def finger(self, *points):
        """The fingers on the glass there, none: lifted."""
        self.call("Input.dispatchTouchEvent", {
            "type": "touchEnd" if not points else "touchStart",
            "touchPoints": [{"x": x, "y": y} for x, y in points]})

    # ---- the keyboard

    def key(self, name, mods=0):
        code = KEYS.get(name) or ord(name.upper())
        e = {"key": name, "windowsVirtualKeyCode": code, "modifiers": mods,
             "code": name if name in KEYS else "Key" + name.upper()}
        text = "\r" if name == "Enter" else name if len(name) == 1 else ""
        if mods & CTRL:
            text = ""
        self.call("Input.dispatchKeyEvent", dict(
            e, type="keyDown" if text else "rawKeyDown", text=text))
        self.call("Input.dispatchKeyEvent", dict(e, type="keyUp"))

    def type(self, text):
        """Letter by letter, as from a keyboard."""
        for c in text:
            self.call("Input.dispatchKeyEvent", {
                "type": "keyDown", "text": "\r" if c == "\n" else c,
                "key": "Enter" if c == "\n" else c,
                "windowsVirtualKeyCode": 13 if c == "\n" else 0})
            self.call("Input.dispatchKeyEvent", {
                "type": "keyUp", "key": "Enter" if c == "\n" else c})

    def fill(self, text):
        """In the box that has the keyboard, in place of what is there."""
        self.key("a", CTRL)
        self.type(text)

    # ---- which functions of its scripts ran

    def cover_start(self):
        self.call("Profiler.enable")
        self.call("Profiler.startPreciseCoverage", {"callCount": True,
                                                    "detailed": False})

    def cover(self, seen):
        """seen[file][(name, where)] = times it ran, added to"""
        for s in self.call("Profiler.takePreciseCoverage")["result"]:
            name = s["url"].split("?")[0].rsplit("/", 1)[-1] or "page"
            if "/ws-" in s["url"]:
                name = "webshark.html"
            elif not s["url"].startswith("https://") or "/xterm/" in s["url"]:
                continue
            of = seen.setdefault(name, collections.Counter())
            for f in s["functions"]:
                r = f["ranges"][0]
                of[(f["functionName"], r["startOffset"])] += r["count"]

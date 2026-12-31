// cr-play.js — Demo panel (the cloonix commands of a demo) and its Comments
// panel (the "#story# " lines).

(() => {
  "use strict";

  let g_demo_seq = 1;   // monotonic id so multiple demo panels can coexist
  var STORY_MARK = "#story# ";

  // the text of a file of the share directory, null when it is not got
  function shareFile(name, dir) {
    return fetch("/files/get?name=" + encodeURIComponent(name) + "&dir=" +
                 encodeURIComponent(dir), { cache: "no-store" })
      .then(r => r.ok ? r.text() : null);
  }

  // One Demo panel: the one open is brought back, a running demo and its log
  // with it, rather than a second empty panel on top.
  function demoPanel() {
    for (var k in g_demo_panels) {
      var st = g_demo_panels[k];
      if (!/^demo_\d+$/.test(k) || !st) continue;
      if (st.transferred && st.popup && !st.popup.closed) {
        st.popup.focus();
        return st;
      }
      if (st.panel) {
        var hs = g_demo_panels[k + "_history"];
        if (hs && hs.panel && !hs.transferred) raisePanel(hs.panel);
        raisePanel(st.panel);
        return st;
      }
    }
    return openDemoPanel();
  }

  function fmtClock(sec) {
    sec = Math.max(0, Math.floor(sec));
    var m = Math.floor(sec / 60), s = sec % 60;
    return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s;
  }

  // The docstring of a demo: its first line is the title, the rest is the
  // network as ascii art, the acts, the image, the packet to catch.
  function parseAbout(script) {
    var m = /^(?:#![^\n]*\n)?\s*[rR]?"""([\s\S]*?)"""/.exec(script || "");
    if (!m) return null;
    var lines = m[1].replace(/\s+$/, "").split("\n");
    return { title: lines[0].trim(), lines: lines.slice(1) };
  }

  function copyText(text, row) {
    try {
      navigator.clipboard.writeText(text).then(() => {
        var old = row.style.background;
        row.style.background = "var(--okfill)";
        setTimeout(() => { row.style.background = old; }, 350);
      });
    } catch (e) {}
  }

  // The command of an ssh line, its quotes off, and what follows them.
  function splitCmd(t) {
    t = t.trim();
    var q = /^(["'])((?:(?!\1)[\s\S])*)\1\s*(.*)$/.exec(t);
    return q ? { cmd: q[2], note: q[3] } : { cmd: t, note: "" };
  }

  // A sniff filter (pcap_filter.c subset) as a webshark display filter; null
  // if untranslatable (portrange): the capture opens unfiltered.
  function sniffToDisplay(text) {
    var tk = (text || "").replace(/([()])/g, " $1 ").trim().split(/\s+/)
                         .filter(w => w);
    var pos = 0;
    var PROTO = { ip: "ip", ip6: "ipv6", arp: "arp", tcp: "tcp", udp: "udp",
                  icmp: "icmp", icmp6: "icmpv6", igmp: "igmp" };
    var IPV4 = /^\d{1,3}(\.\d{1,3}){3}(\/\d{1,2})?$/;
    function peek() { return tk[pos]; }
    function eat(w) { if (tk[pos] === w) { pos++; return true; } return false; }
    function fail() { throw new Error("untranslated"); }
    function num() {
      var t = tk[pos++];
      if (!/^\d+$/.test(t || "")) fail();
      return t;
    }
    function prim(proto) {
      var dir = "";
      if (eat("src")) dir = "src"; else if (eat("dst")) dir = "dst";
      var t = peek();
      if (t === "host" || t === "net") {
        pos++;
        var a = tk[pos++];
        if (!IPV4.test(a || "")) fail();
        return "ip." + (dir || "addr") + " == " + a.replace(/\/32$/, "");
      }
      if (t === "port") {
        pos++;
        var n = num(), f = dir ? dir + "port" : "port";
        if (proto === "tcp" || proto === "udp") return proto + "." + f + " == " + n;
        return "(tcp." + f + " == " + n + " || udp." + f + " == " + n + ")";
      }
      if (t === "less" || t === "greater") {
        pos++;
        return "frame.len " + (t === "less" ? "<=" : ">=") + " " + num();
      }
      fail();
    }
    function primary() {
      var t = peek();
      if ((t === "ip" || t === "ip6") && tk[pos + 1] === "proto") {
        pos += 2;
        return (t === "ip" ? "ip.proto == " : "ipv6.nxt == ") + num();
      }
      if (eat("vlan"))
        return /^\d+$/.test(peek() || "") ? "vlan.id == " + num() : "vlan";
      if (t && PROTO[t]) {
        pos++;
        var n = peek();
        if (["src", "dst", "host", "net", "port", "less", "greater"]
              .indexOf(n) >= 0) {
          var p = prim(t);
          return /^(tcp|udp)\./.test(p) ? p : "(" + PROTO[t] + " && " + p + ")";
        }
        return PROTO[t];
      }
      return prim("");
    }
    function factor() {
      if (eat("not") || eat("!")) return "!" + factor();
      if (eat("(")) {
        var e = expr();
        if (!eat(")")) fail();
        return e;
      }
      return primary();
    }
    function term() {
      var parts = [factor()];
      for (;;) {
        if (eat("and") || eat("&&")) { parts.push(factor()); continue; }
        var t = peek();
        if (t === undefined || t === "or" || t === "||" || t === ")") break;
        parts.push(factor());
      }
      return parts.length > 1 ? "(" + parts.join(" && ") + ")" : parts[0];
    }
    function expr() {
      var parts = [term()];
      while (eat("or") || eat("||")) parts.push(term());
      return parts.length > 1 ? "(" + parts.join(" || ") + ")" : parts[0];
    }
    if (!tk.length) return null;
    try {
      var out = expr();
      if (pos !== tk.length) return null;
      return out.replace(/^\((.*)\)$/, (all, inner) => {
        // the outer brackets only when they close at the end
        var d = 0;
        for (var i = 0; i < inner.length; i++) {
          if (inner[i] === "(") d++;
          else if (inner[i] === ")" && --d < 0) return all;
        }
        return inner;
      });
    } catch (e) { return null; }
  }

  // A cloonix line a web user cannot type: ssh opens the node terminal, sniff
  // the cable capture; null otherwise.
  function webRow(text) {
    var ind = /^\s*/.exec(text)[0];
    var m = /^\s*(?:\$\s+)?cloonix\s+cli\s+\S+\s+ssh\s+(\S+)\s+(.+)$/.exec(text);
    if (m) {
      var node = m[1], sc = splitCmd(m[2]), cmd = sc.cmd;
      var r = el("div", "color:var(--accent);cursor:pointer;border-radius:3px;",
                 ind + "terminal of " + node + ":  " + cmd +
                 (sc.note ? "      " + sc.note : ""));
      r.title = "click: a terminal of " + node +
                " opens and runs this command, also put in the clipboard";
      r.addEventListener("click", () => {
        copyText(cmd, r);
        var n = g_nodes.find(x => x.name === node);
        if (n && g_net) openSshPanel(node, g_net, n, "ssh", cmd);
      });
      return r;
    }
    m = /^\s*(?:\$\s+)?cloonix\s+cli\s+\S+\s+sniff\s+(\S+)(?:\s+eth(\d+))?(?:\s+(.*))?$/.exec(text);
    if (m) {
      var who = m[1], eth = m[2];
      var filt = (m[3] || "").replace(/^--(?:dump|bytes)\b\s*/, "");
      filt = splitCmd(filt).cmd;
      var what = eth !== undefined ? who + " eth" + eth : "the air " + who;
      var disp = sniffToDisplay(filt);
      var c = el("div", "color:var(--accent);cursor:pointer;border-radius:3px;",
                 ind + "capture of " + what + (filt ? ",  " + filt : ""));
      c.title = "click: the capture of " + what + " opens" +
                (disp ? ", filtered on " + disp : "");
      c.addEventListener("click", () => {
        openCapture(who, eth === undefined ? null : parseInt(eth, 10), disp);
      });
      return c;
    }
    m = /^\s*(?:\$\s+)?cloonix\s+cli\s+\S+\s+cnf\s+(\S+)\s+eth(\d+)\s+sniff=on\s*$/.exec(text);
    if (m)
      return el("div", "color:var(--soft);", ind + "eth" + m[2] + " of " + m[1] +
                ": right-click it in the canvas, \"Sniff on\"");
    return null;
  }

  // One line of text, styled by what it is.
  function textRow(text) {
    if (text === "") return el("div", "height:.7em;");
    var web = webRow(text);
    if (web) return web;
    var cmd = /^\s*(?:\$\s+)?(cloonix\s.*)$/.exec(text);
    if (cmd) {
      var c = el("div", "color:var(--accent);cursor:copy;border-radius:3px;", text);
      c.title = "click to copy this command";
      c.addEventListener("click", () => { copyText(cmd[1], c); });
      return c;
    }
    if (/^\s+\.\s/.test(text)) return el("div", "color:var(--soft);", text);
    if (/^-{3,}\s*$/.test(text.trim())) return el("div", "color:var(--soft);", text);
    if (/^[A-Z][A-Z0-9 ,'-]{5,}$/.test(text.trim()))
      return el("div", "color:var(--warn);font-weight:600;", text);
    if (/^\s*ACT\s+\d+/.test(text))
      return el("div", "color:var(--act);", text);
    return el("div", "", text);
  }

  // the on-canvas demo panel
  function openDemoPanel() {
    var key = "demo_" + (g_demo_seq++);
    var title = "Demo";

    var state = { panel: null, ws: null, term: null, fit: null,
                  transferred: false, popup: null,
                  sound: true, voice: "", clip: null, queue: [], acts: {} };

    function close() {
      voiceStop();
      hist.t0 = 0;               // a close is no failure to say
      if (hist.tick) clearInterval(hist.tick);
      historyClose();
      try { if (state.ws) state.ws.close(); } catch (e) {}
      try { if (state.term) state.term.dispose(); } catch (e) {}
      try { if (state.popup && !state.popup.closed) state.popup.close(); } catch (e) {}
      panel.remove();
      delete g_demo_panels[key];
    }

    // the log at the top left, the Comments along the right side, the net in
    // the room left; one over the other on a narrow page
    var wide = canvas.parentElement.clientWidth >= 1100;
    var shell = makePanelShell(title, close, 560, wide ? 300 : 460, state);
    var panel = shell.panel, bar = shell.bar;
    state.panel = panel;

    // Register BEFORE wiring so raise/lower/transfer see it.
    // close belongs ON the state, not only in the closure.
    state.close = close;
    g_demo_panels[key] = state;

    // controls row
    var ctrl = el("div", ".tools");

    var playBtn   = panelBtn("Play", "main");
    var cmdsBtn   = panelBtn("Commands", "");
    var editBtn   = panelBtn("Edit lab", "");
    var labBtn    = panelBtn("Save lab", "");
    var clearBtn  = panelBtn("Clear", "");
    var histBtn   = panelBtn("Comments", "");
    var soundBtn  = panelBtn("Sound", "go");
    var stopBtn   = panelBtn("Stop and delete", "bad");

    var stateLbl = el("span", "", "idle");

    playBtn.title = "the labs, the exercises, the demos";
    cmdsBtn.title = "the lines that build the net as it is, in the log";
    editBtn.title = "the net as a text, to change and apply";
    labBtn.title = "the net as a file";
    histBtn.title = "the panel that explains";
    soundBtn.title = "a sentence said as an act begins";
    stopBtn.title = "the demo ended, the net erased";
    ctrl.append(playBtn, histBtn, soundBtn, stopBtn, cmdsBtn, editBtn, labBtn,
                clearBtn, stateLbl);
    panel.appendChild(ctrl);

    // xterm log (fills the whole lower area)
    var termHost = document.createElement("div");
    termHost.style.cssText = "flex:1 1 auto;min-height:0;background:" +
                             TERM_OPTS.theme.background + ";";
    panel.appendChild(termHost);

    var term = new Terminal(Object.assign({}, TERM_OPTS,
                                          { convertEol: true, cursorBlink: false }));
    var fit = new FitAddon.FitAddon();
    term.loadAddon(fit);
    term.open(termHost);
    try { fit.fit(); } catch (e) {}
    state.term = term; state.fit = fit;
    state.focus = () => { focusTerm(state.term); };
    // A key typed in the log while a demo runs goes to the demo: one text
    // frame per key, which the server hands to the demo's stdin as a line.
    term.onData(data => {
      if (state.ws && state.ws.readyState === WebSocket.OPEN)
        state.ws.send(data);
    });
    state.panelRef = state;
    // After re-docking from a tab, refit the xterm to the restored panel
    // size.
    state.onReturn = () => {
      setTimeout(() => { try { fit.fit(); } catch (e) {} }, 50);
    };

    // Refit when the panel is resized (makePanelShell's grip changes height).
    try {
      var ro = new ResizeObserver(() => { try { fit.fit(); } catch (e) {} });
      ro.observe(termHost);
    } catch (e) {}

    // title-bar right-click menu: Move to new tab / Close
    panelBarMenu(bar, close, () => {
      try { transferPanelToTab(panel, title, g_demo_panels, key); }
      catch (err) { try { fit.fit(); } catch (e) {} }
    });

    // Comments panel: About (the file docstring), then Steps (story text, folded
    // commands, stderr, end), rebuilt from the kept events when reopened.
    // userOff: the reader closed the panel, the next Play leaves it closed
    var hist = { key: key + "_history", state: null, name: "",
                 about: null, events: [], t0: 0, tick: null, ui: null,
                 userOff: false };

    function isExercise() { return /^fix_/.test(hist.name); }

    // The tests of a lab, as TAP tells them, "ok 1 - pc1 ping ..", a tick or a
    // cross each; Check plays them again.
    function testLine(t) {
      var ts = hist.tests, m;
      if ((m = /^1\.\.(\d+)$/.exec(t))) {
        if (!ts || ts.rows.length !== +m[1])
          hist.tests = ts = { rows: Array.from({ length: +m[1] }, () => {
            return { raw: "", ok: null, why: "" }; }) };
        ts.at = 0;
      } else if (!ts || ts.at === null) return false;
      else if ((m = /^(not )?ok (\d+) - (.*)$/.exec(t)) && ts.rows[m[2] - 1]) {
        ts.at = +m[2];
        ts.rows[ts.at - 1] = { raw: m[3].trim(), ok: !m[1], why: "" };
      } else if (/^# \d+ of \d+ hold$/.test(t)) ts.at = null;
      else if (t[0] === "#") {
        if (ts.at) ts.rows[ts.at - 1].why += t.replace(/^#\s*/, "") + "\n";
      } else return false;
      testsDraw();
      return true;
    }

    function testsHeld() {
      var rows = hist.tests ? hist.tests.rows : [];
      return { ok: rows.filter(r => r.ok).length,
               of: rows.length };
    }

    function testsCheck() {
      hist.tests.rows.forEach(r => { r.ok = null; r.why = ""; });
      testsDraw();
      labRun("test", labBase64(new TextEncoder().encode(
        hist.tests.rows.map(r => r.raw + "\n").join(""))),
        t => { if (!testLine(t)) writeLine(t + "\n"); },
        () => {
          // those that no word came of are not held
          hist.tests.rows.forEach(r => { r.ok = !!r.ok; });
          testsDraw();
        });
    }

    function testsDraw() {
      var ui = hist.ui, ts = hist.tests;
      if (!ui) return;
      ui.tests.textContent = "";
      ui.tests.style.display = ts ? "block" : "none";
      if (!ts) return;
      var held = testsHeld(), row = el("div", "");
      var runs = ts.rows.some(r => r.ok === null);
      row.className = "row";
      row.appendChild(el("b", "flex:1;color:var(--" + (held.ok === held.of ? "ok" :
        "ink") + ");", runs ? "the tests are played…" : held.ok < held.of ?
        held.ok + " of " + held.of + " tests hold" :
        isExercise() ? "bravo" : "every test holds"));
      var check = panelBtn("Check", runs ? "" : "main", testsCheck);
      check.disabled = runs;
      row.appendChild(check);
      ui.tests.appendChild(row);
      ts.rows.forEach(r => {
        var line = el("div", "margin-top:4px;font:12px ui-monospace,monospace;");
        line.append(el("span", "font-weight:700;color:var(--" + (r.ok === null ?
          "soft" : r.ok ? "ok" : "bad") + ");", r.ok === null ? "… " : r.ok ?
          "✓ " : "✗ "), r.raw);
        if (r.why) line.appendChild(el("div",
          "color:var(--soft);white-space:pre-wrap;margin-left:18px;",
          r.why.trim()));
        ui.tests.appendChild(line);
      });
    }

    // green while it is open
    function historyBtnSync() { histBtn.classList.toggle("go", !!hist.state); }

    function historyClose() {
      var hs = hist.state;
      hist.state = null; hist.ui = null;
      historyBtnSync();
      canvasHighlight(null);
      if (!hs) return;
      hs.panel.remove();
      delete g_demo_panels[hist.key];
    }

    function historyStatus() {
      var ui = hist.ui;
      if (!ui) return;
      var n = ui.sections.length - 1;          // the introduction is not a step
      var last = hist.events.length ? hist.events[hist.events.length - 1] : null;
      if (last && last.k === "end") {
        ui.status.textContent = (last.ok || last.tests ? "done" : "failed") + " · " +
          n + " step" + (n === 1 ? "" : "s") + " · " + fmtClock(last.at);
        ui.status.style.color = last.tests ? "var(--warn)" :
                                last.ok ? "var(--ok)" : "var(--bad)";
      } else if (hist.t0) {
        ui.status.textContent = "running · step " + n + " · " +
          fmtClock((Date.now() - hist.t0) / 1000);
        ui.status.style.color = "var(--warn)";
      } else {
        ui.status.textContent = "";
      }
    }

    function sectionMark(sec, state) {
      var c = { run: "var(--warn)", ok: "var(--ok)", ko: "var(--bad)" }[state];
      sec.badge.style.background = c;
      sec.chip.style.borderColor = c;
      sec.chip.style.color = (state === "run") ? "var(--well)" : c;
      sec.chip.style.background = (state === "run") ? c : "transparent";
    }

    function sectionNew(title, when) {
      var sec = sectionMake(title, when);
      sec.title = title;
      historyTitle();
      return sec;
    }

    function sectionMake(title, when) {
      var ui = hist.ui, idx = ui.sections.length;
      var prev = idx ? ui.sections[idx - 1] : null;
      if (prev) sectionMark(prev, "ok");
      var box = el("div", "margin:0 0 14px 0;");
      var head = el("div",
        "display:flex;align-items:baseline;gap:8px;margin-bottom:4px;" +
        "padding-bottom:3px;border-bottom:1px solid var(--line);" +
        "font-family:system-ui,sans-serif;white-space:normal;");
      var badge = el("span",
        "flex-shrink:0;min-width:20px;padding:1px 6px;border-radius:10px;" +
        "color:var(--well);font-size:11px;font-weight:700;text-align:center;",
        idx ? String(idx) : "i");
      var act = /^(act\s+\d+)\s*:?\s*(.*)$/i.exec(title);
      var ttl = el("span", "flex:1;color:var(--ink);font-size:13px;font-weight:600;");
      if (act) {
        ttl.appendChild(el("span", "color:var(--act);text-transform:uppercase;" +
                                   "margin-right:8px;", act[1]));
        ttl.appendChild(document.createTextNode(act[2]));
      } else ttl.textContent = title;
      head.appendChild(badge); head.appendChild(ttl);
      if (when) head.appendChild(el("span", "color:var(--soft);font-size:11px;", when));
      var body = el("div", "");
      box.appendChild(head);
      // the hints of an exercise, one click away
      if (idx && isExercise()) {
        var fold = el("details");
        fold.append(el("summary", "cursor:pointer;color:var(--soft);", "show"),
                    body);
        box.appendChild(fold);
      } else box.appendChild(body);
      ui.steps.appendChild(box);
      var chip = el("span",
        "cursor:pointer;padding:0 7px;border:1px solid;border-radius:10px;" +
        "font:600 11px system-ui,sans-serif;line-height:17px;",
        idx ? String(idx) : "i");
      chip.title = title;
      var sec = { box: box, body: body, badge: badge, chip: chip,
                  cmds: null, cmdList: null, cmdCount: 0, names: new Set() };
      // the mouse on a step outlines on the canvas the items it acted on
      [chip, head].forEach(e => {
        e.addEventListener("mouseenter", () => { canvasHighlight(sec.names); });
        e.addEventListener("mouseleave", () => { canvasHighlight(null); });
      });
      chip.addEventListener("click", () => {
        historyTab("steps");
        ui.follow = false;
        ui.steps.scrollTop = box.offsetTop - ui.steps.offsetTop - 4;
      });
      ui.index.appendChild(chip);
      ui.sections.push(sec);
      sectionMark(sec, "run");
      return sec;
    }

    function sectionCmd(sec, line) {
      if (!sec.cmds) {
        sec.cmds = el("details", "margin-top:6px;color:var(--soft);");
        sec.cmdSum = el("summary", "cursor:pointer;font:11px system-ui,sans-serif;");
        sec.cmdList = el("div", "margin:4px 0 0 10px;");
        sec.cmds.appendChild(sec.cmdSum); sec.cmds.appendChild(sec.cmdList);
        sec.box.appendChild(sec.cmds);
      }
      sec.cmdCount++;
      cmdNames(line).forEach(n => { sec.names.add(n); });
      sec.cmdSum.textContent = sec.cmdCount + " cloonix command" +
        (sec.cmdCount === 1 ? "" : "s") + ", as typed in a shell";
      sec.cmdList.appendChild(textRow(line.replace(/^\s+/, "")));
    }

    // Draw one event. Called live, and for every kept event on a reopen.
    function historyDraw(ev) {
      var ui = hist.ui;
      if (!ui) return;
      var cur = ui.sections[ui.sections.length - 1];
      if (ev.k === "story") {
        var m = /^\[\s*(\d+(?:\.\d+)?)s\]\s*(.*)$/.exec(ev.t);
        var n = m ? null : /^(\d+)\.\s+(.*)$/.exec(ev.t);
        if (m)      sectionNew(m[2], fmtClock(parseFloat(m[1])));
        else if (n) sectionNew(n[2], "");
        else        cur.body.appendChild(textRow(ev.t));
      } else if (ev.k === "cmd") {
        sectionCmd(cur, ev.t);
      } else if (ev.k === "note") {
        cur.body.appendChild(el("div",
          "color:var(--" + (ev.bad ? "bad" : ev.soft ? "soft" : "warn") +
          ");white-space:pre-wrap;",
          ev.t));
      } else if (ev.k === "subend") {
        // all.py: 0 done; 3 (EXIT_UNAVAILABLE of demolib) cannot run here,
        // anything else a failure: either stops the run
        var out = (ev.rc === 0) ? "ok" : (ev.rc === 3) ? "na" : "ko";
        sectionMark(cur, out === "ok" ? "ok" : "ko");
        ui.steps.appendChild(el("div",
          "margin:4px 0 10px 0;padding:8px 10px;border-radius:4px;" +
          "white-space:normal;font:12px system-ui,sans-serif;border:1px solid " +
          { ok: "var(--ok);color:var(--ok);", na: "var(--warn);color:var(--warn);",
            ko: "var(--bad);color:var(--bad);" }[out],
          { ok: "End of demo " + ev.path + ".",
            na: ev.path + " cannot run here, the reason above: the run stops, " +
                "the network stays for inspection.",
            ko: ev.path + " failed, exit " + ev.rc + ", the reason above in " +
                "red: the run stops, the network stays for inspection." }[out]));
        historyTitle();
      } else if (ev.k === "end") {
        sectionMark(cur, ev.ok || ev.tests ? "ok" : "ko");
        var endBox = el("div",
          "margin:4px 0 10px 0;padding:8px 10px;border-radius:4px;" +
          "white-space:normal;font:12px system-ui,sans-serif;" +
          "border:1px solid;color:var(--" +
          (ev.tests ? "warn" : ev.ok ? "ok" : "bad") + ");",
          ev.tests ? ev.tests
            : ev.ok
            ? "It went to its end; the network keeps running. A blue " +
              "line above acts on a click: a terminal line runs in the " +
              "terminal of its node, a capture line opens the capture of its " +
              "cable, a cloonix line is copied for a shell."
            : ev.stopped
            ? "The demo was stopped, everything deleted."
            : "The demo stopped on a failure, the reason in red above and in " +
              "the log of the Demo panel; the machines stay for inspection.");
        ui.steps.appendChild(endBox);
      }
      if (ui.follow) ui.steps.scrollTop = ui.steps.scrollHeight;
      historyStatus();
    }

    function historyTab(which) {
      var ui = hist.ui;
      if (!ui) return;
      ui.steps.style.display = (which === "steps") ? "block" : "none";
      ui.head.style.display = (which === "steps") ? "block" : "none";
      ui.index.style.display = (which === "steps") ? "flex" : "none";
      ui.about.style.display = (which === "about") ? "block" : "none";
      [["steps", ui.tabSteps], ["about", ui.tabAbout]].forEach(p => {
        p[1].style.color = (p[0] === which) ? "var(--ink)" : "var(--soft)";
        p[1].style.borderBottomColor = (p[0] === which) ? "var(--warn)" : "transparent";
      });
    }

    // all.py: the demo it plays and its step in the title, "#demo# n/N path
    // line" starting a demo, "#demoend# path rc" ending it.
    function historyTitle() {
      var st = hist.state, ui = hist.ui;
      if (!st || !ui) return;
      var lbl = st.panel.firstElementChild.querySelector("b");
      if (!lbl) return;
      var t = "Comments" + (hist.name ? " — " + hist.name : "");
      if (hist.sub) {
        t += " · " + hist.sub.n + "/" + hist.sub.of + " " + hist.sub.path;
        var n = ui.sections.length - 1;
        if (hist.sub.ended) t += " · end of demo";
        else if (n > 0) t += " · step " + n + ": " + ui.sections[n].title;
      }
      lbl.textContent = t;
    }

    function headDraw() {
      var ui = hist.ui;
      if (!ui) return;
      var a = hist.sub ? hist.subAbout : hist.about;
      var where = hist.sub ? hist.sub.n + "/" + hist.sub.of + " " +
                             hist.sub.path : (hist.name || "demo");
      ui.head.textContent = "";
      ui.head.appendChild(el("div", "font-weight:600;font-size:13px;color:var(--ink);",
        where));
      var what = a && a.title ? a.title : hist.sub ? hist.sub.line : "";
      if (what)
        ui.head.appendChild(el("div", "margin-top:3px;color:var(--ink);", what));
    }

    function historyFill() {
      var ui = hist.ui, a = hist.about;
      canvasHighlight(null);     // of a chip that goes with no mouseleave
      ui.steps.textContent = ""; ui.index.textContent = ""; ui.about.textContent = "";
      ui.sections = []; ui.follow = true;
      headDraw();
      if (a) {
        ui.about.appendChild(el("div",
          "font:600 14px system-ui,sans-serif;color:var(--ink);white-space:normal;" +
          "margin-bottom:8px;", a.title));
        a.lines.forEach(t => { ui.about.appendChild(textRow(t)); });
      } else {
        ui.about.appendChild(el("div", "color:var(--soft);white-space:normal;",
          "No docstring in this file."));
      }
      sectionNew("start", "");
      hist.events.forEach(historyDraw);
      historyStatus();
      historyTitle();
      testsDraw();
    }

    function historyOpen() {
      if (hist.state) { raisePanel(hist.state.panel); return; }
      var room = canvas.parentElement, wide = room.clientWidth >= 1100;
      var W = Math.min(660, Math.round(room.clientWidth * (wide ? 0.46 : 1)) - 10);
      var H = Math.min(wide ? 2000 : 600, room.clientHeight - 20);
      var hs = { panel: null, transferred: false, popup: null };
      var shell = makePanelShell("Comments", () => {
        hist.userOff = true;
        historyClose();
      }, W, H, hs);
      hs.panel = shell.panel;
      hs.close = historyClose;
      hist.state = hs;
      historyBtnSync();
      g_demo_panels[hist.key] = hs;
      shell.panel.style.left = Math.max(0, room.clientWidth - W - 10) + "px";

      var grip = shell.panel.lastChild;
      function add(e) { shell.panel.insertBefore(e, grip); return e; }
      var tabs = add(el("div",
        "display:flex;align-items:center;gap:2px;padding:0 8px;flex-shrink:0;" +
        "background:var(--well);border-bottom:1px solid var(--line);" +
        "font:12px system-ui,sans-serif;"));
      function tab(label, which) {
        var t = el("span", "cursor:pointer;padding:6px 10px;" +
                           "border-bottom:2px solid transparent;", label);
        t.addEventListener("mousedown", e => { e.stopPropagation(); });
        t.addEventListener("click", () => { historyTab(which); });
        tabs.appendChild(t);
        return t;
      }
      var ui = { sections: [], follow: true };
      ui.tabSteps = tab("Steps", "steps");
      ui.tabAbout = tab("About", "about");
      ui.tabSteps.title = "the run, step by step, each step with its cloonix " +
                          "commands folded";
      ui.tabAbout.title = "the whole description of the demo";
      var save = el("span", "cursor:pointer;padding:2px 8px;margin-left:8px;" +
                            "border:1px solid var(--line);border-radius:4px;" +
                            "color:var(--soft);font-size:11px;", "Save");
      save.title = "download these comments as a markdown file";
      save.addEventListener("mousedown", e => { e.stopPropagation(); });
      save.addEventListener("click", historySave);
      tabs.appendChild(save);
      ui.status = el("span", "margin-left:auto;font-size:11px;");
      tabs.appendChild(ui.status);
      ui.index = add(el("div",
        "display:flex;flex-wrap:wrap;gap:4px;padding:5px 8px;flex-shrink:0;" +
        "border-bottom:1px solid var(--line);background:var(--well);"));
      // the description of the demo stays at the top, the steps scroll under
      ui.head = add(el("div",
        "flex-shrink:0;max-height:30%;overflow:auto;padding:8px 12px;" +
        "border-bottom:1px solid var(--line);background:var(--raised);" +
        "white-space:normal;font:12px system-ui,sans-serif;color:var(--ink);"));
      ui.tests = add(el("div", "display:none;flex-shrink:0;max-height:40%;" +
        "overflow:auto;padding:8px 12px;border-bottom:1px solid var(--line);"));
      var pane = "flex:1 1 auto;min-height:0;overflow-y:scroll;padding:10px 12px;" +
                 "white-space:pre;color:var(--ink);scrollbar-width:thin;" +
                 "scrollbar-color:var(--soft) var(--well);" +
                 "font:12px 'SF Mono','Fira Code',monospace;line-height:1.4;";
      ui.steps = add(el("div", pane));
      ui.about = add(el("div", pane));
      [ui.steps, ui.about, ui.index, ui.head, ui.tests].forEach(p => {
        p.addEventListener("mousedown", e => { e.stopPropagation(); });
      });
      // The view follows the run until the reader scrolls up, and again once
      // he is back at the bottom.
      ui.steps.addEventListener("scroll", () => {
        ui.follow = ui.steps.scrollTop + ui.steps.clientHeight >=
                    ui.steps.scrollHeight - 24;
      });
      hist.ui = ui;
      historyFill();
      historyTab("steps");
    }

    // The comments as markdown: About, then each step, its text, its
    // commands and how the demo ended, the worked example to keep.
    function historyMarkdown() {
      var out = [], a = hist.about, cmds = [];
      function flush() {
        if (cmds.length) out.push("", "```sh", cmds.join("\n"), "```");
        cmds = [];
      }
      out.push("# " + (a ? a.title : (hist.name || "demo")), "");
      if (hist.name) out.push("Demo: `" + hist.name + "`", "");
      if (a && a.lines.length) out.push("```", a.lines.join("\n"), "```", "");
      hist.events.forEach(ev => {
        if (ev.k === "story") {
          var m = /^\[\s*(\d+(?:\.\d+)?)s\]\s*(.*)$/.exec(ev.t);
          var n = m ? null : /^(\d+)\.\s+(.*)$/.exec(ev.t);
          if (m || n) {
            flush();
            out.push("", "## " + (m ? m[2] + "  (" + fmtClock(parseFloat(m[1])) +
                                      ")" : n[2]), "");
          } else
            out.push(ev.t.replace(/\s+$/, "") ? "    " + ev.t : "");
        } else if (ev.k === "cmd") {
          cmds.push(ev.t.replace(/^\s+/, ""));
        } else if (ev.k === "note") {
          out.push("> " + ev.t);
        } else if (ev.k === "end") {
          flush();
          out.push("", "**" + (ev.ok ? "done" : ev.stopped ? "stopped"
                                              : "failed") +
                   "** after " + fmtClock(ev.at));
        }
      });
      flush();
      return out.join("\n") + "\n";
    }

    function historySave() {
      saveFile((hist.name || "demo").replace(/\.py$/, "").replace(/\//g, "_") +
               "_comments.md",
               new Blob([historyMarkdown()], { type: "text/markdown" }));
    }

    function historyStart(name, script) {
      hist.name = name || "";
      hist.sub = null;
      hist.about = parseAbout(script);
      hist.events = [];
      hist.stopped = false;
      hist.tests = null;
      hist.t0 = Date.now();
      if (hist.tick) clearInterval(hist.tick);
      hist.tick = setInterval(historyStatus, 1000);
      if (hist.state) historyFill(); else if (!hist.userOff) historyOpen();
      historyTab("steps");
    }

    function historyEvent(ev) {
      hist.events.push(ev);
      historyDraw(ev);
    }

    function historyEnd(ok) {
      if (!hist.t0) return;
      // a lab made, a test of it that does not hold: an exercise is so
      var held = testsHeld(), tests = "";
      if (!hist.stopped && held.ok < held.of)
        tests = held.ok + " of " + held.of + " tests hold. " + (isExercise() ?
          "The fault is yours to find: repair it in a terminal, then Check." :
          "The reason is under the test, above.");
      // all.py said the failure at the end of its demo already
      else if (!ok && !hist.stopped && !hist.sub) voiceFailure(hist.name);
      if (hist.tick) { clearInterval(hist.tick); hist.tick = null; }
      historyEvent({ k: "end", ok: ok, stopped: hist.stopped, tests: tests,
                     at: (Date.now() - hist.t0) / 1000 });
      hist.t0 = 0;
      historyStatus();
    }

    // The voice: the phrase of demos/voice for the demo started, made into
    // audio/<area>/<demo>.ogg by debug/demo_voice.py, then the phrase of
    // each act that has one, audio/<area>/<demo>.act<n>.ogg, as the act
    // starts. Clips are queued, never cut by the next one.
    function voicePlay() {
      voiceStop();
      voiceQueue(state.voice);
    }

    function voiceQueue(url) {
      if (!state.sound || !url) return;
      state.queue.push(url);
      if (!state.clip) voiceNext();
    }

    function voiceNext() {
      var url = state.queue.shift();
      state.clip = null;
      if (!url) return;
      var a = new Audio(url);
      state.clip = a;
      a.addEventListener("ended", () => {
        if (state.clip === a) voiceNext();
      });
      a.addEventListener("error", () => {
        historyEvent({ k: "note", bad: true, t: "no voice clip " + url +
                       ", or this browser plays no ogg" });
        if (state.clip === a) voiceNext();
      });
      a.play().catch(e => {
        if (e.name !== "AbortError" && !a.error)
          historyEvent({ k: "note", bad: true,
                         t: "the browser refused the voice (" + e.name + ")" });
      });
    }

    // The acts of the demo started that demos/voice gives a phrase.
    function voiceActs(key) {
      state.acts = {};
      if (!key) return;
      shareFile("voice", "demos")
        .then(txt => {
          (txt || "").split(/\r?\n/).forEach(ln => {
            var m = /^(\S+\.py)\s+act\s+(\d+)\s/.exec(ln);
            if (m && m[1] === key) state.acts[m[2]] = true;
          });
        })
        .catch(() => {});
    }

    function voiceStop() {
      state.queue = [];
      if (state.clip) { state.clip.pause(); state.clip = null; }
      try { if (window.speechSynthesis) window.speechSynthesis.cancel(); }
      catch (e) {}
    }

    // Why the demo failed, said: the recorded clip, then the first line of
    // the reason by the voice of the browser when it has an english one.
    function failureReason() {
      var notes = hist.events.filter(e => e.k === "note");
      var bad = notes.filter(e => e.bad);
      var first = (bad[0] || notes[0] || { t: "" }).t;
      return first.split("\n")[0].replace(/[_*#]/g, " ").trim().slice(0, 240);
    }

    function voiceFailure(demo) {
      voiceStop();
      if (!state.sound) return;
      var reason = failureReason();
      var a = new Audio("/audio/demo_failed.ogg");
      state.clip = a;
      a.addEventListener("ended", () => {
        var ss = window.speechSynthesis;
        if (!ss || !reason || state.clip !== a) return;
        var vs = ss.getVoices().filter(v => /^en/i.test(v.lang));
        if (!vs.length) return;
        var u = new SpeechSynthesisUtterance(
          (demo ? demo.replace(/\.py$/, "").replace(/[\/_]/g, " ") + ": " : "") +
          reason);
        u.voice = vs.filter(v => /en-GB/i.test(v.lang))[0] || vs[0];
        u.rate = 0.95;
        ss.speak(u);
      });
      a.play().catch(() => {});
    }

    // One play frame: story, "cloonix ..."/"tar ..." command (log and fold),
    // server verdict, else demo stderr or a key request.
    function playLine(s) {
      if (s.indexOf(STORY_MARK) === 0) {
        var st = s.slice(STORY_MARK.length).replace(/\r?\n$/, "");
        var dm = /^#demo# (\d+)\/(\d+) (\S+)\s*(.*)$/.exec(st);
        var de = /^#demoend# (\S+) (-?\d+)$/.exec(st);
        if (dm) {
          // a demo of all.py: its own steps from 1, its own Save
          hist.sub = { n: dm[1], of: dm[2], path: dm[3], line: dm[4],
                       ended: false };
          hist.subAbout = null;
          hist.events = [];
          if (hist.ui) historyFill();
          (sub => {
            var cut = sub.path.lastIndexOf("/");
            shareFile(sub.path.slice(cut + 1),
                      cut >= 0 ? "demos/" + sub.path.slice(0, cut) : "demos")
              .then(txt => {
                if (txt == null || hist.sub !== sub) return;
                hist.subAbout = parseAbout(txt);
                headDraw();
              })
              .catch(() => {});
          })(hist.sub);
          state.voice = "/audio/" + dm[3].replace(/\.py$/, "") + ".ogg";
          voicePlay();
        } else if (de && hist.sub) {
          hist.sub.ended = true;
          historyEvent({ k: "subend", path: de[1], rc: parseInt(de[2], 10) });
          var rc = parseInt(de[2], 10);
          if (rc !== 0) voiceFailure(de[1]);
        } else {
          // an act begins: its phrase, if any; all.py plays the openings only
          var act = /^\[\s*\d+(?:\.\d+)?s\]\s*acts?\s+(\d+)\b/i.exec(st);
          if (act && !hist.sub && state.acts[act[1]]) {
            delete state.acts[act[1]];       // once, a step named again
            voiceQueue(state.voice.replace(/\.ogg$/, ".act" + act[1] + ".ogg"));
          }
          historyEvent({ k: "story", t: st });
        }
        return;
      }
      writeLine(s);
      var t = s.replace(/\r?\n$/, "");
      if (g_lab_playing && testLine(t)) return;
      if (/^(?:cloonix|tar|cd) /.test(t))   historyEvent({ k: "cmd", t: t });
      else if (t.indexOf("[KO stopped") === 0) hist.stopped = true;
      else if (t.indexOf("[DONE") === 0) {
        labEnd(/ok=1 ko=0/.test(t));
        historyEnd(/ok=1 ko=0/.test(t));
      }
      // the tests say it better than the exit of the run
      else if (t.indexOf("[KO") === 0 && testsHeld().ok < testsHeld().of) return;
      else if (t.indexOf("[KO") === 0)   historyEvent({ k: "note", bad: true, t: t });
      else if (t.indexOf(">>> ") === 0 || !t.trim() ||
               g_lab_playing && t[0] === "#") return;
      else historyEvent({ k: "note", soft: !!g_lab_playing, bad: /Traceback|Error|failed|could not|did not/i.test(t),
                          t: t.replace(/press Enter here/, "press Enter in the log of the Demo panel") });
    }

    // colourised log writer
    function writeLine(s) {
      var color = s.indexOf(">>> ") === 0 ? "36" : s.indexOf("[KO") === 0 ? "31"
                : s.indexOf("[DONE") === 0 ? "1" : "";
      term.write(color ? "\x1b[" + color + "m" + s + "\x1b[0m\r\n"
                       : s.replace(/\n/g, "\r\n"));
    }

    // a lab of cr-lab.js, how is apply or dry, with --only or not, or one
    // of demos/labs, how is take and lab its name; what is its name, its about
    // and its text
    state.playLab = (how, lab, what) => {
      if (playBtn.disabled) {
        writeLine("\x1b[31m[a demo is playing: stop it, then drop the lab again]\x1b[0m");
        return;
      }
      state.voice = "";
      state.acts = {};
      labBegin(how, what.text);
      // the view of the user stays, but for a lab that erases what is there
      if (how === "take" || !g_nodes.length) viewForRun();
      connectPlay('"""' + (what.about || what.name).replace(/"/g, "'") + '"""',
                  what.name, "#!cloonix-play-lab " + how + "\n" + lab);
    };
    editBtn.addEventListener("click", () => { labEdit(writeLine); });
    labBtn.addEventListener("click", () => { labSave(writeLine); });

    function runScript(script, dir, name) {
      if (!script || !script.trim()) { writeLine("\x1b[33m(nothing to play)\x1b[0m"); return; }
      var area = (dir || "").replace(/^demos\/?/, "");
      // all.py has no phrase of its own: each demo it plays says its own
      state.voice = (!name || /^PLAYS_THE_PACKAGES\s*=\s*True\b/m.test(script))
                    ? "" : "/audio/" + (area ? area + "/" : "") +
                           name.replace(/\.py$/, "") + ".ogg";
      voiceActs(state.voice ? (area ? area + "/" : "") + name : "");
      viewForRun();
      labBegin("", "");
      connectPlay(script, name,
                  (name ? "#!cloonix-play-dir " + (dir || "") + "\n" +
                          "#!cloonix-play-name " + name + "\n" : "") + script);
      voicePlay();
    }

    // Positions of an earlier run that never got their item are dropped;
    // the fit is asked again, at the bottom of the view (g_demo_view).
    function viewForRun() {
      g_saved_positions = Object.create(null);
      g_has_fitted = false;
      g_fit_anim = null;
    }

    // one run of the host: its text for the Comments, its frame to send
    function connectPlay(script, name, frame) {
      g_demo_view = "plays";
      historyStart(name, script);
      playBtn.disabled = true;
      stateLbl.textContent = "playing…";

      var ws = new WebSocket(wsUrl("/play"));
      state.ws = ws;
      ws.onopen    = () => { ws.send(frame); };
      ws.onmessage = ev => { playLine(ev.data); };
      ws.onerror   = () => { writeLine("\x1b[31m[ws error]\x1b[0m"); };
      ws.onclose   = () => {
        g_demo_view = g_has_fitted || !g_nodes.length ? "" : "ended";
        // a net that says no place is tidied, once its last items are told
        setTimeout(() => {
          var view = g_demo_view;
          if (state.ws || !g_nodes.length) return;
          g_demo_view = "ended";
          if (!tidy(false)) g_demo_view = view;
        }, 700);
        if (hist.t0)                     // no verdict came
          writeLine("\x1b[31m[the link with the server was lost]\x1b[0m");
        historyEnd(false);
        playBtn.disabled = false;
        stateLbl.textContent = "idle";
        state.ws = null;
      };
    }

    // The picker shows the labs of demos/labs, then demos/packages: the
    // packages of the chapter "The course", in its order, each demo with its
    // line of that chapter.
    function browseOpen(opts) {
      var dialog = panelDialog(opts.view ? "Demos: one is playing, the list only"
                                         : "Labs and demos");
      var box = dialog.box, destroy = dialog.close;

      var listHost = el("div", ".list"), btnRow = el("div", ".row end");
      btnRow.appendChild(panelBtn(opts.view ? "Close" : "Cancel", "", destroy));
      box.append(listHost, btnRow);

      function note(text) {
        listHost.appendChild(el("div", "color:var(--bad);", text));
      }

      function titleRow(host, title) {
        host.appendChild(el("div", ".title", title));
      }

      function pickRow(host, path, text, pick) {
        var r = el("div", ".pick");
        r.append(el("code", "", path), el("span", "color:var(--soft);", text));
        if (opts.view) r.style.cursor = "default";
        else r.addEventListener("click", () => { destroy(); pick(); });
        host.appendChild(r);
      }

      function demoRow(path, text) {
        var cut = path.lastIndexOf("/");
        var dir = cut >= 0 ? "demos/" + path.slice(0, cut) : "demos";
        pickRow(listHost, path, text, () => {
          opts.onPick(path.slice(cut + 1), dir);
        });
      }

      // a toy has no lab: demos is asked first, no missing directory is
      function listDirs(dir) {
        return fetch("/files/list?dir=" + dir, { cache: "no-store" })
          .then(r => { return r.ok ? r.json() : { dirs: [] }; })
          .then(j => j.dirs);
      }
      var labHost = el("div", ".group");
      listHost.appendChild(labHost);
      listDirs("demos").then(dirs => {
        return dirs.indexOf("labs") < 0 ? [] : listDirs("demos/labs");
      }).then(names => {
        return Promise.all(names.map(name => {
          return fetch("/files/get?name=lab.yml&dir=demos/labs/" + name,
                       { cache: "no-store" })
            .then(r => r.arrayBuffer())
            .then(b => {
              return labTitle([{ name: "lab.yml", data: new Uint8Array(b) }]);
            });
        }));
      }).then(labs => {
        // the simplest at the top
        labs.sort((a, b) => (b.name === FIRST_LAB) - (a.name === FIRST_LAB));
        [["Labs: a net made at once, then its tests", false],
         ["Exercises: find the fault", true]].forEach(part => {
          var some = labs.filter(what => {
            return /^fix_/.test(what.name) === part[1]; });
          if (some.length) titleRow(labHost, part[0]);
          some.forEach(what => {
            pickRow(labHost, what.name,
                    what.about.split("\n")[0].replace(/^exercise, find the fault: /, ""),
                    () => { state.playLab("take", what.name, what); });
          });
        });
      }).catch(() => { note("(could not read demos/labs)"); });

      shareFile("packages", "demos")
        .then(txt => {
          var nb = 0;
          if (txt == null) { note("(demos/packages is missing on the server)"); return; }
          txt.split(/\r?\n/).forEach(ln => {
            var m;
            if (!ln.trim() || ln.charAt(0) === "#") return;
            if ((m = /^(\d+)\s+(.+)$/.exec(ln))) {
              titleRow(listHost, "Package " + m[1] + ": " + m[2].trim());
              return;
            }
            if ((m = /^(\S+\.py)\s*(.*)$/.exec(ln))) { demoRow(m[1], m[2].trim()); nb++; }
          });
          if (!nb) note("(no demo in demos/packages)");
        })
        .catch(() => { note("(could not read demos/packages)"); });

    }

    function pickAndPlay() {
      browseOpen({
        onPick: (name, dir) => {
          shareFile(name, dir || "")
            .then(txt => {
              if (txt == null) { writeLine("\x1b[31m[could not load " + name + "]\x1b[0m"); return; }
              runScript(txt, dir, name);
            })
            .catch(() => { writeLine("\x1b[31m[could not load " + name + "]\x1b[0m"); });
        }
      });
    }
    playBtn.addEventListener("click", pickAndPlay);
    // The header button on an open panel: its list, only to read while a
    // demo plays.
    state.showList = () => {
      if (playBtn.disabled) browseOpen({ view: true });
      else pickAndPlay();
    };

    clearBtn.addEventListener("click", () => { term.clear(); });
    histBtn.addEventListener("click", () => {
      hist.userOff = !!hist.state;
      if (hist.state) historyClose(); else historyOpen();
    });
    // Server kills the running demos and erases the net; the panel stays
    // (header Delete all also closes the panels).
    stopBtn.addEventListener("click", () => {
      voiceStop();
      send("/ctl/rma", {}).catch(e => {
        writeLine("\x1b[31m[Stop and delete failed: " + e.message + "]\x1b[0m");
      });
    });
    soundBtn.addEventListener("click", () => {
      state.sound = !state.sound;
      soundBtn.classList.toggle("go", state.sound);
      if (state.sound) voicePlay(); else voiceStop();
    });

    // The commands that rebuild the net as it is, from the server: dump commands.
    cmdsBtn.addEventListener("click", () => {
      fetch("/ctl/commands", { cache: "no-store" })
        .then(r => {
          return r.text().then(t => { return { ok: r.ok, t: t }; });
        })
        .then(a => {
          if (!a.ok) {
            writeLine("\x1b[31m[commands: " + a.t.trim() + "]\x1b[0m");
            return;
          }
          var lines = a.t.split("\n").filter(l => l.trim());
          term.write("\x1b[32m── the commands of the net as it is ──\x1b[0m\r\n");
          if (!lines.length) writeLine("\x1b[33m(the net is empty)\x1b[0m");
          lines.forEach(l => {
            term.write("\x1b[36m" + l + "\x1b[0m\r\n");
          });
        })
        .catch(e => {
          writeLine("\x1b[31m[commands failed: " + e + "]\x1b[0m");
        });
    });

    raisePanel(panel);
    return state;
  }

  // a lab of demos/labs by its name, with no list
  function takeLab(name) {
    shareFile("lab.yml", "demos/labs/" + name).then(text => {
      if (text === null) { demoPanel().showList(); return; }    // a toy
      demoPanel().playLab("take", name, labTitle([
        { name: "lab.yml", data: new TextEncoder().encode(text) }]));
    });
  }

  window.demoPanel = demoPanel;
  window.takeLab = takeLab;
  window.lineRow = textRow;
  window.copyText = copyText;

  headerButton("demo-btn", "Demo", "labs and demos, nets that build themselves", () => {
    var had = Object.keys(g_demo_panels).some(k => {
      return /^demo_\d+$/.test(k);
    });
    var st = demoPanel();
    if (!had) st.term.write("Play: a lab, an exercise or a demo, " +
                            "its lines come here\r\nCommands: those of the " +
                            "net as it is\r\n");
    else if (!st.transferred) st.showList();
  }, "main");
})();

// cr-a2b.js — the panel of an a2b: the sliders and the profile of each way.
// Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later

"use strict";

// key of cnf, name, max, step, unit, what it does
const A2B_KEYS = [
  ["loss", "Loss", 10000, 10, "%",
   "Packet loss. On the command line loss=100 is 1 %."],
  ["delay", "Delay", 2000, 5, "ms", "One-way delay added to every packet."],
  ["rate", "Rate", 100000, 100, "kB/s",
   "Throughput cap in kilobytes/s. 0 = unlimited."],
  ["silentms", "Silent", 2000, 10, "ms",
   "The wire closed for this long, then open for as long. 0 = steady."],
  ["jitter", "Jitter", 1000, 5, "ms",
   "Random extra delay per packet, from 0 to this, order kept. 0 = none."],
  ["reorder", "Reorder", 1, 1, "",
   "1: with a Jitter, a packet may arrive before one sent earlier. 0 = order kept."],
  ["burstms", "Loss bursts", 2000, 10, "ms",
   "Mean length of a loss burst; Loss is then the share of time lost. 0 = single losses."],
  ["framems", "Frame", 200, 1, "ms",
   "Packets leave at the start of a frame of this length. 0 = no frames."],
  ["damams", "Request", 1000, 10, "ms",
   "An idle direction waits this long for its grant, as a DAMA return. 0 = none."],
];
// A profile: comments cut, lines kept, so the a2b counts lines as the file.
const PROFILE_MAX = 40000;

const g_a2b_panels = {};         // name -> its window

// One POST in flight per key, the latest value fired when it returns.
const g_a2b_sent = {};           // "name dir cmd" -> { val: to send, busy }
function a2bSend(name, dir, cmd, val) {
  const key = `${name} ${dir} ${cmd}`;
  const one = g_a2b_sent[key] = g_a2b_sent[key] || {};
  one.val = val;
  if (one.busy) return;
  const next = () => {
    one.busy = one.val !== null;
    if (!one.busy) return;
    const body = { name, dir, cmd, val: one.val };
    one.val = null;
    itemPost("/ctl/cnf-a2b", body, t => a2bSaid(name, false, t)).then(next);
  };
  next();
}

function a2bSaid(name, ok, txt) {
  const p = g_a2b_panels[name];
  if (p) itemSaid(p.said, ok, txt);
}

// What the server said of a cnf sent by a panel: ok carries the name,
// a refusal "cnf <name> ...".
function a2bAnswer(ok, txt) {
  a2bSaid(ok ? txt : txt.split(" ")[1], ok, txt);
}

// The profile of a way: a file of the browser, or off.
function a2bProfile(name, dir) {
  const row = el("div", ".row two"), now = el("span", "flex:1;", "none");
  // txt last: read after the rest
  const send = more => itemPost("/ctl/cnf-a2b-profile",
    Object.assign({ name, dir }, more), t => a2bSaid(name, false, t));
  row.show = v => { now.textContent = v; };
  row.off = () => { row.show("none"); send({ off: 1 }); };
  row.append(now, fileButton("File", PROFILE_MAX, f => {
    row.show(f.name);
    send({ file: f.name, txt: f.txt });
  }, t => a2bSaid(name, false, t), txt => txt.replace(/[ \t\r]*(#.*)?$/gm, "")),
    pageButton("Off", "", row.off));
  return row;
}

// A line a setting, a slider and its value for each way: { grid, shown: a way
// -> key -> shows a value the a2b has, off(): no profile }.
function a2bGrid(name) {
  const grid = el("div", ".ways"), shown = [{}, {}];
  grid.append(el("i"), el("b", ".two", "A to B"), el("b", ".two", "B to A"));
  A2B_KEYS.forEach(([cmd, label, max, step, unit, help]) => {
    const said = v => `${unit === "%" ? v / 100 : v} ${unit}`;
    grid.appendChild(el("b", "", label));
    shown.forEach((keys, dir) => {
      const one = slider(0, max, step, v => { a2bSend(name, dir, cmd, v); return said(v); });
      keys[cmd] = v => one.show(v, said(v));
      keys[cmd](0);
      grid.append(one.bar, one.said);
    });
    grid.appendChild(el("small", "", help));
  });
  const files = [a2bProfile(name, 0), a2bProfile(name, 1)];
  files.forEach((one, dir) => { shown[dir].profile = one.show; });
  grid.append(el("b", "", "Profile"), ...files,
              el("small", "", "A file of <seconds> <setting>=<value> lines, in a loop."));
  return { grid, shown, off: () => files.forEach(one => one.off()) };
}

// the settings the a2b has, read in dump commands: the sliders on them
function a2bRead(name, shown) {
  fetch("/ctl/commands", { cache: "no-store" }).then(r => r.text().then(t => {
    if (!r.ok) throw new Error(t);
    t.split("\n").forEach(l => {
      const m = /^cloonix cli \S+ cnf (\S+) (A2B|B2A) (\w+)=(.*)$/.exec(l);
      const show = m && m[1] === name && shown[m[2] === "A2B" ? 0 : 1][m[3]];
      if (show) show(m[4]);
    });
  })).catch(e => a2bSaid(name, false, "settings not read: " + e.message));
}

// one a name: that open comes to the front
function openA2bPanel(name) {
  let p = g_a2b_panels[name];
  if (p) { document.body.appendChild(p); return; }
  let timer = null;
  p = itemWindow("a2b — " + name, 540, () => {
    clearInterval(timer);
    delete g_a2b_panels[name];
  });
  p.id = "a2b-panel-" + name;
  const { grid, shown, off } = a2bGrid(name), foot = el("div", ".foot");
  p.said = el("span", "flex:1;color:var(--soft);overflow:hidden;" +
                      "text-overflow:ellipsis;white-space:nowrap;");
  p.said.title = "the last answer of the a2b";
  foot.append(pageButton("Reset all", "", () => {
    p.querySelectorAll("input[type=range]").forEach(bar => {
      bar.value = 0;
      bar.dispatchEvent(new Event("input"));
    });
    off();
  }), p.said);
  p.append(grid, foot);
  g_a2b_panels[name] = p;
  a2bRead(name, shown);
  timer = setInterval(() => { if (itemGone(name, "a2b")) p.close(); }, 2000);
}

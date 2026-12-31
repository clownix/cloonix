// cr-sat.js — the panels of a sat, of an lte and of an nr: a settings line as
// the cli takes it, a file for the keys that take one, charts, the state of
// the item or its events, its capture. itemPanels() is what they share; what
// is of a sat follows it, what is of an lte or an nr is in cr-lte.js.
// Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later

"use strict";

const HIST = 90;              // samples kept, one per show (2 s)
const ITEM_FILE_MAX = 40000;
// read on the light ground and on the dark one
const COLORS = ["#3b82f6", "#d97706", "#16a34a", "#dc2626", "#a855f7",
                "#0891b2", "#a16207", "#c026d3", "#64748b", "#e11d48"];

const itemKv = line =>
  Object.fromEntries([...line.matchAll(/(\w+)=(\S+)/g)].map(m => [m[1], m[2]]));
const itemNum = (o, k) => parseFloat(o[k]) || 0;
const itemNode = name => g_nodes.find(n => n.name === name);
// the item of a panel no more in the topology: the panel closes
const itemGone = (name, kind) => (itemNode(name) || {}).type !== kind;

// one chart, ids coloured by their rank in all, dash: a second curve
function itemStrip(ctx, y0, hh, w, title, unit, ids, all, hist, get, dash) {
  const t1 = Date.now() / 1000, t0 = t1 - HIST * 2;
  let max = dash ? -1e9 : 0, lo = dash ? 1e9 : 0;
  ids.forEach(id => hist[id].forEach(s => {
    for (let d = 0; d < (dash ? 2 : 1); d++) {
      const v = get(s, d);
      if (v !== null) { max = Math.max(max, v); lo = Math.min(lo, v); }
    }
  }));
  if (lo > max) { lo = 0; max = 1; }
  // a dB may be negative, a rate is not
  if (dash) lo = Math.max(Math.min(lo, 0), Math.floor(lo - 1));
  if (max <= lo) max = lo + 1;
  max += (max - lo) * 0.1;
  ctx.strokeStyle = g_look.line; ctx.strokeRect(40, y0, w - 48, hh);
  ctx.fillStyle = g_look.soft; ctx.font = "10px monospace";
  ctx.fillText(title, 44, y0 + 11);
  ctx.textAlign = "right";
  ctx.fillText(max.toFixed(max < 10 ? 1 : 0), 37, y0 + 9);
  ctx.fillText(lo.toFixed(0), 37, y0 + hh);
  ctx.fillText(unit, 37, y0 + hh / 2 + 3);
  ctx.textAlign = "left";
  ids.forEach(id => {
    ctx.strokeStyle = COLORS[all.indexOf(id) % COLORS.length];
    for (let d = 0; d < (dash ? 2 : 1); d++) {
      ctx.setLineDash(d ? [4, 3] : []);
      ctx.beginPath();
      let first = true;
      hist[id].forEach(s => {
        const v = get(s, d);
        if (v === null) { first = true; return; }
        const x = 40 + (s.t - t0) / (t1 - t0) * (w - 48);
        const y = y0 + hh - (v - lo) / (max - lo) * hh;
        if (first) ctx.moveTo(x, y); else ctx.lineTo(x, y);
        first = false;
      });
      ctx.stroke();
    }
  });
  ctx.setLineDash([]);
}

// The settings line of a window, as the cli takes it, and the file of its
// key. fill(line, file) is the line once a file is chosen, apply(line, txt)
// sends it, txt the text of the file that the line ends with; ko(text) says a
// file too big.
function itemLine(hint, fill, apply, ko) {
  const row = el("div", ".row"), line = el("input", ".field");
  let file = null;
  row.style.padding = "10px 12px 4px";
  line.placeholder = hint;
  line.style.cssText = "flex:1;min-width:0;";
  const go = () => {
    const cmd = line.value.trim();
    if (cmd) apply(cmd, file && cmd.endsWith("=" + file.name) ? file.txt : undefined);
    file = null;
  };
  line.addEventListener("keydown", e => { if (e.key === "Enter") go(); });
  row.append(line, fileButton("File", ITEM_FILE_MAX, f => {
    file = f;
    line.value = fill(line.value, f.name);
  }, ko), pageButton("Apply", "main", go));
  return row;
}

// a setting sent: ko(text) says a refusal
function itemPost(url, body, ko) {
  return send(url, body).then(() => teach(url, body), e => ko(e.message));
}

function itemSaid(line, ok, txt) {
  line.textContent = ok ? "applied" : txt;
  line.style.color = ok ? "var(--ok)" : "var(--bad)";
  if (!ok) teachRefused(txt);
}

// The help under a settings line, where the answers come.
function itemHelp(text) {
  return el("div", "padding:0 12px 8px;font-size:11px;color:var(--soft);", text);
}

// The panels of a type of item, { open, answer }. own is what is its own:
//   type      the type of its nodes on the canvas
//   ctl       where its settings are posted
//   kind(nd)  its word, the first of its state
//   events    what is between "# events of " and that word
//   hint(kind), help   in the settings line, and under it
//   fill(line, file)   the settings line once a file is chosen
//   ids       the parts that have a line in its state
//   point(p, id, line, o, now)   what a line adds to the charts of a part
//   height, legend, strips(ctx, w, ids, hist)   its charts
function itemPanels(own) {
  const panels = {};

  function sample(p, txt) {
    const now = Date.now() / 1000;
    txt.split("\n").slice(1).forEach(l => {
      const id = l.split(" ")[0];
      if (!own.ids.test(id)) return;
      const h = p.hist[id] = p.hist[id] || [];
      h.push(own.point(p, id, l, itemKv(l), now));
      if (h.length > HIST) h.shift();
    });
    const ctx = p.canvas.getContext("2d"), w = p.canvas.width;
    const ids = Object.keys(p.hist).sort(tidyNames);
    let x = 44;
    ctx.clearRect(0, 0, w, p.canvas.height);
    own.strips(ctx, w, ids, p.hist);
    ctx.font = "10px monospace";
    ids.forEach((id, k) => {
      ctx.fillStyle = COLORS[k % COLORS.length];
      ctx.fillText(id, x, own.legend);
      x += ctx.measureText(id).width + 10;
    });
  }

  function post(name, cmd, txt) {
    itemPost(own.ctl, { name, cmd, txt }, t => answer(false, `cnf ${name} ${t}`, t));
  }

  // ok carries the name or the state of a show, a refusal "cnf <name> ..."
  function answer(ok, txt, said) {
    Object.entries(panels).forEach(([name, p]) => {
      if (ok && txt.startsWith(`${p.kind} ${name} `)) {
        sample(p, txt);
        if (!p.events) p.state.textContent = txt;
      } else if (ok && txt.startsWith(`# events of ${own.events}${p.kind} ${name},`)) {
        if (p.events) p.state.textContent = txt;
      } else if (ok ? txt === name : txt.startsWith(`cnf ${name} `))
        itemSaid(p.said, ok, said || txt);
    });
  }

  // one a name: that open comes to the front
  function open(name) {
    if (panels[name]) { document.body.appendChild(panels[name]); return; }
    const kind = own.kind(itemNode(name));
    let timer = null;
    const p = itemWindow(`${kind} — ${name}`, 564, () => {
      clearInterval(timer);
      delete panels[name];
    });
    p.said = itemHelp(own.help);
    // its capture: cnf <item> sniff=on, then its webshark
    const tools = el("div", ".row"), events = pageButton("Events", "", () => {
      p.events = !p.events;
      events.textContent = p.events ? "State" : "Events";
      post(name, p.events ? "show events" : "show");
    });
    tools.style.padding = "0 12px 8px";
    tools.append(pageButton("Capture", "", () => openCapture(name, SAT_SKY_NUM)),
                 events);
    Object.assign(p, { kind, hist: {}, last: {}, canvas: el("canvas"), state: el("pre") });
    Object.assign(p.canvas, { width: 536, height: own.height });
    p.append(itemLine(own.hint(kind), own.fill, (cmd, txt) => post(name, cmd, txt),
                      t => itemSaid(p.said, false, t)),
             p.said, tools, p.canvas, p.state);
    panels[name] = p;
    // the state every 2 s while the panel is open, the events with it
    post(name, "show");
    timer = setInterval(() => {
      if (itemGone(name, own.type)) { p.close(); return; }
      post(name, "show");
      if (p.events) post(name, "show events");
    }, 2000);
  }

  return { open, answer };
}

// a sat: per gw and st, c/n, bit/s received, losses/s from the counters
const SAT_LOST = ["fwd_lost", "rtn_lost", "mesh_lost", "uplink_lost",
                  "feeder_lost", "drops", "obp_drops", "sa_coll"];
const { open: openSatPanel, answer: satAnswer } = itemPanels({
  type: "sat", ctl: "/ctl/cnf-sat", events: "the dama of ",
  kind: () => "sat",
  hint: () => "st1 fade_down=3   or   topology=mesh   or   gw1 fwd_bw=36000",
  help: "a fade, a delay: <dB>, onoff:<on_ms>:<off_ms>:<dB>, " +
        "tri:<period_ms>:<dB>, or a file of <seconds> <value> lines",
  // the key before the = takes the file
  fill: (line, file) => line.replace(/=[^ ]*$/, "") + "=" + file,
  ids: /^(gw|st)\d+$/,
  point: (p, id, line, o, now) => {
    const prev = p.last[id], rx = itemNum(o, "rx_bytes");
    const lost = SAT_LOST.reduce((n, k) => n + itemNum(o, k), 0);
    const s = { t: now, rx: 0, lost: 0,
                fwd: o.fwd_cn !== undefined ? itemNum(o, "fwd_cn") : null,
                rtn: o.rtn_cn !== undefined ? itemNum(o, "rtn_cn") : null };
    if (prev && now > prev.t) {
      s.rx = Math.max(0, (rx - prev.rx) * 8 / 1000 / (now - prev.t));
      s.lost = Math.max(0, (lost - prev.lost) / (now - prev.t));
    }
    p.last[id] = { t: now, rx, lost };
    return s;
  },
  height: 232, legend: 226,
  strips: (ctx, w, ids, hist) => {
    itemStrip(ctx, 4, 70, w, "c/n seen by the terminals: fwd solid, rtn dashed",
              "dB", ids.filter(id => id.startsWith("st")), ids, hist,
              (s, d) => d ? s.rtn : s.fwd, true);
    itemStrip(ctx, 82, 70, w, "received", "kb/s", ids, ids, hist, s => s.rx);
    itemStrip(ctx, 160, 50, w, "lost, dropped, collided", "/s", ids, ids, hist,
              s => s.lost);
  },
});

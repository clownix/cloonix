// cr-walk.js — a ping followed on the canvas: asked from the menu of a
// machine, told by cloonix cli <net> why, drawn as a light that goes along
// its cables, a wide road where the question passed, a line along it where
// the answer came back, a cross where it is lost.

"use strict";

const WALK_SPEED = 420;          // of the light, in world units a second

// from: the machine that asks; to: whom, "" while it is asked; hops, end,
// told: what why said; begun: when the light left
let g_walk = null;

function walkClose() {
  if (g_walk && g_walk.stop) g_walk.stop();
  if (g_walk) g_walk.card.remove();
  g_walk = null;
  draw();
}

function walkAsk(nd) {
  walkClose();
  teachHush();
  const card = el("div");
  card.id = "walk";
  canvas.parentElement.appendChild(card);
  g_walk = { from: nd.name, to: "", card, hops: [], end: null, begun: 0 };
  walkForm("");
  walkPlace();
  draw();
}

// The question of the card: whom to; to: what was asked last.
function walkForm(to) {
  const row = el("div", ".row"), input = el("input", ".field");
  row.style.flexWrap = "wrap";
  input.placeholder = "click a machine, or an address";
  input.style.flex = "1 1 160px";
  const names = el("datalist");
  names.id = "walk-names";
  names.append(...g_nodes.filter(n => n.name !== g_walk.from &&
    (n.type === "cnt" || n.type === "kvm")).map(n => new Option(n.name)));
  input.setAttribute("list", names.id);
  input.value = to;
  const go = () => { if (input.value.trim()) walkGo(input.value.trim()); };
  input.addEventListener("keydown", e => { if (e.key === "Enter") go(); });
  row.append(el("b", "", `A ping from ${g_walk.from} to`), input, names, pageButton(to ? "Again" : "Follow", "main", go),
             pageButton("Close", "", walkClose));
  g_walk.card.replaceChildren(row);
  if (!g_touch) input.focus();
}

// A click on the canvas while the card asks: true when it is for it.
function walkPicks(x, y) {
  const nd = g_walk && !g_walk.to && nodeAt(x, y);
  if (!nd || nd.name === g_walk.from ||
      (nd.type !== "cnt" && nd.type !== "kvm")) return false;
  walkGo(nd.name);
  return true;
}

function walkGo(to) {
  const w = g_walk;
  walkForm(to);
  if (!/^[\w:][\w.:-]*$/.test(to)) {
    walkText(`${to}: a machine of the net, or an address`, "bad");
    return;
  }
  Object.assign(w, { to, hops: [], end: null, begun: 0, told: [], said: [] });
  walkText("followed on every cable…");
  if (w.stop) w.stop();
  w.stop = labRun("why", `${w.from} ${to}`, line => {
    const m = /^(hop|end|cause|look|try) (.*)$/.exec(line);
    if (!m) { if (line.trim()) w.said.push(line); return; }
    const f = m[2].split(" ");
    if (m[1] === "hop")
      w.hops.push({ ms: +f[0], name: f[1], itf: f[2], out: f[3] === "out",
                    way: f[4], text: f.slice(5).join(" ") });
    else if (m[1] === "end")
      w.end = { ok: f[0] === "reached", name: f[1], itf: f[2],
                text: f.slice(3).join(" ") };
    else w.told.push({ kind: m[1], text: m[2] });
  }, () => {
    if (g_walk !== w || w.to !== to) return;
    w.stop = null;
    if (!w.end) {
      walkRefused(w.said);
      return;
    }
    teachKeep(`cloonix cli ${g_net} why ${w.from} ${to}`);
    w.begun = performance.now();
    if (matchMedia("(prefers-reduced-motion: reduce)").matches) w.begun -= 1e6;
    walkTell();
    drawSoon();
  });
}

// A line under the question of the card.
function walkText(text, color) {
  const p = el("p", `white-space:pre-wrap;color:var(--${color || "ink"});`, text);
  while (g_walk.card.children.length > 1) g_walk.card.lastChild.remove();
  g_walk.card.appendChild(p);
  return p;
}

// A line to try acts on a click, as those of the Comments panel.
function walkTry(text) {
  const code = el("code");
  code.appendChild(lineRow(text));
  g_walk.card.appendChild(code);
}

// No ping could be sent: why, and what repairs it, by a button when a machine
// has no address yet.
function walkRefused(said) {
  const lines = said.filter(l => !/^\s*(asked|where)\s*:/.test(l));
  const why = lines.filter(l => !/^\s*try\s*:/.test(l)).join("\n");
  walkText(why.replace(/^cloonix: /, "") || "nothing came back", "bad");
  if (/has no address/.test(why)) {
    const give = pageButton("Give addresses", "main", () => {
      walkClose();
      addressGive();
    });
    give.style.margin = "8px 0 4px";
    g_walk.card.appendChild(give);
  }
  lines.filter(l => !why.includes(l))
       .forEach(l => walkTry(l.replace(/^\s*try\s*:\s*/, "")));
}

// The end in one sentence, its cause, what to type, then each interface.
function walkTell() {
  const w = g_walk, card = w.card;
  walkText(w.end.text).prepend(el("b", `font-size:15px;color:var(--${
    w.end.ok ? "ok" : "bad"});`, w.end.ok ? "✓ " : "✗ "));
  w.told.forEach(one => {
    if (one.kind === "try") walkTry(one.text);
    else card.appendChild(el("p", one.kind === "look" ? "color:var(--soft);" : "",
                               one.text.replace(" ", ": ")));
  });
  const all = el("details");
  const wide = Math.max(0, ...w.hops.map(h => (h.name + h.itf).length)) + 2;
  const rows = w.hops.map(h => `${h.ms.toFixed(3).padStart(9)} ms  ` +
    `${`${h.name} ${h.itf === "-" ? "" : h.itf}`.padEnd(wide)}` +
    `${h.out ? "out" : "in "}  ${h.way.padEnd(8)}  ${h.text}`).join("\n");
  all.append(el("summary", "", "each interface it passed, with the time: " +
                w.hops.length), el("div", ".lines", rows));
  card.appendChild(all);
  walkView();
}

// The side of the card, the foot of the canvas or its top, where it will hide
// less once it says all: chosen when it opens, kept until it is closed.
const WALK_HIGH = 215;
function walkPlace() {
  const v = viewSize(), wide = g_walk.card.offsetWidth / 2 + 20;
  const under = (y0, y1) => g_nodes.concat(g_lans).filter(it => {
    const p = worldToScreen(it.x, it.y);
    return p.y > y0 && p.y < y1 && Math.abs(p.x - v.w / 2) < wide; }).length;
  g_walk.top = under(0, WALK_HIGH) < under(v.h - WALK_HIGH, v.h);
  if (g_walk.top) Object.assign(g_walk.card.style, { top: "14px", bottom: "auto" });
}

// The items of the way hidden by the card, or out of the view: the view moves,
// and is seen from farther when it must.
function walkView() {
  const w = g_walk, names = new Set([w.from].concat(w.hops.map(h => h.name)));
  const items = g_nodes.filter(n => names.has(n.name));
  const v = viewSize(), high = w.card.offsetHeight + 28;
  const free = { x: 0, w: v.w, y: w.top ? high : 0, h: v.h - high };
  const pad = NODE_R + 40;
  const seen = it => {
    const p = worldToScreen(it.x, it.y), r = it.r * g_zoom + 12;
    return p.x > r && p.x < v.w - r && p.y > free.y + r && p.y < free.y + free.h - r;
  };
  if (!items.length || items.every(seen)) return;
  const xs = items.map(it => it.x), ys = items.map(it => it.y);
  const x0 = Math.min(...xs) - pad, x1 = Math.max(...xs) + pad;
  const y0 = Math.min(...ys) - pad, y1 = Math.max(...ys) + pad;
  const z = Math.max(ZOOM_MIN, Math.min(g_zoom, free.w / (x1 - x0), free.h / (y1 - y0)));
  // the least move that shows them
  const move = (pan, lo, hi, from, size) => {
    if (lo * z + pan < from) return from - lo * z;
    return hi * z + pan > from + size ? from + size - hi * z : pan;
  };
  const mid = { x: v.w / 2, y: v.h / 2 };
  const px = mid.x - (mid.x - g_pan_x) * z / g_zoom;
  const py = mid.y - (mid.y - g_pan_y) * z / g_zoom;
  startFitAnim(z, move(px, x0, x1, 0, v.w), move(py, y0, y1, free.y, free.h), 18);
  const glide = () => {
    const more = stepFitAnim();
    draw();
    if (more) requestAnimationFrame(glide);
  };
  glide();
}

// Where the hops of a way pass, now: an item dragged takes its road along. In
// by the lan of the port, out from the middle of the machine.
function walkRoad(way) {
  const road = [];
  let after = null, ms = Infinity;
  road.slow = [];
  g_walk.hops.filter(h => h.way === way).forEach(h => {
    const nd = scene().node.get(h.name);
    let num = 0;
    while (nd && num < nd.nb_eth && !(itemSlot(nd, num) &&
           (h.itf === "-" || portItf(nd, num) === h.itf))) num++;
    if (!nd || num === nd.nb_eth) return;
    const lan = scene().lan.get((edgeOf(nd, num) || {}).lan);
    road.push(h.out ? nd : lan || nd, ethPos(nd, num));
    // where the time goes, a millisecond at least
    if (h.ms - ms >= 1)
      road.slow.push({ nd, ms: Math.round(h.ms - ms), at: road.length - 1 });
    ms = h.ms;
    after = h.out ? lan : nd;
  });
  if (after) road.push(after);
  return road;
}

const roadLen = r => r.reduce((sum, p, i) => i ?
  sum + Math.hypot(p.x - r[i-1].x, p.y - r[i-1].y) : 0, 0);

// The road up to that length: its line, and the point where it stops.
function roadLine(road, len, color, width) {
  let at = road[0];
  ctx.beginPath();
  ctx.moveTo(at.x, at.y);
  for (let i = 1; i < road.length && len > 0; i++) {
    const p = road[i], d = Math.hypot(p.x - at.x, p.y - at.y) || 1;
    const part = Math.min(1, len / d);
    at = { x: at.x + (p.x - at.x) * part, y: at.y + (p.y - at.y) * part };
    ctx.lineTo(at.x, at.y);
    len -= d;
  }
  ctx.strokeStyle = color;
  ctx.lineWidth = width;
  ctx.stroke();
  return at;
}

function drawWalk() {
  if (!g_walk) return;
  const z = Math.min(g_zoom, 1), w = g_walk, from = scene().node.get(w.from);
  if (from) disc(from.x, from.y, from.r + 5, null, g_look.accent, 4 / z);
  if (!w.begun) return;
  let left = (performance.now() - w.begun) / 1000 * WALK_SPEED, at = null;
  let cross = null;
  const slow = w.slow = new Map();       // item -> how long it kept the ping
  w.roads = [];
  ctx.lineJoin = "round";
  [["question", g_look.ok, 10], ["answer", g_look.ground, 3.5],
   ["error", g_look.bad, 3.5]].forEach(([way, color, wide]) => {
    const road = walkRoad(way);
    if (road.length < 2 || left <= 0) return;
    w.roads.push(road);
    at = roadLine(road, left, color, wide / z);
    road.slow.filter(s => left > roadLen(road.slice(0, s.at + 1)))
      .forEach(s => slow.set(s.nd, (slow.get(s.nd) || []).concat(
        `${s.ms} ms ${way === "question" ? "there" : "back"}`)));
    left -= roadLen(road);
    if (way !== "error") cross = at;
  });
  w.light = left < 0 ? at : null;
  w.cross = left < 0 || w.end.ok ? null : cross;
  if (left < 0) drawSoon();
}

// How long an item kept it, beside the item: the first place around it with no
// name, no port, no other item and no road, a little farther each turn.
function walkSlow(lines, nd) {
  const px = textPx(11), font = `bold ${px}px ${FONT}`, high = lines.length * (px + 2);
  const size = (text, f) => { ctx.font = f; return ctx.measureText(text).width; };
  const wide = Math.max(...lines.map(t => size(t, font)));
  const busy = g_labels.map(l => {
    const w = size(l.text, l.font), h = parseFloat(/([\d.]+)px/.exec(l.font)[1]);
    const x = l.align === "center" ? l.x - w / 2 : l.align === "end" ? l.x - w : l.x;
    const y = l.base === "top" ? l.y : l.base === "bottom" ? l.y - h : l.y - h / 2;
    return [x, y, x + w, y + h];
  });
  g_nodes.forEach(n => {
    const r = ringR(n) + ethR(n);
    busy.push([n.x - r, n.y - r, n.x + r, n.y + r]);
  });
  g_lans.forEach(l => busy.push([l.x - LAN_R, l.y - LAN_R, l.x + LAN_R, l.y + LAN_R]));
  g_walk.roads.forEach(road => road.slice(1).forEach((b, i) => {
    const a = road[i], n = Math.ceil(Math.hypot(b.x - a.x, b.y - a.y) / 12);
    for (let k = 0; k < n; k++) {
      const x = a.x + (b.x - a.x) * k / n, y = a.y + (b.y - a.y) * k / n;
      busy.push([x - 7, y - 7, x + 7, y + 7]);
    }
  }));
  let best = null, low = Infinity;
  for (let far = nd.r + 14; far < nd.r + 90 && low > 0; far += 14)
    for (const [sx, sy] of [[0, -1], [0, 1], [1, 0], [-1, 0], [1, -1], [-1, -1],
                            [1, 1], [-1, 1]]) {
      const x = nd.x + sx * (far + wide / 2) - wide / 2;
      const y = nd.y + sy * (far + high / 2) - high / 2;
      const over = busy.reduce((sum, b) => sum +
        Math.max(0, Math.min(b[2], x + wide) - Math.max(b[0], x)) *
        Math.max(0, Math.min(b[3], y + high) - Math.max(b[1], y)), 0);
      if (over < low) { low = over; best = { x: x + wide / 2, y }; }
      if (!low) break;
    }
  lines.forEach((t, k) => drawLabel(t, best.x, best.y + k * (px + 2), g_look.warn,
                                    "top", font));
}

// over the items: the light, or the cross where it died
function drawWalkEnd() {
  if (!g_walk || !g_walk.begun) return;
  const z = Math.min(g_zoom, 1), { light, cross } = g_walk;
  g_walk.slow.forEach(walkSlow);
  if (light) disc(light.x, light.y, 7 / z, g_look.led, g_look.ground, 2 / z);
  if (!cross) return;
  disc(cross.x, cross.y, 15 / z, g_look.ground, g_look.bad, 3 / z);
  drawCross(cross.x, cross.y, 7 / z);
}

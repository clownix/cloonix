// cr-map.js — the map of the net: the machines placed on it in metres, x
// toward the east and y toward the north, their motion and their trail, the
// UEs that go with them; a machine dragged is placed there. The line takes
// what the cli takes after cnf: <machine> [map] x= y= ..., lat= lon=,
// <air> env=.
// Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later

"use strict";

const MAP_POLL_MS = 500;
const MAP_TRAIL = 60;            // positions kept, one per show
const MAP_W = 640, MAP_H = 420;
let g_map = null;                // its window

// the text of dump map: the degrees of x=0 y=0, the machines, the UEs
// at a machine, the airs
function mapRead(txt) {
  const s = { lat: 0, lon: 0, spots: {}, ues: {} };
  txt.split("\n").slice(1).forEach(l => {
    const w = l.trim().split(/\s+/), o = itemKv(l);
    if (w[0] === "x=0" && o.lat !== undefined) {
      s.lat = parseFloat(o.lat);
      s.lon = parseFloat(o.lon);
    } else if ((w[0] === "lte" || w[0] === "nr") && w[3] === "at" && w.length === 5)
      (s.ues[w[4]] = s.ues[w[4]] || []).push(w[2] + "@" + w[1]);
    else if (w.length > 2 && w[1].startsWith("x=")) {
      s.spots[w[0]] = o;
      ["x", "y", "speed", "heading", "alt", "climb"].forEach(k => {
        o[k] = itemNum(o, k); });
    }
  });
  return s;
}

function mapStep(span) {
  const p = 10 ** Math.floor(Math.log10(span)), f = span / p;
  return p * (f < 2 ? 0.2 : f < 5 ? 0.5 : 1);
}

const mapSpot = (v, x, y) => [MAP_W / 2 + (x - v.cx) / v.mpp,
                              MAP_H / 2 - (y - v.cy) / v.mpp];
const mapMetres = (v, cx, cy) => [v.cx + (cx - MAP_W / 2) * v.mpp,
                                  v.cy - (cy - MAP_H / 2) * v.mpp];

// the view: a centre and metres per pixel, fitted to the machines and
// their trails when one leaves it or on Fit
function mapFit(p, force) {
  const all = Object.values(p.trail).flat();
  const seen = ([x, y]) => {
    const c = mapSpot(p.view, x, y);
    return c[0] > 20 && c[0] < MAP_W - 20 && c[1] > 20 && c[1] < MAP_H - 20;
  };
  if (!all.length || (p.view && !force && all.every(seen))) return;
  const xs = all.map(q => q[0]), ys = all.map(q => q[1]);
  const x0 = Math.min(...xs), x1 = Math.max(...xs);
  const y0 = Math.min(...ys), y1 = Math.max(...ys);
  const span = Math.max(x1 - x0, (y1 - y0) * MAP_W / MAP_H, 50) * 1.3;
  p.view = { cx: (x0 + x1) / 2, cy: (y0 + y1) / 2, mpp: span / MAP_W };
}

function mapDraw(p) {
  const ctx = p.canvas.getContext("2d"), st = p.state, v = p.view;
  const line = (...points) => {
    ctx.beginPath();
    points.forEach(([x, y], i) => { if (i) ctx.lineTo(x, y); else ctx.moveTo(x, y); });
    ctx.stroke();
  };
  ctx.clearRect(0, 0, MAP_W, MAP_H);
  ctx.font = "10px monospace";
  ctx.fillStyle = g_look.soft;
  if (!v) {
    ctx.fillText("no machine on the map: <machine> x=0 y=0 in the line",
                 20, MAP_H / 2);
    return;
  }
  const step = mapStep(MAP_W * v.mpp);
  const [x0, y0] = mapMetres(v, 0, MAP_H), [x1, y1] = mapMetres(v, MAP_W, 0);
  const said = m => (m = +m.toPrecision(6),
                     Math.abs(m) >= 1000 ? m / 1000 + " km" : m + " m");
  ctx.strokeStyle = g_look.grid;
  for (let g = Math.ceil(x0 / step) * step; g < x1; g += step) {
    const [x] = mapSpot(v, g, 0);
    line([x, 0], [x, MAP_H]);
    ctx.fillText(said(g), x + 2, MAP_H - 4);
  }
  for (let g = Math.ceil(y0 / step) * step; g < y1; g += step) {
    const [, y] = mapSpot(v, 0, g);
    line([0, y], [MAP_W, y]);
    ctx.fillText(said(g), 2, y - 2);
  }
  const [cx, cy] = mapSpot(v, 0, 0);
  ctx.strokeStyle = g_look.soft;
  line([cx - 6, cy], [cx + 6, cy]);
  line([cx, cy - 6], [cx, cy + 6]);
  ctx.fillText(`x=0 y=0: ${st.lat.toFixed(4)} ${st.lon.toFixed(4)}`, MAP_W - 170, 12);
  ctx.fillText("N", MAP_W - 14, 28);
  Object.entries(st.spots).forEach(([n, s]) => {
    const kind = (itemNode(n) || {}).type;
    const at = p.drag && p.drag.name === n ? p.drag.at : mapSpot(v, s.x, s.y);
    ctx.strokeStyle = ctx.fillStyle = kind === "kvm" ? g_look.accent :
                                      kind === "cnt" ? g_look.ok : g_look.warn;
    ctx.globalAlpha = 0.35;
    line(...p.trail[n].map(q => mapSpot(v, ...q)));
    ctx.globalAlpha = 1;
    ctx.beginPath(); ctx.arc(...at, 5, 0, 2 * Math.PI); ctx.fill();
    if (s.speed > 0 && !s.path) {
      const h = s.heading * Math.PI / 180;
      line(at, [at[0] + 18 * Math.cos(h), at[1] - 18 * Math.sin(h)]);
    }
    ctx.fillStyle = g_look.ink;
    ctx.fillText(n + (s.gps === "on" ? " gps" : "") +
                 (s.follow === "on" ? " follow" : "") + (s.ais ? " ais" : "") +
                 (s.adsb ? s.adsb === "rx" ? " adsb rx" : " adsb" : ""),
                 at[0] + 8, at[1] - 4);
    ctx.fillStyle = g_look.soft;
    ctx.fillText((s.alt > 0 ? Math.round(s.alt) + " m " : "") +
                 (s.climb ? (s.climb > 0 ? "+" : "") + s.climb + " m/s " : "") +
                 (s.speed > 0 ? Math.round(s.speed) + " km/h " : "") +
                 (st.ues[n] || []).join(" "), at[0] + 8, at[1] + 8);
  });
}

function mapShow(p, txt) {
  p.state = mapRead(txt);
  const spots = Object.entries(p.state.spots);
  p.trail = Object.fromEntries(spots.map(([n, s]) =>
    [n, (p.trail[n] || []).concat([[s.x, s.y]]).slice(-MAP_TRAIL)]));
  if (!spots.length) p.view = null;
  mapFit(p, false);
  mapDraw(p);
  p.text.textContent = txt;
}

function mapSaid(ok, txt) {
  if (g_map) itemSaid(g_map.said, ok, txt);
}
function mapPost(name, cmd, txt) {
  itemPost("/ctl/cnf-map", { name, cmd, txt }, t => mapSaid(false, t));
}

// a show carries the map, a cnf its name, OK, or a refusal "cnf ..."
function mapAnswer(ok, txt) {
  if (!g_map) return;
  if (ok && txt.startsWith("the map of ")) mapShow(g_map, txt);
  else if (g_map.asked) {
    g_map.asked = false;
    mapSaid(ok, txt);
  }
}

// <machine> [map] keys, lat= lon=, <air> keys: the name "-" the map
function mapApply(line, txt) {
  const w = line.split(/\s+/), name = w[0].includes("=") ? "-" : w.shift();
  if (name !== "-" && w[0] === "map") w.shift();
  if (!w.length) { mapSaid(false, "keys after " + name); return; }
  g_map.asked = true;
  mapPost(name, w.join(" "), txt);
}

// the machine dragged on the map: a mere click moves nothing
function mapMouse(p) {
  // the canvas is narrower on a phone
  const at = e => [e.offsetX, e.offsetY].map(v => v * MAP_W / p.canvas.clientWidth);
  const near = (a, b, d) => Math.hypot(a[0] - b[0], a[1] - b[1]) < d;
  let press = null;
  p.canvas.addEventListener("mousedown", e => {
    const one = p.view && Object.entries(p.state.spots).reverse()
      .find(([, s]) => near(mapSpot(p.view, s.x, s.y), at(e), 9));
    if (one) press = { name: one[0], at: at(e) };
  });
  p.canvas.addEventListener("mousemove", e => {
    if (press && !near(press.at, at(e), 3)) { p.drag = press; press = null; }
    if (p.drag) { p.drag.at = at(e); mapDraw(p); }
    if (p.view) {
      const m = mapMetres(p.view, ...at(e));
      p.canvas.title = `x=${m[0].toFixed(1)} y=${m[1].toFixed(1)}`;
    }
  });
  p.canvas.addEventListener("mouseup", e => {
    const one = p.drag;
    p.drag = press = null;
    if (!one) return;
    const m = mapMetres(p.view, ...at(e));
    p.asked = true;
    mapPost(one.name, `x=${m[0].toFixed(1)} y=${m[1].toFixed(1)}`);
  });
  p.canvas.addEventListener("mouseleave", () => {
    press = null;
    if (p.drag) { p.drag = null; mapDraw(p); }
  });
}

windowButton("map-btn", "Map", "the machines in metres, for their radios", () => {
  let timer = null;
  const p = g_map = itemWindow("The map of the net", 668, () => {
    clearInterval(timer);
    g_map = null;
  });
  const row = itemLine("sta x=40 y=0 speed=5 heading=90 gps=on   or   " +
                       "lat=48.85 lon=2.29   or   cntwifi env=open",
    (line, file) => (line.replace(/ ?path=[^ ]*$/, "") + " path=" + file).trim(),
    mapApply, t => mapSaid(false, t));
  row.appendChild(pageButton("Fit", "", () => { mapFit(p, true); mapDraw(p); }));
  Object.assign(p, { canvas: el("canvas", "cursor:crosshair;"), text: el("pre"),
    said: itemHelp("a machine dragged is placed where it is dropped; " +
                   "path=: a file of <seconds> <x> <y> lines"),
    trail: {}, state: mapRead(""), view: null, drag: null });
  Object.assign(p.canvas, { width: MAP_W, height: MAP_H });
  p.append(row, p.said, p.canvas, p.text);
  mapMouse(p);
  mapDraw(p);
  const show = () => mapPost("-", "show");
  show();
  timer = setInterval(show, MAP_POLL_MS);
  return p;
});

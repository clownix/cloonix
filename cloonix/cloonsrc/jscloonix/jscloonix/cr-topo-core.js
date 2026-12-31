// cr-topo-core.js — geometry/state globals, helpers, colours, activity and
// the force-directed layout simulation.

"use strict";

// The login in the address, by cloonix try: fetch() refuses such a page, the
// browser keeps the login for the same one without it.
if (/\/\/[^/]*@/.test(document.baseURI))
  location.replace(location.origin + location.pathname + location.search);

// The colours, written here only: the canvas draws with g_look, the page has
// each as a variable, --ink. Of an item: its fill, its edge, what is on it.
// check_canvas.js reads their contrast.
const LOOKS = {
  dark: {
    ground: "#12151e", panel: "#1b202c", raised: "#283044", line: "#3a445b",
    well: "#0d1017", ink: "#e8ecf4", soft: "#a3aec4", accent: "#82b4ff",
    ok: "#5bd18b", warn: "#e9b653", bad: "#ff8f87", act: "#cba6ff",
    okfill: "#17492f", badfill: "#5c2226", shade: "#000a",
    grid: "#232938", cable: "#6d86b3", air: "#e0a340", led: "#ffe27a",
    up: ["#27437c", "#82b0ff", "#eaf1ff"],
    booting: ["#8c2227", "#ff7a72", "#ffeceb"],
    down: ["#37252a", "#a0666c", "#e6d3d5"],
    eths: ["#1c6a41", "#5bd98f", "#ffffff"],
    ethv: ["#1c5663", "#5cbccf", "#ffffff"],
    wlan: ["#7d4f0c", "#e9ad48", "#ffffff"],
    lan: ["#3b4459", "#97a3ba", "#e8ecf4"],
    link: ["#2b3850", "#8fb2dd", "#dce8f8"],
    way: ["#233f3d", "#6fc3b2", "#dcf5ef"],
  },
  light: {
    ground: "#f6f8fb", panel: "#ffffff", raised: "#e8edf5", line: "#c6cfdd",
    well: "#ffffff", ink: "#1a2130", soft: "#4f5a70", accent: "#1a56c0",
    ok: "#17693a", warn: "#7f5200", bad: "#b3261e", act: "#7336b8",
    okfill: "#d5efdf", badfill: "#fbdad7", shade: "#1a213044",
    grid: "#dfe5ee", cable: "#6c84ad", air: "#b06f00", led: "#ff9f0a",
    up: ["#dbe7ff", "#2c62cb", "#163a80"],
    booting: ["#ffd3cf", "#d2322a", "#7c150f"],
    down: ["#ecdfe0", "#9d6a6e", "#5b3539"],
    eths: ["#1b7a44", "#0f5a30", "#ffffff"],
    ethv: ["#1b6e80", "#0f4f5d", "#ffffff"],
    wlan: ["#96600a", "#6f4500", "#ffffff"],
    lan: ["#d9dfe9", "#6b778d", "#1a2130"],
    link: ["#e2ecf9", "#42659a", "#234271"],
    way: ["#d8f0ea", "#23796a", "#0e4c41"],
  },
};
const LOOK_KEPT = "cloonix-look";
let g_look;                      // live: not a picture
// The page, what is drawn on it and the button, whoever asks.
function lookSet(name) {
  g_look = Object.assign({ live: true, name }, LOOKS[name]);
  const style = document.documentElement.style;
  style.colorScheme = name;
  for (const [key, color] of Object.entries(LOOKS[name]))
    if (typeof color === "string") style.setProperty("--" + key, color);
  const btn = document.getElementById("look-btn");
  if (btn) btn.textContent = name === "dark" ? "Light" : "Dark";
  if (ctx) drawSoon();
}
// a browser may refuse to keep anything
function kept(key, value) {
  try {
    if (value === undefined) return localStorage.getItem(key);
    localStorage.setItem(key, value);
  } catch (e) {}
  return null;
}
// Geometry
const NODE_R  = 38;   // a kvm
const CNT_R   = 28;   // a cnt
const SPECIAL_R = 18; // the items that are no machine
const LAN_R   = 12;   // a lan, an air
const LINK_R  = 5;    // a lan of two ends, a plain cable to the eye
// the ports: their radius, and the circle they are on, the edge of a machine,
// around the others
const ETH_R   = 9;
function ethR(nd)  { return nd.r <= SPECIAL_R ? 7 : ETH_R; }
function ringR(nd) { return nd.r + (nd.r <= SPECIAL_R ? 6 : 2); }

// Canvas / context
let canvas, ctx, statusEl;

const g_tune = {
  REPEL:     1000000,  // node/lan mutual repulsion strength (1/dist^2)
  SPRING:    0.9,      // edge (node<->lan) attraction stiffness
  DAMP:      0.88,     // velocity retained per step (higher = less braking)
  VEL_CAP_F: 0.7,      // max per-step speed, as a fraction of NODE_R
  L0_F:      1.15,     // natural link length, as a multiple of NODE_R
  SPRING_MUL_MAX: 12,  // super-linear pull cap for long (stretched) edges
  SETTLE_KE: 0.008,    // avg speed^2 below which the layout idles (rest)
};

// Zoom / pan state
let g_zoom   = 1.0;
let g_pan_x  = 0;
let g_pan_y  = 0;
let g_dpr    = 1;      // pixels of the screen in one of the page
const ZOOM_MIN = 0.15;
const ZOOM_MAX = 8.0;

let g_has_fitted = false;        // becomes true after the first fit completes
// "plays" while a demo does, "ended" until the fit of a short one is done:
// the fit puts the web at the bottom.
let g_demo_view = "";
let g_fit_anim = null;           // { z0,px0,py0, z1,px1,py1, t, dur } while easing

// Start easing the view transform toward (z1, px1, py1) over `frames` frames.
function startFitAnim(z1, px1, py1, frames) {
  g_fit_anim = {
    z0: g_zoom, px0: g_pan_x, py0: g_pan_y,
    z1: z1, px1: px1, py1: py1,
    t: 0, dur: Math.max(1, frames || 24)
  };
}

function stepFitAnim() {
  if (!g_fit_anim) return false;
  const a = g_fit_anim;
  a.t++;
  let u = a.t / a.dur;
  if (u >= 1) u = 1;
  const e = u*u*(3 - 2*u);          // smoothstep
  g_zoom  = a.z0  + (a.z1  - a.z0)  * e;
  g_pan_x = a.px0 + (a.px1 - a.px0) * e;
  g_pan_y = a.py0 + (a.py1 - a.py0) * e;
  if (a.t >= a.dur) { g_fit_anim = null; return false; }
  return true;
}

// Convert screen coordinates to world coordinates
function screenToWorld(sx, sy) {
  return { x: (sx - g_pan_x) / g_zoom,
           y: (sy - g_pan_y) / g_zoom };
}
// Apply the current transform to ctx before drawing
function applyTransform() {
  ctx.setTransform(g_zoom * g_dpr, 0, 0, g_zoom * g_dpr,
                   g_pan_x * g_dpr, g_pan_y * g_dpr);
}
// the canvas, in pixels of the page
function viewSize() {
  return { w: canvas.width / g_dpr, h: canvas.height / g_dpr };
}
function outOfView(it) {
  const p = worldToScreen(it.x, it.y), v = viewSize();
  const r = (it.r || LAN_R) * g_zoom;
  return p.x < r || p.y < r || p.x > v.w - r || p.y > v.h - r;
}
function viewOn(it) {
  const v = viewSize();
  g_pan_x = v.w / 2 - it.x * g_zoom;
  g_pan_y = v.h / 2 - it.y * g_zoom;
}

// Topology state
let g_nodes = [];   // { name, type:"kvm"|"cnt", nb_eth, x, y, r }
let g_lans  = [];   // { name, x, y }
let g_edges = [];   // { name, num, lan }
// The first of a name in each list, kept while the lists are the same: a draw
// looks up every end of every cable.
let g_scene = {};
function scene() {
  if (g_scene.nodes !== g_nodes || g_scene.lans !== g_lans ||
      g_scene.edges !== g_edges) {
    const by = (list, key) => new Map(list.map(x => [key(x), x]).reverse());
    g_scene = { nodes: g_nodes, lans: g_lans, edges: g_edges,
                node: by(g_nodes, n => n.name), lan: by(g_lans, l => l.name),
                eth: by(g_edges, e => e.name + ":" + e.num),
                ends: new Map(g_lans.map(l => [l.name, []])) };
    g_edges.forEach(e => {
      const ends = g_scene.ends.get(e.lan);
      if (ends) ends.push(e);
    });
  }
  return g_scene;
}
function edgeOf(nd, i) { return scene().eth.get(nd.name + ":" + i); }
let g_net   = "";   // cloonix network name (from topo.net)
let g_last_topo = null;  // last real topo from server — used to re-apply with pending LANs

// UI state
let g_selected_lan = null;
let dragging = null, dragOffX = 0, dragOffY = 0;
let g_click_x = -1, g_click_y = -1;
let g_pending_lans = [];

// Object.create(null): a machine may be named constructor
let g_saved_positions = Object.create(null);

let g_eth_angles = Object.create(null);

function ethAnglePinned(name, num) {
  const e = g_eth_angles[name];
  if (!e) return null;
  const d = e[num];
  return (typeof d === "number") ? (d - 90) * Math.PI / 180 : null;
}

const OPENING_MS = 1500;
let g_opened_at = 0, g_opened_timer = null;
function applyItemPos(name, x, y) {
  const it = scene().node.get(name) || scene().lan.get(name);
  if (!it) { g_saved_positions[name] = { x, y, told: { x, y } }; return; }
  // not the echo of a drag of this page
  const moved = Math.abs(it.x - x) > 1 || Math.abs(it.y - y) > 1;
  it.x = x; it.y = y; it.vx = 0; it.vy = 0; it._locked = true;
  it._told = { x, y };
  if (moved && canvas && (g_fit_anim || outOfView(it))) {
    g_has_fitted = false;
    g_fit_anim = null;
  }
  // alone, no layout runs that would frame it
  if (canvas && g_nodes.length + g_lans.length < 2 && outOfView(it)) viewOn(it);
  // the places come just after the first topology: the others go around them
  if (moved && Date.now() - g_opened_at < OPENING_MS) {
    clearTimeout(g_opened_timer);
    g_opened_timer = setTimeout(() => tidy(true), 60);
  }
  // The neighbours must give way to where it now sits.
  reviveLayout(120);
  drawSoon();
}

function reportItemPos(it) {
  if (!it || !it.name) return;
  post("/ctl/position", { name: it.name,
                          x: Math.round(it.x), y: Math.round(it.y) });
}

// At each beat of the server: an item locked here elsewhere than where the
// server has it, for 2 s, has its place told again.
const PLACE_BEATS = 4;
function placesCheck() {
  g_nodes.concat(g_lans).forEach(it => {
    const at = it._told;
    it._off = it._locked && at && it !== dragging &&
              Math.abs(it.x - at.x) + Math.abs(it.y - at.y) > 2 ? (it._off || 0) + 1 : 0;
    if (!it._off || it._off % PLACE_BEATS) return;
    console.warn(`place told again: ${it.name} is at ${Math.round(it.x)} ` +
                 `${Math.round(it.y)}, the server has ${at.x} ${at.y}`);
    reportItemPos(it);
  });
}

// An air is a lan of wlans: an eth goes on a lan, a wlan on an air.
function isWlan(nd, i) { return !!(nd && nd.etype && nd.etype[i] === "wlan"); }
function lanKind(name) {
  const e = (scene().ends.get(name) || [])[0];
  if (!e) return "";
  return isWlan(scene().node.get(e.name), e.num) ? "air" : "lan";
}
function isAir(name) { return lanKind(name) === "air"; }
// the airs captured (cnf <air> sniff=on), the etype eths of topo.air as an
// eth's; an air is born not
let g_air_snf = new Set();
function airOf(nd, i) {
  const e = edgeOf(nd, i);
  return e ? e.lan : null;
}
function wlanIdx(nd, i) {
  let n = 0;
  for (let k = 0; k < i; k++) if (isWlan(nd, k)) n++;
  return n;
}

function reportNodeEths(nd) {
  if (!nd || !nd.name || !nd.nb_eth) return;
  for (let i = 0; i < nd.nb_eth; i++) {
    if (isWlan(nd, i) || !itemSlot(nd, i)) continue;
    const p = ethPos(nd, i);
    let deg = Math.round(Math.atan2(p.y - nd.y, p.x - nd.x) * 180 / Math.PI) + 90;
    deg = ((deg % 360) + 360) % 360;
    if (!g_eth_angles[nd.name]) g_eth_angles[nd.name] = {};
    g_eth_angles[nd.name][i] = deg;
    post("/ctl/poseth", { name: nd.name, num: i, deg: deg });
  }
}

function applyItemPosEth(name, num, deg) {
  if (!g_eth_angles[name]) g_eth_angles[name] = {};
  g_eth_angles[name][num] = deg;
  reviveLayout(120);
  drawSoon();
}

// Image lists
let g_images = { kvm: [], cnt: [] };

let g_kvm_cfg = {
  name: "Cloon", image: "",
  cpu: 4, mem: 4000,
  // radios, wlan0.. of the guest, on the air kvmwifi
  nb_vwif: 0,
  nb_eth: 3,
};
let g_cnt_cfg = {
  name: "Cnt", image: "",
  nb_eth: 3,
  nb_vwif: 0, persistent: 0, startup_env: "", vmount: "",
};
// prefix1, prefix2..: the next no item of the canvas has, a page loaded
// again counts from 1
const g_name_count = {};
function newName(prefix, digits) {
  let name;
  do {
    g_name_count[prefix] = (g_name_count[prefix] || 0) + 1;
    name = prefix + String(g_name_count[prefix]).padStart(digits, "0");
  } while (g_nodes.some(n => n.name === name) ||
           g_lans.some(l => l.name === name));
  return name;
}
// glob_common.h: the gateway slots of a sat before its terminals, the pdn
// slots of an lte before its ues
const SAT_MAX_GW = 4;
const LTE_MAX_PDN = 4;
// the capture of the satellite of a sat, of the air of an lte: <item>_32
// in snf, no attachment
const SAT_SKY_NUM = 32;

// the slots of a sat or an lte past its first block (gw: its gateways or
// its pdns) and before its second are none
function itemSlot(nd, i) {
  return ((nd.type !== "sat") && (nd.type !== "lte")) || (i < (nd.gw || 0)) ||
         (i >= SAT_MAX_GW);
}
let g_brand = "brandkvm";
let g_kvm_absent = false;   // a cloonix without kvm: containers only

// Helpers
function wsUrl(path) {
  return (location.protocol === "https:" ? "wss://" : "ws://") + location.host +
         path;
}

// A request of the page: what it answers, or an error that says why not.
function send(url, body) {
  return fetch(url, { method: "POST", headers: { "Content-Type": "application/json" },
                      body: JSON.stringify(body) })
    .catch(e => { throw new Error("network error: " + e); })
    .then(r => r.ok ? r : r.text().then(t => {
      let why = t;
      try { why = JSON.parse(t).error || t; } catch (e) {}
      throw new Error(why || `the server answered ${r.status}`);
    }));
}

// said: the line of cloonix that tells it, when it is not that of the url
function post(url, body, onOk, said) {
  if (/(add|del)-/.test(url)) g_grows = false;
  send(url, body).then(() => {
    teach(url, body, said);
    if (onOk) onOk();
  }).catch(e => sayNo(e.message));
}

function saveFile(name, blob) {
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = name;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 2000);
}

function snfSet(name, num, on, onOk) {
  // sniff off: the webshark and the plot of that capture close with it
  if (!on) [g_webshark_panels, g_traffic_panels].forEach(reg => {
    const p = reg[`${name}_${num}`];
    if (p) p.close();
  });
  post("/ctl/snf", { name, num, on }, onOk);
}

// The capture of eth num of a machine, of an air (num null), of the sky of a
// sat or the air of an lte (SAT_SKY_NUM), in its webshark, armed first when it
// is not, as the verb sniff does; filter: an initial display filter.
function openCapture(name, num, filter) {
  const list = () => num === null ? g_lans : g_nodes;
  const found = () => list().find(it => it.name === name);
  const armed = it => num === null ? g_air_snf.has(name)
    : num === SAT_SKY_NUM ? !!it.sky : (it.etype || [])[num] === "eths";
  const open = it => {
    if (num === null) openAirWebshark(name, it, filter);
    else if (num === SAT_SKY_NUM) openSkyWebshark(name, it, filter);
    else openWebsharkPanel(name, num, it, undefined, filter);
  };
  const now = found();
  if (!now) return;
  if (armed(now)) { open(now); return; }
  snfSet(name, num || 0, 1, () => {
    const end = Date.now() + 20000;
    const t = setInterval(() => {
      const it = found();
      if (it && !armed(it) && Date.now() < end) return;
      clearInterval(t);
      if (it && armed(it)) open(it);
      else if (it) sayNo(`no capture of ${name} after 20 s, no webshark opened`);
    }, 40);
  });
}

// The angles of the ports of an item, once a drawing: the one pinned, toward
// its lan, or its share of the turn; then apart enough to hide no other.
let g_drawing = 0;
function portAngles(nd) {
  if (nd._drawn === g_drawing && nd._angles.length === nd.nb_eth)
    return nd._angles;
  const turn = 2 * Math.PI, all = [];
  for (let i = 0; i < nd.nb_eth; i++) {
    if (!itemSlot(nd, i)) continue;
    const pin = ethAnglePinned(nd.name, i), edge = edgeOf(nd, i);
    const lan = edge && scene().lan.get(edge.lan);
    const a = pin !== null ? pin : lan ? Math.atan2(lan.y - nd.y, lan.x - nd.x)
              : turn * i / nd.nb_eth - Math.PI / 2 + (nd.ethRot || 0);
    all.push({ i, a: ((a % turn) + turn) % turn, pin: pin !== null });
  }
  all.sort((p, q) => p.a - q.a);
  const nb = all.length;
  const least = Math.min(2 * Math.asin((ethR(nd) + 1) / ringR(nd)), turn / nb);
  for (let again = nb > 1 ? 12 : 0; again; again--) {
    let moved = false;
    all.forEach((p, k) => {
      const q = all[(k + 1) % nb];
      const lack = least - (q.a - p.a + (k === nb - 1 ? turn : 0));
      if (lack < 0.01 || (p.pin && q.pin)) return;
      const share = p.pin || q.pin ? lack : lack / 2;
      if (!p.pin) p.a -= share;
      if (!q.pin) q.a += share;
      moved = true;
    });
    if (!moved) break;
  }
  nd._drawn = g_drawing;
  nd._angles = new Array(nd.nb_eth).fill(0);
  all.forEach(p => { nd._angles[p.i] = p.a; });
  return nd._angles;
}

function ethPos(nd, i) {
  if (nd.nb_eth === 0) return { x: nd.x, y: nd.y };
  const angle = portAngles(nd)[i], out = ringR(nd);
  return { x: nd.x + out * Math.cos(angle),
           y: nd.y + out * Math.sin(angle) };
}

let g_vm_states = Object.create(null);  // name → "down" | "booting" | "up"
// g_activity[name][num] = { tx: bool, rx: bool } — cleared after FLASH_MS
const FLASH_MS = 180;
let g_activity = Object.create(null);   // { "Cloon1": { 0: {tx,rx}, 1: {tx,rx} } }

lookSet(kept(LOOK_KEPT) === "light" ? "light" : "dark");
// changed in another page of the net
window.addEventListener("storage", e => {
  if (e.key === LOOK_KEPT) lookSet(e.newValue === "light" ? "light" : "dark");
});

// One draw at the next frame, however many ask for it.
let g_draw_due = false;
function drawSoon() {
  if (g_draw_due) return;
  g_draw_due = true;
  requestAnimationFrame(() => { g_draw_due = false; draw(); });
}

function setActivity(name, num, ptx, prx) {
  if (!g_activity[name]) g_activity[name] = {};
  const prev = g_activity[name][num] || { tx: false, rx: false };
  g_activity[name][num] = { tx: ptx || prev.tx, rx: prx || prev.rx };
  // Auto-clear after FLASH_MS
  setTimeout(() => {
    if (g_activity[name]) {
      delete g_activity[name][num];
      if (Object.keys(g_activity[name]).length === 0)
        delete g_activity[name];
    }
    drawSoon();
  }, FLASH_MS);
  drawSoon();
}

function getActivity(name, num) {
  return (g_activity[name] && g_activity[name][num]) || null;
}

// Per-node RAM/CPU gauge levels.
let g_usage = Object.create(null);
function setUsage(name, ram, cpu) {
  const u = g_usage[name];
  if (u && u.ram === (ram|0) && u.cpu === (cpu|0)) return;
  g_usage[name] = { ram: ram|0, cpu: cpu|0 };
  drawSoon();
}
function getUsage(name) {
  return g_usage[name] || null;
}

let g_cleared = false;   // emptied while the websocket lives: a new one brings
                         // the net back
function clearServerState() {
  g_cleared = true;
  g_nodes = [];
  g_lans = [];
  g_edges = [];
  g_net = "";
  g_last_topo = null;
  g_pending_lans = [];
  g_vm_states = Object.create(null);
  g_activity = Object.create(null);
  g_usage = Object.create(null);
  g_saved_positions = Object.create(null);
  g_eth_angles = Object.create(null);
  g_notes = Object.create(null);
  stopLayout();
  g_selected_lan = null;
  // Only names declared in a file cloonix.html actually loads may be cleared
  // here.
  try { if (typeof panels_close_all === "function") panels_close_all(); }
  catch(e) { console.error("panels not closed:", e); }
  try { draw(); } catch(e) { console.error("draw failed:", e); }
}

// Where a drawing of that size is shown the largest: the view, less the Demo
// and Comments panels while a demo has just built it.
function freeView(ww, hh) {
  const v = viewSize(), all = { x: 0, y: 0, w: v.w || 800, h: v.h || 600 };
  const boxes = !g_demo_view ? [] : Object.values(g_demo_panels)
    .filter(p => p.panel && !p.transferred).map(p => p.panel)
    .map(p => ({ x0: p.offsetLeft, y0: p.offsetTop,
                 x1: p.offsetLeft + p.offsetWidth,
                 y1: p.offsetTop + p.offsetHeight }));
  const zoom = r => Math.min(1, r.w / ww, r.h / hh);
  let best = null;
  const from = k => [0, ...boxes.map(b => b[k + "1"])];
  const to = (k, end) => [end, ...boxes.map(b => b[k + "0"])];
  for (const x of from("x")) for (const x1 of to("x", all.w))
    for (const y of from("y")) for (const y1 of to("y", all.h)) {
      const r = { x, y, w: x1 - x, h: y1 - y };
      if (r.w > 0 && r.h > 0 && (!best || zoom(r) > zoom(best)) &&
          !boxes.some(b => b.x0 < x1 && b.x1 > x && b.y0 < y1 && b.y1 > y))
        best = r;
    }
  // too small to be read: behind the panels rather
  return best && zoom(best) > 0.35 ? best : all;
}

let g_layout_anim_id = null;
let g_layout_settled = false;  // true once motion has eased to rest
let g_tidied = false;          // each is where tidy() put it: no force
let g_layout_wake = 0;         // frames to stay awake (set on drag-release or
                               // a tuning change); decremented each frame
let g_layout_age = 0;          // frames since then: the motion ends in seconds
let g_layout_step = null;      // the step of the items drawn; no frame is asked
                               // while they rest

function runLayout() {
  if (g_layout_step && g_layout_anim_id === null)
    g_layout_anim_id = requestAnimationFrame(g_layout_step);
}

function stopLayout() {
  if (g_layout_anim_id !== null) cancelAnimationFrame(g_layout_anim_id);
  g_layout_anim_id = null;
  g_layout_step = null;
  g_layout_settled = false;
  g_layout_age = 0;
}

function reviveLayout(frames) {
  g_layout_settled = false;
  g_layout_age = 0;
  g_layout_wake = Math.max(g_layout_wake, g_tidied ? 1 : frames || 90);
  runLayout();
}

function forceLayout(nodes, lans, edges) {
  if (nodes.length + lans.length < 2) return;

  const items  = [...nodes, ...lans];
  const MIN_DIST = NODE_R * 2;
  const FSCALE = 0.0006;
  // "Horizon": a soft, weak centring pull that only kicks in far from origin.
  const HZ1 = (NODE_R*NODE_R)*60, HZ2 = (NODE_R*NODE_R)*200, HZ3 = (NODE_R*NODE_R)*500;

  // Give tiny random jitter to break exact overlaps
  items.forEach(it => {
    it.vx = 0; it.vy = 0;
    if (!it._jittered && !it._locked && !g_tidied) {
      it.x += (Math.random()-0.5)*4;
      it.y += (Math.random()-0.5)*4;
      it._jittered = true;
    }
  });

  const nodeByName = new Map();
  nodes.forEach(n => nodeByName.set(n.name, n));
  const lanByName  = new Map();
  lans.forEach(l => lanByName.set(l.name, l));

  const idx = new Map();
  items.forEach((it,i) => idx.set(it, i));
  const adj = items.map(() => []);
  edges.forEach(edge => {
    const nd  = nodeByName.get(edge.name);
    const lan = lanByName.get(edge.lan);
    if (!nd || !lan) return;
    const ni = idx.get(nd), li = idx.get(lan);
    if (ni===undefined || li===undefined) return;
    adj[ni].push(li);
    adj[li].push(ni);
  });
  // the items that cables join have one number
  const part = new Array(items.length).fill(-1);
  items.forEach((_, start) => {
    const todo = (part[start] < 0) ? [start] : [];
    while (todo.length) {
      const cur = todo.pop();
      part[cur] = start;
      for (const nb of adj[cur]) if (part[nb] < 0) todo.push(nb);
    }
  });

  // Cancel any in-progress layout animation so they don't fight each other
  stopLayout();

  // what this motion pushes out of a view that has it all is framed again
  let whole = canvas && g_has_fitted && !items.some(outOfView);
  const EARLY_KE = 0.4;          // its shape is there
  let early = false;

  function fitWeb() {
    let minx=Infinity,miny=Infinity,maxx=-Infinity,maxy=-Infinity;
    // A demo sends every position before its first item: the fit is on
    // the whole drawing, the items to come included.
    const spots = g_demo_view
      ? items.concat(Object.values(g_saved_positions)) : items;
    for (const it of spots) {
      if (it.x<minx) minx=it.x; if (it.x>maxx) maxx=it.x;
      if (it.y<miny) miny=it.y; if (it.y>maxy) maxy=it.y;
    }
    const pad = NODE_R * (g_demo_view ? 2 : 3);
    const ww = (maxx-minx) + pad*2, hh = (maxy-miny) + pad*2;
    if (isFinite(ww) && isFinite(hh) && ww>0 && hh>0) {
      const v = freeView(ww, hh);
      const z = Math.min(v.w/ww, v.h/hh);          // fit whole web in view
      // 1:1 at most, more on a high screen
      const z1 = Math.max(0.05, Math.min(Math.max(1, viewSize().h / 1100), z));
      startFitAnim(z1, v.x + v.w/2 - z1 * (minx + maxx)/2,
                   v.y + v.h/2 - z1 * (miny + maxy)/2, 24);
    }
  }

  function step() {
    if (g_layout_settled && (!dragging || g_tidied) && g_layout_wake <= 0) {
      g_layout_anim_id = null;
      return;
    }
    if (g_layout_wake > 0) g_layout_wake--;
    if (!g_tidied) push();
    draw();
    ease();
    g_layout_anim_id = requestAnimationFrame(step);
  }

  function push() {
    const REPEL     = g_tune.REPEL;
    const SPRING    = g_tune.SPRING;
    // past its hot time, which grows with the net, the motion is let fade: it
    // went on for twenty seconds, too slow to be seen
    g_layout_age = dragging ? 0 : g_layout_age + 1;
    const fade = 1 - (g_layout_age - 240 - 4 * items.length) / 90;
    const DAMP      = g_tune.DAMP * Math.max(0, Math.min(1, fade));
    const L0        = NODE_R * g_tune.L0_F;
    const VEL_CAP   = NODE_R * g_tune.VEL_CAP_F;
    const SMAX      = g_tune.SPRING_MUL_MAX;
    // Super-linear spring multiplier: an edge stretched past L0 pulls
    // progressively harder, up to SMAX past 2*L0.
    const springMul = (d) => {
      if (d > 2.0*L0)  return SMAX;
      if (d > 1.7*L0)  return Math.max(1, SMAX*0.67);
      if (d > 1.5*L0)  return Math.max(1, SMAX*0.42);
      if (d > 1.3*L0)  return Math.max(1, SMAX*0.25);
      if (d > 1.15*L0) return Math.max(1, SMAX*0.13);
      return 1;
    };

    items.forEach(it => { it.fx = 0; it.fy = 0; });
    nodes.forEach(nd => { nd._ethRotV = 0; });

    const SEP = NODE_R * 3;        // clear gap enforced between any two items
    const OVERLAP_REPEL = 90000;   // short-range anti-overlap strength
    for (let i = 0; i < items.length; i++) {
      for (let j = i+1; j < items.length; j++) {
        const a = items[i], b = items[j];
        const dx = b.x - a.x, dy = b.y - a.y;
        const is = Math.sqrt(dx*dx + dy*dy) || 1;
        const dist = Math.max(is, MIN_DIST), nx = dx/is, ny = dy/is;
        if (part[i] === part[j]) {
          const force = REPEL / (dist * dist);
          a.fx -= force*nx; a.fy -= force*ny;
          b.fx += force*nx; b.fy += force*ny;
        } else if (dist < SEP) {
          // different components: only keep them from physically overlapping
          const over = (SEP - dist) / SEP;
          const of = OVERLAP_REPEL * over / dist;
          a.fx -= of*nx; a.fy -= of*ny;
          b.fx += of*nx; b.fy += of*ny;
        }
      }
    }

    const ROT_SPRING = 0.18;
    edges.forEach(edge => {
      const nd  = nodeByName.get(edge.name);
      const lan = lanByName.get(edge.lan);
      if (!nd || !lan) return;
      const nb = nd.nb_eth || 1;
      const out = ringR(nd);
      const slotAngle = (2*Math.PI*edge.num)/nb - Math.PI/2;
      const rot = nd.ethRot || 0;
      const pin = ethAnglePinned(nd.name, edge.num);
      const angle = (pin !== null) ? pin : slotAngle + rot;
      const ax = nd.x + out*Math.cos(angle);
      const ay = nd.y + out*Math.sin(angle);
      const dx = lan.x - ax, dy = lan.y - ay;
      const dist = Math.sqrt(dx*dx + dy*dy) || 1;
      const stretch = dist - L0;
      const mul = springMul(dist);
      const fx = SPRING * stretch * mul * dx/dist;
      const fy = SPRING * stretch * mul * dy/dist;
      nd.fx += fx;  nd.fy += fy;
      lan.fx -= fx; lan.fy -= fy;

      if (pin === null) {
        const targetAngle = Math.atan2(lan.y - nd.y, lan.x - nd.x);
        let angDiff = (targetAngle - slotAngle) - rot;
        // normalize to [-pi, pi]
        angDiff = ((angDiff + Math.PI) % (2*Math.PI) + 2*Math.PI) % (2*Math.PI) - Math.PI;
        nd._ethRotV = (nd._ethRotV || 0) + ROT_SPRING * angDiff;
      }
    });

    // Soft "horizon" centring: a weak pull back toward origin that only acts
    // far out.
    items.forEach(it => {
      const hf = it.x*it.x + it.y*it.y;
      if      (hf > HZ3) { it.fx -= it.x*0.08; it.fy -= it.y*0.08; }
      else if (hf > HZ2) { it.fx -= it.x*0.03; it.fy -= it.y*0.03; }
      else if (hf > HZ1) { it.fx -= it.x*0.01; it.fy -= it.y*0.01; }
    });

    items.forEach(it => {
      if (dragging && dragging.x !== undefined && it === dragging) {
        it.vx = 0; it.vy = 0; return;
      }
      if (it._locked) { it.vx = 0; it.vy = 0; return; }
      it.vx = (it.vx + it.fx * FSCALE) * DAMP;
      it.vy = (it.vy + it.fy * FSCALE) * DAMP;
      const speed = Math.sqrt(it.vx*it.vx + it.vy*it.vy);
      if (speed > VEL_CAP) { it.vx *= VEL_CAP/speed; it.vy *= VEL_CAP/speed; }
      it.x += it.vx; it.y += it.vy;
    });

    // Integrate eth-ring rotation (nodes only)
    nodes.forEach(nd => {
      if (nd._ethRotV === undefined) return;
      nd._ethRotV *= DAMP;
      nd.ethRot = (nd.ethRot || 0) + nd._ethRotV;
    });
  }

  // at rest or not, and the drawing framed in the view
  function ease() {
    let ke = 0;
    items.forEach(it => { ke += it.vx*it.vx + it.vy*it.vy; });
    if (dragging) whole = false;
    const avgKe = ke / items.length;
    if (avgKe < g_tune.SETTLE_KE && !dragging && g_layout_wake <= 0) {
      items.forEach(it => { it.vx = 0; it.vy = 0; });
      if (whole && items.some(outOfView)) g_has_fitted = false;
      whole = false;
      if (!g_has_fitted && !g_fit_anim && canvas) fitWeb();
      if (stepFitAnim()) {
        draw();
        g_layout_settled = false;
      } else {
        g_has_fitted = true;
        if (g_demo_view === "ended") g_demo_view = "";
        g_layout_settled = true;   // idle until a drag wakes us
      }
    } else {
      // the first drawing of a page, or that of a short run, out of the
      // panels: framed at once, before its rest, which takes half a minute
      if ((g_demo_view === "ended" || (!g_demo_view && !g_has_fitted)) &&
          !early && !dragging && avgKe < EARLY_KE && canvas) {
        early = true;
        fitWeb();
      }
      if (early) stepFitAnim();
      g_layout_settled = false;
    }
  }

  g_layout_step = step;
  runLayout();
}

// An element, its style, or its class when it begins by a dot, its text.
function el(tag, look, text) {
  const e = document.createElement(tag);
  if (look && look[0] === ".") e.className = look.slice(1);
  else if (look) e.style.cssText = look;
  if (text !== undefined) e.textContent = text;
  return e;
}

// A button of the page; kind: "main" what one came for, "go" does, "bad"
// erases, "" the others.
function pageButton(text, kind, click) {
  const btn = document.createElement("button");
  btn.className = "btn " + (kind || "");
  btn.textContent = text;
  if (click) btn.addEventListener("click", click);
  return btn;
}

// One of the header, in the order of the scripts, what it is for under the
// mouse.
function headerButton(id, text, title, click, kind) {
  const btn = pageButton(text, kind, click);
  btn.id = id;
  btn.title = title;
  document.getElementById("header").appendChild(btn);
  return btn;
}

// A button that reads a text file of the browser: got({ name, txt }), its text
// by clean(), or ko(why) over max bytes.
function fileButton(text, max, got, ko, clean = t => t) {
  const pick = el("input");
  pick.type = "file";
  pick.addEventListener("change", () => {
    const f = pick.files[0];
    pick.value = "";
    if (f) f.text().then(raw => {
      const txt = clean(raw);
      if (new TextEncoder().encode(txt).length > max)
        ko(`${f.name}: more than ${max} bytes`);
      else got({ name: f.name, txt });
    });
  });
  return pageButton(text, "", () => pick.click());
}

// One of the header that opens a window, and closes it.
function windowButton(id, text, title, open) {
  let win = null;
  headerButton(id, text, title, () => {
    if (win && win.isConnected) win.close();
    else win = open();
  });
}

// cr-topo-draw.js — topology application (server topo -> scene), canvas
// drawing (nodes/lans/edges) and hit-testing.

// Topo application
function applyTopo(topo, fromServer) {
  if (topo.net) g_net = topo.net;
  // Save real server topo so pending-LAN merges don't lose node data
  if (fromServer) g_last_topo = topo;
  if (fromServer)
    g_air_snf = new Set((topo.air || []).filter(a => a.etype === "eths")
                                        .map(a => a.name));
  if (fromServer && !(topo.kvm||[]).length && !(topo.cnt||[]).length &&
      !(topo.endp||[]).length) {
    g_has_fitted = false;
    g_fit_anim = null;
    // del all forgets them without a word per item
    g_notes = Object.create(null);
  }

  // Snapshot click position before anything resets it
  const cx = g_click_x >= 0 ? g_click_x : null;
  const cy = g_click_y >= 0 ? g_click_y : null;
  const v = canvas ? viewSize() : { w: 800, h: 600 };
  const mid = screenToWorld(v.w/2, v.h/2);
  const cxDef = cx ?? mid.x + (Math.random()-0.5)*40;
  const cyDef = cy ?? mid.y + (Math.random()-0.5)*40;
  g_click_x = g_click_y = -1;

  let g_spawn_i = 0;           // those that nobody placed
  const PHI = Math.PI * (3 - Math.sqrt(5)); // golden angle -> even spiral
  function spawnPos(name) {
    if (name && g_saved_positions && g_saved_positions[name]) {
      const sp = g_saved_positions[name];
      delete g_saved_positions[name];
      return { x: sp.x, y: sp.y, locked: !sp.free, told: sp.told };
    }
    if (cx != null && cy != null) return { x: cx + (Math.random()-0.5)*40,
                                           y: cy + (Math.random()-0.5)*40 };
    const k = g_spawn_i++;
    // Tight spiral so 1/dist^2 repulsion is strong from the start.
    const ring = NODE_R * 0.6;           // spacing between successive bodies
    const rad  = ring * Math.sqrt(k + 0.5);
    const ang  = k * PHI;
    return { x: cxDef + rad * Math.cos(ang),
             y: cyDef + rad * Math.sin(ang) };
  }

  // Nodes
  const keepN = Object.create(null);
  g_nodes.forEach(nd => { keepN[nd.name] = nd; });
  const nextN = [];
  // an item still there keeps its object: its place, its motion
  const put = (nd, name, own) => {
    if (!nd) {
      const p = spawnPos(name);
      nd = { name, x: p.x, y: p.y, _locked: !!p.locked, _told: p.told };
    }
    nextN.push(Object.assign(nd, own));
  };
  const kept = (name, type) =>
    (keepN[name] && keepN[name].type === type) ? keepN[name] : null;
  (topo.kvm||[]).forEach(k => put(kept(k.name, "kvm"), k.name,
    { type: "kvm", r: NODE_R, nb_eth: k.nb_eth, vm_id: k.vm_id,
      etype: k.etype||[], down: k.down||[], cpu: k.cpu, mem: k.mem,
      rootfs: k.rootfs, vm_config_flags: k.vm_config_flags,
      rootfs_used: k.rootfs_used, rootfs_backing: k.rootfs_backing }));
  (topo.cnt||[]).forEach(c => put(kept(c.name, "cnt"), c.name,
    { type: "cnt", r: CNT_R, nb_eth: c.nb_eth, vm_id: c.vm_id,
      etype: c.etype||[], down: c.down||[], image: c.image,
      persistent: c.persistent }));
  // a sat: gateway k on slot k-1, terminal k on SAT_MAX_GW+k-1; an lte:
  // pdn k on slot k-1, ue k on LTE_MAX_PDN+k-1, an nr the same, nr set
  (topo.endp||[]).forEach(sp => put(keepN[sp.name], sp.name,
    { type: sp.kind, r: SPECIAL_R,
      nb_eth: (sp.kind === "a2b") ? 2 :
              (sp.kind === "sat") ? SAT_MAX_GW + (sp.st || 0) :
              (sp.kind === "lte") ? LTE_MAX_PDN + (sp.ue || 0) :
              (sp.kind === "bt") ? 0 : 1,
      gw: (sp.kind === "lte") ? sp.pdn : sp.gw, sky: sp.sky, nr: !!sp.nr,
      kvms: sp.kvms || "", etype: sp.etype || [], phykind: sp.phykind,
      tcp_peered: sp.tcp_peered, udp_peered: sp.udp_peered }));
  g_nodes = nextN;

  // the lans: those of the cables, and those of this browser not cabled yet
  const newEdges = topo.edge || [];
  const cabled = new Set(newEdges.map(e => e.lan).filter(Boolean));
  const keepL = Object.create(null);
  g_lans.forEach(l => { keepL[l.name] = l; });
  if (fromServer) {
    // the net forgot the place of a lan with no cable: told again
    g_pending_lans.filter(name => cabled.has(name) && (keepL[name] || {})._locked)
      .forEach(name => reportItemPos(keepL[name]));
    g_pending_lans = g_pending_lans.filter(name => !cabled.has(name));
  }
  const nextL = [];
  new Set([...g_pending_lans, ...cabled]).forEach(name => {
    if (keepL[name]) nextL.push(keepL[name]);
    else {
      const p = spawnPos(name);
      nextL.push({ name, x: p.x, y: p.y, _locked: !!p.locked, _told: p.told });
    }
  });
  if (g_selected_lan && !nextL.find(l => l.name === g_selected_lan))
    g_selected_lan = null;
  g_lans = nextL;

  const edgeKey = edges => edges.map(e => `${e.name}:${e.num}:${e.lan}`).sort().join("|");
  const edgeChanged = edgeKey(g_edges) !== edgeKey(newEdges);
  const edgeAdded = newEdges.length > g_edges.length;
  g_edges = newEdges;

  const nodeAdded = nextN.some(nd => !keepN[nd.name]);
  const lanAdded  = nextL.some(l  => !keepL[l.name]);
  const goneN = Object.keys(keepN).filter(nm => !nextN.find(nd => nd.name === nm));
  goneN.forEach(nm => { delete g_eth_angles[nm]; });
  // what the mouse holds, or has under it, goes with its item
  const there = it => !it || nextN.includes(it) || nextL.includes(it);
  if (!there(g_hover)) { g_hover = null; canvas.title = ""; }
  if (g_wire && !(there(g_wire.node) && there((g_wire.to || {}).node))) g_wire = null;
  if (dragging && !there(dragging.node || dragging)) dragging = null;
  g_leaving.forEach(nm => {
    if (!scene().node.has(nm) && !scene().lan.has(nm)) g_leaving.delete(nm); });
  const nodeRemoved = goneN.length > 0;
  const lanRemoved  = Object.keys(keepL).some(nm => !nextL.find(l  => l.name === nm));
  const opened = fromServer && !g_demo_view && nextN.length > 1 &&
                 !Object.keys(keepN).length && g_spawn_i;
  const topoChanged = nodeAdded || lanAdded || nodeRemoved || lanRemoved || edgeChanged;
  // an item placed out of the view by a lab or a command: framed again
  const placed = nextN.filter(nd => !keepN[nd.name])
                      .concat(nextL.filter(l => !keepL[l.name]))
                      .filter(it => it._locked && canvas && outOfView(it));
  if (placed.length) g_has_fitted = false;
  if (g_spawn_i || !nextN.length) g_tidied = false;
  if (topoChanged && (nextN.length + nextL.length) > 1) {
    if (opened && tidy(true)) g_opened_at = Date.now();
    else forceLayout(nextN, nextL, g_edges);
  } else if ((nextN.length + nextL.length) <= 1) {
    stopLayout();
    if (placed.length) viewOn(placed[0]);
  }

  const activeNames = new Set(nextN.map(n => n.name));
  // the state of a new one comes a moment before the topology that has it
  if (fromServer)
    Object.keys(g_vm_states).forEach(n => { if (!activeNames.has(n)) delete g_vm_states[n]; });
  Object.keys(g_usage).forEach(n => { if (!activeNames.has(n)) delete g_usage[n]; });

  if (fromServer) {
    try { reapDeadPanels(); } catch(e){ console.error("panels not closed:", e); }
    g_edges.filter(e => !scene().node.has(e.name) || !scene().lan.has(e.lan))
      .forEach(e => console.error("a cable of no item:", e.name, e.num, e.lan));
    addressLater();
    tidyGrown(nodeAdded || lanAdded || edgeAdded);
  }

  updatePanelPositions();
  draw();
}

// Drawing, by g_look: the screen, or a picture of cr-picture.js, which has no
// pin, no led, no gauge.
const FONT = "system-ui,-apple-system,'Segoe UI',sans-serif";

// What an item is, in a square of 24, at a glance and without its colour.
const ICONS = {
  kvm: "M4 5h16v11H4zM9 20h6M12 16v4",
  cnt: "M12 3l8 4.5v9L12 21l-8-4.5v-9zM4 7.5l8 4.5 8-4.5M12 12v9",
  router: "M12 9V2M9.5 4.5L12 2l2.5 2.5M12 15v7M9.5 19.5L12 22l2.5-2.5" +
          "M2 12h7M6.5 9.5L9 12l-2.5 2.5M22 12h-7M17.5 9.5L15 12l2.5 2.5",
  wall: "M3 5h18v14H3zM3 9.7h18M3 14.3h18M12 5v4.7M7.5 9.7v4.6M16.5 9.7v4.6" +
        "M12 14.3V19",
  lan: "M4 9h15M15.5 5.5L19 9l-3.5 3.5M20 15H5M8.5 11.5L5 15l3.5 3.5",
  air: "M3 9.5a13 13 0 0118 0M6.5 13.5a8 8 0 0111 0M10 17.3a3 3 0 014 0",
  nat: "M12 3a9 9 0 100 18 9 9 0 000-18zM3 12h18M12 3c4 4 4 14 0 18" +
       "M12 3c-4 4-4 14 0 18",
  a2b: "M3 12c2.2-8 4.3-8 6.5 0s4.3 8 6.5 0 3-6 5-5",
  sat: "M4 9.5A10.5 10.5 0 0014.5 20zM9.2 14.8L13 11M13 7a4 4 0 014 4" +
       "M13 3a8 8 0 018 8",
  bt: "M7 7.5l10 9L12 21V3l5 4.5-10 9",
  tap: "M6 5h12v9.5H6zM2.5 18.5h19",
  phy: "M4 5h16v14h-4v-3.5H8V19H4zM8 5v4M12 5v4M16 5v4",
  c2c: "M10 14a4 4 0 010-5.6l3-3a4 4 0 015.6 5.6L17 12.6" +
       "M14 10a4 4 0 010 5.6l-3 3a4 4 0 01-5.6-5.6L7 11.4",
};
const g_icon_paths = {};
function drawIcon(kind, x, y, size, color) {
  const s = size / 24, left = x - size / 2, top = y - size / 2;
  ctx.strokeStyle = color;
  ctx.lineWidth = 1.8;
  if (ctx.icon) { ctx.icon(ICONS[kind], left, top, s); return; }
  ctx.save();
  ctx.translate(left, top);
  ctx.scale(s, s);
  ctx.lineCap = ctx.lineJoin = "round";
  ctx.stroke(g_icon_paths[kind] =
               g_icon_paths[kind] || new Path2D(ICONS[kind]));
  ctx.restore();
}

// a machine is told by its name, r1, sw2, fw, or by its image: a router, a
// switch, a firewall, or a host
function iconOf(nd) {
  if (nd.type !== "cnt" && nd.type !== "kvm") return nd.type;
  const said = /^(?:(r|rtr|router|gw|isp|pe|ce|spine|leaf)|(sw|switch|br|bridge)|(fw|firewall))[\d_-]*$/i
    .exec(nd.name);
  if (said) return said[1] ? "router" : said[2] ? "lan" : "wall";
  const image = String(nd.image || nd.rootfs || "").replace(/.*\//, "");
  return /frr|bird|router|srlinux|ceos|vyos/i.test(image) ? "router" :
         /nft|firewall|suricata/i.test(image) ? "wall" : nd.type;
}

// The texts on the ground: after every shape, an edge of the ground around
// each, readable over a cable or a port.
let g_labels = [];
function drawLabel(text, x, y, color, base, font, align) {
  g_labels.push({ text, x, y, color, base, font: font || `10px ${FONT}`,
                  align: align || "center" });
}
function drawLabels() {
  ctx.lineJoin = "round";
  ctx.lineWidth = 3;
  ctx.strokeStyle = g_look.ground;
  g_labels.forEach(l => {
    ctx.font = l.font;
    ctx.textAlign = l.align; ctx.textBaseline = l.base;
    ctx.strokeText(l.text, l.x, l.y);
    ctx.fillStyle = l.color;
    ctx.fillText(l.text, l.x, l.y);
  });
  g_labels = [];
}

// A text keeps a size one reads when the net is seen from far.
function textPx(px) {
  return g_look.live ? Math.min(2.2 * px, Math.max(px, 0.85 * px / g_zoom))
                     : px;
}

// The name of an item and its note, on the side its cables and the other
// machines leave free: below, above, right, left, else a corner. r: of the
// item; port: of its ports, that a name on the side of one goes past; ways:
// the points its cables go to; under: its addresses, before the note.
const SIDES = [[0, 1], [0, -1], [1, 0], [-1, 0],
               [0.75, 0.75], [-0.75, 0.75], [0.75, -0.75], [-0.75, -0.75]];
function drawName(it, r, port, ways, color, px, under = []) {
  const size = textPx(px), small = textPx(10), step = small + 2;
  const lines = under.concat(noteLines(it.name)), high = size + lines.length * step;
  const half = it.name.length * size * 0.29;
  let side = SIDES[0], low = 2;
  for (const s of SIDES) {
    let near = -1;               // the cosine of the nearest way
    for (const w of ways) {
      const dx = w.x - it.x, dy = w.y - it.y;
      near = Math.max(near, (dx * s[0] + dy * s[1]) / (Math.hypot(dx, dy) || 1));
    }
    // or another machine
    const x = it.x + s[0] * (r + 5 + half), y = it.y + s[1] * (r + 4 + high / 2);
    if (g_nodes.some(n => n !== it && Math.abs(n.x - x) < half + n.r &&
                          Math.abs(n.y - y) < high / 2 + n.r)) near += 0.7;
    if (near < low - 0.1) { low = near; side = s; }
    if (near < 0.6 && !under.length) break;
  }
  if (low >= 0.6 && !(side[0] && side[1])) r += port;
  const x = it.x + side[0] * (r + 5);
  let y = it.y + side[1] * (r + 4) + high * (Math.sign(side[1]) - 1) / 2;
  const align = side[0] > 0 ? "start" : side[0] < 0 ? "end" : "center";
  drawLabel(it.name, x, y, color, "top", `bold ${size}px ${FONT}`, align);
  y += size + 2;
  lines.forEach((line, i) => drawLabel(line, x, y + i * step,
    i < under.length ? g_look.accent : g_look.warn, "top", `${small}px ${FONT}`, align));
}

function disc(x, y, r, fill, stroke, width) {
  ctx.beginPath();
  ctx.arc(x, y, r, 0, 2 * Math.PI);
  if (fill) { ctx.fillStyle = fill; ctx.fill(); }
  if (stroke) {
    ctx.strokeStyle = stroke;
    ctx.lineWidth = width;
    ctx.stroke();
  }
}

// the port of a cable, the centre when the port is not known yet
function portOf(nd, num) {
  return (nd.nb_eth && num < nd.nb_eth) ? ethPos(nd, num)
                                        : { x: nd.x, y: nd.y };
}

function drawEdges() {
  const z = Math.min(g_zoom || 1, 1);    // visible when zoomed out
  const plain = [];                      // all the same: one line, drawn once
  g_edges.forEach(edge => {
    const nd  = scene().node.get(edge.name);
    const lan = scene().lan.get(edge.lan);
    if (!nd || !lan) return;
    const ep = portOf(nd, edge.num);
    const cut = isCut(nd, edge.num), air = isAir(lan.name);
    const rate = (nd.etype && nd.etype[edge.num] === "eths") ?
                 cableRate(edge.name, edge.num) : 0;
    if (!cut && !air && rate < 1) { plain.push(ep, lan); return; }
    ctx.setLineDash(cut ? [6 / z, 5 / z] : air ? [1 / z, 5 / z] : []);
    // thicker with each factor of ten over 10 kB/s
    cables([ep, lan], cut ? g_look.bad : air ? g_look.air : g_look.cable,
           (2 + Math.max(0, Math.log10(rate / 1e4))) / z);
    ctx.setLineDash([]);
    if (rate >= 1)
      drawLabel(fmtRate(rate), ep.x + (lan.x - ep.x) * 0.4,
                ep.y + (lan.y - ep.y) * 0.4 - 3, g_look.warn, "bottom",
                `${textPx(10)}px ${FONT}`);
    if (cut) drawCross((ep.x + lan.x) / 2, (ep.y + lan.y) / 2, 6 / z);
  });
  if (plain.length) cables(plain, g_look.cable, 2 / z);
}

// a line between each two points
function cables(ends, color, width) {
  ctx.beginPath();
  for (let i = 0; i < ends.length; i += 2) {
    ctx.moveTo(ends[i].x, ends[i].y);
    ctx.lineTo(ends[i + 1].x, ends[i + 1].y);
  }
  ctx.strokeStyle = color;
  ctx.lineWidth = width;
  ctx.stroke();
}

function drawCross(x, y, d) {
  ctx.beginPath();
  ctx.moveTo(x - d, y - d); ctx.lineTo(x + d, y + d);
  ctx.moveTo(x - d, y + d); ctx.lineTo(x + d, y - d);
  ctx.strokeStyle = g_look.bad;
  ctx.lineWidth = d / 2;
  ctx.stroke();
}

// the cable of eth i of a cnt or a kvm cut by link=down
function isCut(nd, i) { return !!(nd && nd.down && nd.down[i]); }

// the items at the edge of the net, square: it goes out by them
const GATES = new Set(["tap", "nat", "phy", "c2c"]);

// The item under the mouse, lit; its name and more in the title of the canvas.
let g_hover = null;
function hoverAt(x, y) {
  const it = nodeAt(x, y) || lanAt(x, y);
  if (it === g_hover) return;
  g_hover = it;
  canvas.title = !it ? "" : [it.name + (it.nr ? " nr" : it.type ? " " + it.type
    : isAir(it.name) ? " air" : " lan"), it.image || it.rootfs, it._locked ?
    "locked into place" : ""].filter(Boolean).join(", ");
  drawSoon();
}

// The gauges of a kvm: the part of its cores and of its memory in use.
function drawGauges(nd) {
  const u = getUsage(nd.name) || { ram: 0, cpu: 0 };
  [["cpu", u.cpu / 60], ["ram", u.ram / 600]].forEach(([what, part], k) => {
    const x = nd.x - 4, y = nd.y + 10 + k * 8;
    ctx.fillStyle = g_look.up[2];
    ctx.font = `7px ${FONT}`;
    ctx.textAlign = "right"; ctx.textBaseline = "middle";
    ctx.fillText(what, x - 2, y + 2.5);
    ctx.beginPath();
    ctx.rect(x, y, 22, 4);
    ctx.fillStyle = g_look.ground;
    ctx.fill();
    ctx.beginPath();
    ctx.rect(x, y, 22 * Math.max(0, Math.min(1, part)), 4);
    ctx.fillStyle = g_look.led;
    ctx.fill();
  });
}

function drawNode(nd) {
  const { x, y, r, name, type, nb_eth } = nd;
  ctx.globalAlpha = g_leaving.has(name) ? 0.35 : 1;
  const guest = type === "cnt" || type === "kvm";
  // of a guest its state, "down" before the first word of it
  const col = guest ? g_look[g_vm_states[name]] || g_look.down
            : GATES.has(type) ? g_look.way : g_look.link;
  // a c2c says its peer, a sat, an lte or a bt that its sky is captured
  const edge = type === "c2c" ? (!nd.tcp_peered ? g_look.bad : !nd.udp_peered ?
                                 g_look.warn : g_look.ok)
             : nd.sky && !guest ? g_look.ok : col[1];
  const ports = nd.nb_eth ? ethR(nd) : 0;
  drawItemRing(name, x, y, ringR(nd) + ports);
  if (nd === g_hover && g_look.live) disc(x, y, r + 4, null, g_look.accent, 2);
  if (GATES.has(type)) {
    ctx.beginPath();
    ctx.rect(x - r * 0.9, y - r * 0.9, r * 1.8, r * 1.8);
    ctx.fillStyle = col[0]; ctx.fill();
    ctx.strokeStyle = edge; ctx.lineWidth = 2; ctx.stroke();
  } else disc(x, y, r, col[0], edge, 2);
  const gauges = type === "kvm" && g_look.live;
  if (type === "lte") {
    ctx.fillStyle = col[2];
    ctx.font = `bold 13px ${FONT}`;
    ctx.textAlign = "center"; ctx.textBaseline = "middle";
    ctx.fillText(nd.nr ? "5G" : "4G", x, y + 0.5);
  } else drawIcon(iconOf(nd), x, y - (gauges ? 9 : 0), guest ? r * 0.93 :
                  r * 1.2, col[2]);
  if (gauges) drawGauges(nd);

  // the addresses beside the ports, under the name when it has one cable
  const told = g_look.live && !g_addresses_on ? [] :
               Object.values(g_addresses[name] || {});
  const er = ethR(nd), ways = [];
  let cables = 0;
  for (let i = 0; i < nb_eth; i++) if (edgeOf(nd, i)) cables++;
  const lone = told.length === 1 && cables < 2;
  for (let i = 0; i < nb_eth; i++) {
    if (!itemSlot(nd, i)) continue;
    const p = ethPos(nd, i);
    ways.push(p);
    drawPort(nd, i, p, er);
    if (told.length && !lone) drawAddresses(nd, i, p, er);
  }
  drawName(nd, r + (guest ? 1 : 4), er + 3, ways, g_look.ink, 12, lone ? told[0] : []);
  ctx.globalAlpha = 1;
}

function portWord(nd, i) {
  return isWlan(nd, i) ? "w" + wlanIdx(nd, i)
       : (nd.type === "a2b") ? "AB"[i] || i
       : (nd.type === "sat") ? ((i < SAT_MAX_GW) ? "G" + (i + 1)
                                                 : "T" + (i - SAT_MAX_GW + 1))
       : (nd.type === "lte") ? ((i < LTE_MAX_PDN) ? (nd.nr ? "D" : "P") + (i + 1)
                                                  : "U" + (i - LTE_MAX_PDN + 1))
       : i;
}

// A port: hollow when nothing is plugged, full with its cable, lit when it
// can take the cable that is being drawn.
function drawPort(nd, i, p, er) {
  const wlan = isWlan(nd, i), cabled = edgeOf(nd, i);
  const col = wlan ? g_look.wlan
            : nd.etype && nd.etype[i] === "ethv" ? g_look.ethv : g_look.eths;
  const takes = g_look.live && wireTakes(nd, i);
  if (takes) disc(p.x, p.y, er + 5, null, g_look.act, 3);
  // a wlan has the green edge of a capture with its air
  disc(p.x, p.y, er, cabled ? col[0] : g_look.ground,
       wlan && g_air_snf.has(airOf(nd, i)) ? g_look.eths[1] : col[1], 1.8);
  const act = g_look.live && getActivity(nd.name, i);
  if (act && act.tx) disc(p.x, p.y, er + 2, null, g_look.led, 3);
  if (act && act.rx) disc(p.x, p.y, er - 2.5, g_look.led);
  if (er * g_zoom < 4.5 && g_look.live) return;       // too small to be read
  ctx.fillStyle = act && act.rx ? "#1a2130" : cabled ? col[2] : g_look.ink;
  ctx.font = `bold ${er > 8 ? 10 : 7.5}px ${FONT}`;
  ctx.textAlign = "center"; ctx.textBaseline = "middle";
  ctx.fillText(portWord(nd, i), p.x, p.y + 0.5);
}

function lanR(lan) {
  return (scene().ends.get(lan.name) || []).length === 2 && !isAir(lan.name) ?
         LINK_R : LAN_R;
}

function drawLan(lan) {
  const { x, y, name } = lan;
  const sel = g_look.live && name === g_selected_lan;
  const air = isAir(name), r = sel ? LAN_R : lanR(lan);
  const col = air ? g_look.wlan : g_look.lan;
  drawItemRing(name, x, y, r);
  if (sel) disc(x, y, r + 5, null, g_look.act, 3);
  disc(x, y, r, col[0], air && g_air_snf.has(name) ? g_look.eths[1] : col[1],
       1.8);
  if (r === LAN_R) drawIcon(air ? "air" : "lan", x, y, 15, col[2]);
  if (lan === g_hover && g_look.live) disc(x, y, r + 4, null, g_look.accent, 2);
  // seen from far, the name of what is a cable only is not written
  if (r === LINK_R && g_look.live && g_zoom < 0.45 && !g_notes[name] &&
      lan !== g_hover) return;
  const ends = (scene().ends.get(name) || []).map(e => scene().node.get(e.name))
                                             .filter(Boolean);
  drawName(lan, r, 0, ends, r === LINK_R ? g_look.soft : g_look.ink,
           r === LINK_R ? 10 : 11);
}

function worldToScreen(wx, wy) {
  return { x: wx * g_zoom + g_pan_x,
           y: wy * g_zoom + g_pan_y };
}

// a bt to each kvm of its controllers, dotted: the air, not a cable
function drawBtLinks() {
  g_nodes.forEach(bt => {
    if (bt.type !== "bt" || !bt.kvms) return;
    bt.kvms.split(" ").forEach(kvm => {
      const nd = scene().node.get(kvm);
      if (!nd) return;
      ctx.beginPath();
      ctx.setLineDash([1, 5]);
      ctx.moveTo(bt.x, bt.y);
      ctx.lineTo(nd.x, nd.y);
      ctx.strokeStyle = g_look.accent;
      ctx.lineWidth = 2;
      ctx.stroke();
      ctx.setLineDash([]);
    });
  });
}

function drawItems() {
  g_drawing++;
  drawEdges();
  drawBtLinks();
  if (g_look.live) drawWalk();
  const named = g_look.live ? () => {} : it => ctx.item(it.name);
  g_lans.forEach(l => { named(l); drawLan(l); });
  g_nodes.forEach(n => { named(n); drawNode(n); });
  if (g_look.live) { drawWalkEnd(); drawWire(); }
  drawLabels();
}

// What an empty net says, until its first item.
let g_touch = false;           // a finger, no mouse
const HINT_MOUSE = ["right-click here: a machine",
                    "drag from a port to the port of another: a cable",
                    "double-click a machine: its shell",
                    "double-click a port: its packets"];
const HINT_TOUCH = ["hold a finger here: a machine",
                    "tap a port, then the port of another: a cable",
                    "tap twice a machine: its shell",
                    "tap twice a port: its packets"];

// a line of the page, over the drawing
function drawSay(text, y, color, bold) {
  ctx.setTransform(g_dpr, 0, 0, g_dpr, 0, 0);
  ctx.font = `${bold ? "bold " : ""}15px ${FONT}`;
  ctx.textAlign = "center"; ctx.textBaseline = "middle";
  ctx.lineJoin = "round"; ctx.lineWidth = 4; ctx.strokeStyle = g_look.ground;
  ctx.strokeText(text, viewSize().w/2, y);
  ctx.fillStyle = color;
  ctx.fillText(text, viewSize().w/2, y);
}

// the points of the ground follow the drawing
let g_ground_at = "";
function drawGround() {
  const at = `${Math.round(g_pan_x)}px ${Math.round(g_pan_y)}px`;
  if (at === g_ground_at) return;
  g_ground_at = at;
  canvas.parentElement.style.backgroundPosition = at;
}

function draw() {
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.clearRect(0, 0, canvas.width, canvas.height);
  drawGround();
  applyTransform();
  if (g_nodes.length===0 && g_lans.length===0) {
    const mid = viewSize().h/2;
    drawSay("The net is empty", mid - 84, g_look.ink, true);
    (g_touch ? HINT_TOUCH : HINT_MOUSE).forEach((t, i) =>
      drawSay(t, mid - 44 + i * 28, g_look.soft));
    welcome(true);
    return;
  }
  welcome(false);
  drawItems();
  const say = wireSays();
  if (say) drawSay(say, 20, g_look.act, true);
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  updatePanelPositions();
}

// Under the hints of an empty net, two ways to begin with no mouse in hand.
let g_welcome = null;
function welcome(on) {
  const show = on && g_net && !g_cleared;
  if (!!g_welcome === !!show) return;
  if (!show) { g_welcome.remove(); g_welcome = null; return; }
  g_welcome = document.createElement("div");
  g_welcome.id = "welcome";
  g_welcome.append(
    pageButton("Take a first network", "main", () => takeLab(FIRST_LAB)),
    pageButton("Labs and demos", "", () => demoPanel().showList()));
  canvas.parentElement.appendChild(g_welcome);
}

function resize() {
  g_dpr = window.devicePixelRatio || 1;
  canvas.width  = Math.round(canvas.offsetWidth * g_dpr);
  canvas.height = Math.round(canvas.offsetHeight * g_dpr);
  // a phone turned: the net is framed again when nothing of it is seen
  const items = g_nodes.concat(g_lans);
  if (items.length && items.every(outOfView)) {
    g_has_fitted = false;
    reviveLayout(2);
  }
  draw();
}

// Hit testing, of what is drawn last first. A target is never smaller than a
// finger, or than what a mouse finds, however far the net is seen.
function atLeast(r) { return Math.max(r, (g_touch ? 16 : 9) / g_zoom); }

function nodeAt(wx, wy) {
  for (let i=g_nodes.length-1; i>=0; i--) {
    const nd=g_nodes[i];
    if (Math.hypot(wx-nd.x, wy-nd.y) <= ringR(nd) + ethR(nd) + 4) return nd;
  }
  return null;
}

function lanAt(wx, wy) {
  for (let i=g_lans.length-1; i>=0; i--) {
    const l=g_lans[i];
    if (Math.hypot(wx-l.x, wy-l.y) <= atLeast(LAN_R + 6)) return l;
  }
  return null;
}

function ethAt(wx, wy) {
  let best = null, low = Infinity;
  for (const nd of g_nodes) {
    const reach = Math.min(atLeast(ethR(nd) + 4), nd.r);
    for (let i=0; i<nd.nb_eth; i++) {
      if (!itemSlot(nd, i)) continue;
      const p=ethPos(nd,i), d=Math.hypot(wx-p.x, wy-p.y);
      if (d <= reach && d < low) { low = d; best = {node:nd, ethIdx:i}; }
    }
  }
  return best;
}

function edgeAt(wx, wy) {
  let best = null, bestD = atLeast(7);
  for (const edge of g_edges) {
    const nd  = scene().node.get(edge.name);
    const lan = scene().lan.get(edge.lan);
    if (!nd || !lan) continue;
    const ep = portOf(nd, edge.num);
    // distance from point to segment ep->lan
    const vx = lan.x - ep.x, vy = lan.y - ep.y;
    const len2 = vx*vx + vy*vy;
    let t = len2 ? ((wx - ep.x)*vx + (wy - ep.y)*vy) / len2 : 0;
    t = Math.max(0, Math.min(1, t));
    const d = Math.hypot(wx - ep.x - t*vx, wy - ep.y - t*vy);
    if (d < bestD) { bestD = d; best = edge; }
  }
  return best;
}

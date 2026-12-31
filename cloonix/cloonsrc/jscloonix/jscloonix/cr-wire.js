// cr-wire.js — a cable drawn on the canvas: from a port, dragged or tapped,
// to the port of another machine, which makes a small lan named after the
// two, or to a lan, an air, a cable or a machine, which it joins. A lan
// selected first, then a port, as before.

"use strict";

// { node, ethIdx, x, y, to }: the port it comes from, where the mouse is,
// what it would take there; x null: a port tapped, the next one is waited for
let g_wire = null;

// Can port i of nd take the cable drawn, or that of the lan selected. An eth
// goes with an eth or on a lan, a wlan on an air only.
function wireTakes(nd, i) {
  if (g_wire)
    return nd !== g_wire.node && !isWlan(nd, i) &&
           !isWlan(g_wire.node, g_wire.ethIdx);
  if (!g_selected_lan) return false;
  const kind = lanKind(g_selected_lan);
  return !edgeOf(nd, i) && (kind === "" || (kind === "air") === isWlan(nd, i));
}

// What is under the mouse for the cable drawn: { node, ethIdx }, { lan }, or
// null. A machine is taken by its first free port, by its only one when it
// has a cable; full when it has none left.
function wireTarget(x, y) {
  const wlan = isWlan(g_wire.node, g_wire.ethIdx);
  const lan = lanAt(x, y);
  const joins = l => (lanKind(l) === "air") === wlan || lanKind(l) === "";
  if (lan) return joins(lan.name) ? { lan: lan.name } : null;
  const eth = ethAt(x, y);
  if (eth && wireTakes(eth.node, eth.ethIdx)) return eth;
  const nd = nodeAt(x, y);
  if (nd) {
    for (let i = 0; i < nd.nb_eth; i++)
      if (itemSlot(nd, i) && wireTakes(nd, i) && !edgeOf(nd, i))
        return { node: nd, ethIdx: i };
    if (nd === g_wire.node || wlan) return null;
    return nd.nb_eth === 1 ? { node: nd, ethIdx: 0 } : { full: nd };
  }
  const edge = edgeAt(x, y);
  return edge && joins(edge.lan) &&
         !(edge.name === g_wire.node.name && edge.num === g_wire.ethIdx) ?
         { lan: edge.lan } : null;
}

// A port as the command line names it: "pc1 eth0", "sat1 st1", "nat1".
function portItf(nd, i) {
  if (isWlan(nd, i)) return "wlan" + wlanIdx(nd, i);
  switch (nd.type) {
    case "cnt": case "kvm": return "eth" + i;
    case "a2b": return "AB"[i];
    case "sat": return i < SAT_MAX_GW ? "gw" + (i + 1)
                                      : "st" + (i - SAT_MAX_GW + 1);
    case "lte": return i < LTE_MAX_PDN ? (nd.nr ? "dn" : "pdn") + (i + 1)
                                       : "ue" + (i - LTE_MAX_PDN + 1);
  }
  return "";
}
function portName(nd, i) { return `${nd.name} ${portItf(nd, i)}`.trim(); }

// The name of the lan between two ports, as link_name() of the client.
function wireLan(a, b) {
  const name = `${a.node.name.slice(0, 29)}-${b.node.name.slice(0, 29)}`;
  let one = name, nb = 1;
  while (scene().lan.has(one) || scene().node.has(one)) one = `${name}-${++nb}`;
  return one;
}

// Plugged where it was let go. A port that has a cable leaves it for a lan;
// between two ports, the one that has none joins the lan of the other.
function wireMake(from, to) {
  const lanOf = p => (edgeOf(p.node, p.ethIdx) || {}).lan;
  const plug = (p, lan, said) => post("/ctl/add-edge",
    { name: p.node.name, num: p.ethIdx, lan }, null, said);
  const old = lanOf(from);
  if (to.lan) {
    if (old === to.lan) return;
    if (!old || isWlan(from.node, from.ethIdx)) { plug(from, to.lan); return; }
    unplug(edgeOf(from.node, from.ethIdx));
    const end = Date.now() + 2 * UNDO_WAIT_MS, wait = setInterval(() => {
      if (edgeOf(from.node, from.ethIdx) && Date.now() < end) return;
      clearInterval(wait);
      if (!edgeOf(from.node, from.ethIdx)) plug(from, to.lan);
    }, 100);
    return;
  }
  const other = lanOf(to);
  if (old && other) {
    if (old !== other)
      tipAt(ethPos(to.node, to.ethIdx), `${portName(to.node, to.ethIdx)} is on ` +
            `${other}, ${portName(from.node, from.ethIdx)} on ${old}: ` +
            "unplug one of the two first");
    return;
  }
  const said = `plug ${portName(from.node, from.ethIdx)} ` +
               portName(to.node, to.ethIdx);
  if (other) { plug(from, other, said); return; }
  if (old) { plug(to, old, said); return; }
  const lan = wireLan(from, to);
  g_saved_positions[lan] = { x: (from.node.x + to.node.x) / 2,
                             y: (from.node.y + to.node.y) / 2, free: true };
  plug(from, lan, "");
  plug(to, lan, said);
}

// The mouse moves with a port held: past its machine, a cable.
function wireMove(nd, ethIdx, x, y) {
  if (Math.hypot(x - nd.x, y - nd.y) < ringR(nd) + 3 * ethR(nd)) {
    g_wire = null;
    return false;
  }
  g_wire = { node: nd, ethIdx, x, y, to: null };
  g_wire.to = wireTarget(x, y);
  return true;
}

function wireFull(nd) {
  return `${nd.name} has no free port: go to one of its ports, its lan is joined`;
}

// Let go: true when it made a cable.
function wireDrop() {
  const w = g_wire;
  g_wire = null;
  if (!w || !w.to) return false;
  if (w.to.full) tipAt(w.to.full, wireFull(w.to.full));
  else wireMake(w, w.to);
  return true;
}

// A click with no menu and no drag: false when it was for nothing here.
function wireClick(x, y) {
  const eth = ethAt(x, y);
  if (g_selected_lan) {
    const lan = g_selected_lan, kind = lanKind(lan), other = lanAt(x, y);
    g_selected_lan = null;       // the cable is confirmed by the topology
    if (eth && (kind === "" || (kind === "air") === isWlan(eth.node, eth.ethIdx))) {
      const on = edgeOf(eth.node, eth.ethIdx);
      if (on && on.lan === lan) unplug(on);
      else post("/ctl/add-edge", { name: eth.node.name, num: eth.ethIdx, lan });
    } else if (other && other.name !== lan) g_selected_lan = other.name;
  } else if (walkPicks(x, y)) return true;
  else if (g_wire) {
    const same = eth && eth.node === g_wire.node, to = wireTarget(x, y);
    const from = g_wire;
    g_wire = same && eth.ethIdx !== from.ethIdx ? eth : null;
    if (to && to.full) tipAt(to.full, wireFull(to.full));
    else if (to && !same) wireMake(from, to);
  } else if (eth) g_wire = { node: eth.node, ethIdx: eth.ethIdx, x: null };
  else return false;
  draw();
  return true;
}

function wireSays() {
  if (g_selected_lan)
    return `now a port: its cable to ${g_selected_lan}, or off it`;
  if (!g_wire) return "";
  const from = portName(g_wire.node, g_wire.ethIdx), to = g_wire.to;
  if (to && to.full) return wireFull(to.full);
  if (to)
    return `${from}  to  ${to.lan || portName(to.node, to.ethIdx)}`;
  return isWlan(g_wire.node, g_wire.ethIdx) ? `${from}: to an air`
         : `${from}: to a port, a machine or a lan`;
}

function drawWire() {
  if (!g_wire) return;
  const z = Math.min(g_zoom, 1), a = ethPos(g_wire.node, g_wire.ethIdx);
  let to = g_wire.to && !g_wire.to.full && g_wire.to;
  const lan = to && to.lan && scene().lan.get(to.lan);
  if (to && to.lan && !lan) to = null;      // its lan went under the mouse
  disc(a.x, a.y, ethR(g_wire.node) + 5, null, g_look.act, 3);
  if (g_wire.x === null) return;
  const b = lan || (to && to.node ? ethPos(to.node, to.ethIdx) : g_wire);
  ctx.beginPath();
  ctx.moveTo(a.x, a.y);
  ctx.lineTo(b.x, b.y);
  ctx.strokeStyle = g_look.act;
  ctx.lineWidth = 3 / z;
  ctx.setLineDash(to ? [] : [7 / z, 5 / z]);
  ctx.stroke();
  ctx.setLineDash([]);
  if (to) disc(b.x, b.y, (lan ? lanR(lan) : ethR(to.node)) + 8, null,
               g_look.act, 3);
}

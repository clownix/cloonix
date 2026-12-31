// cr-tidy.js — the items placed so that the net is read at a glance: each at
// a distance of the others that is its number of cables, several beginnings
// tried, the one whose cables cross the least kept. When a page opens on a
// net, when a lab has just been made, or from the menu; an item locked into
// place is never moved, the others come around it.

"use strict";

const TIDY_MAX = 500;          // items, the lans of two ends and the ends of a
                               // lan of many not counted: past it the forces
                               // do it alone
const TIDY_HOP = 84;           // from a machine to its lan
const TIDY_WORK = 1e7, TIDY_MS = 300;   // the pairs weighed from one beginning,
                                        // no other beginning past it
// the machines around a lan of many: from how many, their step on the circle,
// the angle left to each of its other cables, the most on one circle
const FAN_LEAST = 3, FAN_STEP = 84, FAN_GAP = 0.45, FAN_ROW = 14;

// The parts of the net, those that cables join: the indexes of their items.
function tidyParts(near, but) {
  const seen = new Set(but), parts = [];
  near.forEach((_, start) => {
    if (seen.has(start)) return;
    const part = [start];
    seen.add(start);
    for (const i of part) near[i].forEach(j => {
      if (!seen.has(j)) { seen.add(j); part.push(j); } });
    parts.push(part);
  });
  return parts.sort((a, b) => b.length - a.length);
}

// The lans of many: hub -> { ends: those with no other cable nor a lock, rows,
// r: their circle }.
function tidyFans(part, near, items) {
  const fans = new Map();
  part.forEach(hub => {
    const ends = items[hub].type ? [] : [...near[hub]].filter(i =>
      near[i].size === 1 && !items[i]._locked);
    const free = 2 * (Math.PI - FAN_GAP * (near[hub].size - ends.length));
    if (ends.length < FAN_LEAST || free < Math.PI / 2) return;
    const rows = Math.ceil(ends.length / FAN_ROW);
    fans.set(hub, { ends, rows, r: Math.max(TIDY_HOP,
                    ends.length * FAN_STEP / rows / free) });
  });
  return fans;
}

// The ends of a lan on its circle, clear of its other cables. at: item ->
// its place; others: the angles of those cables.
function tidyFan(at, hub, fan, others) {
  const c = at.get(hub), nb = fan.ends.length, turn = 2 * Math.PI;
  others.sort((a, b) => a - b);
  const arcs = !others.length ? [[-Math.PI / 2 - Math.PI / nb, turn]] :
    others.map((a, k) => [a + FAN_GAP, (others[k + 1] ?? others[0] + turn) - a -
                                       2 * FAN_GAP]).filter(arc => arc[1] > 0);
  const free = arcs.reduce((sum, arc) => sum + arc[1], 0);
  fan.ends.forEach((i, k) => {
    let left = (k + 0.5) / nb * free, n = 0;
    while (n < arcs.length - 1 && left > arcs[n][1]) left -= arcs[n++][1];
    const a = arcs[n][0] + left, r = fan.r + k % fan.rows * TIDY_HOP;
    at.set(i, { x: c.x + r * Math.cos(a), y: c.y + r * Math.sin(a) });
  });
}

// How far the items are from one of them, along the cables: longer around one
// of many, for the others to have room. wide: of a lan of many.
function tidyFar(start, near, items, wide) {
  const far = new Map([[start, 0]]);
  const room = i => Math.max(TIDY_HOP,
                             wide.has(i) ? 0 : TIDY_HOP / 4.5 * near[i].size);
  for (const [i, is] of far) near[i].forEach(j => {
    if (far.has(j)) return;
    const a = room(i), b = room(j);
    far.set(j, is + Math.max(items[i].type && items[j].type ? a + b : a, b,
                             (wide.get(i) || 0) + (wide.get(j) || 0) + 52));
  });
  return far;
}

// A first drawing: along the two directions that these distances spread the
// most, those of the classical scaling, by the power iteration.
function tidySpread(far, any) {
  const axes = [], dot = (a, b) => a.reduce((sum, x, i) => sum + x * b[i], 0);
  for (let k = 0; k < 2; k++) {
    let v = far.map(any), size = 0;
    for (let turn = 0; turn < 50; turn++) {
      const w = far.map(row => {
        let sum = 0;
        for (let j = 0; j < row.length; j++) sum -= row[j] * row[j] * v[j];
        return sum;
      });
      const mean = w.reduce((sum, x) => sum + x, 0) / w.length;
      const on = k ? dot(w, axes[0]) : 0;
      w.forEach((x, i) => { w[i] = x - mean - (k ? on * axes[0][i] : 0); });
      size = Math.sqrt(dot(w, w)) || 1;
      v = w.map(x => x / size);
    }
    axes.push(v);
    axes[k].size = Math.sqrt(size / 2);
  }
  return far.map((_, i) => ({ x: axes[0][i] * axes[0].size + any(),
                              y: axes[1][i] * axes[1].size + any() }));
}

function tidyCrossings(p, cables) {
  const side = (a, b, c) => (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
  let nb = 0;
  cables.forEach(([a, b], k) => cables.slice(k + 1).forEach(([c, d]) => {
    if (a === c || a === d || b === c || b === d) return;
    if (side(p[a], p[b], p[c]) * side(p[a], p[b], p[d]) < 0 &&
        side(p[c], p[d], p[a]) * side(p[c], p[d], p[b]) < 0) nb++;
  }));
  return nb;
}

// None over another, its name and its ports between them.
function tidyApart(p, r, fixed) {
  for (let again = 0, moved = true; moved && again < 60; again++) {
    moved = false;
    for (let i = 0; i < p.length; i++) for (let j = i + 1; j < p.length; j++) {
      const least = r[i] + r[j] + 24;
      const dx = p[j].x - p[i].x || 0.1, dy = p[j].y - p[i].y;
      if (Math.abs(dx) > least || Math.abs(dy) > least) continue;
      const is = Math.sqrt(dx * dx + dy * dy), lack = (least - is) / 2;
      if (lack < 0.5) continue;
      moved = true;
      if (!fixed[i]) { p[i].x -= dx / is * lack; p[i].y -= dy / is * lack; }
      if (!fixed[j]) { p[j].x += dx / is * lack; p[j].y += dy / is * lack; }
    }
  }
}

// The places of one part, around 0 0 and longer than high, or around those of
// it that are locked: the lans of many first with no ends, then those around;
// null when it is too big.
function tidyPart(whole, near, items) {
  const fans = tidyFans(whole, near, items);
  const ends = new Set([...fans.values()].flatMap(fan => fan.ends));
  const part = whole.filter(i => !ends.has(i)), n = part.length;
  if (n > TIDY_MAX) return null;
  const wide = new Map([...fans].map(([hub, fan]) =>
    [hub, fan.r + (fan.rows - 1) * TIDY_HOP + CNT_R]));
  const far = part.map(i => {
    const all = tidyFar(i, near, items, wide);
    return part.map(j => all.get(j));
  });
  // one after the other: a straight line
  const fixed = part.map(i => items[i]._locked ? items[i] : null);
  const held = fixed.filter(Boolean);
  const end = part.findIndex(i => near[i].size === 1);
  if (!held.length && end >= 0 && part.every(i => near[i].size < 3))
    return far[end].map(x => ({ x, y: 0 }));
  const at = new Map(part.map((i, k) => [i, k]));
  const cables = part.flatMap((i, k) => [...near[i]].filter(j => at.has(j))
    .map(j => [k, at.get(j)]).filter(([a, b]) => a < b));
  let best = null, low = Infinity, seed = 1;
  const any = () => (seed = seed * 16807 % 2147483647) / 2147483647 - 0.5;
  // the first beginning is most often the good one: others are tried while
  // cables cross, at most ten and for a moment
  const begun = performance.now();
  const turns = Math.min(500, TIDY_WORK / (n * n));
  for (let again = 0; !again || again < 10 && low >= 1e9 &&
                      performance.now() - begun < TIDY_MS; again++) {
    const p = !again && !held.length ? tidySpread(far, any) : fixed.map(it =>
      it ? { x: it.x, y: it.y } :
           { x: (held[0] || { x: 0 }).x + any() * n * TIDY_HOP,
             y: (held[0] || { y: 0 }).y + any() * n * TIDY_HOP });
    let wrong = 1e12;
    for (let turn = 0, before = 0; turn < turns && Math.abs(before - wrong) >
                                   wrong * 1e-4; turn++) {
      before = wrong;
      wrong = 0;
      for (let i = 0; i < n; i++) {
        const row = far[i], me = p[i];
        let x = 0, y = 0, sum = 0;
        for (let j = 0; j < n; j++) {
          if (i === j) continue;
          const want = row[j], dx = me.x - p[j].x, dy = me.y - p[j].y;
          const is = Math.sqrt(dx * dx + dy * dy) || 1, w = 1 / (want * want);
          x += w * (p[j].x + dx * want / is);
          y += w * (p[j].y + dy * want / is);
          wrong += w * (is - want) * (is - want);
          sum += w;
        }
        if (sum && !fixed[i]) { me.x = x / sum; me.y = y / sum; }
      }
    }
    // its name too between a machine and the next
    tidyApart(p, part.map(i => wide.get(i) || (items[i].r || LAN_R) + 6), fixed);
    const score = tidyCrossings(p, cables) * 1e9 + wrong;
    if (score < low) { low = score; best = p; }
  }
  // turned to lie along x; the cables of a grid along x and y
  if (!held.length) {
    const mid = k => best.reduce((s, q) => s + q[k], 0) / n, mx = mid("x"), my = mid("y");
    let xx = 0, yy = 0, xy = 0, c4 = 0, s4 = 0;
    best.forEach(q => { q.x -= mx; q.y -= my;
                        xx += q.x * q.x; yy += q.y * q.y; xy += q.x * q.y; });
    cables.forEach(([a, b]) => {
      const way = 4 * Math.atan2(best[b].y - best[a].y, best[b].x - best[a].x);
      c4 += Math.cos(way);
      s4 += Math.sin(way);
    });
    const long = -Math.atan2(2 * xy, xx - yy) / 2, right = -Math.atan2(s4, c4) / 4;
    const turn = Math.sqrt(c4 * c4 + s4 * s4) < 0.8 * cables.length ? long :
                 right + Math.round((long - right) / (Math.PI / 2)) * Math.PI / 2;
    const c = Math.cos(turn), s = Math.sin(turn);
    best = best.map(q => ({ x: q.x * c - q.y * s, y: q.x * s + q.y * c }));
  }
  const out = new Map(best.map((q, k) => [part[k], q]));
  fans.forEach((fan, hub) => tidyFan(out, hub, fan, [...near[hub]]
    .filter(i => !ends.has(i)).map(i => Math.atan2(out.get(i).y - out.get(hub).y,
                                                   out.get(i).x - out.get(hub).x))));
  return whole.map(i => out.get(i));
}

// pc2 before pc10
const tidyNames = (a, b) => a.localeCompare(b, "en", { numeric: true });

// A lan of two ends goes in the middle of them, beside the others between the
// same two.
function tidyMiddles(mids, ends, p) {
  const pairs = {};
  mids.forEach(m => {
    const key = [...ends[m]].sort().join();
    (pairs[key] = pairs[key] || []).push(m);
  });
  Object.values(pairs).forEach(same => {
    const [a, b] = [...ends[same[0]]].map(i => p[i]);
    const dx = b.x - a.x, dy = b.y - a.y, is = Math.sqrt(dx * dx + dy * dy) || 1;
    same.forEach((m, k) => {
      const off = (k - (same.length - 1) / 2) * 3 * LAN_R / is;
      p[m] = { x: (a.x + b.x) / 2 - dy * off, y: (a.y + b.y) / 2 + dx * off };
    });
  });
}

// The place of each item, { x, y } in their order; null for a net that is too
// big, or all locked.
function tidyPlaces(items, edges, tall) {
  if (items.length < 2 || items.every(it => it._locked)) return null;
  const at = new Map(items.map((it, i) => [it.name, i]));
  const near = items.map(() => new Set()), ends = items.map(() => new Set());
  edges.forEach(e => {
    const a = at.get(e.name), b = at.get(e.lan);
    if (a === undefined || b === undefined) return;
    ends[a].add(b);
    ends[b].add(a);
  });
  // a lan of two ends is a cable between them
  const mids = items.map((it, i) => i).filter(i => !items[i].type &&
                                       !items[i]._locked && ends[i].size === 2);
  const isMid = new Set(mids);
  ends.forEach((all, i) => {
    if (isMid.has(i)) [...all].forEach((a, k, two) => near[a].add(two[1 - k]));
    else all.forEach(j => { if (!isMid.has(j)) near[i].add(j); });
  });
  // the parts side by side by their first name, past those with something locked
  const out = [], held = [];
  let x = 0, gap = 0;
  const first = part => part.map(i => items[i].name).sort(tidyNames)[0];
  for (const part of tidyParts(near, isMid).sort((a, b) => tidyNames(first(a), first(b)))) {
    const p = tidyPart(part, near, items);
    if (!p) return null;
    if (part.some(i => items[i]._locked)) {
      part.forEach((i, k) => { held.push(out[i] = p[k]); });
      continue;
    }
    // the first of its ends by name at the left: pc1, then srv
    const ends = part.map((i, k) => ({ name: items[i].name, x: p[k].x,
                                       end: near[i].size < 2 }))
                     .filter(q => q.end).sort((a, b) => tidyNames(a.name, b.name));
    if (ends.length && ends[0].x > ends[ends.length - 1].x)
      p.forEach(q => { q.x = -q.x; });
    const x0 = Math.min(...p.map(q => q.x)), x1 = Math.max(...p.map(q => q.x));
    part.forEach((i, k) => { out[i] = { x: p[k].x - x0 + x, y: p[k].y }; });
    // the addresses of cabled machines have room between two parts
    gap = (part.length > 1 ? 3 : 2) * TIDY_HOP;
    x += x1 - x0 + gap;
  }
  x -= gap;
  const right = Math.max(...held.map(q => q.x)) + 2 * TIDY_HOP;
  const level = held.reduce((sum, q) => sum + q.y, 0) / held.length;
  const p = tidyOrder(items, near, out.map(q => held.includes(q) ? q
    : held.length ? { x: q.x + right, y: q.y + level }
    : tall ? { x: -q.y, y: q.x - x / 2 } : { x: q.x - x / 2, y: q.y }));
  tidyMiddles(mids, ends, p);
  tidyApart(p, items.map(it => (it.r || LAN_R) - 6), items.map((it, i) => !isMid.has(i)));
  return p;
}

// The machines of one lan alone are around it in the order of their names,
// pc1 pc2 pc3, the first the highest: they exchange their places.
function tidyOrder(items, near, p) {
  near.forEach((ends, hub) => {
    const only = [...ends].filter(i => near[i].size === 1 && items[i].type &&
                                       !items[i]._locked);
    if (only.length < 2) return;
    const others = [...ends].filter(i => near[i].size > 1);
    const way = i => Math.atan2(p[i].y - p[hub].y, p[i].x - p[hub].x);
    const base = others.length ? way(others[0]) : -Math.PI / 2;
    const turn = i => (way(i) - base + 4 * Math.PI) % (2 * Math.PI);
    const spots = [...only].sort((a, b) => turn(a) - turn(b)).map(i => p[i]);
    if (spots[0].y > spots[spots.length - 1].y) spots.reverse();
    only.sort((a, b) => tidyNames(items[a].name, items[b].name))
        .forEach((i, k) => { p[i] = spots[k]; });
  });
  return p;
}

// The net placed again, at once or gliding there; false when it cannot be.
let g_tidy = null;             // the frame of the glide
function tidy(at_once) {
  const items = g_nodes.concat(g_lans), v = freeView(1, 1);
  const to = tidyPlaces(items, g_edges, v.h > 1.2 * v.w);
  if (!to) return false;
  const from = items.map(it => ({ x: it.x, y: it.y }));
  // around the place it had: it does not leave the view, then come back
  if (!items.some(it => it._locked)) for (const k of ["x", "y"]) {
    const off = from.reduce((sum, p, i) => sum + p[k] - to[i][k], 0) / items.length;
    to.forEach(p => { p[k] += off; });
  }
  const last = from.slice();     // where the glide put each
  let part = at_once ? 1 : 0;
  cancelAnimationFrame(g_tidy);
  stopLayout();
  const glide = () => {
    part = Math.min(1, part + 1 / 24);
    const e = part * part * (3 - 2 * part);
    items.forEach((it, i) => {
      // dragged or placed meanwhile: it stays there
      if (it.x !== last[i].x || it.y !== last[i].y) return;
      last[i] = { x: from[i].x + (to[i].x - from[i].x) * e,
                  y: from[i].y + (to[i].y - from[i].y) * e };
      Object.assign(it, last[i]);
    });
    draw();
    if (part < 1) { g_tidy = requestAnimationFrame(glide); return; }
    g_has_fitted = false;
    g_tidied = true;
    forceLayout(g_nodes, g_lans, g_edges);
  };
  glide();
  return true;
}

// An item is dragged in a net that is tidied: its lans of two ends stay in the
// middle of them; let go, those under it give way, the others do not move.
function tidyLinks(it) {
  g_edges.filter(e => e.name === it.name).forEach(e => {
    const lan = scene().lan.get(e.lan), ends = scene().ends.get(e.lan) || [];
    const [a, b] = ends.map(one => scene().node.get(one.name));
    if (ends.length !== 2 || !lan || lan._locked || !a || !b) return;
    lan.x = (a.x + b.x) / 2;
    lan.y = (a.y + b.y) / 2;
  });
}
function tidyRoom(it) {
  const items = g_nodes.concat(g_lans);
  tidyApart(items, items.map(one => (one.r || LAN_R) - 4),
            items.map(one => one === it || one._locked));
}

// A net that was empty and grows by the lines of cloonix, no place given, is
// tidied when it is quiet: until this page changes it, or an item is placed.
const TIDY_QUIET_MS = 500;
let g_grows = false;
let g_tidy_timer = null;
function tidyGrown(more) {
  if (!g_nodes.length) g_grows = true;
  if (g_demo_view || g_nodes.concat(g_lans).some(it => it._locked)) g_grows = false;
  if (!more || !g_grows) return;
  clearTimeout(g_tidy_timer);
  g_tidy_timer = setTimeout(() => {
    const busy = !!(dragging || g_wire);      // the mouse holds something: later
    tidyGrown(busy);
    if (g_grows && !busy) tidy(false);
  }, TIDY_QUIET_MS);
}

function tidyAsked() {
  if (!tidy(false))
    teachSay("nothing is moved: all is locked into place, or there are more " +
             `than ${TIDY_MAX} items with two cables or more`);
}

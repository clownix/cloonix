// cr-tune.js — the forces that place the items, a slider each.
// Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later

"use strict";

const TUNE_DEFAULTS = Object.assign({}, g_tune);     // for Reset

// key of g_tune, name, min, max, step, what it does; log: a wide range
const TUNES = [
  ["REPEL", "Repulsion", 50000, 5000000, 10000,
   "How hard the items push each other apart. Higher: a wider drawing.", true],
  ["SPRING", "Link attraction", 0.05, 3, 0.05,
   "How strongly a cable pulls its two ends together. Higher: shorter cables."],
  ["SPRING_MUL_MAX", "Long-link pull", 1, 30, 1,
   "Extra pull of a cable that is too long. Higher: fewer crossings."],
  ["DAMP", "Damping", 0.7, 0.95, 0.01,
   "The speed kept at each step. Higher: faster; over 0.90 it swings."],
  ["VEL_CAP_F", "Max speed", 0.2, 2, 0.05,
   "The most an item moves in a step, in radiuses of a machine."],
  ["L0_F", "Link length", 0.6, 3, 0.05,
   "The length a cable takes by itself, in radiuses of a machine."],
  ["SETTLE_KE", "Settle threshold", 0.001, 0.1, 0.001,
   "How still it must be before it stops. Higher: sooner, rougher.", true],
];

// A slider and what it says: moved(value) gives it; show() sets both with no
// word to moved().
function slider(min, max, step, moved) {
  const bar = el("input"), said = el("span", "color:var(--accent);");
  Object.assign(bar, { type: "range", min, max, step, value: 0 });
  bar.addEventListener("input", () => { said.textContent = moved(+bar.value); });
  return { bar, said, show: (at, text) => { bar.value = at; said.textContent = text; } };
}

function tuneOpen() {
  const wake = () => { g_tidied = false; reviveLayout(120); };
  const said = v => v >= 1e5 ? (v / 1e6).toFixed(2) + "M" : String(+v.toFixed(3));
  const body = el("div", "padding:10px 12px;"), foot = el("div", ".foot");
  const shows = TUNES.map(([key, label, min, max, step, help, log]) => {
    // the slider goes from 0 to 1000, along the logarithms or not
    const on = log ? Math.log : v => v, lo = on(min), wide = on(max) - lo;
    const one = slider(0, 1000, 1, at => {
      const v = lo + at / 1000 * wide;
      g_tune[key] = log ? Math.exp(v) : Math.round(v / step) * step;
      wake();
      return said(g_tune[key]);
    });
    const row = el("div", ".slider"), top = el("div", ".row");
    top.append(el("b", "flex:1;font-weight:500;", label), one.said);
    row.append(top, one.bar, el("small", "", help));
    body.appendChild(row);
    return () => one.show((on(g_tune[key]) - lo) / wide * 1000, said(g_tune[key]));
  });
  shows.forEach(show => show());
  foot.append(pageButton("Reset", "", () => {
    Object.assign(g_tune, TUNE_DEFAULTS);
    shows.forEach(show => show());
    wake();
  }), pageButton("Run again", "", wake));
  const win = itemWindow("How the drawing places itself", 300);
  win.append(body, foot);
  return win;
}

windowButton("tune-btn", "Tune", "how the drawing places itself", tuneOpen);

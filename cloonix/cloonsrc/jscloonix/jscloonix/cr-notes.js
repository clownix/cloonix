// cr-notes.js — item notes on the canvas (cnf <n> note=), and the items of
// the Comments step under the mouse outlined.

"use strict";

const NOTE_MAX_BYTES = 100;    // MAX_NOTE_LEN-1 of the switch, in utf-8 bytes
const NOTE_LINE = 28;          // columns per line of a note under an item
// the letters and the pictures two columns wide
const NOTE_WIDE = /[\u1100-\u11ff\u2e80-\ua4cf\uac00-\ud7ff\uf900-\ufaff\uff00-\uff60\u{1f000}-\u{3ffff}]/u;

let g_notes = Object.create(null);   // name -> text, from "itemnote"
let g_note_cut = {};           // text -> its lines
let g_highlight = null;        // Set of names outlined, or null
let g_highlight_timer = null;

function applyItemNote(name, txt) {
  if (txt) g_notes[name] = txt; else delete g_notes[name];
  draw();
}

// The whole note of an item, cut in lines at the spaces, in a word too long.
function noteLines(name) {
  const t = g_notes[name];
  if (!t) return [];
  if (g_note_cut[t]) return g_note_cut[t];
  const lines = [""];
  const wide = s => [...s].reduce((n, c) => n + (NOTE_WIDE.test(c) ? 2 : 1), 0);
  const last = more => wide(lines[lines.length - 1] + more) <= NOTE_LINE;
  t.split(" ").forEach((w, k) => {
    if (k && last(" " + w)) w = " " + w;
    else if (lines[lines.length - 1]) lines.push("");
    for (const c of w) {
      if (!last(c)) lines.push("");
      lines[lines.length - 1] += c;
    }
  });
  return g_note_cut[t] = lines;
}

// A pulsing ring around an outlined item.
function drawItemRing(name, x, y, r) {
  if (!g_look.live || !g_highlight || !g_highlight.has(name)) return;
  const k = 0.5 + 0.5 * Math.sin(Date.now() / 160);
  disc(x, y, r + 4 + 4 * k, null, g_look.warn, 3 / (g_zoom || 1));
}

// names: the words of the commands of a step; only the items drawn count.
function canvasHighlight(names) {
  const live = new Set();
  if (names) names.forEach(n => {
    if (g_nodes.some(x => x.name === n) || g_lans.some(x => x.name === n))
      live.add(n);
  });
  g_highlight = live.size ? live : null;
  if (g_highlight && !g_highlight_timer)
    g_highlight_timer = setInterval(draw, 50);
  if (!g_highlight && g_highlight_timer) {
    clearInterval(g_highlight_timer);
    g_highlight_timer = null;
  }
  draw();
}

// The words of a cloonix line that can name an item: before any quote, so
// the command an ssh carries is not read as names.
function cmdNames(line) {
  const head = line.split(/["']/)[0];
  return head.trim().split(/\s+/).filter(w => /^[A-Za-z0-9_][A-Za-z0-9_.-]*$/.test(w));
}

// Right-click, Note…: the server checks it again and tells every browser.
function noteEdit(name) {
  askLine(`Note under ${name}, empty for none`, g_notes[name] || "", txt => {
    const n = new TextEncoder().encode(txt).length;
    if (n > NOTE_MAX_BYTES)
      return `${NOTE_MAX_BYTES} bytes at most, this one has ${n}`;
    if (txt !== (g_notes[name] || "")) post("/ctl/note", { name, txt });
  });
}

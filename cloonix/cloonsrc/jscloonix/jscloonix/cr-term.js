// cr-term.js — what the terminals of the canvas and the page of one share.

"use strict";

const TERM_OPTS = {
  cursorBlink:true, fontSize:13,
  fontFamily:"'SF Mono','Fira Code','Cascadia Code',monospace",
  theme:{
    background:'#0d1117', foreground:'#e6edf3', cursor:'#58a6ff',
    selectionBackground:'#2f6feb',
    selectionForeground:'#ffffff',
    selectionInactiveBackground:'#26456e',
    black:'#21262d', red:'#ff7b72', green:'#3fb950', yellow:'#d29922',
    blue:'#388bfd', magenta:'#bc8cff', cyan:'#39c5cf', white:'#b1bac4',
    brightBlack:'#484f58', brightRed:'#ffa198', brightGreen:'#56d364',
    brightYellow:'#e3b341', brightBlue:'#79c0ff', brightMagenta:'#d2a8ff',
    brightCyan:'#56d4dd', brightWhite:'#f0f6fc',
  },
  scrollback:5000,
};

// A refusal a retry cannot change, its reason in the terminal: no guest of
// that name or none with a cloonix agent, no exec server in the guest, a
// console the server refused. An agent not answering yet is retried.
const REFUSALS = ["KO_name_not_found", "NO_CXP_SERVER", "\x1b[31mcloonix: "];

// The server is told what a terminal has shown, and is never far ahead of it.
const TERM_TOLD = 100000, REFUSED_WITHIN = 4000;
function termShown(ws, nb) {
  ws.shown = (ws.shown || 0) + nb;
  if (ws.shown < TERM_TOLD || ws.readyState !== WebSocket.OPEN) return;
  ws.send(JSON.stringify({ ack: ws.shown }));
  ws.got -= ws.shown;
  ws.shown = 0;
}

// What a shell says, written; true when it is a refusal, which comes first. A
// page out of sight, its timers slowed, has shown it at once: no program of a
// guest waits for it.
function termWrite(term, data, ws) {
  const nb = data.byteLength, away = term.element.ownerDocument.hidden;
  ws.said = (ws.said || 0) + nb;
  ws.got = (ws.got || 0) + nb;
  try { term.write(new Uint8Array(data), () => away || termShown(ws, nb)); }
  catch (e) { console.warn(`${nb} bytes of a terminal not shown: ${e.message}`); }
  if (away) termShown(ws, nb);
  if (ws.said > REFUSED_WITHIN) return false;
  const text = new TextDecoder().decode(data);
  return REFUSALS.some(r => text.includes(r));
}

// Ended after the frame its view may have asked for in win, the window it was
// made in, and without the one asked since: it would find nothing to draw, an
// error of the console.
function termEnd(term, win) {
  const end = () => {
    try { win.cancelAnimationFrame(term._core.viewport._refreshAnimationFrame); }
    catch (e) {}
    try { term.dispose(); } catch (e) {}
  };
  if (win.closed) end(); else win.requestAnimationFrame(end);
}

// What the page says in a terminal: a fault in red, or that it connects, taken
// off once it has.
function termSay(term, text) { term.write(`\r\n\x1b[31m${text}\x1b[0m\r\n`); }
const TERM_WAITS = "\x1b[33mconnecting…\x1b[0m", TERM_READY = "\r\x1b[K";

// cr-teach.js — a gesture of the canvas as the line of cloonix that does the
// same: shown as it is done, kept in a history to copy or to save as a
// script; and what was deleted or unplugged brought back, from the net kept
// as a text (dump lab) before the gesture, applied again.

"use strict";

const TEACH_MAX = 500, SAID_MS = 6000;
const UNDO_MAX = 20, UNDO_WAIT_MS = 8000;

let g_lines = [];                // { text, off: refused }
let g_undo = [];                 // { what, lab, places, tidied }
let g_undo_lost = false;         // the net before the last one was not got
let g_leaving = new Set();       // the items asked to go, not gone yet

// The words after "cloonix cli <net>" of a request of the page, "" for one
// that is no line; quoted when the shell would cut it.
const quoted = t => /^[\w./:=,@%+-]+$/.test(t) ? t
                    : `'${t.replace(/'/g, "'\\''")}'`;
const setting = (b, ...keys) => keys.filter(k => b[k]).map(k =>
  `${k}=${quoted(String(b[k]))}`).join(" ");
const portWords = b => {
  const nd = scene().node.get(b.name) || scene().lan.get(b.name);
  return nd && nd.type ? portName(nd, b.num) : b.name;
};
const LINES = {
  "/ctl/add-vm": b => `add kvm ${b.name} ram=${b.mem} cpu=${b.cpu} ` +
    `eth=${b.nb_eth} ${b.nb_vwif ? `wlan=${b.nb_vwif} ` : ""}${b.image}`,
  "/ctl/add-cnt": b => `add cnt ${b.name} eth=${b.nb_eth} ` +
    `${b.nb_vwif ? `wlan=${b.nb_vwif} ` : ""}` +
    `${b.persistent ? "--persistent " : ""}` +
    `${setting(b, "startup_env", "vmount")} ${b.image}`,
  "/ctl/add-tap": b => `add tap ${b.name}`,
  "/ctl/add-nat": b => `add nat ${b.name}`,
  "/ctl/add-a2b": b => `add a2b ${b.name}`,
  "/ctl/add-bt": b => `add bt ${b.name}`,
  "/ctl/add-phy": b => `add phy ${b.name}` +
    (b.type === "macvlan" ? " --macvlan" : ""),
  "/ctl/add-c2c": b => `add c2c ${b.name} ${b.dest}`,
  "/ctl/add-sat": b => `add sat ${b.name} gateways=${b.gateways} ` +
    `terminals=${b.terminals}`,
  "/ctl/add-lte": b => `add lte ${b.name} ` +
    setting(b, "enbs", "pdns", "ues", "gnbs"),
  "/ctl/add-nr": b => `add nr ${b.name} gnbs=${b.enbs} dns=${b.pdns} ` +
    `ues=${b.ues}`,
  "/ctl/add-edge": b => `plug ${portWords(b)} ${b.lan}`,
  "/ctl/del-edge": b => `unplug ${portWords(b)}`,
  "/ctl/del-node": b => `del ${b.name}`,
  "/ctl/rma": () => "del all",
  "/ctl/snf": b => `cnf ${b.num === SAT_SKY_NUM ? b.name : portWords(b)} ` +
    `sniff=${b.on ? "on" : "off"}`,
  "/ctl/link": b => `cnf ${portWords(b)} link=${b.up ? "up" : "down"}`,
  "/ctl/cnf-a2b": b => `cnf ${b.name} ${b.dir ? "B2A" : "A2B"} ` +
    `${b.cmd}=${b.val}`,
  "/ctl/cnf-a2b-profile": b => `cnf ${b.name} ${b.dir ? "B2A" : "A2B"} ` +
    `profile=${b.off ? "off" : quoted(b.file)}`,
  "/ctl/cnf-sat": b => `cnf ${b.name} ${b.cmd}`,
  "/ctl/cnf-lte": b => `cnf ${b.name} ${b.cmd}`,
  "/ctl/cnf-map": b => isAir(b.name) ? `cnf ${b.name} ${b.cmd}`
    : `cnf ${b.name === "-" ? "" : b.name + " "}map ${b.cmd}`,
  "/ctl/cnf-setting": b => `cnf ${b.name} ${b.cmd}`,
  "/ctl/note": b => `cnf ${b.name} note=${quoted(b.txt)}`,
  "/ctl/position": b => `cnf ${b.name} x=${b.x} y=${b.y}`,
  "/ctl/save-vm": b => `save ${b.name} ${quoted(b.path)}`,
  "/ctl/reboot-vm": b => `ssh ${b.name} reboot`,
};

// What is asked again of the same thing, a slider that moves, an item that
// is dragged, is one line, the last.
const stem = t => t.replace(/=[^ ]*/g, "=");
function teach(url, body, said) {
  const how = said === undefined ? LINES[url] : () => said;
  if (!how || said === "" || /^show\b/.test(body.cmd || "")) return;
  const text = `cloonix cli ${g_net} ${how(body)}`.replace(/  +/g, " ");
  const last = g_lines[g_lines.length - 1];
  if (last && / cnf /.test(text) && stem(last.text) === stem(text))
    g_lines.pop();
  teachKeep(text);
  // the places are kept, and not told
  if (url === "/ctl/position") return;
  if (url === "/ctl/add-edge") teachSay(text, "Give addresses", () => addressGive());
  else if (!/del-|rma$/.test(url)) teachSay(text);
  else if (g_undo_lost) teachSay(text + "   (the net was not kept: no undo)");
  else teachSay(text, "Undo", undoLast);
}
function teachKeep(text) {
  g_lines.push({ text, off: false });
  if (g_lines.length > TEACH_MAX) g_lines.shift();
  if (g_lines_win) linesShow();
}

// the server refused: the last line about an item that its reason names
function teachRefused(why) {
  const named = new Set(why.split(/[^\w.-]+/));
  const one = g_lines.slice(-5).reverse().find(l => {
    const words = l.text.split(" ");
    return named.has(words[words[3] === "add" ? 5 : 4]);
  });
  if (one) one.off = true;
  if (g_lines_win) linesShow();
}

// The line at the foot of the canvas, for a moment; button: one beside it.
let g_said = null, g_said_timer = null;
function teachSay(text, button, click) {
  if (!g_said) {
    g_said = el("div");
    g_said.id = "said";
    canvas.parentElement.appendChild(g_said);
  }
  const line = el("code", "", text);
  line.title = "what this gesture is on the command line: click for all of them";
  line.addEventListener("click", linesOpen);
  g_said.replaceChildren(line);
  if (button) g_said.appendChild(pageButton(button, "", click));
  clearTimeout(g_said_timer);
  g_said_timer = setTimeout(teachHush, SAID_MS * (button ? 2 : 1));
}
function teachHush() {
  if (g_said) g_said.remove();
  g_said = null;
}

// The window of the history.
let g_lines_win = null;
function linesText() {
  return g_lines.filter(l => !l.off).map(l => l.text + "\n").join("");
}
function linesOpen() {
  if (g_lines_win) { g_lines_win.close(); return; }
  g_lines_win = itemWindow("What was done here, on the command line", 620,
                           () => { g_lines_win = null; });
  g_lines_win.list = el("div", ".lines");
  g_lines_win.undo = pageButton("Undo", "", undoLast);
  const foot = el("div", ".row");
  foot.style.padding = "10px";
  foot.append(
    pageButton("Copy", "main", () => copyText(linesText(), g_lines_win.list)),
    pageButton("Save as a script", "", () => saveFile(`${g_net}.sh`, new Blob(
      [`# what was done on the canvas of ${g_net}, played again by\n` +
       `#   sh ${g_net}.sh     or, faster,     cloonix - < ${g_net}.sh\n` +
       linesText()]))),
    g_lines_win.undo);
  g_lines_win.append(g_lines_win.list, foot);
  linesShow();
}
function linesShow() {
  const list = g_lines_win.list;
  list.replaceChildren(...g_lines.map(l => {
    const row = el("div", l.off ? ".off" : "", l.text);
    row.title = l.off ? "refused by the server" : "click to copy";
    row.addEventListener("click", () => copyText(l.text, row));
    return row;
  }));
  if (!g_lines.length)
    list.append(el("div", "", "Nothing yet: add, plug, set or delete with the " +
                   "mouse, the line that does the same comes here."));
  list.scrollTop = list.scrollHeight;
  const last = g_undo[g_undo.length - 1];
  g_lines_win.undo.disabled = !last;
  g_lines_win.undo.textContent = last ? `Undo ${last.what}` : "Undo";
}

// A gesture that takes away: the net is kept as a text first, go() then does
// it, with no undo when the text does not come.
function teachUndo(what, names, go) {
  const places = {};
  g_nodes.concat(g_lans).forEach(it => {
    places[it.name] = { x: it.x, y: it.y, free: !it._locked }; });
  const tidied = g_tidied;
  names.forEach(n => g_leaving.add(n));
  draw();
  let over = false;
  const then = lab => {
    if (over) return;
    over = true;
    // they leave it with the topology, or stay: the server refused
    setTimeout(() => {
      names.forEach(n => g_leaving.delete(n));
      draw();
    }, UNDO_WAIT_MS);
    g_undo_lost = !lab || lab.length > LAB_MAX;
    if (!g_undo_lost) g_undo.push({ what, lab, places, tidied });
    if (g_undo.length > UNDO_MAX) g_undo.shift();
    go();
  };
  setTimeout(then, UNDO_WAIT_MS, null);
  labDump(() => {}, then);
}

function undoLast() {
  const last = g_undo.pop();
  if (!last) return;
  const names = new Set(g_nodes.concat(g_lans).map(it => it.name));
  Object.keys(last.places).forEach(n => {
    if (!names.has(n)) g_saved_positions[n] = last.places[n]; });
  g_grows = false;
  g_tidied = last.tidied;
  teachSay(`undo of ${last.what}…`);
  const why = [];
  labRun("apply", labBase64(last.lab), line => {
    if (/^cloonix cli /.test(line)) teachKeep(line);
    else if (!/^(#|>>>|cd )/.test(line)) why.push(line);
  }, ok => {
    if (ok) teachSay(`${last.what}: undone, what was typed in a machine is not back`);
    else g_undo.push(last);
    if (!ok) sayNo(`the undo of ${last.what} did not end:\n${why.slice(-6).join("\n")}`);
  });
  if (g_lines_win) linesShow();
}

// Ctrl-Z, and Delete for the item under the mouse, but where one types. A
// terminal gives up Ctrl-Z while the button Undo is there, when the last
// press was not in a panel.
let g_press_in = null;
document.addEventListener("mousedown", e => {
  g_press_in = e.target.closest && e.target.closest(".panel"); }, true);
document.addEventListener("keydown", e => {
  const undo = e.key.toLowerCase() === "z" && (e.ctrlKey || e.metaKey) && !e.shiftKey;
  if (!undo && !(e.key === "Delete" && g_hover)) return;
  if (e.target.closest("input,textarea,.xterm,.veil,[contenteditable]") &&
      !(undo && !g_press_in && g_said && /Undo$/.test(g_said.textContent) &&
        e.target.closest(".xterm"))) return;
  e.preventDefault();
  e.stopPropagation();
  if (!undo) itemDelete(g_hover);
  else if (g_undo.length) undoLast();
  else teachSay("nothing to undo: Ctrl-Z brings back what was deleted or unplugged");
}, true);

headerButton("history-btn", "History", "what was done here, on the command line",
             linesOpen);
headerButton("look-btn", "", "a light ground or a dark one", () => {
  lookSet(g_look.name === "dark" ? "light" : "dark");
  kept(LOOK_KEPT, g_look.name);
});
lookSet(g_look.name);          // the word of the button

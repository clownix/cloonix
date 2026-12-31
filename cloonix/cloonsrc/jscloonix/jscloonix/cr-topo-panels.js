// cr-topo-panels.js — click/dblclick handling and the floating panel manager
// (SSH, console, VNC and webshark panels, raise/lower, tab transfer).

// what a double click says of an item, by it for four seconds
function tipAt(p, text) {
  const sc = worldToScreen(p.x, p.y);
  const tip = el("div", ".tip", text), at = canvas.getBoundingClientRect();
  tip.style.left = at.left + sc.x + 12 + "px";
  tip.style.top = at.top + sc.y + 12 + "px";
  document.body.appendChild(tip);
  setTimeout(()=>tip.remove(), 4000);
}

// A double click: on an air, a port, a sat, an lte or a bt its packets, a
// wlan those of its air; on a lan it is selected, on a machine its shell.
function handleDblClick(mx, my) {
  g_wire = null;
  const lan = lanAt(mx, my), port = !lan && ethAt(mx, my);
  if (lan && isAir(lan.name)) openCapture(lan.name, null);
  else if (lan) {
    g_selected_lan = (g_selected_lan === lan.name) ? null : lan.name;
    draw();
  } else if (port) {
    const { node, ethIdx } = port, air = airOf(node, ethIdx);
    if (!isWlan(node, ethIdx)) openCapture(node.name, ethIdx);
    else if (air) openCapture(air, null);
    else tipAt(ethPos(node, ethIdx), `${portName(node, ethIdx)} is on no air`);
  } else {
    const nd = nodeAt(mx, my);
    if (nd && ["sat", "lte", "bt"].includes(nd.type))
      openCapture(nd.name, SAT_SKY_NUM);
    else if (nd && g_net && (nd.type === "kvm" || nd.type === "cnt"))
      openSshPanel(nd.name, g_net, nd, "ssh");
  }
}

let g_ssh_panels = {};       // panelKey → { panel, term, ws, fitAddon, anchorNode }
let g_demo_panels = {};      // panelKey → { panel, close, transferred, popup } — script player panels
let g_ssh_seq = 1;           // monotonic id for unlimited ssh panels

const CANVAS_Z = 400;
const PANEL_Z_BG = 100;      // baseline z-index for backgrounded panels
let g_panel_z = CANVAS_Z;    // monotonic z-index for panels raised to front

function raisePanel(panel) {
  g_panel_z += 1;
  if (g_panel_z > 900) g_panel_z = CANVAS_Z + 1;
  panel.style.zIndex = g_panel_z;
}

// Keyboard to an xterm: its window needs the focus first (an iframe panel
// keeps it, xterm prevents the click default).
function focusTerm(term) {
  const doc = (term.element && term.element.ownerDocument) || document;
  try {
    const a = doc.activeElement;
    if (a && a.tagName === "IFRAME") a.blur();
  } catch(_){}
  try { doc.defaultView.focus(); } catch(_){}
  try { term.focus(); } catch(_){}
}

// The keyboard stays with the panel clicked last: a focus fallen on nothing,
// or taken by an iframe nobody clicked (a vnc reconnecting), goes back to it.
let g_kbd_panel = null;  // { panel, focus }

function kbdKept(a) {
  if (!a || a === document.body) return false;
  if (a.tagName === "IFRAME")
    return !a._kbdHooked || (g_kbd_panel && g_kbd_panel.panel.contains(a));
  return a.matches("input,textarea,select,[contenteditable],.veil,.veil *,.menu *");
}

function kbdCheck() {
  setTimeout(() => {
    const k = g_kbd_panel;
    if (!k || !k.panel.isConnected || k.panel.ownerDocument !== document) return;
    if (!document.hasFocus() || kbdKept(document.activeElement)) return;
    k.focus();
  }, 0);
}
document.addEventListener("focusout", kbdCheck, true);
window.addEventListener("focus", kbdCheck);

// the ssh and the consoles, the desktops, the websharks, the demos, the plots
function panelRegistries() {
  return [g_ssh_panels, g_vnc_panels, g_webshark_panels, g_demo_panels,
          g_traffic_panels];
}
function allPanels() {
  return panelRegistries().flatMap(reg => Object.values(reg));
}

function lowerAllPanels() {
  allPanels().forEach(p => { if (p.panel) p.panel.style.zIndex = PANEL_Z_BG; });
  g_panel_z = CANVAS_Z;   // next raise goes just above the canvas
}

// the lans too: that of a wifi anchors the capture of its air
function reapDeadPanels() {
  const live = new Set(g_nodes.concat(g_lans).map(it => it.name));
  allPanels().forEach(p => {
    if (p.vmKey && !live.has(p.vmKey)) {
      try { p.close(); } catch(e){ console.error("panel not closed:", p.vmKey, e); }
    }
  });
  if (g_walk && !live.has(g_walk.from)) walkClose();
}

function panels_close_all() {
  panelRegistries().forEach(reg => Object.keys(reg).forEach(k => {
    try { reg[k].close(); } catch(e) { console.error("panel not closed:", k, e); }
    delete reg[k];
  }));
}

// The panel raised the most of those whose box, given by its part, holds the
// point of the screen, or null.
function topPanelAt(clientX, clientY, part) {
  let best = null, bestZ = -1;
  allPanels().forEach(p => {
    const el = (p.panel && !p.transferred) ? part(p.panel) : null;
    if (!el) return;
    const rc = el.getBoundingClientRect();
    if (clientX >= rc.left && clientX <= rc.right &&
        clientY >= rc.top  && clientY <= rc.bottom) {
      const z = parseInt(p.panel.style.zIndex || PANEL_Z_BG, 10);
      if (z >= bestZ) { bestZ = z; best = p.panel; }
    }
  });
  return best;
}
function panelAtScreen(clientX, clientY) {
  return topPanelAt(clientX, clientY, panel => panel);
}
// makePanelShell appends the bar first
function panelBarAtScreen(clientX, clientY) {
  return topPanelAt(clientX, clientY, panel => panel.firstElementChild);
}

// Panel border under the canvas at this point if nothing covers it:
// { panel, dir } or null (elementsFromPoint, paint order).
function panelBorderAtScreen(clientX, clientY) {
  const r = canvas.getBoundingClientRect();
  const w = screenToWorld(clientX - r.left, clientY - r.top);
  if (nodeAt(w.x, w.y) || lanAt(w.x, w.y) || ethAt(w.x, w.y)) return null;
  const els = document.elementsFromPoint(clientX, clientY);
  const k = els.indexOf(canvas);
  const el = (k >= 0) ? els[k + 1] : null;
  if (!el || !el.dataset || !el.dataset.rdir) return null;
  return { panel: el.parentElement, dir: el.dataset.rdir };
}

let g_webshark_panels = {};  // "name_num" → { panel, anchorNode }

function updatePanelPositions() {
  // Reposition panels anchored to their node — but skip if manually dragged
  // (pinned)
  const wrap = canvas.parentElement;
  if (!wrap) return;
  const wRect = wrap.getBoundingClientRect();

  // Base sizes at zoom=1
  const SSH_BASE_W = 540, SSH_BASE_H = 280;
  const WS_BASE_W  = 720, WS_BASE_H  = 420;

  // Build a per-anchor-node stagger index so multiple panels anchored to the
  // same node cascade instead of stacking exactly on top of each other.
  const stagger = {};
  function staggerIndex(nd) {
    if (!nd) return 0;
    const k = nd.name || "?";
    const i = stagger[k] || 0;
    stagger[k] = i + 1;
    return i;
  }

  // least: of its base size, however far the net is seen from
  function reposition(panelObj, baseW, baseH, least, fixedSize) {
    if (panelObj.transferred) return;
    const zf = Math.max(least, Math.min(2.0, g_zoom));
    let pw, ph;
    if (fixedSize) {
      const wrap2 = canvas.parentElement;
      const vw = wrap2 ? wrap2.clientWidth  : window.innerWidth;
      const vh = wrap2 ? wrap2.clientHeight : window.innerHeight;
      pw = Math.min(baseW, Math.round(vw * 0.9));
      ph = Math.min(baseH, Math.round(vh * 0.9));
    } else {
      pw = Math.min(wRect.width, Math.round(baseW * zf));
      ph = Math.min(wRect.height, Math.round(baseH * zf));
    }

    // Resize panel div to follow zoom (only if not pinned — pinned panels
    // keep their size)
    if (!panelObj.pinned) {
      panelObj.panel.style.width  = pw + "px";
      panelObj.panel.style.height = ph + "px";
    }

    if (panelObj.pinned) return;   // don't reposition pinned panels

    const nd = panelObj.anchorNode;
    if (!nd) return;
    const si = staggerIndex(nd);
    const sc = worldToScreen(nd.x, nd.y);
    let px = sc.x + (nd.r || LAN_R) * g_zoom + 8 + si * 26;
    let py = sc.y - ph / 2 + si * 26;
    px = Math.max(0, Math.min(px, wRect.width  - pw));
    py = Math.max(0, Math.min(py, wRect.height - ph));
    panelObj.panel.style.left   = px + "px";
    panelObj.panel.style.top    = py + "px";
    panelObj.panel.style.right  = "auto";
    panelObj.panel.style.bottom = "auto";
  }

  Object.values(g_ssh_panels).forEach(p => reposition(p, SSH_BASE_W, SSH_BASE_H, 0.78));
  Object.values(g_webshark_panels).forEach(p => reposition(p, WS_BASE_W, WS_BASE_H, 0.9));
  Object.values(g_vnc_panels).forEach(p => reposition(p, 800, 520, 1, true));
  Object.values(g_traffic_panels).forEach(p => reposition(p, 480, 300, 0.78));
}

function panelBtn(label, kind, click) {
  const b = pageButton(label, kind, click);
  b.addEventListener("mousedown", e => e.stopPropagation());
  return b;
}

// a dialog over the whole page: the box to fill, close() takes it away
function panelDialog(title) {
  const overlay = el("div", ".veil"), box = el("div", ".dialog");
  overlay.addEventListener("mousedown", e => e.stopPropagation());
  box.appendChild(el("h3", "", title));
  overlay.appendChild(box);
  document.body.appendChild(overlay);
  overlay.tabIndex = -1;
  overlay.focus();
  overlay.addEventListener("keydown", e => {
    e.stopPropagation();
    if (e.key === "Escape") overlay.remove();
  });
  return { box, close: () => overlay.remove() };
}

// A window over the canvas, moved by its bar; close() and its cross take it
// away, gone() is told.
function itemWindow(title, width, gone) {
  const p = el("div", ".window"), bar = el("div", ".bar");
  const cross = el("span", ".cross", "✕");
  if (width) p.style.width = `min(${width}px, 100vw)`;
  p.close = () => { p.remove(); if (gone) gone(); };
  cross.addEventListener("click", p.close);
  bar.append(el("b", "", title), cross);
  bar.addEventListener("mousedown", e => {
    const r = p.getBoundingClientRect();
    const move = m => {
      p.style.right = "auto";
      p.style.left = r.left + m.clientX - e.clientX + "px";
      p.style.top = Math.max(0, r.top + m.clientY - e.clientY) + "px";
    };
    window.addEventListener("mousemove", move);
    window.addEventListener("mouseup",
      () => window.removeEventListener("mousemove", move), { once: true });
    e.preventDefault();
  });
  p.appendChild(bar);
  document.body.appendChild(p);
  return p;
}

// What went wrong, in a box of the page: that of the browser stops the page,
// the word of the server with it. Another one meanwhile goes in the same box.
const NO_MAX = 20;
let g_no = null;
function sayNo(text) {
  if (g_no && g_no.isConnected) {
    if (g_no.children.length < NO_MAX)
      g_no.insertBefore(el("pre", "", text), g_no.lastChild);
    return;
  }
  const [title, ...more] = String(text).split("\n");
  const dialog = panelDialog(title);
  if (more.length) dialog.box.appendChild(el("pre", "", more.join("\n")));
  const row = el("div", ".row end"), ok = pageButton("OK", "main", dialog.close);
  row.appendChild(ok);
  dialog.box.appendChild(row);
  g_no = dialog.box;
  ok.focus();
}

// One line asked; what done() gives back is why it cannot be: the box stays.
function askLine(title, text, done) {
  const dialog = panelDialog(title), input = el("input", ".field");
  const wrong = el("div", "color:var(--bad);"), row = el("div", ".row end");
  input.value = text;
  const go = () => {
    const why = done(input.value.trim());
    if (!why) { dialog.close(); return; }
    wrong.textContent = why;
    input.focus();               // OK was pressed: to type again
  };
  input.addEventListener("keydown", e => { if (e.key === "Enter") go(); });
  row.append(pageButton("Cancel", "", dialog.close), pageButton("OK", "main", go));
  dialog.box.append(input, wrong, row);
  input.focus();
  input.select();
}

function makePanelShell(title, onClose, w, h, panelRef) {
  // panelRef { pinned } is shared with the caller.
  const wrap = canvas.parentElement;
  wrap.style.position = "relative";
  const panel = el("div", ".panel");
  panel.style.cssText = `left:10px; top:10px; width:${w}px; height:${h}px;`;

  const bar = el("div", ".bar"), cross = el("span", ".cross", "✕");
  cross.title = "Close";
  cross.addEventListener("click", onClose);
  bar.append(el("b", "", title), cross);

  panel.appendChild(bar);
  wrap.appendChild(panel);

  raisePanel(panel);
  // One click raises the panel and gives it the keyboard: panelRef.focus
  // (a terminal), else the iframe, whose canvas needs its document focused.
  function focusPanel() {
    if (panelRef && panelRef.focus) { try { panelRef.focus(); } catch(_){} return; }
    const f = panel.querySelector("iframe");
    if (!f) return;
    try { f.focus(); } catch(_){}
    try { if (f.contentWindow) f.contentWindow.focus(); } catch(_){}
  }
  function own() {
    if ((panelRef && panelRef.focus) || panel.querySelector("iframe"))
      g_kbd_panel = { panel, focus: focusPanel };
  }
  // Also called by the canvas: a lowered panel is under it, the click lands there.
  panel._take = ()=>{ raisePanel(panel); own(); focusPanel(); };
  panel.addEventListener("mousedown", panel._take, true);
  // A click inside an iframe never reaches this document.
  panel.addEventListener("load", e=>{
    const f = e.target;
    if (f.tagName !== "IFRAME") return;
    try { f.contentWindow.addEventListener("mousedown", own, true); f._kbdHooked = true; }
    catch(_){}
  }, true);

  let pdx=0, pdy=0;

  function setIframePointerEvents(val) {
    panel.querySelectorAll("iframe").forEach(f => f.style.pointerEvents = val);
  }

  function startDrag(e) {
    if (panel.ownerDocument !== document) return;   // in a tab of its own
    document.addEventListener("mousemove", onDrag);
    document.addEventListener("mouseup", stopDrag);
    const pr=panel.getBoundingClientRect();
    pdx=e.clientX-pr.left; pdy=e.clientY-pr.top;
    setIframePointerEvents("none");  // let mouse events pass through iframe
    e.preventDefault(); e.stopPropagation();
  }
  // Also called by the canvas: a lowered panel's bar is under it.
  panel._drag = startDrag;
  bar.addEventListener("mousedown", e=>{
    if(e.button!==0) return;
    startDrag(e);
  });
  // A button released out of the window: no mouseup, seen at the next move.
  function onDrag(e) {
    if(!(e.buttons & 1)) { stopDrag(null); return; }
    // pinned at the first move: a draw() meanwhile would put it back by its node
    if(panelRef) panelRef.pinned = true;
    const wr=wrap.getBoundingClientRect();
    const pw=panel.offsetWidth, ph=panel.offsetHeight;
    let nx=e.clientX-wr.left-pdx, ny=e.clientY-wr.top-pdy;
    nx=Math.max(0,Math.min(nx,wr.width-pw));
    ny=Math.max(0,Math.min(ny,wr.height-ph));
    panel.style.left=nx+"px"; panel.style.top=ny+"px";
    panel.style.right="auto"; panel.style.bottom="auto";
  }
  function stopDrag(e) {
    if(e && e.button!==0) return;
    document.removeEventListener("mousemove", onDrag);
    document.removeEventListener("mouseup", stopDrag);
    setIframePointerEvents("");  // restore iframe interaction
  }

  // Resized from any border or corner, as a desktop window; the corner
  // bottom right keeps its drawn grip.
  const MIN_W = 180, MIN_H = 120;
  // the top corners are small, the close button sits near the right one
  const EDGE = 6, CORNER = 14, TOP_CORNER = 8;
  const CURSOR = { n:"ns-resize", s:"ns-resize", e:"ew-resize", w:"ew-resize",
                   ne:"nesw-resize", sw:"nesw-resize",
                   nw:"nwse-resize", se:"nwse-resize" };
  const PLACE = {
    n:  `top:0; left:${TOP_CORNER}px; right:${TOP_CORNER}px; height:${EDGE}px;`,
    s:  `bottom:0; left:${CORNER}px; right:${CORNER}px; height:${EDGE}px;`,
    w:  `left:0; top:${TOP_CORNER}px; bottom:${CORNER}px; width:${EDGE}px;`,
    e:  `right:0; top:${TOP_CORNER}px; bottom:${CORNER}px; width:${EDGE}px;`,
    nw: `top:0; left:0; width:${TOP_CORNER}px; height:${TOP_CORNER}px;`,
    ne: `top:0; right:0; width:${TOP_CORNER}px; height:${TOP_CORNER}px;`,
    sw: `bottom:0; left:0; width:${CORNER}px; height:${CORNER}px;`,
    se: `bottom:0; right:0; width:16px; height:16px;
         background:linear-gradient(135deg, transparent 50%, var(--line) 50%, var(--line) 60%,
         transparent 60%, transparent 72%, var(--line) 72%, var(--line) 82%, transparent 82%);`,
  };

  let rsz=null, rsx=0, rsy=0, rsl=0, rst=0, rsw=0, rsh=0;
  function startResize(e, dir) {
    if (panel.ownerDocument !== document) return;
    rsz = dir;
    document.addEventListener("mousemove", onResize);
    document.addEventListener("mouseup", stopResize);
    rsx = e.clientX; rsy = e.clientY;
    rsl = panel.offsetLeft; rst = panel.offsetTop;
    rsw = panel.offsetWidth; rsh = panel.offsetHeight;
    panel.style.right = "auto"; panel.style.bottom = "auto";
    panel.style.left = rsl + "px"; panel.style.top = rst + "px";
    setIframePointerEvents("none");  // iframes swallow mousemove/up otherwise
    raisePanel(panel);
    // pinned from the start: the zoom follow would undo the size meanwhile
    if (panelRef) panelRef.pinned = true;
    e.preventDefault(); e.stopPropagation();
  }
  // the se grip last: cr-play.js inserts its content before lastChild
  ["n", "s", "w", "e", "nw", "ne", "sw", "se"].forEach(dir => {
    const h = document.createElement("div");
    h.style.cssText = `position:absolute; z-index:10; cursor:${CURSOR[dir]}; ${PLACE[dir]}`;
    h.dataset.rdir = dir;
    h.addEventListener("mousedown", e => {
      if (e.button !== 0) return;
      startResize(e, dir);
    });
    panel.appendChild(h);
  });
  // Also called by the canvas: the border of a lowered panel is under it.
  panel._resize = startResize;

  function onResize(e) {
    if(!(e.buttons & 1)) { stopResize(null); return; }
    const dx = e.clientX - rsx, dy = e.clientY - rsy;
    let l = rsl, t = rst, w = rsw, h = rsh;
    if (rsz.includes("e")) w = Math.max(MIN_W, rsw + dx);
    if (rsz.includes("s")) h = Math.max(MIN_H, rsh + dy);
    if (rsz.includes("w")) { w = Math.max(MIN_W, rsw - dx); l = rsl + rsw - w; }
    if (rsz.includes("n")) { h = Math.max(MIN_H, rsh - dy); t = rst + rsh - h; }
    panel.style.left = l + "px"; panel.style.top = t + "px";
    panel.style.width = w + "px"; panel.style.height = h + "px";
    e.preventDefault();
  }
  function stopResize(e){
    if(e && e.button!==0) return;
    document.removeEventListener("mousemove", onResize);
    document.removeEventListener("mouseup", stopResize);
    setIframePointerEvents("");
  }

  return { panel, bar, own };
}

// toTab: moves the panel to a tab of its own, null when it has none
function panelBarMenu(bar, onClose, toTab) {
  bar.addEventListener("contextmenu", e=>{
    e.preventDefault();
    e.stopPropagation();
    removeCtxMenu();
    const menu = makeMenu(e.clientX, e.clientY);
    if (toTab) menu.appendChild(menuItem("Move to new tab", toTab));
    menu.appendChild(menuItem("Close panel", onClose));
  });
}

function showTabError(win, msg) {
  const d = win.document.createElement("div");
  d.textContent = msg;
  d.style.cssText = "position:fixed;left:0;right:0;top:0;z-index:99999;" +
    "background:var(--badfill);color:var(--ink);padding:8px 12px;" +
    "white-space:pre-wrap;";
  win.document.body.appendChild(d);
}

// The size on the canvas is kept for "Back to canvas".
function panelFillsTab(panel, entry) {
  if (entry) {
    const r = panel.getBoundingClientRect();
    entry.savedW = Math.round(r.width);
    entry.savedH = Math.round(r.height);
  }
  panel.style.position = "static";
  panel.style.left = "0"; panel.style.top = "0";
  panel.style.width  = "100vw";
  panel.style.height = "100vh";
  panel.style.maxWidth = "none";
  panel.style.borderRadius = "0";
  panel.style.boxShadow = "none";
}

// the user stays on the canvas
function tabBehind(popup) {
  const back = () => { try { popup.blur(); window.focus(); } catch(e){} };
  back();
  setTimeout(back, 0);
}

// the page of a tab begins with the looks of this one, xterm.css with them:
// a link written there is not loaded by chrome
const TAB_HEAD = () => '<!DOCTYPE html><html style="' +
  document.documentElement.style.cssText.replace(/"/g, "'") +
  '"><head><meta charset="utf-8"><style>' + [...document.styleSheets]
    .flatMap(sheet => [...sheet.cssRules]).map(rule => rule.cssText).join("\n") +
  "</style>";

function transferPanelToTab(panel, title, registry, key) {
  const popup = window.open("about:blank", `${key}-tab`);
  if (!popup) { sayNo("Popup blocked — allow popups for this site to move panels."); return; }

  popup.document.open();
  popup.document.write(
    TAB_HEAD() + '<style>iframe{border:none;width:100%;height:100%;' +
    'display:block;}</style></head><body></body></html>'
  );
  popup.document.close();
  popup.document.title = title;

  panelFillsTab(panel, registry[key]);
  popup.document.body.appendChild(panel);

  const entry = registry[key];
  if (entry) { entry.popup = popup; entry.transferred = true; }
  // The user closes the tab: the panel closes, unless another has its key.
  const _bu = ()=>{ if (entry && registry[key] === entry) entry.close(); };
  if (entry) entry._beforeUnload = _bu;
  popup.addEventListener("beforeunload", _bu);
  updatePanelPositions();
  tabBehind(popup);

  // Offer a way back: a button inside the tab that re-docks the panel here.
  addReturnButton(popup, registry, key);
}

function addReturnButton(popup, registry, key) {
  const doc = popup.document;
  const btn = doc.createElement("button");
  btn.textContent = "Back to canvas";
  btn.className = "btn main";
  btn.style.cssText = "position:fixed; top:4px; right:8px; z-index:2147483647;";
  btn.addEventListener("click", ()=> returnPanelFromTab(registry, key));
  doc.body.appendChild(btn);
}

function returnPanelFromTab(registry, key) {
  const entry = registry[key];
  if (!entry || !entry.transferred || !entry.panel) return;

  const panel = entry.panel;
  const popup = entry.popup;

  // Detach the popup's own teardown so closing the tab won't kill the
  // session.
  if (popup) {
    try { if (entry._beforeUnload) popup.removeEventListener("beforeunload", entry._beforeUnload); }
    catch(e){}
  }

  // Adopt the node back into THIS document and re-attach to the canvas wrap.
  const wrap = canvas.parentElement;
  wrap.appendChild(document.adoptNode(panel));

  // Restore floating geometry.
  const w = entry.savedW || 560;
  const h = entry.savedH || 420;
  panel.style.position    = "absolute";
  panel.style.width       = w + "px";
  panel.style.height      = h + "px";
  panel.style.left        = "40px";
  panel.style.top         = "40px";
  panel.style.right       = "auto";
  panel.style.bottom      = "auto";
  panel.style.maxWidth = panel.style.borderRadius = panel.style.boxShadow = "";

  entry.transferred = false;
  if (entry.panelRef) entry.panelRef.pinned = true;

  // Close the now-empty tab.
  if (popup) { try { popup.close(); } catch(e){} entry.popup = null; }

  if (entry.onReturn) entry.onReturn();     // an xterm refits

  raisePanel(panel);
  updatePanelPositions();
  window.focus();
}

// A panel by an item, one of a key in its registry, that open closes for the
// new one: its bar, its menu, its tab. ends(): what stops with it.
function itemPanel(registry, key, title, w, h, nodeObj, vmKey, ends) {
  if (registry[key]) registry[key].close();
  const panelRef = { pinned: false };
  const close = () => {
    if (ends) ends();
    dropPanel(registry, key, shell.panel);
  };
  const shell = makePanelShell(title, close, w, h, panelRef);
  panelBarMenu(shell.bar, close,
               () => transferPanelToTab(shell.panel, title, registry, key));
  registry[key] = { panel: shell.panel, panelRef, anchorNode: nodeObj, vmKey, close,
                    popup: null, transferred: false,
                    get pinned() { return panelRef.pinned; } };
  updatePanelPositions();
  return Object.assign(shell, { close });
}

// off the canvas, its tab with it
function dropPanel(registry, key, panel) {
  const e = registry[key];
  panel.remove();
  if (e && e.popup) { try { e.popup.close(); } catch(x){} }
  delete registry[key];
  updatePanelPositions();
}

// VNC panel
let g_vnc_panels = {};  // vmName → { panel, anchorNode, pinned }

function openVncPanel(vmName, url, nodeObj) {
  const { panel, own } = itemPanel(g_vnc_panels, vmName, `Desktop: ${vmName}`,
                                   800, 520, nodeObj, vmName);
  const frame = panelFrame(url);
  frame.tabIndex = 0;  // focusable, so clicking the panel can hand it the keyboard
  panel.appendChild(frame);
  own();
}
function panelFrame(url) {
  const frame = el("iframe", "flex:1; border:none; width:100%;");
  frame.src = url;
  return frame;
}

// The capture already open is raised: false when none is.
function raiseWebshark(key, filter) {
  const p = g_webshark_panels[key];
  if (!p) return false;
  raisePanel(p.panel);
  if (filter && p.setFilter) p.setFilter(filter);
  return true;
}

// An air has one capture, opened from the air.
function openAirWebshark(air, lanObj, filter) {
  if (!raiseWebshark(`${air}_0`, filter))
    openWebsharkPanel(air, 0, lanObj, `webshark: air ${air}`, filter);
}

// the satellite of a sat, the air of an lte
function skyWord(nodeObj) {
  return (nodeObj && nodeObj.type === "sat") ? "the satellite of" : "the air of";
}

// A sat has one capture of its satellite, the frames of the sky, an lte of
// its air and its core.
function openSkyWebshark(item, nodeObj, filter) {
  if (!raiseWebshark(`${item}_${SAT_SKY_NUM}`, filter))
    openWebsharkPanel(item, SAT_SKY_NUM, nodeObj,
                      `webshark: ${(nodeObj && nodeObj.type === "sat") ? "satellite" : "air"} ${item}`,
                      filter);
}

// filter: a display filter the capture opens with (a sniff line of a demo).
// A running PcapRec on this interface is not in the way: a capture has as
// many subscribers as wanted.
function openWebsharkPanel(nodeName, ethNum, nodeObj, airTitle, filter) {
  launchWebshark(nodeName, ethNum, nodeObj, `${nodeName}_${ethNum}`,
                 airTitle || `webshark: ${nodeName} eth${ethNum}`, filter);
}

// key: its capture, <snf_dir>/<name>_<num>_pcap_sock
function launchWebshark(nodeName, ethNum, nodeObj, key, title, filter) {
  const sockName = `sock_${key}`;          // webshark listens there
  let everConnected = false, closed = false;
  const stop = () => fetch(`/ctl/stop?sock=${encodeURIComponent(sockName)}`).catch(()=>{});
  const { panel, close } = itemPanel(g_webshark_panels, key, title, 720, 420,
                                     nodeObj, nodeName, () => {
    closed = true;
    stop();
    window.removeEventListener("message", onMsg);
    clearTimeout(graceTimer);
  });
  const frame = panelFrame(`/ws-${sockName}/`);
  panel.appendChild(frame);

  // closed, and why in a panel in its place
  function refused(why){
    if (closed) return;
    close();
    const said = itemPanel(g_webshark_panels, key, title, 480, 150, nodeObj, nodeName);
    said.panel.appendChild(el("div", "margin:auto;padding:18px;text-align:center;" +
                              "color:var(--bad);", why));
  }

  // the page of webshark tries again after 2 s: one that stays away, its
  // server there, is said
  let up = false;
  function lost(){
    setTimeout(()=>{
      if (up || closed) return;
      if (g_topo_ws && g_topo_ws.readyState === WebSocket.OPEN)
        refused("webshark ended by itself; open the capture again");
      else close();
    }, 3500);
  }

  function onMsg(ev){
    if (!frame.contentWindow || ev.source !== frame.contentWindow) return;
    const d = ev.data;
    if (!d || typeof d !== "object" || !("cloonix_webshark" in d)) return;
    if (d.cloonix_webshark === "connected") {
      if (!everConnected && filter) setFilter(filter);
      everConnected = up = true;
    } else if (d.cloonix_webshark === "disconnected") {
      up = false;
      if (everConnected) lost();
    }
  }
  window.addEventListener("message", onMsg);

  // the page applies it as if typed in its Filter box
  function setFilter(f) {
    try { frame.contentWindow.postMessage({ cloonix_webshark_filter: f }, "*"); }
    catch(e){}
  }

  // never running: its page never says connected
  const graceTimer = setTimeout(() => {
    if (!everConnected) refused("webshark did not answer in 12 s");
  }, 12500);

  const of = isAir(nodeName) ? `of the air ${nodeName}`
             : (ethNum === SAT_SKY_NUM) ? `of ${skyWord(nodeObj)} ${nodeName}`
             : `on ${nodeName} eth${ethNum}`;
  const why = of.startsWith("on ") ? "no snf, or its snf" :
                                     "not captured, or its capture";
  Object.assign(g_webshark_panels[key], { setFilter,
    refused: () => refused(`no capture ${of}: ${why} not up after 10 s`) });

  // launched even if the first request fails
  send("/ctl/wireshark-start", { name: nodeName, num: ethNum })
    .catch(() => {})
    .then(() => closed ? null :
          fetch(`/ctl/start?sock=${encodeURIComponent(sockName)}` +
                `&snf_sock=${encodeURIComponent(key)}`))
    .then(r => {
      // closed while it started, and not opened again: nobody would stop it
      if (closed) return r && !g_webshark_panels[key] ? stop() : null;
      return r.ok ? null : r.text().then(t => refused(`webshark did not start: ${t}`));
    })
    .catch(() => {});
}

// Middle-click paste, last selection wins: a web selection is seen when
// made; a host one is deduced at the paste (focus lost, new paste text).
let g_primary_selection = "";
let g_web_at = 0;
let g_away_at = 0;
let g_native_ref = null;
const g_sel_wins = new Set();

function webSelection(text){
  if (!text) return;
  g_primary_selection = text;
  g_web_at = Date.now();
}

function hookSelectionWindow(win){
  if (g_sel_wins.has(win)) return;
  g_sel_wins.add(win);
  win.addEventListener("blur", () => {
    const at = Date.now();
    setTimeout(() => {
      for (const w of g_sel_wins) {
        let focus = false;
        try { focus = !w.closed && w.document.hasFocus(); } catch(e){}
        if (w.closed) g_sel_wins.delete(w);
        if (focus) return;
      }
      g_away_at = at;
    }, 250);
  });
  win.document.addEventListener("selectionchange", () => {
    const a = win.document.activeElement;
    if (a && a.closest && a.closest(".xterm")) return;
    webSelection(String(win.document.getSelection() || ""));
  });
}

// firstCmd: a command typed in the shell once it has shown its prompt (a
// terminal line of the Comments panel).
function openSshPanel(vmName, net, nodeObj, kindOverride, firstCmd) {
  // kind: "ssh" cloonix exec pipe, "shk" serial console of a kvm, "box" container shell.
  const kind = kindOverride ? kindOverride
              : nodeObj && nodeObj.type === "kvm" ? "shk"
              : nodeObj && nodeObj.type === "cnt" ? "box"
              : "ssh";
  const label = kind === "ssh" ? "ssh" : "console";
  const isConsole = (kind !== "ssh");

  // console (shk/box): at most one per node; ssh: unlimited.
  let panelKey;
  if (isConsole) {
    panelKey = `console:${vmName}`;
    if (g_ssh_panels[panelKey]) g_ssh_panels[panelKey].close();
  } else {
    panelKey = `ssh:${vmName}:${g_ssh_seq++}`;
  }

  const wsUri = wsUrl(`/sh-${net}/${kind}/${vmName}/ws`);

  const panelRef = { pinned: false };
  const { panel, bar, own } = makePanelShell(
    `${net} / ${vmName} [${label}]`,
    ()=>closePanel(panelKey),
    540, 280, panelRef);

  let termDiv = document.createElement("div");
  termDiv.className = "ssh-panel-term";
  termDiv.style.cssText = "flex:1; min-height:0; overflow:hidden;" +
                          `background:${TERM_OPTS.theme.background};`;
  panel.appendChild(termDiv);

  let term = new Terminal(TERM_OPTS);
  let fitAddon = new FitAddon.FitAddon();
  term.loadAddon(fitAddon);
  term.open(termDiv);
  fitAddon.fit();
  term.focus();
  panelRef.focus = () => focusTerm(term);
  own();

  let ws=null, destroyed=false, g_popup=null;
  let refused = false;
  // Reconnect policy: retry a healthy session that drops, but give up when
  // the guest is gone (after "Delete all" or the VM dying).
  const MAX_DEAD_RETRIES = 4;
  const STABLE_MS = 2000;
  let deadRetries = 0, openedAt = 0;
  // the first output of the shell, then a quiet moment: the prompt is there
  let cmdPending = firstCmd || "", cmdTimer = null;
  function cmdSoon(){
    if (!cmdPending) return;
    clearTimeout(cmdTimer);
    cmdTimer = setTimeout(()=>{
      if (cmdPending && ws && ws.readyState === WebSocket.OPEN) {
        ws.send(new TextEncoder().encode(cmdPending + "\r"));
        cmdPending = "";
      }
    }, 300);
  }
  function shellOut(e){
    if (termWrite(term, e.data, ws)) refused = true;
    cmdSoon();
  }
  function sendResize(){
    if(ws&&ws.readyState===WebSocket.OPEN)
      ws.send(JSON.stringify({cols:term.cols,rows:term.rows}));
  }
  function connect(){
    if(destroyed) return;
    openedAt = 0;
    term.write(TERM_WAITS);
    ws=new WebSocket(wsUri,['binary']);
    ws.binaryType='arraybuffer';
    ws.onopen =()=>{ openedAt = Date.now();
                     term.write(TERM_READY); sendResize(); };
    ws.onmessage=shellOut;
    // term is rebound by wireTerm() when the panel changes window.
    ws.onclose=()=>{
      if(destroyed) return;
      if(refused){
        termSay(term, "Refused, for the reason above: no reconnection.");
        return;
      }
      const wasStable = (openedAt && (Date.now() - openedAt >= STABLE_MS));
      if(wasStable) deadRetries = 0;
      else          deadRetries++;
      if(deadRetries >= MAX_DEAD_RETRIES){
        termSay(term, "Guest unreachable — closing this console.");
        setTimeout(()=>closePanel(panelKey), 800);
        return;
      }
      termSay(term, "Disconnected — reconnecting in 3s");
      setTimeout(connect,3000);
    };
    ws.onerror=()=>termSay(term, "WebSocket error");
  }
  function wireTerm(){
    term.onData(data=>{
      if(ws&&ws.readyState===WebSocket.OPEN)
        ws.send(new TextEncoder().encode(data));
    });
    term.onResize(()=>sendResize());
    if(ws) ws.onmessage = shellOut;
    wireSelection();
  }

  function wireSelection(){
    term.onSelectionChange(() => webSelection(term.getSelection()));
    hookSelectionWindow(termDiv.ownerDocument.defaultView);

    // The browser pastes on middle release: chosen there; without a paste
    // event the web selection goes PASTE_MS after the release.
    const PASTE_MS = 200;
    let middle = false, timer = null;

    function middleEnd(){ middle = false; clearTimeout(timer); timer = null; }

    termDiv.addEventListener("mousedown", e => {
      middleEnd();
      if (e.button !== 1) return;
      middle = true;
      e.preventDefault();
    });

    termDiv.addEventListener("mouseup", e => {
      if (e.button !== 1 || !middle) return;
      timer = setTimeout(() => {
        middleEnd();
        sendPrimary(g_primary_selection);
      }, PASTE_MS);
    }, true);

    // Released outside the terminal: a keyboard paste stays the browser's.
    termDiv.addEventListener("keydown", middleEnd, true);

    // Capture phase on the container: runs before xterm's own paste listener.
    termDiv.addEventListener("paste", e => {
      if (!middle) return;
      middleEnd();
      let native = "";
      try { native = (e.clipboardData && e.clipboardData.getData("text")) || ""; }
      catch(err){}
      const hostLast = native && native !== g_native_ref && g_away_at > g_web_at;
      g_native_ref = native;
      if (hostLast) g_primary_selection = "";
      if (!g_primary_selection) return;
      e.preventDefault();
      e.stopPropagation();
      sendPrimary(g_primary_selection);
    }, true);
  }

  function sendPrimary(text){
    if (text && ws && ws.readyState === WebSocket.OPEN)
      ws.send(new TextEncoder().encode(text));
  }

  // Plain text of what is on screen and in the scrollback, so a rebuilt
  // terminal does not start blank.
  function snapshotTerm(){
    let out = "";
    try {
      const b = term.buffer.active;
      const first = Math.max(0, b.length - 2000);
      for (let i = first; i < b.length; i++) {
        const ln = b.getLine(i);
        if (ln) out += ln.translateToString(true) + "\r\n";
      }
      out = out.replace(/(\r\n)+$/, "\r\n");
    } catch(e){}
    return out;
  }

  let termWin = window;
  function rebuildTerminalIn(win){
    let nterm = null, nfit = null, ndiv = null;
    try {
      ndiv = win.document.createElement("div");
      ndiv.style.width = "100%";
      ndiv.style.height = "100%";
      termDiv.parentNode.insertBefore(ndiv, termDiv);
      nterm = new win.Terminal(TERM_OPTS);
      nfit  = new win.FitAddon.FitAddon();
      nterm.loadAddon(nfit);
      nterm.open(ndiv);
    }
    catch(e) {
      try { if (ndiv && ndiv.parentNode) ndiv.parentNode.removeChild(ndiv); } catch(e2){}
      const msg = "cloonix: could not rebuild the terminal in this window: " +
                  (e && e.message ? e.message : e);
      try { (win.console || console).error(msg, e); } catch(e2){}
      try { termSay(term, msg); } catch(e2){}
      try { if (win !== window) showTabError(win, msg); } catch(e2){}
      return false;
    }

    // The new terminal is up.
    const snap = snapshotTerm();
    try { ro.disconnect(); } catch(e){}
    termEnd(term, termWin);
    termWin = win;
    try { termDiv.parentNode.removeChild(termDiv); } catch(e){}
    termDiv = ndiv;
    term = nterm;
    fitAddon = nfit;
    try { fitAddon.fit(); } catch(e){}
    if (snap) { try { term.write(snap); } catch(e){} }
    // what the old one had not shown yet went with it
    if (ws) { ws.shown = 0; termShown(ws, ws.got || 0); }
    wireTerm();
    try {
      ro = new win.ResizeObserver(()=>{ try{fitAddon.fit();}catch(e){} sendResize(); });
      ro.observe(termDiv);
    } catch(e){}
    try { term.focus(); } catch(e){}
    sendResize();
    return true;
  }

  wireTerm();
  connect();

  let ro=new ResizeObserver(()=>{ fitAddon.fit(); sendResize(); });
  ro.observe(termDiv);

  // Transfer to a new window, keeping WebSocket + shell session alive
  function transferToWindow(){
    const popup = window.open("about:blank", panelKey.replace(/[:]/g,"-"));
    if (!popup) { sayNo("Popup blocked — allow popups for this site to move terminals."); return; }
    g_popup = popup;

    popup.document.open();
    popup.document.write(
      TAB_HEAD() + '</head><body></body></html>'
    );
    popup.document.close();
    popup.document.title = `${g_net} / ${vmName} [${label}]`;

    ro.disconnect();

    panelFillsTab(panel, g_ssh_panels[panelKey]);
    popup.document.body.appendChild(panel);

    popup.addEventListener("resize", ()=>{ try{fitAddon.fit();}catch(e){} sendResize(); });

    (function loadXtermInTab(){
      const need = ["/xterm/xterm.js", "/xterm/addon-fit.js"];
      let left = need.length;
      const fail = (src, why)=>{
        const msg = "cloonix: " + src + " did not load in the tab (" + why +
                    "), the terminal cannot be rebuilt here";
        try { (popup.console || console).error(msg); } catch(e){}
        try { showTabError(popup, msg); } catch(e){}
      };
      const done = ()=>{
        if (--left) return;
        if (destroyed || popup.closed) return;
        if (!popup.Terminal || !popup.FitAddon) {
          fail("xterm", "loaded but defined no global");
          return;
        }
        rebuildTerminalIn(popup);
      };
      try {
        need.forEach(src=>{
          const sc = popup.document.createElement("script");
          sc.src = src;
          sc.onload  = done;
          sc.onerror = ()=>{ fail(src, "network error"); left = 99; };
          popup.document.head.appendChild(sc);
        });
      }
      catch(e) { fail("xterm", e && e.message ? e.message : e); }
    })();

    const refocusTerm = ()=>{ try { term.focus(); } catch(e){} };
    popup.addEventListener("focus", refocusTerm);
    popup.document.addEventListener("mousedown", refocusTerm, true);
    popup.document.addEventListener("mouseup",
                                    ()=>setTimeout(refocusTerm, 0), true);

    const _bu = ()=>{
      destroyed = true;
      if (ws) { ws.onclose=null; ws.close(); }
      try { ro.disconnect(); } catch(e){}
      term.dispose();
      delete g_ssh_panels[panelKey];   // user closed the tab manually
      g_popup = null;
    };
    popup.addEventListener("beforeunload", _bu);

    const _e = g_ssh_panels[panelKey];
    if (_e) {
      _e.transferred = true;
      _e.popup = popup;
      _e._beforeUnload = _bu;
      // returnPanelFromTab() calls this after re-docking: rebind the xterm
      // ResizeObserver to THIS window and refit the terminal.
      _e.onReturn = ()=>{ setTimeout(()=>rebuildTerminalIn(window), 50); };
    }
    updatePanelPositions();
    // Add the "Back to canvas" button inside the tab.
    addReturnButton(popup, g_ssh_panels, panelKey);
    tabBehind(popup);
  }

  panelBarMenu(bar, ()=>closePanel(panelKey), transferToWindow);

  function closePanel(name){
    destroyed=true;
    if(ws){ws.onclose=null;ws.close();}
    try { ro.disconnect(); } catch(e){}
    termEnd(term, termWin);
    panel.remove();
    delete g_ssh_panels[name];
    if (g_popup) { try { g_popup.close(); } catch(e){} g_popup = null; }
    updatePanelPositions();
  }

  g_ssh_panels[panelKey] = { panel, term, fitAddon,
                            anchorNode: nodeObj, vmKey: vmName, panelRef,
                            get pinned() { return panelRef.pinned; },
                            close:()=>closePanel(panelKey) };
  updatePanelPositions();
}

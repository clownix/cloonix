// cr-topo-menu.js — context menus, config / node-info dialogs, the topology
// WebSocket connections and init.

const VMF_PERSISTENT = 0x00001,
      VMF_NO_REBOOT  = 0x00040, VMF_DERIVED_BACKING = 0x10000;

let ctxMenu = null;
function removeCtxMenu() {
  if (ctxMenu) { ctxMenu.remove(); ctxMenu = null; }
  document.querySelectorAll(".menu").forEach(el => el.remove());
}

// A press outside closes the menu (not a mouseleave: leaving toward a submenu
// must not tear the menu down).
let g_menu_shut = false;         // by the press that goes on, the second one of
                                 // a double click leaves it
document.addEventListener("mousedown", ev => {
  g_menu_shut = !!ctxMenu && !(ev.target.closest && ev.target.closest(".menu"));
  if (g_menu_shut && ev.detail < 2) removeCtxMenu();
}, true);

// On linux the menu is up at the press of the right button: its release with
// no move chooses nothing, a menu kept in the window being under the mouse; nor
// does the second click of a double one.
let g_menu_at = [0, 0, 0];
function menuPressOnly(e) {
  return (e.button === 2 || Date.now() - g_menu_at[2] < 400) &&
         Math.hypot(e.clientX - g_menu_at[0], e.clientY - g_menu_at[1]) < 5;
}

// An entry: what it does, a word of why beside it.
function menuItem(label, onClick, why) {
  const item = el("div", ".menu-item", label);
  if (why) item.appendChild(el("span", "", why));
  item.tabIndex = -1;
  if (onClick) item.addEventListener("mouseup", e => {
    e.stopPropagation();
    if (menuPressOnly(e)) return;
    removeCtxMenu();
    onClick();
  });
  return item;
}

// The arrows and Enter in a menu, as the mouse; > goes in the one beside.
function menuKey(e) {
  const at = document.activeElement, way = { ArrowDown: 1, ArrowUp: -1 }[e.key];
  if (e.key === "Enter" && at.matches(".menu-item"))
    at.dispatchEvent(new MouseEvent("mouseup", { bubbles: true }));
  else if (e.key === "ArrowRight" && at.more) at.more.firstChild.focus();
  else if (way) {
    const all = [...(at.closest(".menu") || ctxMenu).querySelectorAll(".menu-item")];
    all[(Math.max(all.indexOf(at), way < 0 ? 0 : -1) + way + all.length) %
        all.length].focus();
  } else return;
  e.preventDefault();
}

function menuSep() { return el("div", ".menu-sep"); }

// the item of the menu: its name, what it is
function menuHead(name, what) {
  const head = menuItem(name, null, what);
  head.className = "menu-head";
  return head;
}

// A lan goes with its cables.
function itemDelete(it) {
  if (g_leaving.has(it.name)) return;       // asked already
  const ends = () => scene().ends.get(it.name) || [];
  const go = () => {
    if (it.type) { post("/ctl/del-node", { name: it.name }); return; }
    ends().forEach(e =>
      post("/ctl/del-edge", { name: e.name, num: e.num, lan: it.name }));
    if (g_pending_lans.includes(it.name)) post("/ctl/del-lan", { name: it.name });
    g_pending_lans = g_pending_lans.filter(n => n !== it.name);
  };
  // the text of a net has no lan without a cable: no undo of it
  if (it.type || ends().length) teachUndo(`del ${it.name}`, [it.name], go);
  else go();
}

// What every item has, after what is its own. A lock is as cnf x= y= does, on
// the server too.
function menuOfAll(menu, it) {
  menu.append(menuItem("Note…", () => noteEdit(it.name), "a comment under it"),
              it._locked ? menuItem("Unlock", () => {
                it._locked = false;
                reviveLayout(120);
                draw();
              }, "it places itself") : menuItem("Lock into place", () => {
                it._locked = true;
                reportItemPos(it);
                draw();
              }));
  if (it.type) menu.appendChild(menuItem("Info", () => showNodeInfo(it)));
  menu.append(menuSep(), menuItem("Delete", () => itemDelete(it),
                                    g_touch ? "" : "or the key Delete"));
}

// A capture, num as for openCapture().
function menuCapture(menu, on, name, num) {
  menu.appendChild(menuItem(on ? "Webshark" : "Sniff on",
    () => openCapture(name, num), on ? "its packets, decoded" :
                                       "then its packets in webshark"));
  if (on) menu.appendChild(menuItem("Sniff off",
                                    () => snfSet(name, num || 0, 0)));
}
function menuAir(menu, air) {
  menuCapture(menu, g_air_snf.has(air), air, null);
}

// The cable of a port, asked on one or on the other; a guest loses its
// carrier when it is cut.
function menuCable(menu, edge) {
  const nd = scene().node.get(edge.name), num = edge.num;
  if (nd && (nd.type === "cnt" || nd.type === "kvm") && !isWlan(nd, num)) {
    const cut = isCut(nd, num);
    menu.appendChild(menuItem(cut ? "Mend the cable" : "Cut the cable",
      () => post("/ctl/link", { name: edge.name, num, up: cut ? 1 : 0 }),
      cut ? "" : "it stays there, dead"));
  }
  menu.appendChild(menuItem(`Unplug from ${edge.lan}`, () => unplug(edge)));
}
function unplug(edge) {
  const nd = scene().node.get(edge.name);
  teachUndo(`unplug ${nd ? portName(nd, edge.num) : edge.name}`, [], () => {
    if ((scene().ends.get(edge.lan) || []).length === 1)
      g_pending_lans = g_pending_lans.filter(n => n !== edge.lan);
    post("/ctl/del-edge", { name: edge.name, num: edge.num, lan: edge.lan });
  });
}

function clampToViewport(el, clientX, clientY) {
  // Called after the menu's items are in the DOM so we know its real size.
  const M = 6;                       // margin from the window edge
  const vw = window.innerWidth, vh = window.innerHeight;
  const rect = el.getBoundingClientRect();
  let left = clientX, top = clientY;
  if (left + rect.width  > vw - M) left = Math.max(M, vw - rect.width  - M);
  if (top  + rect.height > vh - M) top  = Math.max(M, vh - rect.height - M);
  el.style.left = left + "px";
  el.style.top  = top  + "px";
}

function makeMenu(clientX, clientY) {
  const menu = el("div", ".menu");
  menu.style.visibility = "hidden";
  document.body.appendChild(menu);
  ctxMenu = menu;
  g_menu_at = [clientX, clientY, Date.now()];
  requestAnimationFrame(()=>{ clampToViewport(menu, clientX, clientY);
                              menu.style.visibility = "visible"; });
  return menu;
}

// An entry that opens a menu beside it, under the mouse or a finger.
function menuMore(menu, label, items) {
  const sub = el("div", ".menu"), btn = menuItem(label + "  ▸", null);
  let timer = null;
  sub.style.display = "none";
  sub.append(...items);
  btn.more = sub;
  document.body.appendChild(sub);
  const show = () => {
    clearTimeout(timer);
    sub.style.display = "block";
    const r = btn.getBoundingClientRect(), w = sub.offsetWidth;
    clampToViewport(sub, r.right + w > window.innerWidth ?
                         Math.max(0, r.left - w) : r.right - 4, r.top);
  };
  const hide = () => { timer = setTimeout(() => {
    sub.style.display = "none"; }, 260); };
  [sub, btn].forEach(el => {
    ["mouseenter", "focusin"].forEach(on => el.addEventListener(on, show));
    ["mouseleave", "focusout"].forEach(on => el.addEventListener(on, hide));
  });
  menu.appendChild(btn);
}

function buildCtxMenu(mx, my, clientX, clientY) {
  const menu = makeMenu(clientX, clientY);
  const ehit = ethAt(mx, my);
  if (ehit) {
    const nd = ehit.node, i = ehit.ethIdx, edge = edgeOf(nd, i);
    const etype = (nd.etype && nd.etype[i]) || "eths";
    menu.appendChild(menuHead(portName(nd, i), edge ? "on " + edge.lan :
                                                      "no cable"));
    if (etype === "wlan") {
      // a wlan is captured with its air: the choices of the air
      if (edge) menuAir(menu, edge.lan);
    } else if (etype === "eths" || etype === "ethv")
      menuCapture(menu, etype === "eths", nd.name, i);
    if (etype === "eths")
      menu.appendChild(menuItem("Plot the rate",
        () => openTrafficPanel(nd.name, i, nd), "live"));
    menu.appendChild(menuSep());
    if (edge && (nd.type === "cnt" || nd.type === "kvm"))
      menu.appendChild(menuItem("Give an address",
        () => addressGive(portName(nd, i)), "a free one, or that of its nat"));
    if (edge) menuCable(menu, edge);
    else menu.appendChild(menuItem("Plug…", () => {
      g_wire = { node: nd, ethIdx: i, x: null };
      draw();
    }, "then click a port, a machine or a lan"));
    return;
  }

  const lhit = lanAt(mx, my);
  if (lhit) {
    const air = isAir(lhit.name);
    menu.appendChild(menuHead(lhit.name, air ? "an air, of wlans" : "a lan"));
    if (air) menuAir(menu, lhit.name);
    menu.appendChild(menuItem("Select", () => {
      g_selected_lan = lhit.name;
      draw();
    }, `then a ${air ? "wlan" : "port"}: plugged, or unplugged`));
    if (!air) settingsLanMenu(menu, lhit.name);
    menu.appendChild(menuSep());
    menuOfAll(menu, lhit);
    return;
  }

  const nhit = nodeAt(mx, my);
  const edgeHit = nhit ? null : edgeAt(mx, my);
  if (edgeHit) {
    const nd = scene().node.get(edgeHit.name);
    menu.appendChild(menuHead(nd ? portName(nd, edgeHit.num) : edgeHit.name,
                              "on " + edgeHit.lan));
    menuCable(menu, edgeHit);
    return;
  }

  if (nhit) {
    const type = nhit.type, guest = type === "kvm" || type === "cnt";
    const kind = nhit.nr ? "nr" : type;
    const image = String(nhit.image || nhit.rootfs || "").replace(/.*\//, "");
    menu.appendChild(menuHead(nhit.name, `${kind} ${image}`));
    if (guest) {
      menu.append(
        menuItem("Shell", () => openSshPanel(nhit.name, g_net, nhit, "ssh"),
                 "root, as a double-click"),
        menuItem("Console", () => openSshPanel(nhit.name, g_net, nhit),
                 type === "kvm" ? "its serial line" : ""));
      if (type === "kvm") menu.appendChild(menuItem("Desktop", () =>
        openDesktop(nhit), "its screen"));
      menu.append(menuItem("Follow a ping to…", () => walkAsk(nhit),
                           "where it passes, where it dies"), menuSep());
    }
    if (type === "a2b")
      menu.appendChild(menuItem("Tune a2b", () => openA2bPanel(nhit.name),
                                "delay, loss, rate"));
    else if (type === "sat")
      menu.appendChild(menuItem("Tune sat", () => openSatPanel(nhit.name)));
    else if (type === "lte")
      menu.appendChild(menuItem(`Tune ${kind}`, () => openLtePanel(nhit.name)));
    if (type === "sat" || type === "lte" || type === "bt")
      menuCapture(menu, nhit.sky, nhit.name, SAT_SKY_NUM);
    settingsMenu(menu, nhit);
    if (type === "kvm")
      menu.append(menuItem("Save…", () => askLine(
        `The disk of ${nhit.name}, saved on the host as`,
        `/var/lib/cloonix/${g_net}/save/${nhit.name}.qcow2`, path => {
          if (!path) return "the path of a file";
          post("/ctl/save-vm", { name: nhit.name, path });
        }), "its disk"), menuItem("Reboot", () =>
        post("/ctl/reboot-vm", { name: nhit.name })));
    if (!guest) menu.appendChild(menuSep());
    menuOfAll(menu, nhit);
    return;
  }

  // The empty canvas: what can be added.
  const kvm = g_brand === "brandkvm";
  const images = kvm ? g_images.kvm : g_images.cnt;
  const cfg = kvm ? g_kvm_cfg : g_cnt_cfg;
  if (images.length && !images.includes(cfg.image)) cfg.image = images[0];
  const again = () => buildCtxMenu(mx, my, clientX, clientY);
  const add = () => {
    const eth = Array.from({ length: cfg.nb_eth }, () => ({ type: "ethv" }));
    const body = { name: newName(cfg.name, 0), image: cfg.image,
                   nb_eth: cfg.nb_eth, eth, nb_vwif: cfg.nb_vwif || 0,
                   persistent: cfg.persistent || 0 };
    post(kvm ? "/ctl/add-vm" : "/ctl/add-cnt", Object.assign(body, kvm ?
      { cpu: cfg.cpu, mem: cfg.mem, no_qemu_ga: 0 } :
      { startup_env: cfg.startup_env, vmount: cfg.vmount }));
  };
  const top = cfg.image ? menuItem("Add " + cfg.image, add, kvm ?
      "a virtual machine" : cfg.image === "self_rootfs" ?
      "a container, of the files of the toy" : "a container")
    : menuItem("no image: cloonix get trixie, on the host", null);
  top.style.fontWeight = "600";
  menu.appendChild(top);
  if (images.length > 1) menuMore(menu, "Other image", images.map(img => {
    const it = menuItem(img, () => { cfg.image = img; again(); });
    if (img === cfg.image) it.style.color = "var(--ok)";
    return it;
  }));
  // Two kinds of machine, kvm and cnt; cnt alone when there is no kvm.
  if (!g_kvm_absent) menu.appendChild(menuItem(
    kvm ? "Containers instead" : "Virtual machines instead", () => {
      g_brand = kvm ? "brandcnt" : "brandkvm";
      again();
    }, kvm ? "cnt" : "kvm"));
  menu.append(menuItem("Options…", () => showConfigDialog(g_brand),
                       kvm ? "cpu, ram, ports" : "ports, wifi"),
              menuSep());

  const named = (kind, why) => menu.appendChild(menuItem(kind, () =>
    post("/ctl/add-" + kind, { name: newName(kind, 2) }), why));
  const counted = (kind, why, asks, dflt, min, max, keys) =>
    menu.appendChild(menuItem(kind, () => askLine(asks, dflt, t => {
      const nb = t.split(/\s+/), body = {};
      if (nb.length < min || nb.length > max || !nb.every(x => /^\d+$/.test(x)))
        return `numbers apart by spaces, as ${dflt}`;
      body.name = newName(kind, 2);
      keys.forEach((k, i) => { body[k] = +(nb[i] || 0); });
      post("/ctl/add-" + kind, body);
    }), why));
  menu.appendChild(menuItem("lan", () => {
    const name = newName("lan", 2);
    post("/ctl/add-lan", { name });
    g_pending_lans.push(name);
    if (g_last_topo) applyTopo(g_last_topo, false);
    else draw();
  }, "for three machines or more"));
  named("nat", "the internet");
  named("a2b", "a line with delay and loss");
  named("tap", "an interface of the host");
  const phys = (g_last_topo && g_last_topo.info_phy) || [];
  if (phys.length) menuMore(menu, "phy", phys.flatMap(name =>
    ["macvlan", "absorb"].map(type => menuItem(name, () =>
      post("/ctl/add-phy", { name, type }), type))));
  menu.append(menuItem("c2c", () => askLine(
    "A cable to which net? One of cloonix list", "", dest => {
      if (!dest) return "the name of a running net";
      post("/ctl/add-c2c", { name: newName("c2c", 2), dest });
    }), "a cable to another net"), menuSep());
  counted("sat", "a satellite", "A sat: gateways, terminals", "1 1", 2, 2,
          ["gateways", "terminals"]);
  counted("lte", "4G, cells and phones", "An lte: enbs, pdns, ues, and gnbs if any", "1 1 2",
          3, 4, ["enbs", "pdns", "ues", "gnbs"]);
  counted("nr", "5G, cells and phones", "An nr: gnbs, dns, ues", "1 1 2", 3, 3,
          ["enbs", "pdns", "ues"]);
  // a kvm joins it by cnf <kvm> bt=<air>
  named("bt", "a Bluetooth air");
  menu.append(menuSep(),
    menuItem("Give addresses", () => addressGive(), "to the ports that have none"),
    menuItem(g_addresses_on ? "Hide the addresses" : "Show the addresses",
             () => addressShow(!g_addresses_on)),
    menuItem("Tidy", tidyAsked, "placed again, no cable crossed"),
    menuItem("Fit the view", () => { g_has_fitted = false; reviveLayout(2); }),
    menuItem("Save the picture…", savePicture, "svg or png"),
    menuItem("Save the lab", () => labSave(teachSay), "a file, to drop here again"));
}

function openDesktop(nd) {
  send("/ctl/vnc-desktop", { name: nd.name }).then(r => r.json())
    .then(j => openVncPanel(nd.name, j.url, nd))
    .catch(e => sayNo(`Desktop of ${nd.name}: ${e.message}`));
}

// A dialog closed by a click beside it, its buttons at the end:
// [text, kind, what it does before it closes] each
function itemDialog(title) {
  const dialog = panelDialog(title);
  dialog.box.parentElement.addEventListener("click", e => {
    if (!dialog.box.contains(e.target)) dialog.close();
  });
  const buttons = list => {
    const row = el("div", ".row end");
    list.forEach(([text, kind, onClick]) => row.appendChild(
      pageButton(text, kind, () => { onClick(); dialog.close(); })));
    dialog.box.appendChild(row);
  };
  return { dlg: dialog.box, buttons };
}

// Config dialog
function showConfigDialog(brand) {
  const isKvm=brand==="brandkvm";
  const cfg=isKvm?g_kvm_cfg:g_cnt_cfg;
  const { dlg, buttons }=itemDialog(isKvm?"The next kvm":"The next cnt");

  function row(label,widget){
    const r=el("label", ".row", label);
    r.style.justifyContent="space-between";
    r.appendChild(widget); dlg.appendChild(r); return widget;
  }
  function inp(val){
    const one=el("input", ".field"); one.value=val;
    one.style.width="190px"; return one;
  }
  function spn(min,max,val){
    return Object.assign(inp(val), { type:"number", min, max });
  }

  const inpName=row("name",inp(cfg.name));
  let inpCpu,inpMem,cbPers,inpEnv;
  const MAX_ETH = 8;
  if(isKvm){
    inpCpu=row("cpu",spn(1,32,cfg.cpu));
    inpMem=row("ram, MB",spn(128,50000,cfg.mem));
  }
  const inpNbEth=row("eth, its ports",spn(0,MAX_ETH,cfg.nb_eth));
  const inpWif=row("wlan, its radios",spn(0,3,cfg.nb_vwif));
  if(!isKvm){
    cbPers=document.createElement("input"); cbPers.type="checkbox";
    cbPers.checked=!!cfg.persistent;
    row("--persistent, its files are kept",cbPers);
    inpEnv=row("startup_env",inp(cfg.startup_env));
  }

  buttons([["Cancel","",()=>{}],["OK","main",()=>{
    cfg.name=inpName.value.trim()||cfg.name;
    cfg.nb_eth=Math.max(0, Math.min(MAX_ETH, parseInt(inpNbEth.value)|0));
    cfg.nb_vwif=parseInt(inpWif.value)|0;
    if(isKvm){ cfg.cpu=parseInt(inpCpu.value)||cfg.cpu; cfg.mem=parseInt(inpMem.value)||cfg.mem; }
    else { cfg.persistent=cbPers.checked?1:0; cfg.startup_env=inpEnv.value; }
  }]]);
}

// What an item is, a line each thing.
function showNodeInfo(nd) {
  const { dlg, buttons } = itemDialog(nd.name), f = nd.vm_config_flags || 0;
  const line = (name, value) => {
    const row = el("div", ".row"), told = el("span", "overflow-wrap:anywhere;", value);
    row.append(el("span", "flex:0 0 76px;color:var(--soft);", name), told);
    if (value) dlg.appendChild(row);
  };
  const kvm = nd.type === "kvm", cnt = nd.type === "cnt";
  line("kind", kvm ? "kvm, a virtual machine" : cnt ? "cnt, a container" :
               nd.nr ? "nr" : nd.type);
  if (cnt) line("image", nd.image);
  if (kvm) {
    line("image", nd.rootfs_used || nd.rootfs);
    if (f & VMF_DERIVED_BACKING) line("over", nd.rootfs_backing);
    line("cpu, ram", `${nd.cpu}, ${nd.mem} MB`);
    line("more", [[VMF_NO_REBOOT, "no reboot"], [0x80, "a cdrom"], [0x100, "a disk"],
                  [0x200, "no qemu guest agent"]].filter(([bit]) => f & bit)
                                                  .map(one => one[1]).join(", "));
  }
  if (kvm || cnt) {
    line("its files", (kvm ? f & VMF_PERSISTENT : nd.persistent) ?
                      "kept, --persistent" : "lost when it goes");
    line("vm_id", nd.vm_id);
  }
  line("ports", [...Array(nd.nb_eth).keys()].filter(i => itemSlot(nd, i))
    .map(i => (portItf(nd, i) + (edgeOf(nd, i) ? " on " + edgeOf(nd, i).lan : "")).trim())
    .filter(Boolean).join(", "));
  buttons([["Close", "main", () => {}]]);
}

function startDrag(obj, wx, wy) {
  dragging=obj;
  runLayout();
  dragOffX = obj.x - wx;
  dragOffY = obj.y - wy;
}

const PAGE_BUILD = "__JS_BUILD__";

const BEAT_DEAD_MS = 4000;

let g_last_beat = Date.now();
let g_overlay = null;
let g_topo_ws = null, g_images_ws = null;
let g_dead_confirm = 0;

let g_srv_build = null;

function overlayShow(title, detail) {
  if (!g_overlay) {
    g_overlay = document.createElement("div");
    g_overlay.id = "overlay";
    g_overlay.innerHTML = '<div id="ovl-t"></div><div id="ovl-d"></div>';
    document.body.appendChild(g_overlay);
  }
  g_overlay.querySelector("#ovl-t").textContent = title;
  g_overlay.querySelector("#ovl-d").innerHTML = detail;
  g_overlay.style.display = "flex";
}

// The net does not answer: said first, with what starts it, then emptied.
let g_lost_net = "&lt;net&gt;";
function lostShow(title, why) {
  g_lost_net = g_net || g_lost_net;
  overlayShow(title, `${why}<br><br>if the net was stopped, this starts it: ` +
              `<b>cloonix start ${g_lost_net}</b><br>the page comes back by itself`);
  try { clearServerState(); } catch (e) { console.error("clear failed", e); }
}

function overlayHide() {
  if (g_overlay) g_overlay.style.display = "none";
}

setInterval(() => {
  const silent = Date.now() - g_last_beat;
  if (silent <= BEAT_DEAD_MS) { g_dead_confirm = 0; return; }

  // Silence is not always the server's.
  const open = g_topo_ws && g_topo_ws.readyState === WebSocket.OPEN;
  if (open && g_dead_confirm < 1) { g_dead_confirm++; return; }
  g_dead_confirm = 0;

  lostShow("UNABLE TO CONNECT", "no answer from the cloonix server for " +
                                Math.floor(silent / 1000) + " seconds");
  // a websocket open and silent, its peer lost with no word: a new one is made
  [g_topo_ws, g_images_ws].forEach(ws => {
    if (ws && ws.readyState === WebSocket.OPEN) ws.close();
  });
}, 1000);

// WebSocket connections: a server still starting is not a failure.
const SRV_DOWN_BEATS    = 4;     // beats of srv:0 before believing it
const RECONNECT_MIN_MS  = 250;   // first retry, then doubling
const RECONNECT_MAX_MS  = 3000;
const RECONNECT_QUIET_MS = 1500; // a disconnect shorter than this says nothing

let g_srv_down_count = 0;
let g_reconnect_ms = RECONNECT_MIN_MS;
let g_reconnect_overlay_timer = null;

// A browser delays a websocket to a host:port where websockets failed,
// firefox up to a minute: fetch, not delayed, waits for the server first.
function whenServerUp(connect, ms) {
  setTimeout(() => {
    fetch("/favicon.ico", {cache: "no-store"}).then(() => connect(),
      () => whenServerUp(connect, Math.min(ms * 2, RECONNECT_MAX_MS)));
  }, ms);
}

// what the server said of a cnf, to the panel or the dialog that sent it
const ANSWERS = {
  a2b_answer: (ok, txt) => a2bAnswer(ok, txt),
  sat_answer: (ok, txt) => satAnswer(ok, txt),
  lte_answer: (ok, txt) => lteAnswer(ok, txt),
  map_answer: (ok, txt) => mapAnswer(ok, txt),
  setting_answer: (ok, txt) => settingAnswer(ok, txt),
};

// The net and the state of its link, in the header.
function statusSay(trouble) {
  if (trouble !== undefined) statusEl.trouble = trouble;
  const text = statusEl.trouble || g_net || "connected";
  if (statusEl.textContent !== text) statusEl.textContent = text;
  statusEl.className = statusEl.trouble ? "bad" : "";
}

function connectTopo() {
  const ws=new WebSocket(wsUrl("/topo"));
  g_topo_ws = ws;
  ws.addEventListener("open",()=>{
    statusSay("");
    g_last_beat = Date.now();
    g_cleared = false;
    g_reconnect_ms = RECONNECT_MIN_MS;
    if (g_reconnect_overlay_timer !== null) {
      clearTimeout(g_reconnect_overlay_timer);
      g_reconnect_overlay_timer = null;
    }
  });
  ws.addEventListener("message",ev=>{
    // any message is proof of life, not only the beat
    g_last_beat = Date.now();
    try {
      const m=JSON.parse(ev.data);
      if(m.type==="beat") {
        if (m.bld) {
          if (g_srv_build === null)
            g_srv_build = m.bld;
          else if (g_srv_build !== m.bld) {
            overlayShow("RELOAD THIS PAGE",
              "the cloonix server has been rebuilt since this page was " +
              "loaded<br><br>this page is still running the older " +
              "javascript<br>press <b>ctrl-shift-R</b> to pick up the new " +
              "one<br><br><span>page: " +
              g_srv_build + " &nbsp;&nbsp; server: " + m.bld + "</span>");
            return;
          }
        }
        if (m.srv !== 0) {
          g_srv_down_count = 0;
          overlayHide();
          // emptied: the topology comes with a new websocket, or on a change
          if (g_cleared) ws.close();
          placesCheck();
        }
        else if (++g_srv_down_count >= SRV_DOWN_BEATS)
          lostShow("NET IS DOWN", "the web server answers, the net behind it does not");
        return;
      }
      if(m.type==="topo") applyTopo(m, true);
      else if(m.type==="activity") {
        (m.evts||[]).forEach(e => setActivity(e.name, e.num, e.ptx, e.prx));
      }
      else if(m.type==="usage") {
        (m.evts||[]).forEach(e => setUsage(e.name, e.ram, e.cpu));
      }
      else if(m.type==="traffic") {
        // Feed any open plot (cr-traffic.js).
        (m.evts||[]).forEach(e => trafficFeed(e.name, e.num, e.ms, e.btx, e.brx));
      }
      else if(m.type==="webshark_error") {
        // Capture refused by the switch: close the panel rather than wait for ever.
        const p = g_webshark_panels[`${m.name}_${m.num}`];
        if (p && p.refused) p.refused();
      }
      else if(ANSWERS[m.type]) ANSWERS[m.type](m.ok, m.txt || "");
      else if(m.type==="vmstate") {
        g_vm_states[m.name] = m.state;
        drawSoon();
      }
      else if(m.type==="itempos") applyItemPos(m.name, m.x, m.y);
      else if(m.type==="itemposeth") applyItemPosEth(m.name, m.num, m.deg);
      else if(m.type==="itemnote") applyItemNote(m.name, m.txt);
      else if(m.type==="pending_lans"){
        g_pending_lans = m.lans||[];
        // Re-apply the last real topo so nodes are never lost
        if (g_last_topo) applyTopo(g_last_topo, false);
        else draw();
      }
      else console.error("topo message of no known type:", m.type);
    } catch(e){ console.error("topo message handling failed:", e, ev.data && ev.data.slice ? ev.data.slice(0,200) : ev.data); }
  });
  ws.addEventListener("close",()=>{
    statusSay("reconnecting…");
    // The overlay is not raised on the spot.
    if (g_reconnect_overlay_timer === null) {
      g_reconnect_overlay_timer = setTimeout(() => {
        g_reconnect_overlay_timer = null;
        lostShow("UNABLE TO CONNECT", "the connection to the cloonix server was closed");
      }, RECONNECT_QUIET_MS);
    }
    whenServerUp(connectTopo, g_reconnect_ms);
    g_reconnect_ms = Math.min(g_reconnect_ms * 2, RECONNECT_MAX_MS);
  });
  ws.addEventListener("error",()=>ws.close());
}

// trixie, the plain one, is proposed first, the others by name
function imageOrder(list) {
  const later = name => !/^trixie(\.|$)/.test(name);
  return (list || []).sort((a, b) => later(a) - later(b) || tidyNames(a, b));
}

function connectImages() {
  const ws=new WebSocket(wsUrl("/images"));
  g_images_ws = ws;
  ws.addEventListener("message",ev=>{
    try {
      const m=JSON.parse(ev.data);
      if(m.type==="images"){
        g_images.kvm=imageOrder(m.kvm); g_images.cnt=imageOrder(m.cnt);
        g_kvm_absent=!!m.kvm_absent;
        // no kvm, or at first containers alone: a container is proposed
        if(g_kvm_absent || (!g_kvm_cfg.image&&!g_images.kvm.length&&
                            !g_cnt_cfg.image&&g_images.cnt.length))
          g_brand="brandcnt";
        if(!g_kvm_cfg.image&&g_images.kvm.length) g_kvm_cfg.image=g_images.kvm[0];
        if(!g_cnt_cfg.image&&g_images.cnt.length) g_cnt_cfg.image=g_images.cnt[0];
      }
    } catch(e){ console.error("images message handling failed:", e); }
  });
  ws.addEventListener("close",()=>whenServerUp(connectImages,5000));
  ws.addEventListener("error",()=>ws.close());
}

function zoomAt(factor, sx, sy) {
  const nz = Math.max(ZOOM_MIN, Math.min(ZOOM_MAX, g_zoom * factor));
  g_pan_x = sx - (sx - g_pan_x) * (nz / g_zoom);
  g_pan_y = sy - (sy - g_pan_y) * (nz / g_zoom);
  g_zoom  = nz;
  drawSoon();
}

// A finger on the canvas as the mouse: a tap clicks, two make a double click,
// one held opens the menu, one that moves takes the item under it or the whole
// drawing, two of them zoom.
const HOLD_MS = 500, TWICE_MS = 350, FINGER = 10;
function touchAsMouse() {
  let from = null, at = null, button = -1, hold = null, tap = null, apart = 0;
  const far = (a, b) => Math.hypot(a.clientX - b.clientX, a.clientY - b.clientY);
  const fire = (type, p, b) => canvas.dispatchEvent(new MouseEvent(type,
    { clientX: p.clientX, clientY: p.clientY, button: b, bubbles: true,
      cancelable: true }));
  const stop = () => {
    clearTimeout(hold);
    if (button >= 0) fire("mouseup", at, button);
    from = null; button = -1;
  };
  canvas.addEventListener("touchstart", e => {
    e.preventDefault();
    stop();
    apart = e.touches.length === 2 ? far(e.touches[0], e.touches[1]) : 0;
    if (e.touches.length > 1) return;
    from = at = e.touches[0];
    hold = setTimeout(() => {
      const p = from;
      from = null;
      fire("contextmenu", p, 2);
    }, HOLD_MS);
  }, { passive: false });
  canvas.addEventListener("touchmove", e => {
    e.preventDefault();
    const r = canvas.getBoundingClientRect();
    if (apart && e.touches.length === 2) {
      const [a, b] = e.touches, now = far(a, b);
      zoomAt(now / apart, (a.clientX + b.clientX) / 2 - r.left,
             (a.clientY + b.clientY) / 2 - r.top);
      apart = now;
      return;
    }
    if (!from) return;
    at = e.touches[0];
    if (button < 0) {
      if (far(from, at) < FINGER) return;
      clearTimeout(hold);
      const w = screenToWorld(from.clientX - r.left, from.clientY - r.top);
      button = ethAt(w.x, w.y) || lanAt(w.x, w.y) || nodeAt(w.x, w.y) ? 0 : 1;
      fire("mousedown", from, button);
    }
    fire("mousemove", at, button);
  }, { passive: false });
  canvas.addEventListener("touchend", e => {
    e.preventDefault();
    const p = from, taps = p && button < 0;
    stop();
    if (!taps) return;
    fire("mousedown", p, 0);
    fire("mouseup", p, 0);
    if (tap && Date.now() - tap.when < TWICE_MS && far(tap.p, p) < 3 * FINGER) {
      fire("dblclick", p, 0);
      tap = null;
    } else tap = { when: Date.now(), p };
  }, { passive: false });
  canvas.addEventListener("touchcancel", stop);
}

// Init
document.addEventListener("DOMContentLoaded",()=>{
  canvas=document.getElementById("topo-canvas");
  ctx=canvas.getContext("2d");
  statusEl=document.getElementById("status");
  if(!canvas||!ctx||!statusEl){ console.error("DOM elements not found"); return; }
  g_touch = matchMedia("(pointer: coarse)").matches;

  setInterval(() => {
    const s = (Date.now() - g_last_beat) / 1000;
    statusEl.title = "the last word of the server " + s.toFixed(1) +
                     " s ago, the page built " + PAGE_BUILD;
    if (!statusEl.trouble || /^no word/.test(statusEl.trouble))
      statusSay(s > 2.5 ? `no word for ${Math.round(s)} s` : "");
  }, 500);

  // the wheel zooms where the mouse is, a notch of 100 pixels or 3 lines, the
  // small steps of a touchpad as they come
  canvas.addEventListener("wheel", e=>{
    e.preventDefault();
    const r = canvas.getBoundingClientRect();
    const lines = e.deltaMode !== 0;          // firefox: read before deltaY
    const notch = e.deltaY / (lines ? 3 : 100);
    zoomAt(1.12 ** -Math.max(-2, Math.min(2, notch)), e.clientX - r.left,
           e.clientY - r.top);
  }, { passive: false });
  touchAsMouse();

  // The ground dragged, or the middle button anywhere, moves the drawing:
  // { x, y } from where, { px, py } the pan it had, far: no mere click.
  let pan = null;
  const panFrom = e => { pan = { x: e.clientX, y: e.clientY, px: g_pan_x,
                                 py: g_pan_y, far: false }; };

  // Track mousedown world position to distinguish click from drag; a click
  // counts when it began on the canvas, not in a panel or a dialog over it
  let mdWorldX = 0, mdWorldY = 0, mdCanvas = false;
  let dragFar = false;            // the item held has left its place

  function movedFromPress(w) {
    const tol=5/g_zoom;
    return Math.abs(w.x-mdWorldX)>tol || Math.abs(w.y-mdWorldY)>tol;
  }

  // Let go, by a release or by leaving the canvas: where the user put it is
  // where dump commands must put it back.
  function letGo(moved) {
    const d = dragging;
    dragging = null;
    if (!d) return;
    if (d.type !== "ethrot") moved = dragFar;
    if (!moved) { if (d.type !== "ethrot") draw(); return; }
    if (d.type === "ethrot") {
      const w = g_wire;
      if (!wireDrop()) {
        if (w) d.node.ethRot = Math.atan2(w.y-d.node.y, w.x-d.node.x) - d.slotAngle;
        reportNodeEths(d.node);
      }
      draw();
      return;
    }
    d.vx = 0; d.vy = 0;
    if (g_tidied) tidyRoom(d);
    reviveLayout(120);
    reportItemPos(d);
  }

  canvas.addEventListener("mousedown", e=>{
    if(e.button===1){
      e.preventDefault();
      panFrom(e);
      return;
    }
    if(e.button!==0) return;
    const r=canvas.getBoundingClientRect();
    const w=screenToWorld(e.clientX-r.left, e.clientY-r.top);
    mdWorldX=w.x; mdWorldY=w.y; mdCanvas=true;
    dragFar = false;

    const border = panelBorderAtScreen(e.clientX, e.clientY);
    if (border) { border.panel._take(); border.panel._resize(e, border.dir); return; }
    const barPnl = panelBarAtScreen(e.clientX, e.clientY);
    if (barPnl) { barPnl._take(); barPnl._drag(e); return; }

    const hitEth = g_selected_lan ? null : ethAt(w.x,w.y);
    const hitLan = lanAt(w.x,w.y);
    const hitNode = nodeAt(w.x,w.y);
    const onTopo = hitEth || hitLan || hitNode;
    if (onTopo) {
      lowerAllPanels();
    } else {
      const pnl = panelAtScreen(e.clientX, e.clientY);
      if (pnl) { pnl._take(); e.preventDefault(); return; }
      lowerAllPanels();
      panFrom(e);
      return;
    }
    if(hitEth){
      const nd=hitEth.node;
      // Offset between the grabbed eth's current angle and its "slot" angle,
      // so the dot follows the mouse exactly while others stay evenly spaced.
      const slotAngle = (2*Math.PI*hitEth.ethIdx)/(nd.nb_eth||1) - Math.PI/2;
      dragging = { type:"ethrot", node:nd, slotAngle, num:hitEth.ethIdx,
                   was:nd.ethRot };
      return;
    }
    if(hitLan){ startDrag(hitLan,w.x,w.y); return; }
    if(hitNode){ startDrag(hitNode,w.x,w.y); return; }
  });

  // The canvas in a selection of the page, as a double click leaves it: the
  // browser would drag the text and keep the release, the item left half way.
  document.addEventListener("dragstart", e => {
    if (dragging || pan || e.target.nodeName === "CANVAS") e.preventDefault();
  });

  document.addEventListener("mousemove", e=>{
    // a release that never came here, another window had it; a finger says no
    // button
    if ((dragging || pan) && e.isTrusted && !e.buttons) {
      g_wire = null;
      letGo(true);
      pan = null;
    }
    if (pan) {
      const dx = e.clientX - pan.x, dy = e.clientY - pan.y;
      if (!pan.far && Math.hypot(dx, dy) < 4) return;
      pan.far = true;
      canvas.style.cursor = "grabbing";
      g_pan_x = pan.px + dx;
      g_pan_y = pan.py + dy;
      drawSoon();
      return;
    }
    if(!dragging) return;
    const r=canvas.getBoundingClientRect();
    const w=screenToWorld(e.clientX-r.left, e.clientY-r.top);
    if(dragging.type==="ethrot"){
      // along its machine a port turns, away from it a cable comes out
      const nd = dragging.node;
      if (!movedFromPress(w)) return;
      nd.ethRot = wireMove(nd, dragging.num, w.x, w.y) ? dragging.was :
                  Math.atan2(w.y-nd.y, w.x-nd.x) - dragging.slotAngle;
      runLayout();
      drawSoon();
      return;
    }
    // a click does not move it: another page may be placing it
    if (!dragFar && !movedFromPress(w)) return;
    dragFar = true;
    dragging.x=w.x+dragOffX;
    dragging.y=w.y+dragOffY;
    if (g_tidied) tidyLinks(dragging);
    drawSoon();
  });

  document.addEventListener("mouseup", e=>{
    const panned = pan && pan.far;
    pan = null;
    if (e.button === 1) return;
    if(e.button!==0){
      if (!(dragging && dragging.x !== undefined && dragging.type !== "ethrot"))
        dragging = null;
      return;
    }
    const r=canvas.getBoundingClientRect();
    const w=screenToWorld(e.clientX-r.left, e.clientY-r.top);
    const moved = movedFromPress(w);
    const click = mdCanvas && !moved && !panned;
    mdCanvas = false;
    letGo(moved);
    // on an empty net the left button is for its menu too
    if (click && !wireClick(w.x, w.y) && !g_menu_shut && !g_nodes.length &&
        !g_lans.length) openMenu(w, e);
  });

  canvas.addEventListener("dblclick",e=>{
    const r=canvas.getBoundingClientRect();
    const w=screenToWorld(e.clientX-r.left, e.clientY-r.top);
    handleDblClick(w.x,w.y);
  });

  canvas.addEventListener("mouseleave",e=>{
    g_hover = null;
    const r=canvas.getBoundingClientRect();
    letGo(movedFromPress(screenToWorld(e.clientX-r.left, e.clientY-r.top)));
    pan = null;
  });

  // The mouse alone: over a port or the border of a panel under the canvas,
  // its cursor says that it can be taken; a cable begun follows it.
  canvas.addEventListener("mousemove", e => {
    if (e.buttons) return;
    const r = canvas.getBoundingClientRect();
    const w = screenToWorld(e.clientX - r.left, e.clientY - r.top);
    const b = panelBorderAtScreen(e.clientX, e.clientY);
    canvas.style.cursor = b ? getComputedStyle(b.panel.querySelector(
      `[data-rdir="${b.dir}"]`)).cursor : ethAt(w.x, w.y) ? "crosshair" : "";
    hoverAt(w.x, w.y);
    if (!g_wire) return;
    Object.assign(g_wire, w, { to: wireTarget(w.x, w.y) });
    drawSoon();
  });
  document.addEventListener("keydown", e => {
    if (ctxMenu) menuKey(e);
    if (e.key !== "Escape") return;
    if (!(g_wire || g_selected_lan || ctxMenu || g_walk)) {
      const last = [...document.querySelectorAll(".window")].pop();
      if (last && !e.target.closest(".veil,.panel,input,textarea")) last.close();
      return;
    }
    if (!ctxMenu && g_walk) walkClose();
    removeCtxMenu();
    g_wire = g_selected_lan = null;
    draw();
  });

  // w: where in the drawing, what is added goes there
  function openMenu(w, e) {
    g_click_x = w.x; g_click_y = w.y;
    buildCtxMenu(w.x, w.y, e.clientX, e.clientY);
  }

  canvas.addEventListener("contextmenu",e=>{
    e.preventDefault();
    g_wire = null;
    removeCtxMenu();
    const r=canvas.getBoundingClientRect();
    const w=screenToWorld(e.clientX-r.left, e.clientY-r.top);
    if (dragging && dragging.x !== undefined && dragging.type !== "ethrot") {
      const it = dragging;
      it._locked = true;
      it.vx = 0; it.vy = 0;
      dragging = null;
      reportItemPos(it);
      draw();
      return;          // no menu — the gesture's whole purpose was to lock
    }
    openMenu(w, e);
  });

  resize();
  // the window, or a header on two lines
  new ResizeObserver(resize).observe(canvas.parentElement);
  connectTopo();
  connectImages();
});


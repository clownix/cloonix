// check_canvas.js - the drawing of the canvas, run in node with a context
// that records: the colours of the two grounds, their contrast; a cut cable
// dashed and red, a whole one not; the picture of
// the net, an svg framed on its items, each named, every name escaped, the
// addresses a lab gives beside their interfaces, the view put back, the files
// named; the tar of a
// lab dropped read by the tar of the host, what it says of itself; an empty
// net says its gestures, a finger on the canvas is the mouse; the button
// Traffic, the rate written on a cable; one frame
// asked for a burst of leds, none once the layout rests, a drag waking it; a
// name of the canvas taken by an item skipped. A cable drawn from a port to
// another makes a lan of the two names, to a lan, a cable or a machine joins
// it; each request of the page as the line of cloonix that does it; what is
// deleted kept first and applied again by an undo; what a terminal tells of
// what it has shown; a ping followed, its road
// and the place where it is lost; a note cut in lines; the table of who reaches whom. Then the page
// of webshark: a /
// typed in a box stays in it, a filter refused leaves the rows, those of the
// view alone are in the page. Run by
// check_tree.sh where node is; no browser, no server.
//     check_canvas.js picture <dir>    the messages of /topo on its input, one
// a line: the svg the scripts of dir make of them (sub_web_ws_topo.py)
"use strict";
const fs = require("fs");
const vm = require("vm");
const path = require("path");

const JS = path.join(__dirname, "..", "cloonix", "cloonsrc", "jscloonix",
                     "jscloonix");
const calls = [];

function fail(why) {
  console.log("check_canvas.js: " + why);
  process.exit(1);
}

// a 2d context: every call and every setting recorded with its canvas
function context(tag) {
  return new Proxy({}, {
    get(t, k) {
      if (k in t) return t[k];
      return (...a) => { calls.push([tag, k, a]); return { width: 10 }; };
    },
    set(t, k, v) { t[k] = v; calls.push([tag, "=" + k, v]); return true; },
  });
}

function element(t) {
  return { style: { setProperty() {} }, dataset: {}, children: [],
           classList: { add() {}, toggle() {} }, offsetHeight: 0, click() {}, remove() {},
           appendChild() {}, append() {}, prepend() {}, replaceChildren() {},
           setAttribute() {}, focus() {}, addEventListener() {} };
}

const box = {
  console, Math, Date, JSON, Set, Map, Object, Array, String, Number, Proxy,
  setTimeout: () => 0, clearTimeout: () => 0, setInterval: () => 0,
  requestAnimationFrame: () => 0, cancelAnimationFrame: () => 0,
  fetch: () => ({ then() { return this; }, catch() { return this; } }),
  window: { innerWidth: 1200, innerHeight: 800, addEventListener() {} },
  performance: { now: () => 0 }, Option: class {},
  btoa: x => Buffer.from(x, "latin1").toString("base64"),
  document: {
    addEventListener() {}, documentElement: element(),
    getElementById(id) { return (id === "header") ? element() : null; },
    querySelectorAll() { return []; }, createElement: element,
    body: { appendChild() {}, contains() { return true; } },
  },
};
vm.createContext(box);
const pictureOnly = process.argv[2] === "picture";
for (const f of ["cr-topo-core.js", "cr-notes.js", "cr-topo-draw.js",
                 "cr-tidy.js", "cr-wire.js", "cr-topo-menu.js", "cr-traffic.js", "cr-lab.js",
                 "cr-teach.js", "cr-walk.js", "cr-address.js", "cr-reach.js",
                 "cr-picture.js"])
  vm.runInContext(fs.readFileSync(path.join(pictureOnly ? process.argv[3] : JS,
                                            f), "utf8"), box, { filename: f });
box.__context = context;
box.__calls = calls;
vm.runInContext(`
  updatePanelPositions = reapDeadPanels = function () {};
  sayNo = m => __calls.push(["alert", m]);
  canvas = { width: 1000, height: 700,
             parentElement: document.createElement("div") };
  ctx = __context("screen");
`, box);
if (pictureOnly) {
  box.__lines = fs.readFileSync(0, "utf8").split("\n").filter(l => l);
  console.log(vm.runInContext(`
    __lines.map(JSON.parse).forEach(m => {
      if (m.type === "topo") applyTopo(m, true);
      if (m.type === "itemnote") applyItemNote(m.name, m.txt);
    });
    pictureSvg(LOOK_PAPER, {})`, box));
  process.exit(0);
}
vm.runInContext(`
  g_zoom = 0.7; g_pan_x = 33; g_pan_y = 12; g_net = "nemo";
  g_nodes = [{ name: "cnt1", type: "cnt", nb_eth: 1, etype: ["eths"],
               down: [1], x: -250, y: 0, r: CNT_R },
             { name: "cnt2", type: "cnt", nb_eth: 1, etype: ["ethv"],
               down: [0], x: 250, y: 40, r: CNT_R }];
  g_lans = [{ name: "lan1", x: 0, y: 0 }];
  g_edges = [{ name: "cnt1", num: 0, lan: "lan1" },
             { name: "cnt2", num: 0, lan: "lan1" }];
  draw();
`, box);

// each text on each ground, what is written on an item on its fill: 4.5; the
// edge of an item and a cable on the ground: 3
const light = h => [1, 3, 5].map(i => parseInt(h.substr(i, 2), 16) / 255)
  .map(v => v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4)
  .reduce((sum, v, i) => sum + v * [0.2126, 0.7152, 0.0722][i], 0);
const contrast = (a, b) => (Math.max(light(a), light(b)) + 0.05) /
                           (Math.min(light(a), light(b)) + 0.05);
let pairs = 0;
Object.entries(vm.runInContext("LOOKS", box)).forEach(([name, look]) => {
  const want = (a, b, least, what) => {
    pairs++;
    if (contrast(a, b) < least)
      fail(`${name}: ${what} has a contrast of ` + contrast(a, b).toFixed(2) +
           `, ${least} wanted`);
  };
  for (const text of ["ink", "soft", "accent", "ok", "warn", "bad", "act"])
    for (const ground of ["ground", "panel", "raised", "well"])
      want(look[text], look[ground], 4.5, `${text} on ${ground}`);
  want(look.ink, look.okfill, 4.5, "a button that does");
  want(look.ink, look.badfill, 4.5, "a button that erases");
  Object.entries(look).filter(([, c]) => Array.isArray(c)).forEach(([kind, c]) => {
    want(c[2], c[0], 4.5, `what is on ${kind}`);
    want(c[1], look.ground, 3, `the edge of ${kind}`);
  });
  want(look.cable, look.ground, 3, "a cable");
  want(look.air, look.ground, 3, "an air");
});
console.log(pairs + " pairs of colours read, 4.5 of contrast for a text");

const on = (tag, what) => calls.filter(c => c[0] === tag && c[1] === what);
// the screen: one cable dashed and red, the other solid and blue
const dashes = on("screen", "setLineDash").filter(c => c[2][0].length);
if (dashes.length !== 1)
  fail(dashes.length + " dashed lines on the screen, the cut cable alone wanted");
const LOOK = vm.runInContext("LOOKS.dark", box);
if (!on("screen", "=strokeStyle").some(c => c[2] === LOOK.bad))
  fail("the cut cable is not red");
if (!on("screen", "=strokeStyle").some(c => c[2] === LOOK.cable))
  fail("the whole cable has not its colour");

// the button Traffic: 10 MB in a second on cnt2, then a second of silence
const rates = () => {
  calls.length = 0;
  vm.runInContext("draw();", box);
  return [Math.max(...on("screen", "=lineWidth").map(c => c[2] * 0.7)),
          on("screen", "fillText").map(c => c[2][0]).filter(
            t => / .?B\/s$/.test(t)).join()];
};
vm.runInContext(`for (let i = 0; i <= 10; i++)
                   trafficFeed("cnt2", 0, 1000 + i * 100, 4e5, 6e5);`, box);
if (rates()[1])
  fail("a rate is drawn with the button Traffic off");
vm.runInContext(`g_cable_rates = {}; g_nodes[1].etype = ["eths"];
                 for (let i = 0; i <= 10; i++)
                   trafficFeed("cnt2", 0, 1000 + i * 100, i ? 4e5 : 0,
                               i ? 6e5 : 0);`, box);
const busy = rates();
if (busy[1] !== "9.54 MB/s" || Math.abs(busy[0] - 5) > 0.01)
  fail("10 MB/s on a cable is drawn " + busy + ", 5,9.54 MB/s wanted");
vm.runInContext(`trafficFeed("cnt2", 0, 3100, 0, 0);`, box);
if (rates()[1])
  fail("a cable at rest keeps its rate: " + rates());
vm.runInContext(`g_nodes[1].etype = ["ethv"];
                 trafficFeed("cnt2", 0, 4200, 9e6, 0);`, box);
if (rates()[1])
  fail("a port not captured any more keeps its rate");
vm.runInContext("g_cable_rates = null; g_draw_due = false;", box);
console.log("the button Traffic writes the rate of a cable and thickens it");

// the picture: every item named and escaped, nothing of the page
vm.runInContext(`g_nodes[0]._locked = g_lans[0]._locked = true;
                 applyItemNote("cnt1", '<b>&"c"');
                 g_selected_lan = "lan1"; setActivity("cnt1", 0, 1, 1);`, box);
const labText = "nodes:\n    cnt1:\nlinks:\n" +
  "    l1: [tap1, cnt1 eth2 10.0.0.1/24 fd00::1/64 gw 10.0.0.9, cnt2]\n" +
  "    l2: [cnt2 10.0.1.2/24, cnt1 10.0.1.1/24]\n" +
  "    l3: [cnt2 wlan0 10.0.2.2/24]\ncnf:\n    - x: [cnt2 10.9.9.9/9]\n";
box.__lab = labText;
const told_ip = JSON.stringify(vm.runInContext("labAddresses(__lab)", box));
if (told_ip !== '{"cnt1":{"eth2":["10.0.0.1/24","fd00::1/64"],' +
                '"eth3":["10.0.1.1/24"]},"cnt2":{"eth1":["10.0.1.2/24"],' +
                '"wlan0":["10.0.2.2/24"]}}')
  fail("the addresses of a lab are read as " + told_ip);
calls.length = 0;
const svg = vm.runInContext(
  `pictureSvg(LOOK_PAPER, { cnt1: { eth0: ["10.0.0.1/24"] } })`, box);
const view = vm.runInContext("[g_zoom, g_pan_x, g_pan_y, canvas.width, " +
                             "ctx instanceof SvgPen, g_look.live, " +
                             "g_labels.length]", box);
if (JSON.stringify(view) !== "[0.7,33,12,1000,false,true,0]")
  fail("the view is not put back after the picture: " + JSON.stringify(view));
for (const one of ["<title>cnt1</title>", "<title>cnt2</title>",
                   "<title>lan1</title>", ">10.0.0.1/24</text>",
                   ">&#60;b&#62;&#38;&#34;c&#34;</text>",
                   'fill="#ffffff"/>', 'stroke-dasharray="6 5"'])
  if (!svg.includes(one))
    fail("the picture has not " + one + "\n" + svg);
if (/<script|<foreignObject|\son\w+=|href|\u{1F512}|NaN|undefined/u.test(svg))
  fail("the picture holds what it must not\n" + svg);
if ((svg.match(/stroke-dasharray/g) || []).length !== 1)
  fail("the picture does not draw the cut cable alone dashed");
// framed on what is drawn: cnt1 on its left, cnt2 on its right
const R = vm.runInContext("[CNT_R + PICTURE_MARGIN, ETH_R]", box);
const size = /width="(\d+)" height="(\d+)" viewBox="(-?\d+) /.exec(
  vm.runInContext("pictureSvg(LOOK_PAPER, {})", box));
if (Math.abs(+size[1] - 500 - 2 * R[0]) > 20 ||
    Math.abs(+size[3] + 250 + R[0]) > 10)
  fail("the picture is " + size[0] + ", some " + (500 + 2 * R[0]) + " wide wanted");
if (!/^cloonix-nemo-\d{4}-\d\d-\d\d-\d{6}\.svg$/.test(
      vm.runInContext(`pictureName("svg")`, box)))
  fail("the picture is named " + vm.runInContext(`pictureName("svg")`, box));
const dark = vm.runInContext("pictureSvg(LOOK_NIGHT, {})", box);
if (!dark.includes(`fill="${LOOK.ground}"/>`) || dark.includes("10.0.0.1"))
  fail("the picture on a dark ground with no address\n" + dark);
if (calls.some(c => c[0] === "alert" || c[0] === "screen"))
  fail("the picture draws on the screen, or an alert: " +
       calls.find(c => c[0] === "alert" || c[0] === "screen"));
vm.runInContext(`g_selected_lan = null; applyItemNote("cnt1", "");
                 g_nodes[0]._locked = g_lans[0]._locked = false;
                 g_draw_due = false;`, box);
console.log("the canvas draws a cut cable dashed and red, its picture is an " +
            "svg of " + size[1] + "x" + size[2] + " that names each item");

// the frames asked, played by hand
let frames = [];
box.requestAnimationFrame = f => frames.push(f);
const play = () => { const f = frames; frames = []; f.forEach(g => g()); };
const run = s => vm.runInContext(s, box);
run(`for (let i = 0; i < 60; i++) setActivity("cnt" + i, 0, 1, 1);`);
if (frames.length !== 1)
  fail(frames.length + " frames asked for the leds of 60 eths, 1 wanted");
play();
run(`g_has_fitted = true;
     applyTopo({ type: "topo", net: "nemo",
                 cnt: [{ name: "cnt1", nb_eth: 1 }, { name: "Cnt1", nb_eth: 1 }],
                 endp: [{ name: "x", kind: "tap" }],
                 edge: [{ name: "cnt1", num: 0, lan: "lan1" }] }, true);`);
run(`g_selected_lan = "lan1"; applyTopo(g_last_topo, true);`);
if (run("g_lans.map(l => l.name).join() + g_selected_lan") !== "lan1lan1")
  fail("a lan selected is not kept by the next topology");
let turns = 0;
while (frames.length && turns < 20000) { play(); turns++; }
if (frames.length)
  fail("the layout still asks frames after " + turns);
run("startDrag(g_nodes[0], 0, 0);");
if (frames.length !== 1)
  fail("a drag does not wake the layout");
frames = [];
if (run(`newName("Cnt", 0) + newName("lan", 2)`) !== "Cnt2lan01")
  fail("the names proposed beside a Cnt1 are not Cnt2 and lan01");
run(`applyTopo({ type: "topo", net: "nemo",
                 cnt: [{ name: "x", nb_eth: 0 },
                       { name: "constructor", nb_eth: 0 }] }, true);`);
if (run("g_nodes.map(n => n.type + n.name).join()") !== "cntx,cntconstructor")
  fail("a tap x then a cnt x, or a cnt constructor, drawn as " +
       run("g_nodes.map(n => n.type + n.name).join()"));
console.log("the canvas asks one frame for 60 leds and none at rest, after " +
            turns);

// a net emptied says what to do, a finger on the canvas is the mouse
calls.length = 0;
run(`applyTopo({ type: "topo", net: "nemo" }, true);`);
if (!on("screen", "fillText").some(c => /^right-click here/.test(c[2][0])))
  fail("an empty net does not say its gestures");
Object.assign(box, { __on: {}, __sent: [], __later: null,
  setTimeout: f => { box.__later = f; return 1; },
  clearTimeout: () => { box.__later = null; },
  MouseEvent: class { constructor(t, o) { this.of = t + o.button; } } });
run(`canvas.addEventListener = (k, f) => { __on[k] = f; };
     canvas.dispatchEvent = e => __sent.push(e.of);
     canvas.getBoundingClientRect = () => ({ left: 0, top: 0 });
     touchAsMouse();`);
const finger = (kind, ...at) => box.__on["touch" + kind]({
  preventDefault() {}, touches: at.map(([x, y]) => ({ clientX: x, clientY: y })) });
const sent = () => box.__sent.splice(0).join(" ");
finger("start", [50, 50]); finger("end");
finger("start", [52, 50]); finger("end");
if (sent() !== "mousedown0 mouseup0 mousedown0 mouseup0 dblclick0")
  fail("two taps are not two clicks and a double one");
finger("start", [50, 50]); box.__later(); finger("end");
if (sent() !== "contextmenu2")
  fail("a finger held is not the right button");
finger("start", [50, 50]); finger("move", [90, 50]); finger("end");
if (sent() !== "mousedown1 mousemove1 mouseup1")
  fail("a finger that moves on the ground does not move the drawing");
const before = run("g_zoom");
finger("start", [50, 50], [150, 50]); finger("move", [0, 50], [200, 50]);
finger("end");
if (sent() || Math.abs(run("g_zoom") / before - 2) > 0.01)
  fail("two fingers apart twice as far do not zoom by two");
console.log("an empty net says its gestures, a finger is the mouse");

// tidied: four routers in a ring, two machines, their cables crossed at first
const tidied = run(`(() => {
  const names = ["r3", "pc1", "r1", "pc2", "r4", "r2"], lans = {
    a: "pc1 r1", b: "r1 r2", c: "r2 r3", d: "r3 r4", e: "r4 r1", f: "r3 pc2" };
  const items = names.concat(Object.keys(lans)).map((name, i) =>
    ({ name, type: i < 6 ? "cnt" : undefined, x: (i * 5 % 12) * 50,
       y: (i * i % 12) * 50 }));
  const edges = Object.keys(lans).flatMap(lan =>
    lans[lan].split(" ").map(name => ({ name, lan })));
  const at = n => items.findIndex(it => it.name === n);
  const cables = edges.map(e => [at(e.name), at(e.lan)]);
  const p = tidyPlaces(items, edges, false);
  Object.assign(items[3], { _locked: true, x: 700, y: 50 });
  const around = tidyPlaces(items, edges, false);
  items.forEach(it => { it._locked = true; });
  return [tidyCrossings(items, cables) > 0, tidyCrossings(p, cables),
          p[at("pc1")].x < p[at("pc2")].x,
          Math.min(...p.flatMap((a, i) => p.slice(i + 1).map(b =>
            Math.hypot(a.x - b.x, a.y - b.y)))) > 40,
          around[3].x === 700 && tidyCrossings(around, cables),
          tidyPlaces(items, edges, false)];
})()`);
if (JSON.stringify(tidied) !== "[true,0,true,true,0,null]")
  fail("a ring of routers is tidied as " + JSON.stringify(tidied));
// a hundred routers in a square, two cables between the first two, eight
// machines on the last: placed as a square, along x and y, no cable crossed
const square = run(`(() => {
  const nd = name => ({ name, type: "cnt", r: CNT_R, x: 0, y: 0 });
  const nodes = [], lans = [], edges = [];
  const cable = (a, b) => {
    lans.push({ name: "l" + lans.length, x: 0, y: 0 });
    [a, b].forEach(i => edges.push({ name: nodes[i].name, lan: "l" + (lans.length - 1) }));
  };
  for (let i = 0; i < 100; i++) nodes.push(nd("r" + i));
  for (let i = 0; i < 100; i++) {
    if (i % 10 < 9) cable(i, i + 1);
    if (i < 90) cable(i, i + 10);
  }
  cable(0, 1);
  for (let i = 0; i < 8; i++) { nodes.push(nd("pc" + i)); cable(99, 100 + i); }
  const items = nodes.concat(lans), p = tidyPlaces(items, edges, false);
  if (!p) return "not placed";
  const at = new Map(items.map((it, i) => [it.name, p[i]]));
  const way = (a, b) => Math.abs(Math.atan2(at.get(b).y - at.get(a).y,
                                            at.get(b).x - at.get(a).x)) * 180 / Math.PI;
  const skew = [["r44", "r45"], ["r44", "r54"]].map(([a, b]) => way(a, b) % 90)
                                               .map(d => Math.min(d, 90 - d));
  const all = p.map((q, i) => ({ ...q, r: items[i].r || LINK_R }));
  return [tidyCrossings(p, edges.map(e => [items.findIndex(it => it.name === e.name),
                                           items.findIndex(it => it.name === e.lan)])),
          Math.max(...skew) < 5,
          Math.min(...all.flatMap((a, i) => all.slice(i + 1).map(b =>
            Math.hypot(a.x - b.x, a.y - b.y) - a.r - b.r))) > 10];
})()`);
if (JSON.stringify(square) !== "[0,true,true]")
  fail("a hundred routers in a square are tidied as " + JSON.stringify(square));
// 90 machines around ten lans, their routers in a ring: each on the circle of
// its lan, none over another; then held: one dragged, the others stay, a cable
// of two ends keeps its lan in the middle
const fans = run(`(() => {
  const was = [g_nodes, g_lans, g_edges, g_tidied];
  const nd = name => ({ name, type: "cnt", nb_eth: 3, r: CNT_R, x: 0, y: 0 });
  g_nodes = []; g_lans = []; g_edges = [];
  for (let i = 0; i < 100; i++) {
    const k = Math.floor(i / 10), router = i % 10 === 0;
    g_nodes.push(nd((router ? "r" : "pc") + i));
    g_edges.push({ name: g_nodes[i].name, num: 0, lan: "lan" + k });
    if (router) for (const [num, to] of [[1, k], [2, (k + 1) % 10]])
      g_edges.push({ name: "r" + i, num, lan: "bb" + to });
  }
  for (let k = 0; k < 10; k++)
    g_lans.push({ name: "lan" + k, x: 0, y: 0 }, { name: "bb" + k, x: 0, y: 0 });
  const items = g_nodes.concat(g_lans);
  tidyPlaces(items, g_edges, false).forEach((p, i) => Object.assign(items[i], p));
  let least = Infinity;
  items.forEach((a, i) => items.slice(i + 1).forEach(b => {
    least = Math.min(least, Math.hypot(a.x - b.x, a.y - b.y) - (a.r || LAN_R) -
                            (b.r || LAN_R)); }));
  const far = g_nodes.slice(1, 10).map(n =>
    Math.hypot(n.x - g_lans[0].x, n.y - g_lans[0].y));
  const round = Math.max(...far) - Math.min(...far) < 1;
  const at = items.map(it => it.x + " " + it.y), r0 = g_nodes[0];
  r0.x = g_nodes[1].x; r0.y = g_nodes[1].y;
  const bb1 = scene().lan.get("bb1"), r10 = scene().node.get("r10");
  tidyLinks(r0);
  const mid = Math.abs(bb1.x - (r0.x + r10.x) / 2) < 1;
  tidyRoom(r0);
  const moved = items.filter((it, i) => it !== r0 && at[i] !== it.x + " " + it.y)
                     .map(it => it.name);
  const out = [least > 15, round, moved.length < 8 && moved.includes("pc1"),
               mid];
  [g_nodes, g_lans, g_edges, g_tidied] = was;
  return out;
})()`);
if (JSON.stringify(fans) !== "[true,true,true,true]")
  fail("ten lans of ten machines are tidied, then one moved, as " +
       JSON.stringify(fans));
// one that grows from nothing by the lines of cloonix is, when it is quiet;
// not one the page adds to, nor one with a place given
const grown = run(`(() => {
  const was = [setTimeout, tidy, drawSoon, g_nodes, g_lans, g_edges];
  dragging = { type: "pan" };
  let quiet = () => {}, n = 0;
  setTimeout = f => { quiet = f; return 1; };
  tidy = () => { n++; return true; };
  const grow = between => {
    n = 0;
    const cnt = [];
    ["pc1", "pc2", "pc3"].forEach(name => {
      applyTopo({ cnt: cnt.slice(), edge: [] }, true);
      cnt.push({ name, nb_eth: 1, vm_id: 1 });
      if (name === "pc3") between();
    });
    quiet();
    dragging = null;
    if (!n) quiet();
    applyTopo({ cnt: [], edge: [] }, true);
    return n;
  };
  const got = [grow(() => {}), grow(() => post("/ctl/add-cnt", {})),
               grow(() => { g_nodes[0]._locked = true; }), grow(() => {})];
  // the look changed is drawn, whoever changes it
  let drawn = 0;
  drawSoon = () => { drawn++; };
  lookSet("light");
  lookSet("dark");
  got.push(drawn);
  [setTimeout, tidy, drawSoon, g_nodes, g_lans, g_edges] = was;
  return got;
})()`);
if (JSON.stringify(grown) !== "[1,0,0,1,2]")
  fail("a net that grows by itself, then a look changed: " + JSON.stringify(grown));
// one brought back by an undo has its places again, and keeps them
const undone = run(`(() => {
  const was = tidy, nd = name => ({ name, nb_eth: 1 });
  let n = 0;
  tidy = () => { n++; return true; };
  g_tidied = true;
  Object.assign(g_saved_positions, { a: { x: 10, y: 20, free: true },
                                     b: { x: 500, y: 40, free: true } });
  applyTopo({ cnt: [nd("a"), nd("b")], edge: [] }, true);
  const out = [n, g_tidied, g_nodes.map(it => it.x + " " + it.y).join()];
  applyTopo({ cnt: [], edge: [] }, true);
  tidy = was;
  return out.concat(g_tidied);
})()`);
if (JSON.stringify(undone) !== '[0,true,"10 20,500 40",false]')
  fail("a net brought back by an undo is placed as " + JSON.stringify(undone));
console.log("a net is tidied with no cable crossed, around what is locked, " +
            "by itself when it grows from nothing");

// a cable drawn: what the page asks of the server
const asked = [];
box.__asked = asked;
box.clearInterval = () => {};
run(`fetch = (url, how) => {
       __asked.push(url.slice(5) + " " + how.body);
       const r = { ok: true };
       return { then(f) { f(r); return this; }, catch() { return this; } };
     };
     tipAt = (p, text) => __asked.push(text);
     teachSay = () => {};
     labDump = (say, done) => done(new Uint8Array([1]));
     g_zoom = 1; g_net = "nemo"; g_lines = [];
     applyTopo({ type: "topo", net: "nemo", cnt: [
         { name: "pc1", nb_eth: 1 }, { name: "r1", nb_eth: 3 },
         { name: "pc2", nb_eth: 1 }, { name: "sta", nb_eth: 1, etype: ["wlan"] }],
       endp: [{ name: "sat1", kind: "sat", gw: 1, st: 1 }],
       edge: [{ name: "pc2", num: 0, lan: "lan2" }, { name: "r1", num: 2, lan: "lan2" },
              { name: "sta", num: 0, lan: "air1" }] }, true);
     [["pc1", -300, 0], ["r1", 0, 0], ["pc2", 0, 300], ["sta", 300, 0],
      ["sat1", 300, 300], ["lan2", 0, 150], ["air1", 450, 0]].forEach(
       ([name, x, y]) => Object.assign(g_nodes.concat(g_lans).find(
         it => it.name === name), { x, y, ethRot: 0 }));
     draw();`);
// three cables to one side: no port hides another
if (run(`(() => {
      const nd = { name: "z", type: "cnt", r: CNT_R, nb_eth: 5, x: 0, y: 0 };
      const old = [g_nodes, g_edges, g_lans];
      g_nodes = [nd]; g_lans = [{ name: "far", x: 900, y: 3 }];
      g_edges = [0, 2, 3].map(num => ({ name: "z", num, lan: "far" }));
      const p = [0, 1, 2, 3, 4].map(i => ethPos(nd, i));
      [g_nodes, g_edges, g_lans] = old;
      return Math.min(...p.flatMap((a, i) => p.slice(i + 1).map(
        b => Math.hypot(a.x - b.x, a.y - b.y)))) < 2 * ETH_R;
    })()`))
  fail("two ports of a machine are one over the other");
const drawn = (name, num, x, y) => {
  asked.length = 0;
  run(`wireMove(g_nodes.find(n => n.name === "${name}"), ${num}, ${x}, ${y});
       wireDrop();`);
  return asked.join(" | ");
};
const cable = (n, num, lan) => `add-edge {"name":"${n}","num":${num},"lan":"${lan}"}`;
[["pc1", 0, "ethPos(g_nodes[1], 1).x", "ethPos(g_nodes[1], 1).y",
  cable("pc1", 0, "pc1-r1") + " | " + cable("r1", 1, "pc1-r1"), "a port"],
 ["pc1", 0, 0, 0, cable("pc1", 0, "pc1-r1") + " | " + cable("r1", 0, "pc1-r1"),
  "a machine"],
 ["pc1", 0, 0, 150, cable("pc1", 0, "lan2"), "a lan"],
 ["pc1", 0, 0, 90, cable("pc1", 0, "lan2"), "a cable"],
 ["pc1", 0, 0, 300, cable("pc1", 0, "lan2"), "a machine with one port, cabled"],
 ["pc1", 0, 450, 0, "", "an air"],
 ["sta", 0, 0, 150, "", "a lan, from a wlan"],
 ["pc1", 0, -150, -200, "", "nothing"],
 ["pc1", 0, -300, 30, "", "its own machine"],
].forEach(([name, num, x, y, want, to]) => {
  const got = drawn(name, num, x, y);
  if (got !== want)
    fail(`a cable drawn from ${name} to ${to} asks: ${got || "nothing"}`);
});
run("g_nodes[2].x = 0; g_edges.push({ name: 'pc1', num: 0, lan: 'lan9' });" +
    "g_scene = {};");
if (!/^pc2 eth0 is on lan2, pc1 eth0 on lan9/.test(drawn("pc1", 0, 0, 300)))
  fail("two ports cabled already: " + asked.join(" | "));
run("g_edges.pop(); g_scene = {}; g_lines = [];");
drawn("pc1", 0, 0, 0);
drawn("r1", 1, 0, 300);
if (run("linesText()") !== "cloonix cli nemo plug pc1 eth0 r1 eth0\n" +
                           "cloonix cli nemo plug r1 eth1 pc2 eth0\n")
  fail("two cables drawn are said " + run("linesText()"));
console.log("a cable drawn joins two ports by a lan of their names, a lan, a " +
            "cable, a machine");

// addresses given: two lans joined by an a2b are one network, a router is a
// gateway, what is there stays, a nat is asked
const given = run(`(() => {
  const nd = (name, type, nb_eth) => ({ name, type, nb_eth, r: 28 });
  const old = [g_nodes, g_edges, g_lans];
  g_nodes = [nd("pc1", "cnt", 1), nd("pc2", "cnt", 1), nd("r1", "cnt", 3),
             nd("srv", "cnt", 1), nd("w", "a2b", 2), nd("n", "nat", 1)];
  g_edges = ["pc1 0 a", "pc2 0 a", "r1 0 a", "r1 1 b", "w 0 b", "w 1 c",
             "srv 0 c", "r1 2 d", "n 0 d"].map(t => t.split(" "))
            .map(([name, num, lan]) => ({ name, num: +num, lan }));
  g_lans = ["a", "b", "c", "d"].map(name => ({ name }));
  const text = "nodes:\\n    pc1:\\nlinks:\\n    a: [pc1, pc2 10.0.0.10/24, r1]\\n" +
    "    b: [r1, w A]\\n    c: [w B, srv]\\n    d: [r1, n]\\nitems:\\n    n: [x]\\n";
  const out = addressWrite(text, addressPlan(addressNets(), labAddresses(text)));
  [g_nodes, g_edges, g_lans] = old;
  return out.split("links:\\n")[1];
})()`);
if (given !== "    a: [pc1 10.0.0.11/24 gw 10.0.0.1, pc2 10.0.0.10/24, r1 10.0.0.1/24]\n" +
              "    b: [r1 10.0.1.1/24, w A]\n" +
              "    c: [w B, srv 10.0.1.10/24 gw 10.0.1.1]\n    d: [r1 dhcp, n]\n" +
              "items:\n    n: [x]\n")
  fail("the addresses given are\n" + given);
// a note: 28 columns a line, a wide letter two of them, none cut in half
const note = JSON.stringify(run(`["a web server, 443 only, of the dmz", "x\u{1f600}".repeat(12),
  "\u65e5\u672c".repeat(9) + " r1", "y".repeat(60)].map(t => {
  g_notes.cnt1 = t; return noteLines("cnt1"); })`));
run('delete g_notes.cnt1');
if (note !== JSON.stringify([["a web server, 443 only, of", "the dmz"],
    ["x\u{1f600}".repeat(9) + "x", "\u{1f600}" + "x\u{1f600}".repeat(2)],
    ["\u65e5\u672c".repeat(7), "\u65e5\u672c".repeat(2) + " r1"],
    ["y".repeat(28), "y".repeat(28), "yyyy"]]))
  fail("the notes are cut as " + note);

// the table of dump reach
const table = JSON.stringify(run(`reachRead([
  "reach of nemo: a ping from each guest of a row to every address of each column",
  "      pc1   pc10  pc2", "pc1   .     ok    --", "pc10  ok    .     1/2",
  "pc2   noip  ok    .", "", "no answer:", "  pc1 -> pc2 10.0.0.2 (eth0)",
  "  pc10 -> pc2 10.0.1.2 (eth1)", "", "where one stops, and why:",
  "cloonix cli nemo why pc1 10.0.0.2", "", "the addresses:", "  pc1   eth0 10.0.0.1/24"])`));
if (table !== '{"names":["pc1","pc2","pc10"],"at":{"pc1 pc1":".","pc1 pc10":"ok",' +
              '"pc1 pc2":"--","pc10 pc1":"ok","pc10 pc10":".","pc10 pc2":"1/2",' +
              '"pc2 pc1":"noip","pc2 pc10":"ok","pc2 pc2":"."},"lost":{"pc1 pc2":' +
              '"10.0.0.2","pc10 pc2":"10.0.1.2"},"more":[]}')
  fail("the table of who reaches whom is read as " + table);
if (run(`imageOrder(["frr_trixie", "trixie_systemd", "trixie", "alpine"]).join()`) !==
    "trixie,alpine,frr_trixie,trixie_systemd")
  fail("trixie is not the first image proposed");
console.log("the ports with no address are given one, their router as gateway");

// each request as a line, the same setting once, what is refused left out
run(`g_lines = [];
     teach("/ctl/add-cnt", { name: "c", image: "trixie", nb_eth: 2, nb_vwif: 1,
                             persistent: 1, startup_env: "A=b c", vmount: "" });
     teach("/ctl/add-edge", { name: "sat1", num: 4, lan: "l" });
     teach("/ctl/snf", { name: "sat1", num: 32, on: 1 });
     teach("/ctl/snf", { name: "air1", num: 0, on: 0 });
     teach("/ctl/cnf-a2b", { name: "w", dir: 1, cmd: "delay", val: 10 });
     teach("/ctl/cnf-a2b", { name: "w", dir: 1, cmd: "delay", val: 90 });
     teach("/ctl/cnf-sat", { name: "sat1", cmd: "show" });
     teach("/ctl/note", { name: "r1", txt: "it's $HOME" });
     teach("/ctl/add-c2c", { name: "k", dest: "fido" });
     teachRefused("no net fido is running, c2c k");`);
const lines = run("linesText()");
if (lines !== `cloonix cli nemo add cnt c eth=2 wlan=1 --persistent startup_env='A=b c' trixie
cloonix cli nemo plug sat1 st1 l
cloonix cli nemo cnf sat1 sniff=on
cloonix cli nemo cnf air1 sniff=off
cloonix cli nemo cnf w B2A delay=90
cloonix cli nemo cnf r1 note='it'\\''s $HOME'
`)
  fail("the lines of the gestures are\n" + lines);
// a delete keeps the net first, the undo applies it, its places put back
asked.length = 0;
run(`labRun = (what, body, onLine, onEnd) => {
       __asked.push(what + " " + body.trim());
       onLine("cloonix cli nemo add cnt pc1 eth=1 trixie"); onEnd(true); };
     teachUndo("del pc1", ["pc1"], () => post("/ctl/del-node", { name: "pc1" }));
     g_nodes = g_nodes.filter(n => n.name !== "pc1");
     undoLast(); undoLast();`);
if (asked.join(" | ") !== 'del-node {"name":"pc1"} | apply AQ==' ||
    run("JSON.stringify(g_saved_positions.pc1)") !== '{"x":-300,"y":0,"free":true}' ||
    !/del pc1\n.* add cnt pc1 eth=1 trixie\n$/.test(run("linesText()")))
  fail("a delete then its undo ask " + asked.join(" | ") + "\n" + run("linesText()"));
// a lan deleted: its cables taken off, the net kept first; the page that lost
// its net says what starts it, still when it is emptied
asked.length = 0;
run(`itemDelete(scene().lan.get("lan2"));`);
if (asked.join(" | ") !== 'del-edge {"name":"pc2","num":0,"lan":"lan2"} | ' +
                          'del-edge {"name":"r1","num":2,"lan":"lan2"}')
  fail("a lan deleted asks " + asked.join(" | "));
const lostSays = run(`(() => {
  const was = [overlayShow, clearServerState, g_net], said = [];
  overlayShow = (title, text) => said.push(/cloonix start [^<]*/.exec(text)[0]);
  clearServerState = () => { g_net = ""; };
  lostShow("A", "b"); lostShow("A", "b");
  [overlayShow, clearServerState, g_net] = was;
  return said.join();
})()`);
if (lostSays !== "cloonix start nemo,cloonix start nemo")
  fail("a page that lost its net says " + lostSays);
console.log("each gesture is said as its line of cloonix, a delete is undone");

// a ping followed: lost at the middle of r1, its answer lost on lan2
const walk = lines => {
  box.__walk = lines;
  return run(`(() => {
    lineRow = () => null; viewSize = () => ({ w: 1000, h: 700 });
    matchMedia = () => ({ matches: false });
    labRun = (what, body, onLine, onEnd) => {
      __walk.forEach(onLine); setTimeout = f => 0; onEnd(true); };
    g_nodes = g_last_topo.cnt.map(c => ({ ...c, type: "cnt", r: CNT_R,
      x: { pc1: -300, r1: 0, pc2: 0, sta: 300 }[c.name],
      y: c.name === "pc2" ? 300 : 0 }));
    g_edges = [{ name: "pc1", num: 0, lan: "lan1" }, { name: "r1", num: 0, lan: "lan1" },
               { name: "r1", num: 2, lan: "lan2" }, { name: "pc2", num: 0, lan: "lan2" }];
    g_lans = [{ name: "lan1", x: -150, y: 0 }, { name: "lan2", x: 0, y: 150 }];
    walkAsk(g_nodes[0]); walkGo("pc2");
    performance.now = () => 1e6;
    g_walk.begun = 1;
    drawWalk();
    return JSON.stringify([g_walk.cross, walkRoad("question").length,
                           walkRoad("question").slow.map(s => s.ms)]);
  })()`);
};
const there = ["hop 0.000 pc1 eth0 out question a", "hop 0.100 r1 eth0 in question a"];
const lost = walk(there.concat("end lost r1 eth0 it never left"));
if (lost !== '[{"x":0,"y":0},5,[]]')
  fail("a ping lost in r1: cross, road, times are " + lost);
const half = walk(there.concat("hop 20.300 r1 eth2 out question a",
  "hop 20.400 pc2 eth0 in question a", "hop 20.500 pc2 eth0 out answer b",
  "hop 20.600 r1 eth2 out error c", "end lost pc2 eth0 its answer is lost"));
if (half !== '[{"x":0,"y":150},9,[20]]')
  fail("the answer of a ping lost on lan2: cross, road, times are " + half);
if (walk(there.concat("end reached r1 eth0 well"))[1] !== "n")
  fail("a ping that is answered has a cross");
// no ping sent, a machine with no address: said, what repairs it a button
const refusal = run(`(() => {
  const was = [walkText, walkTry, pageButton], said = [];
  walkText = t => said.push(t);
  walkTry = t => said.push(t);
  pageButton = t => { said.push(t); return { style: {} }; };
  walkRefused(["cloonix: pc2 has no address", "  asked : why pc1 pc2 --lines",
               "  where : net nemo", "  try   : cloonix cli nemo cnf pc2 eth0 ip=10.0.0.1/24"]);
  [walkText, walkTry, pageButton] = was;
  return said.join("|");
})()`);
if (refusal !== "pc2 has no address|Give addresses|cloonix cli nemo cnf pc2 eth0 ip=10.0.0.1/24")
  fail("a ping to a machine with no address says " + refusal);
console.log("a ping followed is a road, a cross where it is lost, its slow " +
            "place told");

// pc2 is under what the card will say: the card keeps its side, the view
// moves; the time is written where the name of lan2 and the ports are not
const slowly = there.concat("hop 20.300 r1 eth2 out question a",
  "hop 20.400 pc2 eth0 in question a", "end reached pc2 eth0 well");
walk(slowly);
const seen = run(`(() => {
  const frames = [], was = requestAnimationFrame;
  requestAnimationFrame = f => { frames.push(f); return 1; };
  g_zoom = 1; g_pan_x = 500; g_pan_y = 350; g_fit_anim = null;
  const side = g_walk.top;
  g_walk.card.offsetHeight = 200;
  walkTell();
  while (frames.length) frames.shift()();
  requestAnimationFrame = was;
  const y = worldToScreen(0, 300).y, top = worldToScreen(0, 0).y;
  g_labels = [];
  drawLabel("lan2", 0, -CNT_R - 26, "", "top");
  drawWalkEnd();
  const time = g_labels[1];
  return [side === g_walk.top, y + CNT_R < 700 - 228, top - CNT_R > 0,
          time.text, Math.abs(time.x) > CNT_R || time.y > CNT_R ||
                     time.y < -CNT_R - 26 - 11];
})()`);
if (JSON.stringify(seen) !== '[true,true,true,"20 ms there",true]')
  fail("the card of a ping, the view, its time: " + JSON.stringify(seen));

// a terminal: what it has shown is told to the server by 100000 bytes, at once
// by a page out of sight; the words of a refusal are read in its first bytes
const term = { console, TextDecoder, TextEncoder, Uint8Array, JSON, WebSocket: { OPEN: 1 },
               __told: [], __done: [] };
vm.createContext(term);
vm.runInContext(fs.readFileSync(path.join(JS, "cr-term.js"), "utf8") + `
  const page = { hidden: false }, ws = { readyState: 1, send: t => __told.push(t) };
  const one = { element: { ownerDocument: page }, write: (b, f) => __done.push(f) };
  const say = text => termWrite(one, new TextEncoder().encode(text).buffer, ws);
  var out = [say("x KO_name_not_found"), say("y".repeat(150000)), __told.length];
  __done.splice(0).forEach(f => f());
  out.push(__told.splice(0).join(), say("KO_name_not_found"), ws.got);
  page.hidden = true;
  out.push(say("z".repeat(200000)), __told.splice(0).join());
  __done.splice(1).forEach(f => f());
  out.push(__told.length);`, term, { filename: "cr-term.js" });
if (JSON.stringify(term.out) !== JSON.stringify([true, false, 0,
      '{"ack":150019}', false, 17, false, '{"ack":200000}', 0]))
  fail("a terminal tells what it has shown as " + JSON.stringify(term.out));
console.log("a terminal tells the server what it has shown");

// the tar of a lab dropped: the one of the host reads it
const tool = { console, TextEncoder, TextDecoder, Uint8Array, RegExp, String,
               Promise, Error, sayNo: m => fail(m), g_net: "nemo",
               btoa: t => Buffer.from(t, "latin1").toString("base64"),
               document: { addEventListener() {} } };
vm.createContext(tool);
vm.runInContext(fs.readFileSync(path.join(JS, "cr-lab.js"), "utf8"), tool,
                { filename: "cr-lab.js" });
const bytes = t => new Uint8Array(Buffer.from(t));
tool.__files = [
  { name: "room/lab.yml", data: bytes("about: two pc\nname: 'my room'\n") },
  { name: "room/r1/etc/start", data: bytes("#!/bin/sh\n" + "x".repeat(502)) },
  { name: "room/r1/empty", data: bytes("") }];
const packed = Buffer.from(vm.runInContext("labBase64(labTar(__files))", tool)
                             .replace(/\n/g, ""), "base64");
const listed = require("child_process").execFileSync(
  "tar", ["-tvf", "-"], { input: packed }).toString().split("\n")
  .map(l => l.split(/\s+/)).filter(l => l.length > 4)
  .map(l => l[0] + " " + l[2] + " " + l[l.length - 1]).join(", ");
if (listed !== "-rw-r--r-- 30 room/lab.yml, -rwxr-xr-x 512 room/r1/etc/start," +
               " -rw-r--r-- 0 room/r1/empty")
  fail("the tar of a lab dropped is read by tar as " + listed);
const title = vm.runInContext("labTitle(__files)", tool);
if (title.name !== "my room" || title.about !== "two pc")
  fail("a lab says of itself " + JSON.stringify(title));
tool.__files = [{ name: "lab.yml", data: bytes(
  "name: ring\nabout: |\n    four routers\n\n      r1 -- r2\nnodes:\n") }];
const long = vm.runInContext("labTitle(__files)", tool);
if (long.name !== "ring" || long.about !== "four routers\n\n  r1 -- r2")
  fail("a lab with a text says of itself " + JSON.stringify(long));
// a tar read again is the files it was made of
tool.__tar = packed;
const again = vm.runInContext("labUntar(new Uint8Array(__tar))", tool);
// the tests of a lab, taken back when its net is opened as a text
const own = vm.runInContext(`labBegin("apply", "nodes:\\n    a:\\ntests:\\n" +
  "    - a ls\\n- a pwd\\n\\nlinks:\\n    l: [a]\\ntry: [dump lab]\\n");
  labEnd(false); g_lab_own + "|" + (labEnd(true), g_lab_own)`, tool);
if (own !== "|tests:\n    - a ls\n- a pwd\n\ntry: [dump lab]\n")
  fail("the tests of a lab kept as " + JSON.stringify(own));
again.then(files => {
  const names = files.map(f => f.name + " " + f.data.length + " " +
                               f.mode.toString(8)).join(", ");
  if (names !== "room/lab.yml 30 644, room/r1/etc/start 512 755, " +
                "room/r1/empty 0 644")
    fail("the tar of a lab read again gives " + names);
});
console.log("a lab dropped on the canvas goes as a tar the host reads");

// the script of webshark.html, its elements by id
const html = fs.readFileSync(path.join(JS, "webshark", "webshark.html"), "utf8");
const byId = {}, on_doc = {};
function stub() {
  const c = new Set();
  return { style: {}, value: "", textContent: "", innerHTML: "", dataset: {},
           scrollTop: 0, clientHeight: 400, offsetHeight: 25, scrollHeight: 0,
           addEventListener() {}, focus() {},
           classList: { add: x => c.add(x), remove: x => c.delete(x),
                        contains: x => c.has(x),
                        toggle: (x, y) => y ? c.add(x) : c.delete(x) } };
}
class Ws { constructor() { this.readyState = 1; Ws.last = this; } send() {} close() {} }
Ws.OPEN = 1;
const shark = {
  console, WebSocket: Ws, setTimeout: () => 0,
  requestAnimationFrame: f => f(), location: { pathname: "/", host: "x" },
  window: { addEventListener() {} },
  document: { getElementById: id => byId[id] = byId[id] || stub(),
              querySelectorAll: () => [], querySelector: stub,
              addEventListener: (k, f) => { on_doc[k] = f; } },
};
vm.createContext(shark);
vm.runInContext(html.slice(html.lastIndexOf("<script>") + 8,
                           html.lastIndexOf("</script>")), shark,
                { filename: "webshark.html" });
const told = m => {
  shark.__m = m;
  vm.runInContext("Handlers.dispatch(__m)", shark);
};
told({ type: "packet_list", cols: ["No.", "Protocol", "Info"], total: 1,
       replay: true, from: 1, filter: "",
       packets: [{ num: 1, cols: ["1", "ICMP", "<b>ping"] }] });
byId["filter-input"].value = "nosuch";
vm.runInContext("UI.applyFilter()", shark);
told({ type: "error", msg: "nosuch is no field" });
if (!/&lt;b&gt;ping/.test(byId["packet-tbody"].innerHTML) ||
    byId["packet-table"].style.display === "none")
  fail("webshark: the rows are gone, or not as text, after a filter refused");
if (!byId["filter-input"].classList.contains("bad") ||
    !/nosuch is no field/.test(byId["flow-bar"].textContent))
  fail("webshark: a filter refused is not marked, or its reason not shown");
// 20500 rows: 20000 kept, those of the view in the page, the last one with
// them; one arrow down, the packet after is asked
const pane = byId["packet-pane"], shown = () => [...byId["packet-tbody"].innerHTML
  .matchAll(/data-num="(\d+)"/g)].map(m => +m[1]);
Object.defineProperty(pane, "scrollHeight", { get: () => 25 + 20 * shown().length +
  parseInt(byId["rows-above"].style.height) + parseInt(byId["rows-below"].style.height) });
for (let k = 0; k < 41; k++)
  told({ type: "packet_list", total: 500 * k + 501, packets: Array.from({ length: 500 },
         (_, i) => ({ num: 500 * k + i + 2, cols: ["", "TCP", "x"] })) });
const rows = shown();
if (rows.length > 100 || rows[rows.length - 1] !== 20501 ||
    byId["rows-above"].style.height !== `${(20000 - rows.length) * 20}px`)
  fail(`webshark: ${rows.length} rows in the page, ${rows[0]} to ${rows[rows.length - 1]
       }, ${byId["rows-above"].style.height} above them`);
pane.scrollTop = 0;
vm.runInContext("Rows.draw(); UI.selectPacket(502)", shark);
on_doc.keydown({ key: "ArrowUp", target: { tagName: "BODY" }, preventDefault() {} });
told({ type: "packet_list", total: 20502, packets: [{ num: 20502, cols: ["", "TCP", "x"] }] });
if (shown()[0] !== 503 || vm.runInContext("State.selected", shark) !== 502)
  fail(`webshark: scrolled at its first row it shows ${shown()[0]}, 503 wanted`);
const slash = tagName => {
  let taken = 0;
  on_doc.keydown({ key: "/", target: { tagName },
                   preventDefault: () => { taken = 1; } });
  return taken;
};
if (slash("INPUT") || !slash("BODY"))
  fail("webshark: a / typed in a box does not stay in it");
console.log("webshark takes a / in its boxes, keeps its rows after a filter " +
            "refused, those of the view alone in the page");
// its capture ends, another of the same name comes, with no packet yet: no
// list is told before its first rows
told({ type: "stopped", frames: 20502, reason: "ended" });
Ws.last.onopen();
told({ type: "packet_list", cols: ["No.", "Protocol", "Info"], total: 2,
       packets: [1, 2].map(num => ({ num, cols: ["", "TCP", "x"] })) });
if (shown().join() !== "1,2" || byId["btn-stop"].disabled !== false ||
    byId["flow-bar"].textContent)
  fail(`webshark: another capture shows ${shown().length} rows for its 2, stop ${
       byId["btn-stop"].disabled ? "off" : "on"}, "${byId["flow-bar"].textContent}"`);
console.log("a page of webshark whose capture is made again shows the new one alone");

// cr-traffic.js — the rate on the cables, and the plot of one interface, live.

let g_traffic_panels = {};

const TRAFFIC_PERIOD_MS = 950;    // one rate sample per second
let g_traffic_accum = {};         // "name_num" -> { tx, rx, last_ms }

function trafficKey(name, num) { return `${name}_${num}`; }

// The ports of the machines that are green, their packets seen, or the others
// that have a cable: { name, num } each.
function ports(green) {
  return g_nodes.filter(n => n.type === "kvm" || n.type === "cnt").flatMap(nd =>
    nd.etype.slice(0, nd.nb_eth).map((etype, num) => ({ name: nd.name, num, etype }))
      .filter(p => green ? p.etype === "eths" : p.etype === "ethv" &&
                           edgeOf(nd, p.num)))
    .sort((a, b) => tidyNames(a.name, b.name) || a.num - b.num);
}
// Traffic and PcapRec, when none is green
function greenAsk() {
  if (!ports(true).length && ports(false).length)
    teachSay("no green port: Sniff on in its menu", "Every port",
             () => ports(false).forEach(p => snfSet(p.name, p.num, 1)));
}

// the button Traffic: "name_num" -> bytes/s both ways, null when it is off
let g_cable_rates = null;

function cableRate(name, num) {
  return (g_cable_rates && g_cable_rates[trafficKey(name, num)]) || 0;
}

function trafficFeed(name, num, ms, btx, brx) {
  const key = trafficKey(name, num);
  if (g_cable_rates && !g_traffic_accum[key])
    g_traffic_accum[key] = { tx: 0, rx: 0, last_ms: 0 };
  const acc = g_traffic_accum[key];
  if (!acc) return;                       // nobody watching this interface
  acc.tx += (btx | 0);
  acc.rx += (brx | 0);
  if (acc.last_ms === 0) { acc.last_ms = ms; return; }
  const delta = ms - acc.last_ms;
  if (delta < TRAFFIC_PERIOD_MS) return;
  // bytes accumulated over `delta` ms -> bytes/second
  const rateTx = acc.tx * 1000 / delta;
  const rateRx = acc.rx * 1000 / delta;
  acc.tx = 0; acc.rx = 0; acc.last_ms = ms;
  if (g_cable_rates && g_cable_rates[key] !== rateTx + rateRx) {
    g_cable_rates[key] = rateTx + rateRx;
    drawSoon();
  }
  // Feed the rate sample to every plot open on this interface.
  const entry = g_traffic_panels[key];
  if (entry) entry.pushSample(ms, rateTx, rateRx);
}

// Byte-rate formatting for the Y axis / legend
function fmtRate(bps) {
  if (bps < 1)        return "0";
  const u = ["B/s","kB/s","MB/s","GB/s"];
  let i = 0, v = bps;
  while (v >= 1024 && i < u.length-1) { v /= 1024; i++; }
  return (v >= 100 ? v.toFixed(0) : v >= 10 ? v.toFixed(1) : v.toFixed(2)) + " " + u[i];
}

const TRAFFIC_WINDOW_S = 60;      // sliding window width in seconds

function makeTrafficPlot(cv) {
  const series = [];
  let maxRate = 1;            // current Y scale (bytes/s), grows/shrinks smoothly
  let lastT = 0;

  function push(tMs, tx, rx) {
    const t = tMs / 1000;
    lastT = t;
    series.push({ t, tx, rx });
    // drop points older than the window
    const cutoff = t - TRAFFIC_WINDOW_S;
    while (series.length && series[0].t < cutoff) series.shift();
  }

  function draw() {
    const rect = cv.getBoundingClientRect();
    const dpr = (cv.ownerDocument.defaultView || window).devicePixelRatio || 1;
    const w = Math.max(80, Math.round(rect.width));
    const h = Math.max(60, Math.round(rect.height));
    if (cv.width !== Math.round(w*dpr) || cv.height !== Math.round(h*dpr)) {
      cv.width = Math.round(w*dpr); cv.height = Math.round(h*dpr);
    }
    const g = cv.getContext("2d");
    g.setTransform(dpr,0,0,dpr,0,0);
    g.clearRect(0,0,w,h);
    g.fillStyle = g_look.well; g.fillRect(0,0,w,h);

    const padL = 64, padR = 10, padT = 22, padB = 18;
    const plotW = Math.max(1, w - padL - padR);
    const plotH = Math.max(1, h - padT - padB);

    let peak = 1;
    for (const s of series) { if (s.tx > peak) peak = s.tx; if (s.rx > peak) peak = s.rx; }
    const target = peak * 1.2;
    maxRate += (target - maxRate) * 0.15;
    if (maxRate < 1) maxRate = 1;

    const tEnd   = lastT || 0;
    const tStart = tEnd - TRAFFIC_WINDOW_S;
    const xOf = t => padL + ((t - tStart) / TRAFFIC_WINDOW_S) * plotW;
    const yOf = r => padT + plotH - (r / maxRate) * plotH;

    // grid + Y tick labels (4 rows)
    g.strokeStyle = g_look.line; g.lineWidth = 1;
    g.fillStyle = g_look.soft;
    g.font = "10px monospace"; g.textBaseline = "middle";
    for (let i = 0; i <= 4; i++) {
      const yy = padT + plotH - (i/4)*plotH;
      g.beginPath(); g.moveTo(padL, yy); g.lineTo(w-padR, yy); g.stroke();
      g.textAlign = "right";
      g.fillText(fmtRate(maxRate * i/4), padL-6, yy);
    }

    function plotSeries(field, color) {
      if (series.length < 2) return;
      g.strokeStyle = color; g.lineWidth = 1.5;
      g.beginPath();
      let started = false;
      for (const s of series) {
        const x = xOf(s.t), y = yOf(s[field]);
        if (!started) { g.moveTo(x,y); started = true; } else g.lineTo(x,y);
      }
      g.stroke();
    }
    plotSeries("rx", g_look.ok);
    plotSeries("tx", g_look.accent);

    // legend with current instantaneous values
    const cur = series.length ? series[series.length-1] : { tx:0, rx:0 };
    g.textBaseline = "alphabetic"; g.textAlign = "left";
    g.fillStyle = g_look.ok; g.fillText("● RX " + fmtRate(cur.rx), padL+4, 14);
    const rxW = g.measureText("● RX " + fmtRate(cur.rx)).width;
    g.fillStyle = g_look.accent; g.fillText("● TX " + fmtRate(cur.tx), padL+4+rxW+18, 14);
  }

  return { push, draw };
}

function openTrafficPanel(nodeName, ethNum, nodeObj) {
  const key = trafficKey(nodeName, ethNum);
  let alive = true;
  const { panel } = itemPanel(g_traffic_panels, key, `${nodeName} eth${ethNum}: its rate`,
                              480, 300, nodeObj, nodeName, () => {
    alive = false;
    delete g_traffic_accum[key];
  });
  g_traffic_accum[key] = g_traffic_accum[key] || { tx: 0, rx: 0, last_ms: 0 };
  const cv = el("canvas", "flex:1; width:100%; height:100%; display:block;");
  panel.appendChild(cv);
  const plot = makeTrafficPlot(cv);
  // the scale eases, the panel is resized: 10 frames a second
  const loop = () => {
    if (!alive) return;
    plot.draw();
    setTimeout(() => requestAnimationFrame(loop), 100);
  };
  loop();
  // drawn here too: in a tab of its own the page behind has no frames
  g_traffic_panels[key].pushSample = (ms, tx, rx) => { plot.push(ms, tx, rx); plot.draw(); };
}

const g_traffic_btn = headerButton("traffic-btn", "Traffic",
                                   "the rate on the cables, of the green ports", () => {
  g_cable_rates = g_cable_rates ? null : Object.create(null);
  g_traffic_btn.classList.toggle("go", !!g_cable_rates);
  if (g_cable_rates) greenAsk();
  drawSoon();
});

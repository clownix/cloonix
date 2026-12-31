// cr-address.js — the addresses of the machines: written beside their ports,
// read by dump lab; given to those that have none, a network for the lans
// that a cable, an a2b or a sat joins, that of its nat where there is one, the
// net then applied as a lab.

"use strict";

const ADDRESS_LATER_MS = 2500; // a net that changes is read again after it

let g_addresses = {};          // name -> { eth0: [address, ..], wlan0: .. }
let g_addresses_on = false, g_addresses_timer = null;

// Beside the dot of interface i, away from its machine.
function drawAddresses(nd, i, ep, r) {
  const list = (g_addresses[nd.name] || {})[portItf(nd, i)] || [];
  const out = ep.x >= nd.x ? 1 : -1, align = out > 0 ? "start" : "end";
  const flat = Math.abs(ep.x - nd.x) > Math.abs(ep.y - nd.y);
  const px = textPx(10), font = `${px}px ${FONT}`;
  list.forEach((one, k) => flat
    ? drawLabel(one, ep.x - out * 2, ep.y - r - 3 - k * (px + 1), g_look.accent,
                "bottom", font, align)
    : drawLabel(one, ep.x + out * (r + 4), ep.y + k * (px + 1), g_look.accent,
                "middle", font, align));
}

// done(files, text of the lab.yml), or fail(why)
function addressRead(done, fail) {
  const why = [];
  labDump(line => why.push(line.trim()), data => {
    if (!data) { fail(why.join("\n") || "the net was not read"); return; }
    labUntar(data).then(files => {
      const text = new TextDecoder().decode(labYml(files).data);
      g_addresses = labAddresses(text);
      draw();
      done(files, text);
    }).catch(e => fail(e.message));
  });
}

function addressShow(on) {
  g_addresses_on = on;
  draw();
  if (on) addressRead(() => {}, why => teachSay(`no address: ${why}`));
}

// the net has changed: those shown are read again, once it is quiet
function addressLater() {
  if (!g_addresses_on) return;
  clearTimeout(g_addresses_timer);
  g_addresses_timer = setTimeout(() => {
    if (g_addresses_on && g_nodes.length) addressRead(() => {}, () => {});
  }, ADDRESS_LATER_MS);
}

// The ports of machines that hear each other, a list a network, nat set when
// a nat of it gives the addresses; an lte or an nr gives its own.
function addressNets() {
  const net = new Map(g_lans.map(l => [l.name, l.name]));
  const by = (a, b) => a.name < b.name ? -1 : 1, ports = {};
  const some = (kinds, go) => g_nodes.forEach(nd => {
    if (kinds.includes(nd.type)) go(g_edges.filter(e => e.name === nd.name)
                                           .map(e => net.get(e.lan)));
  });
  some(["a2b", "sat"], lans => net.forEach((one, lan) => {
    if (lans.includes(one)) net.set(lan, lans[0]); }));
  g_edges.forEach(e => {
    const nd = scene().node.get(e.name), one = net.get(e.lan);
    if (nd && (nd.type === "cnt" || nd.type === "kvm"))
      (ports[one] = ports[one] || []).push({ name: nd.name, itf: portItf(nd, e.num) });
  });
  some(["lte"], lans => lans.forEach(l => delete ports[l]));
  some(["nat"], lans => lans.forEach(l => { if (ports[l]) ports[l].nat = true; }));
  return Object.values(ports).map(p => p.sort(by)).sort((p, q) => by(p[0], q[0]));
}

// { "pc1 eth0": "10.0.0.10/24 gw 10.0.0.1" } for the ports with no address:
// those of a router from 1, the others from 10; "dhcp" where a nat answers.
function addressPlan(nets, has) {
  const of = p => ((has[p.name] || {})[p.itf] || []).find(a => a.includes("."));
  const taken = new Set(Object.values(has).flatMap(o => Object.values(o).flat())
                              .map(a => a.split("/")[0]));
  const nb = {}, plan = {};
  nets.forEach(ports => ports.forEach(p => { nb[p.name] = (nb[p.name] || 0) + 1; }));
  nets.forEach(ports => {
    if (ports.nat) {
      ports.forEach(p => { if (!of(p)) plan[`${p.name} ${p.itf}`] = "dhcp"; });
      return;
    }
    const old = ports.map(of).find(Boolean);
    if (old && !old.endsWith("/24")) return;
    let k = 0;
    const busy = one => [...taken].some(a => a.startsWith(one));
    while (busy(`10.0.${k}.`) && k < 255) k++;
    const base = old ? old.replace(/\d+\/24$/, "") : `10.0.${k}.`;
    const free = from => {
      while (taken.has(base + from) && from < 254) from++;
      taken.add(base + from);
      return base + from;
    };
    const now = ports.map(p => [p, nb[p.name] > 1, of(p)]);
    now.filter(n => n[1]).concat(now.filter(n => !n[1])).forEach(n => {
      if (n[2]) return;
      n[2] = free(n[1] ? 1 : 10) + "/24";
      plan[`${n[0].name} ${n[0].itf}`] = n[2];
    });
    const router = now.find(n => n[1]);
    if (router) now.forEach(([p, many]) => {
      const one = `${p.name} ${p.itf}`;
      if (!many && plan[one]) plan[one] += ` gw ${router[2].split("/")[0]}`;
    });
  });
  return plan;
}

// The text of a lab with the addresses of a plan at the ends of its links.
function addressWrite(text, plan) {
  const next = {};
  return text.replace(/^links:\n(?: .*\n)*/m, links =>
    links.replace(/\[(.*)\]/g, (all, row) => `[${labEnds(row, next).map(end => {
      const more = end.itf && plan[`${end.name} ${end.itf}`];
      return more ? `${end.text} ${more}` : end.text; }).join(", ")}]`));
}

// port: "pc1 eth0", that one alone; then: what follows, a word for the table
// of who reaches whom without it
function addressGive(port, then) {
  teachSay("the addresses there are, read in the machines…");
  addressRead((files, text) => {
    const all = addressPlan(addressNets(), g_addresses);
    const plan = !port ? all : all[port] ? { [port]: all[port] } : {};
    g_addresses_on = true;
    const nb = Object.keys(plan).length;
    if (!nb) {
      teachSay(`${port || "every machine on a lan"} has its address`);
      draw();
      return;
    }
    labYml(files).data = new TextEncoder().encode(addressWrite(text, plan));
    const why = [];
    labRun("apply", labBase64(labTar(files)), line => {
      const m = /^cloonix cli \S+ cnf (\S+ \S+) (.*)$/.exec(line);
      // what a nat answered to ip=dhcp is no line to keep
      if (m && (plan[m[1]] !== "dhcp" || m[2] === "ip=dhcp")) {
        teachKeep(line);
        teachSay(line);
      } else if (!m && !/^(#|>>>|cd |cloonix )/.test(line)) why.push(line);
    }, ok => {
      const said = (nb > 1 ? `${nb} addresses` : "1 address") + " given";
      if (ok && then) { teachSay(said); then(); }
      else if (ok) teachSay(said, "Reach",
                            () => document.getElementById("reach-btn").click());
      else sayNo(`the addresses were not all given:\n${why.slice(-6).join("\n")}`);
      addressRead(() => {}, () => {});
    });
  }, why => sayNo(`the addresses were not read: ${why}`));
}

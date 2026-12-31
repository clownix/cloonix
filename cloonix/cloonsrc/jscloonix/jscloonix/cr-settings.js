// cr-settings.js — the settings of the items with no panel of their own,
// from the menu of the canvas, as cnf takes them on the command line: the
// caps of a cnt, the published ports of a nat, the stp of a lan, the
// source mac a c2c gives. The refusal of the server is shown.

"use strict";

// "8080:80 127.0.0.1:53:53/udp" or "none"
//   -> publish=tcp:8080:80,udp:127.0.0.1:53:53
function settingsPublish(text) {
  const words = text.trim().split(/[\s,]+/).filter(w => w);
  if (words.length === 1 && words[0].toLowerCase() === "none")
    return "publish=none";
  const out = words.map(w => {
    const m = w.match(/^(?:(\d+\.\d+\.\d+\.\d+):)?(\d+):(\d+)(?:\/(tcp|udp))?$/i);
    if (!m) throw new Error(`${w}: [address:]hostport:guestport[/udp]`);
    if (m[1] && m[1].split(".").some(b => +b > 255))
      throw new Error(`${m[1]} is not an ipv4 address`);
    [m[2], m[3]].forEach(p => {
      if (+p < 1 || +p > 65535) throw new Error(`${p} is not a port`);
    });
    return `${(m[4] || "tcp").toLowerCase()}:${m[1] ? m[1] + ":" : ""}` +
           `${+m[2]}:${+m[3]}`;
  });
  if (!out.length) throw new Error("a port, or none");
  return "publish=" + out.join(",");
}

// "cpu=50 ram=2G" -> cpu=50 ram=2048, a cap not named keeps its value
function settingsCaps(text) {
  const out = [];
  text.trim().split(/\s+/).filter(w => w).forEach(w => {
    let m = w.match(/^cpu=(\d+)$/);
    if (m) { out.push(`cpu=${+m[1]}`); return; }
    m = w.match(/^ram=(\d+)([mMgG]?)[bB]?$/);
    if (m) { out.push(`ram=${+m[1] * (/g/i.test(m[2]) ? 1024 : 1)}`); return; }
    throw new Error(`${w}: cpu=<percent of a core> or ram=<megabytes>`);
  });
  if (!out.length) throw new Error("cpu= or ram=");
  return out.join(" ");
}

function settingsMac(text) {
  const t = text.trim().replace(/^mac_mangle=/, "");
  if (!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(t))
    throw new Error(`${t}: six hex bytes, xx:xx:xx:xx:xx:xx`);
  return "mac_mangle=" + t.toUpperCase();
}

const SETTINGS = {
  cnt: { label: "Caps…", why: "cpu, ram",
         ask: "cpu=<percent of a core> ram=<megabytes>, 0 lifts a cap:",
         dflt: "cpu=50 ram=200", cmd: settingsCaps },
  nat: { label: "Publish…", why: "a port of the host into a machine",
         ask: "hostport:guestport[/udp], several apart by spaces, or none:",
         dflt: "8080:80", cmd: settingsPublish },
  c2c: { label: "Mac mangle…", why: "the source mac of what comes in",
         ask: "the mac the frames from the peer wear on this side:",
         dflt: "02:00:00:00:00:01", cmd: settingsMac },
};

function settingsPost(name, kind, cmd) {
  post("/ctl/cnf-setting", { name, kind, cmd });
}

function settingsEdit(name, kind) {
  const s = SETTINGS[kind];
  askLine(`${name}: ${s.ask}`, s.dflt, t => {
    try { settingsPost(name, kind, s.cmd(t)); }
    catch (e) { return e.message; }
  });
}

// the menu items of the settings of a node, nothing for the other kinds
function settingsMenu(menu, nd) {
  const s = SETTINGS[nd.type];
  if (s)
    menu.appendChild(menuItem(s.label, ()=> settingsEdit(nd.name, nd.type),
                              s.why));
}

// the spanning tree of a lan: on or off
function settingsLanMenu(menu, lan) {
  menu.append(
    menuItem("STP on", () => settingsPost(lan, "lan", "stp=on"),
             "a loop of lans is broken"),
    menuItem("STP off", () => settingsPost(lan, "lan", "stp=off")));
}

// what the server said of a setting: a refusal is shown
function settingAnswer(ok, txt) {
  if (ok) return;
  teachRefused(txt);
  sayNo(txt || "refused, the server gave no reason");
}

// cr-pcaprec.js — the green ports of the machines recorded, a pcap each, in a
// directory of the share directory.

"use strict";

const REC_ROOT = "/usr/share/cloonix";
let g_rec_dir = "pcap";          // under REC_ROOT

function recOpen() {
  const key = "pcaprec", title = "PcapRec";
  if (g_demo_panels[key]) { raisePanel(g_demo_panels[key].panel); return; }
  const state = { ws: null, transferred: false, popup: null };
  const close = () => {
    if (state.ws) state.ws.close();
    dropPanel(g_demo_panels, key, state.panel);
  };
  const { panel, bar } = makePanelShell(title, close, 460, 460, state);
  // registered before it is filled, for the raise and the move to a tab
  Object.assign(state, { panel, panelRef: state, close });
  g_demo_panels[key] = state;
  panelBarMenu(bar, close, () => transferPanelToTab(panel, title, g_demo_panels, key));

  const said = el("span", "", "idle"), tools = el("div", ".tools");
  const where = el("code", ".tools"), list = el("div", ".list");
  const whereSay = () => { where.textContent = `in ${REC_ROOT}/${g_rec_dir}`; };
  whereSay();
  list.style.cssText = "flex:1;max-height:none;border:0;";
  list.appendChild(el("div", "color:var(--soft);", "Record: every green port, a file each"));

  let counts = {};               // "pc1 0" -> where its number of packets is
  const show = found => {
    counts = {};
    list.replaceChildren(...found.map(({ name, num, file }) => {
      const row = el("div", ".row"), eth = `${name}_eth${num}`;
      const count = el("b", "min-width:64px;text-align:right;color:var(--ok);", "0");
      // the number of the file comes with the first answer of the server
      row.append(el("code", "flex:1;", eth), el("code", "color:var(--soft);",
                 file || eth + "_?.pcap"), count);
      counts[`${name} ${num}`] = count;
      return row;
    }));
    if (!found.length) list.appendChild(el("div", "color:var(--bad);",
      "no green port in the net: Sniff on, in the menu of a port"));
  };

  const record = () => {
    const found = ports(true).map(({ name, num }) => ({ name, num }));
    show(found);
    if (!found.length) return;
    const ws = state.ws = new WebSocket(wsUrl("/rec"));
    const idle = yes => { rec.disabled = !yes; stop.disabled = yes; };
    rec.disabled = true;
    said.textContent = "starting…";
    ws.onopen = () => ws.send(JSON.stringify({ cmd: "start", dir: g_rec_dir,
                                               ifaces: found }));
    ws.onmessage = ev => {
      const m = JSON.parse(ev.data);
      if (m.type === "started") {
        if (m.ifaces) show(m.ifaces);        // those it has
        idle(false);
        said.textContent = "recording";
      } else if (m.type === "count") {
        const count = counts[`${m.name} ${m.num}`];
        if (count) count.textContent = m.pkts;
      } else if (m.type === "stopped") said.textContent = "saved";
      else if (m.type === "error") {
        said.textContent = "error: " + (m.msg || "");
        idle(true);
      }
    };
    ws.onclose = () => {
      state.ws = null;
      idle(true);
      if (said.textContent.endsWith("ing…") || said.textContent === "recording")
        said.textContent = "stopped";
    };
  };
  const rec = panelBtn("Record", "go", () => recDir(() => { whereSay(); record(); }));
  const stop = panelBtn("Stop", "bad", () => {
    const ws = state.ws;
    stop.disabled = true;
    if (!ws) return;
    said.textContent = "stopping…";
    ws.send(JSON.stringify({ cmd: "stop" }));
    setTimeout(() => ws.close(), 400);      // its files are flushed first
  });
  stop.disabled = true;
  tools.append(rec, stop, said);
  panel.append(tools, where, list);
  greenAsk();
}

// The directory to record in, chosen under the share directory.
function recDir(go) {
  let dir = g_rec_dir;
  const { box, close } = panelDialog("Choose record directory");
  const crumbs = el("code"), list = el("div", ".list"), row = el("div", ".row end");
  row.append(panelBtn("Cancel", "", close), panelBtn("Use this directory", "main", () => {
    g_rec_dir = dir;
    close();
    go();
  }));
  box.append(crumbs, list, row);
  const pick = (text, to) => {
    const one = el("div", ".pick", text);
    one.addEventListener("click", () => load(to));
    return one;
  };
  const load = to => {
    dir = to;
    const parts = dir.split("/").filter(Boolean);
    crumbs.replaceChildren(...[REC_ROOT, ...parts].flatMap((text, i) => {
      const one = el("span", "cursor:pointer;color:var(--accent);", text);
      one.addEventListener("click", () => load(parts.slice(0, i).join("/")));
      return i ? [" / ", one] : [one];
    }));
    fetch("/files/list?dir=" + encodeURIComponent(dir), { cache: "no-store" })
      .then(r => r.ok ? r.json() : { dirs: [] })
      .then(({ dirs = [] }) => {
        list.replaceChildren(...(dir ? [pick("↑ ..", parts.slice(0, -1).join("/"))] : []),
          ...dirs.map(d => pick("▸ " + d, dir ? `${dir}/${d}` : d)));
        if (!dirs.length) list.appendChild(el("div", "color:var(--soft);",
          "nothing under it: Use this directory to record here"));
      })
      .catch(() => list.replaceChildren(el("div", "color:var(--bad);",
                                           "the directory could not be listed")));
  };
  load(dir);
}

headerButton("pcaprec-btn", "PcapRec", "every green port recorded in a file", recOpen);

// cr-reach.js — who reaches whom: a ping from each machine to each, by
// cloonix cli <net> dump reach, as a table, a click on a square follows that
// ping on the canvas; asked again, what changed since is outlined.

"use strict";

const REACH = {
  ok: ["ok", "✓", "answers"], "--": ["bad", "✗", "no answer"],
  noip: ["", "", "it has no address"], nossh: ["", "", "not reached by cloonix"],
  noping: ["", "", "no ping in this machine"],
};
let g_reach = null;              // its window; was: the squares of the last table

// The text of dump reach: { names, at: { "pc1 pc2": "ok" }, lost: the first
// address that did not answer, more: what it says beside the table }.
function reachRead(lines) {
  const t = { names: [], at: {}, lost: {}, more: [] };
  let part = "";
  lines.forEach(line => {
    const w = line.trim().split(/\s+/);
    if (/^reach of .* column$/.test(line)) part = "head";
    else if (!line.trim()) part = part === "more" ? part : "";
    else if (part === "head") { t.names = w; part = "row"; }
    else if (part === "row")
      t.names.forEach((to, k) => { t.at[`${w[0]} ${to}`] = w[k + 1]; });
    else if (w[1] === "->") t.lost[`${w[0]} ${w[2]}`] = w[3];
    else if (/^(WARNING|reach of|not answering)/.test(line)) t.more.push(line);
  });
  t.names.sort(tidyNames);
  return t;
}

function reachAsk() {
  const w = g_reach, lines = [];
  if (!w) return;
  w.again.disabled = true;
  w.said.textContent = "every machine pings every other…";
  labRun("reach", "", line => lines.push(line), ok => {
    if (g_reach !== w) return;
    w.again.disabled = false;
    if (ok) teachKeep(`cloonix cli ${g_net} dump reach`);
    reachShow(ok ? reachRead(lines) : { names: [], more: lines });
  });
}

function reachShow(t) {
  const w = g_reach, small = t.names.length > 20 ? ".small" : "";
  const table = el("table", small), top = el("tr");
  top.append(el("th", "", "from, to"), ...t.names.map(n => el("th", ".up", n)));
  table.appendChild(top);
  const bare = t.names.filter(to => t.names.some(from =>
    t.at[`${from} ${to}`] === "noip")).length;
  let lost = 0, all = 0, turned = 0;
  t.names.forEach(from => {
    const row = el("tr");
    row.appendChild(el("th", "", from));
    t.names.forEach(to => {
      const key = `${from} ${to}`, one = t.at[key];
      const [kind, mark, why] = REACH[one] || ["warn", "½", `${one} of its addresses answer`];
      const td = el("td", from === to ? ".self" : kind && "." + kind,
                    from === to ? "" : mark);
      row.appendChild(td);
      if (from === to) return;
      all++;
      if (one !== "ok" && one !== "noip") lost++;
      if (w.was[key] && w.was[key] !== one) { turned++; td.classList.add("new"); }
      td.title = `${from} to ${to}: ${why}` +
                 (td.classList.contains("new") ? ", since the last time" : "");
      td.addEventListener("mouseenter", () => canvasHighlight(new Set([from, to])));
      td.addEventListener("click", () => {
        const nd = scene().node.get(from);
        if (!nd) return;
        walkAsk(nd);
        walkGo(t.lost[key] || to);
      });
    });
    table.appendChild(row);
  });
  table.addEventListener("mouseleave", () => canvasHighlight(null));
  w.said.textContent = [
    lost && `${lost} of ${all} pings have no answer: a click on one shows where it dies`,
    bare && `${bare} of ${t.names.length} machines have no address`,
    all && !lost && !bare && "every machine reaches every other",
    turned && `${turned} changed since the last time`].filter(Boolean).join("; ");
  w.said.style.color = `var(--${!all ? "ink" : lost ? "bad" : bare ? "warn" : "ok"})`;
  w.give.hidden = !bare;
  w.body.replaceChildren(...(all ? [table] : []),
                         ...t.more.map(line => el("p", "", line)));
  if (all) w.was = t.at;
}

windowButton("reach-btn", "Reach", "who reaches whom: a ping from each machine " +
             "to each", () => {
  const w = g_reach = itemWindow("Who reaches whom", 0, () => {
    g_reach = null;
    canvasHighlight(null);
  });
  const row = el("div", ".row");
  w.id = "reach";
  Object.assign(w, { was: {}, body: el("div"), said: el("span", "flex:1;"),
                     again: pageButton("Again", "main", reachAsk),
                     give: pageButton("Give addresses", "go",
                                      () => addressGive("", reachAsk)) });
  w.give.hidden = true;
  row.append(w.said, w.again, w.give);
  w.append(row, w.body);
  reachAsk();
  return w;
});

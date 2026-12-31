// cr-lte.js — the panel of an lte or an nr, by itemPanels() of cr-sat.js.
// Copyright (C) 2006-2026 authors: Vincent Perrier and Claude.ai  SPDX-License-Identifier: AGPL-3.0-or-later

"use strict";

// per ue its sinr, its rates and its height, per cell its losses/s
const { open: openLtePanel, answer: lteAnswer } = itemPanels({
  type: "lte", ctl: "/ctl/cnf-lte", events: "",
  kind: nd => nd && nd.nr ? "nr" : "lte",
  hint: kind => `ue1 speed=50 heading=0   or   ${kind === "nr" ? "gnb2" : "enb2"}` +
                " power=off   or   ue1 path=<file>",
  help: "a route: a file of <seconds> <x> <y> lines in metres, " +
        "loop a line alone to go round",
  // the file is the route of path=
  fill: (line, file) => (line.replace(/ ?path=[^ ]*/, "") + " path=" + file).trim(),
  ids: /^(ue|enb|gnb)\d+$/,
  point: (p, id, line, o, now) => {
    const prev = p.last[id], lost = itemNum(o, "dl_lost") + itemNum(o, "ul_lost");
    p.last[id] = { t: now, lost };
    return { t: now, dl: itemNum(o, "dl_mbps"), ul: itemNum(o, "ul_mbps"),
             sinr: o.sinr !== undefined && !line.includes(" off ") ?
                   itemNum(o, "sinr") : null, alt: itemNum(o, "alt"),
             lost: prev && now > prev.t ?
                   Math.max(0, (lost - prev.lost) / (now - prev.t)) : 0 };
  },
  height: 284, legend: 278,
  strips: (ctx, w, ids, hist) => {
    const ues = ids.filter(id => id.startsWith("ue"));
    itemStrip(ctx, 4, 70, w, "sinr of the downlink at each ue", "dB", ues, ids,
              hist, s => s.sinr);
    itemStrip(ctx, 82, 70, w, "rate of each ue: down solid, up dashed", "Mb/s",
              ues, ids, hist, (s, d) => d ? s.ul : s.dl, true);
    itemStrip(ctx, 160, 44, w, "height of each ue above the ground", "m", ues,
              ids, hist, s => s.alt);
    itemStrip(ctx, 212, 50, w, "transport blocks lost by each cell", "/s",
              ids.filter(id => /^[eg]nb/.test(id)), ids, hist, s => s.lost);
  },
});

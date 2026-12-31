// cr-lab.js — a lab as a file on the canvas: a lab.yml, its directory or a
// tar of it dropped on the page, shown as a text to change, is given to
// cloonix cli <net> apply by the Demo panel. The buttons of the panel: Edit
// lab opens that of the net the same way, Save lab downloads it.

"use strict";

// the one of cloonix try
const FIRST_LAB = "two_sites";
const LAB_MAX = 1400000;       // bytes of a lab from a browser, see WS_RX_MAX
// what an empty net proposes
const LAB_FIRST = `about: two machines on one lan

nodes:
    pc1:
    pc2:

links:
    lan1: [pc1 10.0.0.1/24, pc2 10.0.0.2/24]

tests:
    - pc1  ping -c 1 -W 1 10.0.0.2   within 20
`;
// the lab whose Apply has not ended well yet: Edit lab opens it again
let g_lab_kept = null;
// what the net does not know of the lab it was made from: its text, its
// tests, its lines to try; those of the play that goes on, then of the net
let g_lab_playing = "", g_lab_own = "";

// The files of an entry dropped, [{ name, data }], a directory with its own.
function labFiles(entry, dir) {
  if (entry.isFile)
    return new Promise((ok, ko) => entry.file(ok, ko))
      .then(f => f.arrayBuffer())
      .then(b => [{ name: dir + entry.name, data: new Uint8Array(b) }]);
  const reader = entry.createReader(), all = [];
  const more = () => new Promise((ok, ko) => reader.readEntries(ok, ko))
    .then(list => {
      if (!list.length)
        return Promise.all(all).then(a => [].concat(...a));
      list.forEach(e => all.push(labFiles(e, dir + entry.name + "/")));
      return more();
    });
  return more();
}

// The files of a tar, gzip or not; a text alone is a lab.yml.
async function labUntar(data) {
  if (data[0] === 0x1f && data[1] === 0x8b)
    data = new Uint8Array(await new Response(new Blob([data]).stream()
      .pipeThrough(new DecompressionStream("gzip"))).arrayBuffer());
  const dec = new TextDecoder(), files = [];
  const text = (at, len) => dec.decode(data.subarray(at, at + len))
                               .replace(/\0.*$/s, "");
  if (text(257, 5) !== "ustar") return [{ name: "lab.yml", data }];
  let long = "";               // the name a header of its own gives
  for (let at = 0; at + 512 <= data.length && data[at];) {
    const size = parseInt(text(at + 124, 12), 8) || 0, body = at + 512;
    const kind = text(at + 156, 1) || "0", dir = text(at + 345, 155);
    const name = long || (dir ? dir + "/" : "") + text(at, 100);
    long = "";
    if (kind === "0")
      files.push({ name, data: data.slice(body, body + size),
                   mode: parseInt(text(at + 100, 8), 8) & 0o777 });
    else if (kind === "x")
      long = (/\d+ path=(.*)\n/.exec(text(body, size)) || ["", ""])[1];
    else if (kind === "L")
      long = text(body, size);
    at = body + Math.ceil(size / 512) * 512;
  }
  return files;
}

// A tar of these files. A browser does not say which can be run: those that
// begin by #! are.
function labTar(files) {
  const enc = new TextEncoder(), parts = [];
  files.forEach(f => {
    const head = new Uint8Array(512), name = enc.encode(f.name);
    if (name.length > 100) throw new Error(f.name + ": over 100 letters");
    const put = (at, text) => head.set(enc.encode(text), at);
    const octal = (at, len, nb) => put(at, nb.toString(8).padStart(len, "0"));
    head.set(name);
    octal(100, 7, f.mode ||
               (f.data[0] === 35 && f.data[1] === 33 ? 0o755 : 0o644));
    octal(108, 7, 0);
    octal(116, 7, 0);
    octal(124, 11, f.data.length);
    octal(136, 11, 0);
    put(148, "        0");
    put(257, "ustar\u000000");
    octal(148, 6, head.reduce((sum, b) => sum + b, 0));
    head[154] = 0;
    parts.push(head, f.data, new Uint8Array(-f.data.length & 511));
  });
  parts.push(new Uint8Array(1024));
  const all = new Uint8Array(parts.reduce((sum, p) => sum + p.length, 0));
  let at = 0;
  parts.forEach(p => { all.set(p, at); at += p.length; });
  return all;
}

function labBase64(data) {
  let text = "";
  for (let i = 0; i < data.length; i += 3000)
    text += btoa(String.fromCharCode(...data.subarray(i, i + 3000))) + "\n";
  return text;
}

// The lab.yml among the files, the nearest to their top.
function labYml(files) {
  return files.filter(f => /\.ya?ml$/.test(f.name))
              .sort((a, b) => a.name.length - b.name.length)[0];
}

// What a lab says of itself: its name: and its about:, or its file.
function labTitle(files) {
  const yml = labYml(files);
  const text = yml ? new TextDecoder().decode(yml.data) : "";
  const key = k => {
    const m = new RegExp("^" + k + ":[ \\t]*(.*)((?:\n(?:[ \\t]+.*)?)*)",
                         "m").exec(text) || ["", "", ""];
    if (!/^[|>]/.test(m[1])) return m[1].replace(/^(["'])(.*)\1$/, "$2");
    const rows = m[2].replace(/^\n+|\s+$/g, "").split("\n");
    const deep = /^ */.exec(rows[0])[0].length;
    return rows.map(r => r.slice(deep)).join("\n");
  };
  return { name: key("name") || (yml || files[0]).name, about: key("about"),
           text };
}

// The ends of a link, { text, name, itf, list: its addresses }: an eth with no
// name is the one after that of the link before, next keeps them from row to
// row; no itf, no end but a setting.
function labEnds(row, next) {
  return row.split(",").map(text => {
    text = text.trim();
    const words = text.split(/\s+/), name = words[0];
    if (/=/.test(name) || !name) return { text };
    const itf = /^(eth|wlan)\d+$/.test(words[1]) ? words[1]
                                                 : "eth" + (next[name] || 0);
    if (itf.startsWith("eth")) next[name] = +itf.slice(3) + 1;
    return { text, name, itf,
             list: words.filter(w => /^[0-9a-f.:]+\/\d+$/i.test(w)) };
  });
}

// The addresses a lab gives its machines, name -> { eth0: [address, ..] }.
function labAddresses(text) {
  const out = {}, next = {}, links = /^links:\n((?: .*\n)*)/m.exec(text);
  for (const row of links ? links[1].matchAll(/\[(.*)\]/g) : [])
    labEnds(row[1], next).forEach(({ name, itf, list }) => {
      if (list && list.length) (out[name] = out[name] || {})[itf] = list;
    });
  return out;
}

// The text of a lab in a box, to change, and those of the files beside it,
// then given to apply. whole: it is all of the net, what it does not name goes.
function labAsk(files, whole) {
  const yml = labYml(files);
  if (!yml) {
    sayNo("no lab.yml in what was dropped: " + files.map(f => f.name)
                                                    .slice(0, 5).join(" "));
    return;
  }
  const dialog = panelDialog("A lab as a file: " + labTitle(files).name);
  const area = document.createElement("textarea");
  // the file open in the box, its text before a change
  let open = null, was = "";
  const keep = () => {
    if (open && area.value !== was) open.data = new TextEncoder().encode(area.value);
  };
  const top = yml.name.slice(0, yml.name.lastIndexOf("/") + 1);
  const tabs = document.createElement("div");
  tabs.style.cssText = `display:flex; flex-wrap:wrap; gap:4px; overflow:auto;
    max-width:min(76vw,860px); max-height:84px;`;
  const show = (file, tab) => {
    keep();
    open = file;
    area.value = was = new TextDecoder().decode(file.data);
    for (const one of tabs.children) one.classList.toggle("main", one === tab);
  };
  [yml, ...files.filter(f => f !== yml && f.data.indexOf(0) < 0)].forEach(f => {
    const tab = panelBtn(f.name.startsWith(top) ? f.name.slice(top.length) :
                                                  f.name, "");
    tab.addEventListener("click", () => { show(f, tab); area.focus(); });
    tabs.appendChild(tab);
  });
  show(yml, tabs.firstChild);
  if (tabs.children.length > 1) dialog.box.appendChild(tabs);
  area.spellcheck = false;
  area.style.cssText = `width:min(76vw,860px); height:min(60vh,560px);
    background:var(--well); color:var(--ink); border:1px solid var(--line); padding:8px;
    border-radius:4px; font:13px/1.45 'SF Mono','Fira Code',monospace;
    white-space:pre; tab-size:4;`;
  // a new line begins under the one before
  area.addEventListener("keydown", e => {
    e.stopPropagation();
    if (e.key !== "Enter") return;
    e.preventDefault();
    const at = area.selectionStart;
    const line = area.value.slice(area.value.lastIndexOf("\n", at - 1) + 1, at);
    area.setRangeText("\n" + /^ */.exec(line)[0], at, area.selectionEnd, "end");
  });
  dialog.box.appendChild(area);
  const say = document.createElement("div");
  say.style.cssText = "max-width:min(76vw,860px); color:var(--soft);";
  say.textContent = `Apply: ${g_net} is made to be this. What it has not is ` +
    "added, what is not so is made again, what is so is left alone.";
  dialog.box.appendChild(say);
  const row = document.createElement("div");
  row.style.cssText = "display:flex; gap:8px; align-items:center;";
  const only = document.createElement("input");
  only.type = "checkbox";
  only.checked = whole;
  const label = document.createElement("label");
  label.style.cssText = "flex:1; cursor:pointer;";
  label.append(only, " delete what the file does not name");
  row.appendChild(label);
  [["Apply", "main", "apply"], ["Say it only", "", "dry"],
   ["Cancel", "", ""]].forEach(([text, kind, how]) => {
    const b = panelBtn(text, kind);
    b.addEventListener("click", () => {
      let data = null;
      if (how) {
        keep();
        try { data = labTar(files); }
        catch (err) { sayNo(err.message); return; }
        if (data.length > LAB_MAX) {
          sayNo(`${data.length} bytes, ${LAB_MAX} at most from here: ` +
                `cloonix cli ${g_net} apply takes any size`);
          return;
        }
      }
      dialog.close();
      g_lab_kept = how ? { files, whole: only.checked } : null;
      if (how)
        demoPanel().playLab(how + (only.checked ? " --only" : ""),
                            labBase64(data), labTitle(files));
    });
    row.appendChild(b);
  });
  dialog.box.appendChild(row);
  area.focus();
  area.setSelectionRange(0, 0);
}

// A lab begins to play; how "" is a demo, which erases it.
function labBegin(how, text) {
  g_lab_playing = how.indexOf("dry") === 0 ? null :
    (text.match(/^(about|tests|try):.*\n(?:(?:[ \t-].*)?\n)*/gm) || [])
      .map(one => one.trimEnd() + "\n").join("\n");
}

// The end of a play: a lab made is kept no more.
function labEnd(ok) {
  if (!ok || g_lab_playing === null) return;
  g_lab_own = g_lab_playing;
  g_lab_kept = null;
}

// One line of the client by /play, those of lab_script of web_ctl_play.c,
// with no panel: what it says to onLine, then its end.
function labRun(what, body, onLine, onEnd) {
  const ws = new WebSocket(wsUrl("/play"));
  let over = false;
  const end = ok => { if (!over) { over = true; ws.close(); onEnd(ok); } };
  ws.onopen = () => ws.send(`#!cloonix-play-lab ${what}\n${body}`);
  ws.onerror = ws.onclose = () => end(false);
  ws.onmessage = ev => {
    const line = ev.data.replace(/\r?\n$/, "");
    if (line.startsWith("[DONE")) end(/ok=1/.test(line));
    else if (!line.startsWith(">>> ")) onLine(line);
  };
  return () => { over = true; ws.close(); };
}

// dump lab: the text of the file, or a tar with those of the machines; null
// when it is not got.
function labDump(panelSay, done) {
  let text = "";
  labRun("dump", "", line => {
    if (/^[A-Za-z0-9+\/]+=*$/.test(line)) text += line;
    else panelSay(line + "\n");
  }, ok => done(ok ? Uint8Array.from(atob(text), c => c.charCodeAt(0)) : null));
}

function labSave(panelSay) {
  labDump(panelSay, data => {
    if (!data) return;
    const tar = data[0] === 0x1f && data[1] === 0x8b;
    const name = g_net + (tar ? "_lab.tar.gz" : "_lab.yml");
    saveFile(name, new Blob([data]));
    panelSay(name + (tar ? ": the lab.yml and the files of its " +
             "machines" : "") + ", to drop here again or for apply\n");
  });
}

function labEdit(panelSay) {
  if (g_lab_kept) labAsk(g_lab_kept.files, g_lab_kept.whole);
  else if (!g_nodes.length)
    labAsk([{ name: "lab.yml", data: new TextEncoder().encode(LAB_FIRST) }],
           true);
  else
    labDump(panelSay, data => data && labUntar(data).then(files => {
      const yml = labYml(files), text = new TextDecoder().decode(yml.data);
      if (g_lab_own)
        yml.data = new TextEncoder().encode(text.trimEnd() + "\n\n" + g_lab_own);
      labAsk(files, true);
    }).catch(err => panelSay("[KO the lab was not read: " + err.message + "]")));
}

document.addEventListener("dragover", e => {
  if (e.dataTransfer && [...e.dataTransfer.types].includes("Files"))
    e.preventDefault();
});
document.addEventListener("drop", e => {
  if (!e.dataTransfer || !e.dataTransfer.files.length) return;
  e.preventDefault();
  const entries = [...e.dataTransfer.items].map(i => i.webkitGetAsEntry())
                                           .filter(Boolean);
  Promise.all(entries.map(one => labFiles(one, "")))
    .then(a => [].concat(...a))
    .then(a => a.length === 1 && /\.(tar|tgz|tar\.gz)$/.test(a[0].name) ?
               labUntar(a[0].data) : a)
    .then(a => labAsk(a, false))
    .catch(err => sayNo("the drop cannot be read: " + err.message));
});

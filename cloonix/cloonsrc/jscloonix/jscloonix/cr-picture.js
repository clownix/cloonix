// cr-picture.js — the picture of the net, for a document: the drawing of
// cr-topo-draw.js painted into an svg, the png made from that svg; on white
// or on the ground of the canvas, the addresses of the machines beside their
// interfaces when a dump of the net as a lab gives them.

"use strict";

const LOOK_PAPER = Object.assign({}, LOOKS.light, { ground: "#ffffff" });
const LOOK_NIGHT = LOOKS.dark;
const PICTURE_SCALE = 2, PICTURE_MAX = 8000, PICTURE_MARGIN = 20;

function xmlText(t) {
  return String(t).replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`);
}

// What the drawing asks of a canvas, as elements of an svg.
class SvgPen {
  constructor() {
    this.out = [];
    this.box = [Infinity, Infinity, -Infinity, -Infinity];
    this.dash = "";
    this.open = false;
    this.beginPath();
  }
  item(name) {
    if (this.open) this.out.push("</g>");
    this.open = !!name;
    if (name) this.out.push(`<g><title>${xmlText(name)}</title>`);
  }
  grow(x0, y0, x1, y1) {
    const b = this.box;
    this.box = [Math.min(b[0], x0), Math.min(b[1], y0),
                Math.max(b[2], x1), Math.max(b[3], y1)];
  }
  beginPath() { this.shape = ""; this.d = ""; this.filled = ""; }
  moveTo(x, y) { this.point("M", x, y); }
  lineTo(x, y) { this.point("L", x, y); }
  closePath() { this.d += "Z"; }
  point(how, x, y) {
    this.d += `${how}${svgNum(x)} ${svgNum(y)}`;
    this.grow(x, y, x, y);
  }
  arc(x, y, r) {
    this.shape = `<circle cx="${svgNum(x)}" cy="${svgNum(y)}" r="${r}"`;
    this.grow(x - r, y - r, x + r, y + r);
  }
  rect(x, y, w, h) {
    this.shape = `<rect x="${svgNum(x)}" y="${svgNum(y)}" width="${w}" ` +
                 `height="${h}"`;
    this.grow(x, y, x + w, y + h);
  }
  // a path of a square of 24 put at x y, s times its size
  icon(d, x, y, s) {
    this.out.push(`<path d="${d}" transform="translate(${svgNum(x)} ` +
                  `${svgNum(y)}) scale(${+s.toFixed(3)})" fill="none" ` +
                  `stroke="${this.strokeStyle}" stroke-width="` +
                  `${this.lineWidth}" stroke-linecap="round" ` +
                  `stroke-linejoin="round"/>`);
  }
  setLineDash(list) { this.dash = list.join(" "); }
  put(look) { this.out.push(`${this.shape || `<path d="${this.d}"`}${look}/>`); }
  fill() {
    this.filled = ` fill="${this.fillStyle}"`;
    this.put(this.filled);
  }
  // a shape filled then edged is one element
  stroke() {
    if (this.filled) this.out.pop();
    this.put(`${this.filled || ` fill="none"`} stroke="${this.strokeStyle}" ` +
             `stroke-width="${svgNum(this.lineWidth)}"` +
             (this.dash ? ` stroke-dasharray="${this.dash}"` : ""));
  }
  text(t, x, y, look) {
    const [, bold, px] = /^(bold )?([\d.]+)px/.exec(this.font);
    const w = String(t).length * px * 0.58;
    const x0 = { center: x - w / 2, start: x, end: x - w, right: x - w }
               [this.textAlign];
    // the baseline: not every reader of svg knows the others
    y += px * { top: 0.8, middle: 0.35, bottom: -0.2 }[this.textBaseline];
    this.grow(x0, y - px, x0 + w, y + px * 0.25);
    const anchor = this.textAlign === "center" ? "" :
                   ` text-anchor="${this.textAlign}"`;
    this.out.push(`<text x="${svgNum(x)}" y="${svgNum(y)}" font-size="${px}"` +
                  `${bold ? ` font-weight="bold"` : ""}${anchor}${look}>` +
                  `${xmlText(t)}</text>`);
  }
  fillText(t, x, y) { this.text(t, x, y, ` fill="${this.fillStyle}"`); }
  strokeText(t, x, y) {
    this.text(t, x, y, ` fill="${this.strokeStyle}" stroke="` +
              `${this.strokeStyle}" stroke-width="${this.lineWidth}" ` +
              `stroke-linejoin="round"`);
  }
  svg(title, ground) {
    this.item("");
    const [x0, y0, x1, y1] = this.box, m = PICTURE_MARGIN;
    const x = Math.floor(x0 - m), y = Math.floor(y0 - m);
    const w = Math.ceil(x1 + m) - x, h = Math.ceil(y1 + m) - y;
    return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" ` +
           `height="${h}" viewBox="${x} ${y} ${w} ${h}" ` +
           `font-family="system-ui,'Segoe UI',Arial,sans-serif" ` +
           `text-anchor="middle">\n` +
           `<title>${xmlText(title)}</title>\n` +
           `<rect x="${x}" y="${y}" width="${w}" height="${h}" ` +
           `fill="${ground}"/>\n${this.out.join("\n")}\n</svg>\n`;
  }
}

function svgNum(v) { return +v.toFixed(1); }

function pictureSvg(look, addresses) {
  const keep = [ctx, g_zoom, g_look, g_addresses], pen = new SvgPen();
  ctx = pen; g_zoom = 1; g_look = look; g_addresses = addresses;
  try { drawItems(); }
  finally {
    [ctx, g_zoom, g_look, g_addresses] = keep;
    g_labels = [];
  }
  return pen.svg(g_net, look.ground);
}

function pictureName(kind) {
  const d = new Date(), two = n => String(n).padStart(2, "0");
  return `cloonix-${g_net || "net"}-${d.getFullYear()}-` +
         `${two(d.getMonth() + 1)}-${two(d.getDate())}-` +
         `${two(d.getHours())}${two(d.getMinutes())}${two(d.getSeconds())}` +
         `.${kind}`;
}

// The menu of the canvas: the picture shown, its choices, the two files.
function savePicture() {
  if (!g_nodes.length && !g_lans.length) {
    sayNo("nothing on the canvas to save");
    return;
  }
  const dialog = panelDialog(`The picture of ${g_net}`);
  const view = document.createElement("img");
  view.style.cssText = `max-width:min(76vw,860px); max-height:60vh;
    align-self:center; border:1px solid var(--line);`;
  dialog.box.appendChild(view);
  const row = document.createElement("div");
  row.style.cssText = `display:flex; flex-wrap:wrap; gap:8px 14px;
    align-items:center;`;
  dialog.box.appendChild(row);
  const box = text => {
    const b = document.createElement("input"), l = document.createElement("label");
    b.type = "checkbox";
    b.addEventListener("change", paint);
    l.style.cursor = "pointer";
    l.append(b, " " + text);
    row.appendChild(l);
    return b;
  };
  let svg = "", addresses = {};
  function paint() {
    svg = pictureSvg(night.checked ? LOOK_NIGHT : LOOK_PAPER,
                     tell.checked ? addresses : {});
    view.src = "data:image/svg+xml," + encodeURIComponent(svg);
  }
  const night = box("dark ground"), tell = box("addresses");
  tell.parentElement.style.flex = "1";
  const say = el("div", "min-height:1.5em;color:var(--soft);");
  dialog.box.appendChild(say);     // on its line: no button moves when it changes
  const save = (kind, blob) => {
    const name = pictureName(kind);
    saveFile(name, blob);
    say.textContent = name;
  };
  const button = (text, kind, click) =>
    row.appendChild(panelBtn(text, kind, click));
  button("Save svg", "main",
         () => save("svg", new Blob([svg], { type: "image/svg+xml" })));
  button("Save png", "main", () => view.decode().then(() => {
    const w = view.naturalWidth, h = view.naturalHeight;
    const scale = Math.min(PICTURE_SCALE, PICTURE_MAX / w, PICTURE_MAX / h);
    const off = document.createElement("canvas");
    off.width = Math.ceil(w * scale);
    off.height = Math.ceil(h * scale);
    off.getContext("2d").drawImage(view, 0, 0, off.width, off.height);
    off.toBlob(b => b ? save("png", b) : sayNo("the png could not be made"),
               "image/png");
  }).catch(e => sayNo("the png could not be made: " + e.message)));
  button("Close", "", dialog.close);

  tell.disabled = true;
  paint();
  if (!g_nodes.some(n => n.type === "cnt" || n.type === "kvm")) return;
  say.textContent = "the addresses are asked to the machines…";
  addressRead(() => {
    addresses = g_addresses;
    tell.disabled = !Object.keys(addresses).length;
    tell.checked = !tell.disabled;
    say.textContent = tell.disabled ? "no machine has an address" : "";
    paint();
  }, why => { say.textContent = "no address: " + why; });
}

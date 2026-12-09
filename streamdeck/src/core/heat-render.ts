/**
 * (1.4.3) Heating looks: a heated room (or a radiator head) on one key - its name readable at the top, the mode
 * it is on now ("eco", "max"), how far its valves are open and its temperature drawn behind - in twenty ways to
 * choose from (Reading and Thermostat keys, "Heating look"). Drawn only from the model; nothing here asks anything.
 */
import { P, X } from "./palette.js";
import { keyGlyph } from "./glyphs.js";
import type { Info } from "./themes.js";
import { elemHeard, fit, fitSize, icon as icon0, n, nameLines, svgDoc, text, textWidth, type ElemScale, type NameFit, type TextScale } from "./svg.js";

export interface HeatModel {
  /** The room (or the key's own label). */
  name: string;
  /** The mode on now, lower case: plan's step ("eco"), "max", "by hand"... "" when unknown. */
  mode: string;
  /** How far the valves are open, 0..100; null when nothing says. */
  valve: number | null;
  /** The temperature over the key's span, oldest first. */
  history: number[];
  /** The temperature wanted, for the look that draws it; null without one. */
  wanted: number | null;
  online: boolean;
  /** (1.4.4) The badges every key draws: locked, held to act, a low battery, taken by hand. */
  allowed?: boolean;
  hold?: boolean;
  battery?: number | null;
  taken?: boolean;
}

/** The looks by number (1..20), as the property inspector lists them. */
export const HEAT_LOOKS: readonly string[] = [
  "Classic plus", "Valve pill", "Side bar", "Valve ring", "Header & footer", "Big valve", "Tinted", "Columns", "Arc around", "Radiator",
  "Colour header", "Minimal", "Glass card", "Half dial", "Wanted line", "Glyph tile", "Flame size", "Edge frame", "Two halves", "Neon",
];
export const HEAT_LOOK_MAX = HEAT_LOOKS.length;

const GLYPH: Record<string, string> = { plan: "calendar", comfort: "sun", eco: "leaf", night: "moon", max: "flame", off: "power", manual: "hand", "by hand": "hand" };
const COLOUR: Record<string, string> = { plan: P.info, comfort: P.warn, eco: P.ok, night: P.purple, max: P.orange, off: P.dim, manual: P.water, "by hand": P.water };

/** A heating look's number from a setting: 1..20, else 0 (the key's usual look). */
export function heatLookOf(v: unknown): number {
  const k = typeof v === "string" && v.trim() !== "" ? Number(v) : v;
  return typeof k === "number" && Number.isInteger(k) && k >= 1 && k <= HEAT_LOOK_MAX ? k : 0;
}

type Pt = [number, number];
const VALVE = P.water;

function points(h: number[], x: number, y: number, w: number, ht0: number): Pt[] {
  // (1.4.4) the graph at its size: taller or lower, its bottom where it was
  elemHeard("graph");
  const ht = Math.max(6, Math.min(ht0 * K.graph, y + ht0 - 4));
  y += ht0 - ht;
  const lo = Math.min(...h) - 0.3, hi = Math.max(...h) + 0.3;
  return h.map((v, i) => [x + (i / (h.length - 1)) * w, y + ht - ((v - lo) / (hi - lo)) * ht]);
}
function smooth(p: Pt[]): string {
  let d = `M${n(p[0]![0])} ${n(p[0]![1])}`;
  for (let i = 1; i < p.length; i++) {
    const [x0, y0] = p[i - 1]!, [x1, y1] = p[i]!, mx = (x0 + x1) / 2;
    d += ` C${n(mx)} ${n(y0)} ${n(mx)} ${n(y1)} ${n(x1)} ${n(y1)}`;
  }
  return d;
}
const area = (p: Pt[], bottom: number): string => smooth(p) + ` L${n(p[p.length - 1]![0])} ${n(bottom)} L${n(p[0]![0])} ${n(bottom)} Z`;
const grad = (id: string, c: string, a1: number, a2: number): string =>
  `<linearGradient id="${id}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${c}" stop-opacity="${a1}"/><stop offset="1" stop-color="${c}" stop-opacity="${a2}"/></linearGradient>`;
/** An arc in radians (0 = right, clockwise on screen). */
function arc(cx: number, cy: number, r: number, a0: number, a1: number): string {
  const p = (a: number): Pt => [cx + r * Math.cos(a), cy + r * Math.sin(a)];
  const [x0, y0] = p(a0), [x1, y1] = p(a1);
  return `M${n(x0)} ${n(y0)} A${r} ${r} 0 ${a1 - a0 > Math.PI ? 1 : 0} 1 ${n(x1)} ${n(y1)}`;
}
function T(x: number, y: number, s: string, size: number, fill: string, weight = 600, anchor: "start" | "middle" | "end" = "start", extra = ""): string {
  const t = text(x, y, s, { size, fill, weight, anchor });
  return extra ? t.replace("<text ", `<text ${extra} `) : t;
}
/** The biggest of `sizes` the word fits `w` at. */
function sized(word: string, sizes: number[], w: number, weight = 750): number {
  const k = K.value;
  // (1.4.4) at the key's Value size; bigger, the usual sizes stay below as the fallbacks
  const all = k === 1 ? sizes : k > 1 ? [...new Set([...sizes.map((z) => z * k), ...sizes])].sort((a, b) => b - a) : sizes.map((z) => Math.max(6, z * k));
  for (const s of all) if (textWidth(word, s, weight) <= w) return s;
  return all[all.length - 1]!;
  return sizes[sizes.length - 1]!;
}

/**
 * (1.4.4) The key's Sizes: the name, the mode (as the key's Value), the valve (as its second value, Detail), the small
 * words beside it (Unit), the icon and the graph. Set while one look is drawn (drawing is synchronous); 1 = as before.
 */
export interface HeatSizes {
  ts?: TextScale;
  es?: ElemScale;
  /** (1.4.4) What the key shows (its Show switches): the name, the mode (state / mode), the valve (detail), icons, the graph, the wanted line (target). */
  info?: Info;
  /** (1.4.4) The key's own colour for the mode, and for "off". */
  accent?: string;
  offAccent?: string;
  /** (1.4.4) How a long name is laid: cut with "…", shrunk to fit, or on two lines. */
  fit?: NameFit;
}
const K1 = { name: 1, value: 1, detail: 1, unit: 1, icon: 1, graph: 1, meter: 1, bar: 1, badges: 1 };
let K = K1;
let O: HeatSizes = {};
/** The width the badges chip takes from the top right (0: none), the names keep clear of it. */
let CHIP = 0;
const shown = (k: keyof Info): boolean => O.info?.[k] ?? true;
/** What shows the valve (a bar, a ring, a pill): drawn with its number, hidden with it. */
const V = (svg: string): string => (shown("detail") ? svg : "");
/** The looks whose valve is a gauge (ring, arc, half dial, frame) or a level bar: their size rows. */
const METER = [4, 9, 14, 18], BAR = [3, 5, 10, 12];
/** Where a text may reach: the key's inner edges about its anchor. */
function room(x: number, anchor: "start" | "middle" | "end"): number {
  return anchor === "start" ? 136 - x : anchor === "end" ? x - 8 : 2 * Math.min(x - 8, 136 - x);
}
/** A size times k; bigger, held to what still fits `w` (never below the size itself). */
function grown(s: string, size: number, k: number, w: number, weight: number): number {
  if (k === 1) return size;
  if (k < 1) return Math.max(6, size * k);
  for (let z = size * k; z > size; z -= 1) if (textWidth(s, z, weight) <= w) return z;
  return size;
}
/** A text of a role, its size scaled by that role's factor. */
function TR(k: number, x: number, y: number, s: string, size: number, fill: string, weight = 600, anchor: "start" | "middle" | "end" = "start", extra = "", w?: number): string {
  return T(x, y, s, grown(s, size, k, Math.min(room(x, anchor), w ?? 999), weight), fill, weight, anchor, extra);
}
/** The name at the top, fitted to `w` at its size (bigger only as far as it still fits whole). */
function TN(x: Ctx, px: number, py: number, size: number, w: number, fill: string, weight = 650, anchor: "start" | "middle" | "end" = "start"): string {
  if (!shown("name") || !x.m.name) return "";
  // at the top, clear of the badges chip
  // (a centred name moves to the left edge: it keeps the most of its width)
  if (CHIP && py < 50 && anchor === "middle") {
    anchor = "start";
    px = Math.max(12, px - w / 2);
  }
  if (CHIP && py < 50 && anchor === "start") w = Math.min(w, 136 - CHIP - px);
  const z = grown(x.m.name, size, K.name, w, weight), how = O.fit ?? "cut";
  if (how === "fit") {
    const f = fitSize(x.m.name, [z, z * 0.9, z * 0.8, z * 0.7, z * 0.6, z * 0.5], w, weight);
    return T(px, py, f.text, f.size, fill, weight, anchor);
  }
  if (how === "wrap") {
    const l = nameLines(x.m.name, "wrap", z, w, weight, 2);
    if (l.lines.length > 1) {
      // two lines: the second where the one was, the first above it (kept on the key)
      const lh = l.size * 1.05, y1 = Math.max(l.size * 0.8 + 3, py - lh);
      return T(px, y1, l.lines[0]!, l.size, fill, weight, anchor) + T(px, y1 + lh, l.lines[1]!, l.size, fill, weight, anchor);
    }
    return T(px, py, l.lines[0] ?? x.m.name, l.size, fill, weight, anchor);
  }
  return T(px, py, fit(x.m.name, z, w, weight), z, fill, weight, anchor);
}
/** The mode's word (hidden when the key hides its state or its mode). */
function TW(x: number, y: number, s: string, size: number, fill: string, weight = 600, anchor: "start" | "middle" | "end" = "start", extra = ""): string {
  return shown("state") && shown("mode") ? T(x, y, s, size, fill, weight, anchor, extra) : "";
}
/** The valve's number (the key's second value: Detail), hidden with it. */
function TV(x: number, y: number, s: string, size: number, fill: string, weight = 600, anchor: "start" | "middle" | "end" = "start", extra = "", w?: number): string {
  return shown("detail") ? TR(K.detail, x, y, s, size, fill, weight, anchor, extra, w) : "";
}
/** The small word beside the valve ("valve", "%"): the key's Unit size. */
function TU(x: number, y: number, s: string, size: number, fill: string, weight = 600, anchor: "start" | "middle" | "end" = "start", extra = "", w?: number): string {
  return shown("detail") ? TR(K.unit, x, y, s, size, fill, weight, anchor, extra, w) : "";
}
/** An icon at the icon size, grown about its middle. */
function icon(name: string, x: number, y: number, size: number, stroke: string, width?: number): string {
  if (!shown("icon")) return "";
  elemHeard("icon");
  if (K.icon === 1) return icon0(name, x, y, size, stroke, width);
  const z = size * K.icon;
  return icon0(name, x + (size - z) / 2, y + (size - z) / 2, z, stroke, width);
}

interface Ctx {
  m: HeatModel;
  c: string;
  word: string;
  Word: string;
  glyph: string;
  /** 0..100, 0 when unknown */
  v: number;
  vs: string;
  vn: string;
  h: number[] | null;
}

/** One of the twenty looks (1..20) for this model. */
export function renderHeatLook(look: number, m: HeatModel, sz: HeatSizes = {}): string {
  const t = sz.ts, e = sz.es;
  // the mode is the key's value (and its mode / preset); as in Classic, a text grows only so far
  K = {
    name: t?.name ?? 1, value: Math.min(1.8, (t?.value ?? 1) * (t?.mode ?? 1)), detail: Math.min(1.5, t?.detail ?? 1), unit: Math.min(1.6, t?.unit ?? 1),
    icon: Math.min(1.4, e?.icon ?? 1), graph: e?.graph ?? 1, meter: e?.meter ?? 1, bar: e?.bar ?? 1, badges: Math.min(1.5, e?.badges ?? 1),
  };
  O = sz;
  CHIP = chipWidth(m);
  try {
    return drawLook(look, m);
  } finally {
    K = K1;
    O = {};
    CHIP = 0;
  }
}

function drawLook(look: number, m: HeatModel): string {
  const k = heatLookOf(look) || 1;
  if (shown("detail")) {
    if (METER.includes(k)) elemHeard("meter");
    if (BAR.includes(k)) elemHeard("bar");
  }
  const mode = m.mode.trim().toLowerCase();
  const word = !m.online ? "offline" : mode || "—";
  const c = !m.online ? P.crit : (mode === "off" ? O.offAccent : O.accent) ?? COLOUR[mode] ?? P.info;
  const v = m.online && m.valve !== null && Number.isFinite(m.valve) ? Math.max(0, Math.min(100, Math.round(m.valve))) : null;
  const h = m.history.filter((x) => Number.isFinite(x)).slice(-40);
  const ctx: Ctx = {
    m, c, word, Word: word.charAt(0).toUpperCase() + word.slice(1), glyph: m.online ? keyGlyph(GLYPH[mode] ?? "thermo") : "wifiOff",
    v: v ?? 0, vs: v === null ? "—" : `${v} %`, vn: v === null ? "—" : String(v), h: h.length >= 2 && shown("graph") ? h : null,
  };
  const [body, defs, bg] = LOOKS[k - 1]!(ctx);
  return svgDoc(144, 144, `<rect width="144" height="144" fill="${bg ?? P.bg}"/>` + body + marks(m), defs);
}

/** (1.4.4) The key's badges in a small chip in the top right corner, over the look (the Badges size). */
function markList(m: HeatModel): [string, string][] {
  const list: [string, string][] = [];
  if (m.allowed === false) list.push(["lock", P.crit]);
  if (shown("battery") && typeof m.battery === "number" && m.battery <= 20) list.push(["battery", m.battery <= 10 ? P.crit : P.warn]);
  if (m.hold) list.push(["hand", P.dim]);
  if (m.taken) list.push(["person", P.warn]);
  return list;
}
const S0 = 14, GAP = 4, PAD = 4;
function chipWidth(m: HeatModel): number {
  const l = markList(m).length;
  return l ? (l * S0 + (l - 1) * GAP + 2 * PAD) * Math.min(1.5, O.es?.badges ?? 1) + 4 : 0;
}
function marks(m: HeatModel): string {
  const list = markList(m);
  if (!list.length) return "";
  const k = K.badges, s0 = S0, gap = GAP, pad = PAD, w = list.length * s0 + (list.length - 1) * gap + 2 * pad, h = s0 + 2 * pad;
  let g = `<rect x="${n(140 - w)}" y="4" width="${n(w)}" height="${n(h)}" rx="${n(h / 2)}" fill="${P.bg}" fill-opacity=".88" stroke="${P.line}"/>`;
  list.forEach(([name, c], i) => (g += icon0(name, 140 - w + pad + i * (s0 + gap), 4 + pad, s0, c, 2)));
  return k === 1 ? g : `<g transform="matrix(${n(k)} 0 0 ${n(k)} ${n(140 * (1 - k))} ${n(4 * (1 - k))})">${g}</g>`;
}

type Look = (x: Ctx) => [string, string, string?];
const nm = (x: Ctx, size: number, w: number): string => fit(x.m.name, size, w, 650);
const graphArea = (x: Ctx, y: number, ht: number, bottom = 144, a1 = 0.28, a2 = 0.02, line = 0, w = 144, x0 = 0): [string, string] => {
  if (!x.h) return ["", ""];
  const p = points(x.h, x0, y, w, ht);
  return [`<path d="${area(p, bottom)}" fill="url(#hg)"/>` + (line ? `<path d="${smooth(p)}" stroke="${x.c}" stroke-opacity="${line}" stroke-width="2" fill="none"/>` : ""), grad("hg", x.c, a1, a2)];
};
const graphLine = (x: Ctx, y: number, ht: number, stroke: string, op: number, extra = "", w = 144, x0 = 0): string =>
  x.h ? `<path d="${smooth(points(x.h, x0, y, w, ht))}" stroke="${stroke}" stroke-opacity="${op}" stroke-width="2" fill="none" ${extra}/>` : "";

const LOOKS: Look[] = [
  // 1 Classic plus
  (x) => {
    const [g, d] = graphArea(x, 70, 60, 144, 0.28, 0.02, 0.45);
    return [g + icon(x.glyph, 12, 12, 18, x.c, 2) + TN(x, 36, 27, 16, 96, P.text, 650)
      + TW(12, 84, x.word, sized(x.word, [42, 36, 30, 24, 19], 122), x.c, 750, "start", 'letter-spacing="-0.5"')
      + V(icon("drop", 12, 112, 16, VALVE, 2)) + TV(32, 126, x.vs, 18, P.text, 700), d];
  },
  // 2 Valve pill
  (x) => {
    const [g, d] = graphArea(x, 86, 50, 144, 0.32, 0, 0.7);
    return [g + TN(x, 12, 28, 17, 120, P.text, 650)
      + V(`<rect x="80" y="38" width="54" height="22" rx="11" fill="${VALVE}" fill-opacity=".16" stroke="${VALVE}" stroke-opacity=".5"/>`) + TV(107, 54, x.vs.replace(" ", ""), 14, VALVE, 700, "middle", "", 46)
      + TW(12, 94, x.Word, sized(x.Word, [36, 30, 25, 20], 122), x.c, 750), d];
  },
  // 3 Side bar
  (x) => {
    const [g, d] = graphArea(x, 80, 56, 144, 0.3, 0.02, 0, 124), hh = 112 * x.v / 100;
    const bw = Math.min(16, 8 * K.bar), bx = 136 - bw;
    return [g + V(`<rect x="${n(bx)}" y="16" width="${n(bw)}" height="112" rx="${n(bw / 2)}" fill="${P.line}"/>` + (hh > 0 ? `<rect x="${n(bx)}" y="${n(16 + 112 - hh)}" width="${n(bw)}" height="${n(Math.max(bw, hh))}" rx="${n(bw / 2)}" fill="${VALVE}"/>` : ""))
      + TN(x, 12, 28, 16, 110, P.text, 650) + TW(12, 78, x.word, sized(x.word, [40, 34, 28, 22, 18], 110), x.c, 750) + TV(12, 124, x.vs === "—" ? "—" : x.vs + " open", 14, P.dim, 650), d];
  },
  // 4 Valve ring
  (x) => {
    const [g, d] = graphArea(x, 88, 48);
    const a0 = -Math.PI / 2, a1 = a0 + (x.v / 100) * Math.PI * 2 - (x.v >= 100 ? 0.001 : 0);
    return [g + TN(x, 12, 28, 16, 120, P.text, 650) + TW(12, 76, x.word, sized(x.word, [34, 29, 24, 20], 122), x.c, 750)
      + V(`<circle cx="112" cy="110" r="20" stroke="${P.line}" stroke-width="${n(Math.min(12, 5 * K.meter))}" fill="${P.bg}" fill-opacity=".7"/>` + (x.v > 0 ? `<path d="${arc(112, 110, 20, a0, a1)}" stroke="${VALVE}" stroke-width="${n(Math.min(12, 5 * K.meter))}" fill="none" stroke-linecap="round"/>` : ""))
      + TV(112, 115, x.vn, x.vn.length > 2 ? 13 : 14, P.text, 700, "middle", "", 30), d];
  },
  // 5 Header & footer
  (x) => {
    const [g, d] = x.h ? graphArea(x, 40, 60, 112, 0.25, 0.02, 0.5) : ["", ""], fb = Math.min(20, 8 * K.bar);
    return [g + `<rect width="144" height="38" fill="${P.panel2}"/>` + TN(x, 72, 25, 17, 128, P.text, 650, "middle")
      + TW(72, 86, x.word, sized(x.word, [38, 32, 27, 22], 128), x.c, 750, "middle")
      + `<rect y="112" width="144" height="32" fill="${P.panel2}"/>` + V(`<rect x="12" y="${n(128 - fb / 2)}" width="68" height="${n(fb)}" rx="${n(fb / 2)}" fill="${P.line}"/>`
      + (x.v > 0 ? `<rect x="12" y="${n(128 - fb / 2)}" width="${n(Math.max(fb, 68 * x.v / 100))}" height="${n(fb)}" rx="${n(fb / 2)}" fill="${VALVE}"/>` : ""))
      + TV(132, 133, x.vs.replace(" ", ""), 15, P.text, 700, "end", "", 44), d];
  },
  // 6 Big valve
  (x) => {
    // the mode in its pill at the Value size (the pill grows with it, to 20 px)
    const ws = K.value < 1 ? 14 * K.value : grown(x.word, 14, K.value, 92, 700), wz = Math.min(20, ws), ph = Math.max(16, wz + 8);
    const cw = textWidth(x.word, wz, 700);
    const big = x.vn, bs = big.length > 2 ? 40 : 44;
    return [graphLine(x, 92, 44, x.c, 0.55) + TN(x, 12, 28, 16, 120, P.text, 650)
      + (shown("state") && shown("mode") ? `<rect x="12" y="${n(49 - ph / 2)}" width="${n(Math.min(120, cw + 30))}" height="${n(ph)}" rx="${n(ph / 2)}" fill="${x.c}" fill-opacity=".18"/>` + icon(x.glyph, 17, 42, 14, x.c, 2) : "") + TW(34, 49 + wz * 0.36, fit(x.word, wz, 92, 700), wz, x.c, 700)
      + TV(12, 112, big, bs, P.text, 750, "start", "", 96) + (big !== "—" ? TU(16 + textWidth(big, grown(big, bs, K.detail, 96, 750), 750), 112, "%", 20, P.dim, 650) : ""), ""];
  },
  // 7 Tinted
  (x) => [`<rect width="144" height="144" fill="url(#hg)"/>` + graphLine(x, 82, 50, X.white, 0.35)
    + TN(x, 12, 28, 17, 120, P.text, 650) + TW(12, 80, x.Word, sized(x.Word, [36, 30, 25, 20], 122), X.white, 750)
    + TV(12, 128, x.vs, 18, X.white, 700, "start", "", 58) + TU(132, 128, "valve", 13, X.white, 600, "end", 'fill-opacity=".7"', 54), grad("hg", x.c, 0.55, 0.12)],
  // 8 Columns
  (x) => {
    let bars = "";
    if (x.h) {
      elemHeard("graph");
      const h = x.h.filter((_, i) => i % 2 === 0), lo = Math.min(...h) - 0.4, hi = Math.max(...h, lo + 0.5);
      bars = h.map((v, i) => { const bh = 8 + Math.min(120, 46 * K.graph) * (v - lo) / (hi - lo); return `<rect x="${n(2 + i * (140 / h.length))}" y="${n(140 - bh)}" width="${n(Math.max(2, 140 / h.length - 2))}" height="${n(bh)}" rx="1.5" fill="${x.c}" fill-opacity="${n(0.12 + 0.25 * i / h.length)}"/>`; }).join("");
    }
    const vt = x.vs.replace(" ", ""), ve = 132 - CHIP, vz = shown("detail") ? grown(vt, 14, K.detail, 40, 700) : 0;
    const ix = shown("detail") ? ve - textWidth(vt, vz, 700) - 17 : 132;
    return [bars + TN(x, 12, 28, 16, ix - 18, P.text, 650) + TW(12, 76, x.word, sized(x.word, [38, 32, 27, 22], 122), x.c, 750)
      + V(icon("drop", ix, 14, 14, VALVE, 2)) + TV(ve, 26, vt, 14, VALVE, 700, "end", "", 40), ""];
  },
  // 9 Arc around
  (x) => {
    const a0 = Math.PI * 0.75, a1 = a0 + Math.PI * 1.5 * x.v / 100;
    const sw = n(Math.min(14, 6 * K.meter));
    return [V(`<path d="${arc(72, 76, 60, Math.PI * 0.75, Math.PI * 2.25)}" stroke="${P.line}" stroke-width="${sw}" fill="none" stroke-linecap="round"/>`
      + (x.v > 0 ? `<path d="${arc(72, 76, 60, a0, Math.max(a0 + 0.01, a1))}" stroke="${VALVE}" stroke-width="${sw}" fill="none" stroke-linecap="round"/>` : ""))
      + graphLine(x, 84, 30, x.c, 0.5, "", 88, 28)
      + TN(x, 72, 48, 15, 84, P.text, 650, "middle") + TW(72, 84, x.word, sized(x.word, [30, 25, 21, 17], 96), x.c, 750, "middle") + TV(72, 136, x.vs, 15, VALVE, 700, "middle"), ""];
  },
  // 10 Radiator
  (x) => {
    const [g, d] = graphArea(x, 30, 40, 76, 0.22, 0), lit = Math.round(5 * x.v / 100);
    let r = "";
    const fw = Math.min(10, 8 * K.bar), fh = Math.min(48, 40 * K.bar);
    for (let i = 0; i < 5; i++) r += `<rect x="${n(78 + i * 11 + (8 - fw) / 2)}" y="${n(128 - fh)}" width="${n(fw)}" height="${n(fh)}" rx="${n(fw / 2)}" fill="${i < lit ? x.c : P.line}" fill-opacity="${i < lit ? 0.9 : 1}"/>`;
    return [g + TN(x, 12, 28, 16, 120, P.text, 650) + TW(12, 74, x.word, sized(x.word, [34, 29, 24, 20], 122), x.c, 750)
      + V(r) + TV(12, 126, x.vs.replace(" ", ""), x.vs.length > 4 ? 19 : 22, P.text, 700, "start", "", 60), d];
  },
  // 11 Colour header
  (x) => {
    const [g, d] = graphArea(x, 82, 52, 144, 0.22, 0);
    return [`<rect width="144" height="40" fill="${x.c}"/>` + TN(x, 12, 27, 17, 94, P.bg, 700) + icon(x.glyph, 112, 11, 18, P.bg, 2.2)
      + g + TW(12, 84, x.Word, sized(x.Word, [32, 27, 22, 18], 122), x.c, 750) + TV(132, 128, x.vs.replace(" ", ""), 18, P.text, 700, "end", "", 60) + TU(12, 128, "valve", 13, P.dim, 600, "start", "", 54), d];
  },
  // 12 Minimal
  (x) => [graphLine(x, 40, 70, x.c, 0.22, 'stroke-dasharray="1 4" stroke-linecap="round"')
    + TN(x, 72, 26, 16, 128, P.dim, 650, "middle") + TW(72, 94, x.word, sized(x.word, [48, 40, 33, 27, 22], 130, 800), x.c, 800, "middle", 'letter-spacing="-1"')
    + V(`<rect x="0" y="${n(144 - Math.min(14, 6 * K.bar))}" width="144" height="${n(Math.min(14, 6 * K.bar))}" fill="${P.line}"/><rect x="0" y="${n(144 - Math.min(14, 6 * K.bar))}" width="${n(144 * x.v / 100)}" height="${n(Math.min(14, 6 * K.bar))}" fill="${VALVE}"/>`) + TV(72, 128, x.vs === "—" ? "—" : x.vs + " open", 13, P.text, 650, "middle"), ""],
  // 13 Glass card
  (x) => {
    const [g, d] = graphArea(x, 20, 110, 144, 0.45, 0.05, 0.8);
    return [g + `<rect x="10" y="44" width="124" height="60" rx="14" fill="${P.panel}" fill-opacity=".82" stroke="${X.white}" stroke-opacity=".08"/>`
      + TN(x, 72, 28, 16, 128, P.text, 650, "middle") + TW(72, 84, x.word, sized(x.word, [30, 25, 21, 17], 112), x.c, 750, "middle") + TV(72, 130, x.vs, 16, P.text, 700, "middle"), d];
  },
  // 14 Half dial
  (x) => {
    const [g, d] = graphArea(x, 36, 36, 76, 0.22, 0), a0 = Math.PI, a1 = Math.PI + Math.PI * x.v / 100;
    return [g + TN(x, 12, 26, 16, 120, P.text, 650) + TW(12, 66, x.word, sized(x.word, [28, 24, 20, 17], 122), x.c, 750)
      + V(`<path d="${arc(72, 134, 40, Math.PI, Math.PI * 2)}" stroke="${P.line}" stroke-width="${n(Math.min(16, 8 * K.meter))}" fill="none" stroke-linecap="round"/>`
      + (x.v > 0 ? `<path d="${arc(72, 134, 40, a0, Math.max(a0 + 0.01, a1))}" stroke="${VALVE}" stroke-width="${n(Math.min(16, 8 * K.meter))}" fill="none" stroke-linecap="round"/>` : ""))
      + TV(72, 132, x.vs.replace(" ", ""), 18, P.text, 700, "middle", "", 56), d];
  },
  // 15 Wanted line
  (x) => {
    let g = "", d = "";
    if (x.h) {
      const w = shown("target") && x.m.wanted !== null && Number.isFinite(x.m.wanted) ? x.m.wanted : null;
      const lo = Math.min(...x.h) - 0.5, hi = Math.max(...x.h, w !== null ? Math.min(w, Math.max(...x.h) + 2) : -Infinity) + 0.5;
      const yy = (v: number) => 132 - (Math.max(lo, Math.min(v, hi)) - lo) / (hi - lo) * 64;
      const p: Pt[] = x.h.map((v, i) => [i * 144 / (x.h!.length - 1), yy(v)]), last = p[p.length - 1]!;
      g = `<path d="${area(p, 144)}" fill="url(#hg)"/>` + (w !== null ? `<line x1="0" x2="144" y1="${n(yy(w))}" y2="${n(yy(w))}" stroke="${x.c}" stroke-dasharray="4 4" stroke-opacity=".7"/>` : "")
        + `<path d="${smooth(p)}" stroke="${P.text}" stroke-opacity=".6" stroke-width="1.8" fill="none"/><circle cx="${n(last[0] - 3)}" cy="${n(last[1])}" r="3.5" fill="${P.text}"/>`;
      d = grad("hg", x.c, 0.2, 0);
    }
    const vt = x.vs.replace(" ", ""), ve = 132 - CHIP, vw = shown("detail") ? textWidth(vt, grown(vt, 15, K.detail, 44, 700), 700) + 10 : 0;
    return [g + TN(x, 12, 26, 16, Math.min(122, ve - vw - 12), P.text, 650) + TW(12, 60, x.word, sized(x.word, [28, 24, 20, 17], 122), x.c, 750) + TV(ve, 26, vt, 15, VALVE, 700, "end", "", 44), d];
  },
  // 16 Glyph tile
  (x) => {
    const [g, d] = graphArea(x, 96, 40, 144, 0.25, 0);
    return [g + TN(x, 12, 28, 17, 120, P.text, 650)
      + `<rect x="12" y="42" width="44" height="44" rx="12" fill="${x.c}" fill-opacity=".18"/>` + icon(x.glyph, 21, 51, 26, x.c, 2.2)
      + TV(132, 74, x.vn, x.vn.length > 2 ? 30 : 34, P.text, 750, "end", "", 66) + TU(132, 90, "% valve", 11, P.dim, 600, "end", "", 66) + TW(12, 112, fit(x.Word, Math.min(30, K.value < 1 ? 20 * K.value : grown(x.Word, 20, K.value, 120, 700)), 120, 700), Math.min(30, K.value < 1 ? 20 * K.value : grown(x.Word, 20, K.value, 120, 700)), x.c, 700), d];
  },
  // 17 Flame size
  (x) => {
    const [g, d] = graphArea(x, 92, 44, 144, 0.2, 0), s = 18 + 26 * x.v / 100;
    return [g + TN(x, 12, 28, 16, 120, P.text, 650) + TW(12, 72, x.word, sized(x.word, [34, 29, 24, 20], 122), x.c, 750)
      + V(icon("flame", 126 - s, 134 - s, s, x.v > 0 ? P.orange : P.muted, 2.2)) + TV(12, 126, x.vs.replace(" ", ""), 18, P.text, 700, "start", "", 76), d];
  },
  // 18 Edge frame
  (x) => {
    const [g, d] = graphArea(x, 84, 46, 138, 0.22, 0, 0, 132, 6);
    const fw = Math.min(10, 5 * K.meter), fo = 1.5 + fw / 2, fs = 144 - 2 * fo;
    return [g + V(`<rect x="${n(fo)}" y="${n(fo)}" width="${n(fs)}" height="${n(fs)}" rx="22" fill="none" stroke="${P.line}" stroke-width="${n(fw)}"/>`
      + (x.v > 0 ? `<rect x="${n(fo)}" y="${n(fo)}" width="${n(fs)}" height="${n(fs)}" rx="22" fill="none" stroke="${VALVE}" stroke-width="${n(fw)}" pathLength="100" stroke-dasharray="${x.v} 100"/>` : ""))
      + TN(x, 72, 34, 16, 116, P.text, 650, "middle") + TW(72, 80, x.word, sized(x.word, [34, 29, 24, 20], 116), x.c, 750, "middle") + TV(72, 122, x.vs, 16, P.text, 700, "middle"), d];
  },
  // 19 Two halves
  (x) => {
    const [g, d] = graphArea(x, 92, 44, 144, 0.25, 0, 0.6);
    return [g + TN(x, 72, 26, 17, 128, P.text, 650, "middle") + `<line x1="72" x2="72" y1="40" y2="86" stroke="${P.line}" stroke-width="2"/>`
      + icon(x.glyph, 27, 40, 18, x.c, 2) + TW(36, 80, x.word, sized(x.word, [19, 16, 13, 11], 62), x.c, 750, "middle")
      + V(icon("drop", 99, 40, 18, VALVE, 2)) + TV(108, 80, x.vs.replace(" ", ""), 19, P.text, 750, "middle", "", 60), d];
  },
  // 20 Neon
  (x) => [graphLine(x, 112, 26, x.c, 1, 'filter="url(#hglow)"')
    + TN(x, 72, 28, 16, 128, P.text, 650, "middle") + TW(72, 74, x.word, sized(x.word, [38, 32, 27, 22], 130, 800), x.c, 800, "middle", 'filter="url(#hglow)"')
    + TV(72, 104, x.vs, 15, VALVE, 700, "middle", 'filter="url(#hglow)"'),
  `<filter id="hglow" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="2.2" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>`, X.night],
];

/** For the tests: what a look says, its words in order (the name, the mode, the valve). */
export function heatWords(svg: string): string[] {
  return [...svg.matchAll(/<text[^>]*>([^<]*)<\/text>/g)].map((m) => m[1]!).map((s) => s.replace(/&amp;/g, "&"));
}

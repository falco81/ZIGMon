/**
 * (1.4.3) Heating looks: a heated room (or a radiator head) on one key - its name readable at the top, the mode
 * it is on now ("eco", "max"), how far its valves are open and its temperature drawn behind - in twenty ways to
 * choose from (Reading and Thermostat keys, "Heating look"). Drawn only from the model; nothing here asks anything.
 */
import { P, X } from "./palette.js";
import { fit, icon, n, svgDoc, text, textWidth } from "./svg.js";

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

function points(h: number[], x: number, y: number, w: number, ht: number): Pt[] {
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
  for (const s of sizes) if (textWidth(word, s, weight) <= w) return s;
  return sizes[sizes.length - 1]!;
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
export function renderHeatLook(look: number, m: HeatModel): string {
  const k = heatLookOf(look) || 1;
  const mode = m.mode.trim().toLowerCase();
  const word = !m.online ? "offline" : mode || "—";
  const c = !m.online ? P.crit : COLOUR[mode] ?? P.info;
  const v = m.online && m.valve !== null && Number.isFinite(m.valve) ? Math.max(0, Math.min(100, Math.round(m.valve))) : null;
  const h = m.history.filter((x) => Number.isFinite(x)).slice(-40);
  const ctx: Ctx = {
    m, c, word, Word: word.charAt(0).toUpperCase() + word.slice(1), glyph: m.online ? GLYPH[mode] ?? "thermo" : "wifiOff",
    v: v ?? 0, vs: v === null ? "—" : `${v} %`, vn: v === null ? "—" : String(v), h: h.length >= 2 ? h : null,
  };
  const [body, defs, bg] = LOOKS[k - 1]!(ctx);
  return svgDoc(144, 144, `<rect width="144" height="144" fill="${bg ?? P.bg}"/>` + body, defs);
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
    return [g + icon(x.glyph, 12, 12, 18, x.c, 2) + T(36, 27, nm(x, 16, 96), 16, P.text, 650)
      + T(12, 84, x.word, sized(x.word, [42, 36, 30, 24, 19], 122), x.c, 750, "start", 'letter-spacing="-0.5"')
      + icon("drop", 12, 112, 16, VALVE, 2) + T(32, 126, x.vs, 18, P.text, 700), d];
  },
  // 2 Valve pill
  (x) => {
    const [g, d] = graphArea(x, 86, 50, 144, 0.32, 0, 0.7);
    return [g + T(12, 28, nm(x, 17, 120), 17, P.text, 650)
      + `<rect x="80" y="38" width="54" height="22" rx="11" fill="${VALVE}" fill-opacity=".16" stroke="${VALVE}" stroke-opacity=".5"/>` + T(107, 54, x.vs.replace(" ", ""), 14, VALVE, 700, "middle")
      + T(12, 94, x.Word, sized(x.Word, [36, 30, 25, 20], 122), x.c, 750), d];
  },
  // 3 Side bar
  (x) => {
    const [g, d] = graphArea(x, 80, 56, 144, 0.3, 0.02, 0, 124), hh = 112 * x.v / 100;
    return [g + `<rect x="128" y="16" width="8" height="112" rx="4" fill="${P.line}"/>` + (hh > 0 ? `<rect x="128" y="${n(16 + 112 - hh)}" width="8" height="${n(Math.max(8, hh))}" rx="4" fill="${VALVE}"/>` : "")
      + T(12, 28, nm(x, 16, 110), 16, P.text, 650) + T(12, 78, x.word, sized(x.word, [40, 34, 28, 22, 18], 110), x.c, 750) + T(12, 124, x.vs === "—" ? "—" : x.vs + " open", 14, P.dim, 650), d];
  },
  // 4 Valve ring
  (x) => {
    const [g, d] = graphArea(x, 88, 48);
    const a0 = -Math.PI / 2, a1 = a0 + (x.v / 100) * Math.PI * 2 - (x.v >= 100 ? 0.001 : 0);
    return [g + T(12, 28, nm(x, 16, 120), 16, P.text, 650) + T(12, 76, x.word, sized(x.word, [34, 29, 24, 20], 122), x.c, 750)
      + `<circle cx="112" cy="110" r="20" stroke="${P.line}" stroke-width="5" fill="${P.bg}" fill-opacity=".7"/>` + (x.v > 0 ? `<path d="${arc(112, 110, 20, a0, a1)}" stroke="${VALVE}" stroke-width="5" fill="none" stroke-linecap="round"/>` : "")
      + T(112, 115, x.vn, x.vn.length > 2 ? 13 : 14, P.text, 700, "middle"), d];
  },
  // 5 Header & footer
  (x) => {
    const [g, d] = x.h ? graphArea(x, 40, 60, 112, 0.25, 0.02, 0.5) : ["", ""];
    return [g + `<rect width="144" height="38" fill="${P.panel2}"/>` + T(72, 25, nm(x, 17, 128), 17, P.text, 650, "middle")
      + T(72, 86, x.word, sized(x.word, [38, 32, 27, 22], 128), x.c, 750, "middle")
      + `<rect y="112" width="144" height="32" fill="${P.panel2}"/><rect x="12" y="124" width="68" height="8" rx="4" fill="${P.line}"/>`
      + (x.v > 0 ? `<rect x="12" y="124" width="${n(Math.max(8, 68 * x.v / 100))}" height="8" rx="4" fill="${VALVE}"/>` : "")
      + T(132, 133, x.vs.replace(" ", ""), 15, P.text, 700, "end"), d];
  },
  // 6 Big valve
  (x) => {
    const cw = textWidth(x.word, 14, 700);
    const big = x.vn, bs = big.length > 2 ? 40 : 44;
    return [graphLine(x, 92, 44, x.c, 0.55) + T(12, 28, nm(x, 16, 120), 16, P.text, 650)
      + `<rect x="12" y="38" width="${n(Math.min(120, cw + 30))}" height="22" rx="11" fill="${x.c}" fill-opacity=".18"/>` + icon(x.glyph, 17, 42, 14, x.c, 2) + T(34, 54, fit(x.word, 14, 92, 700), 14, x.c, 700)
      + T(12, 112, big, bs, P.text, 750) + (big !== "—" ? T(16 + textWidth(big, bs, 750), 112, "%", 20, P.dim, 650) : ""), ""];
  },
  // 7 Tinted
  (x) => [`<rect width="144" height="144" fill="url(#hg)"/>` + graphLine(x, 82, 50, X.white, 0.35)
    + T(12, 28, nm(x, 17, 120), 17, P.text, 650) + T(12, 80, x.Word, sized(x.Word, [36, 30, 25, 20], 122), X.white, 750)
    + T(12, 128, x.vs, 18, X.white, 700) + T(132, 128, "valve", 13, X.white, 600, "end", 'fill-opacity=".7"'), grad("hg", x.c, 0.55, 0.12)],
  // 8 Columns
  (x) => {
    let bars = "";
    if (x.h) {
      const h = x.h.filter((_, i) => i % 2 === 0), lo = Math.min(...h) - 0.4, hi = Math.max(...h, lo + 0.5);
      bars = h.map((v, i) => { const bh = 8 + 46 * (v - lo) / (hi - lo); return `<rect x="${n(2 + i * (140 / h.length))}" y="${n(140 - bh)}" width="${n(Math.max(2, 140 / h.length - 2))}" height="${n(bh)}" rx="1.5" fill="${x.c}" fill-opacity="${n(0.12 + 0.25 * i / h.length)}"/>`; }).join("");
    }
    const vt = x.vs.replace(" ", ""), ix = 132 - textWidth(vt, 14, 700) - 17;
    return [bars + T(12, 28, nm(x, 16, ix - 18), 16, P.text, 650) + T(12, 76, x.word, sized(x.word, [38, 32, 27, 22], 122), x.c, 750)
      + icon("drop", ix, 14, 14, VALVE, 2) + T(132, 26, vt, 14, VALVE, 700, "end"), ""];
  },
  // 9 Arc around
  (x) => {
    const a0 = Math.PI * 0.75, a1 = a0 + Math.PI * 1.5 * x.v / 100;
    return [`<path d="${arc(72, 76, 60, Math.PI * 0.75, Math.PI * 2.25)}" stroke="${P.line}" stroke-width="6" fill="none" stroke-linecap="round"/>`
      + (x.v > 0 ? `<path d="${arc(72, 76, 60, a0, Math.max(a0 + 0.01, a1))}" stroke="${VALVE}" stroke-width="6" fill="none" stroke-linecap="round"/>` : "")
      + graphLine(x, 84, 30, x.c, 0.5, "", 88, 28)
      + T(72, 48, nm(x, 15, 84), 15, P.text, 650, "middle") + T(72, 84, x.word, sized(x.word, [30, 25, 21, 17], 96), x.c, 750, "middle") + T(72, 136, x.vs, 15, VALVE, 700, "middle"), ""];
  },
  // 10 Radiator
  (x) => {
    const [g, d] = graphArea(x, 30, 40, 76, 0.22, 0), lit = Math.round(5 * x.v / 100);
    let r = "";
    for (let i = 0; i < 5; i++) r += `<rect x="${78 + i * 11}" y="88" width="8" height="40" rx="4" fill="${i < lit ? x.c : P.line}" fill-opacity="${i < lit ? 0.9 : 1}"/>`;
    return [g + T(12, 28, nm(x, 16, 120), 16, P.text, 650) + T(12, 74, x.word, sized(x.word, [34, 29, 24, 20], 122), x.c, 750)
      + r + T(12, 126, x.vs.replace(" ", ""), x.vs.length > 4 ? 19 : 22, P.text, 700), d];
  },
  // 11 Colour header
  (x) => {
    const [g, d] = graphArea(x, 82, 52, 144, 0.22, 0);
    return [`<rect width="144" height="40" fill="${x.c}"/>` + T(12, 27, nm(x, 17, 94), 17, P.bg, 700) + icon(x.glyph, 112, 11, 18, P.bg, 2.2)
      + g + T(12, 84, x.Word, sized(x.Word, [32, 27, 22, 18], 122), x.c, 750) + T(132, 128, x.vs.replace(" ", ""), 18, P.text, 700, "end") + T(12, 128, "valve", 13, P.dim, 600), d];
  },
  // 12 Minimal
  (x) => [graphLine(x, 40, 70, x.c, 0.22, 'stroke-dasharray="1 4" stroke-linecap="round"')
    + T(72, 26, nm(x, 16, 128), 16, P.dim, 650, "middle") + T(72, 94, x.word, sized(x.word, [48, 40, 33, 27, 22], 130, 800), x.c, 800, "middle", 'letter-spacing="-1"')
    + `<rect x="0" y="138" width="144" height="6" fill="${P.line}"/><rect x="0" y="138" width="${n(144 * x.v / 100)}" height="6" fill="${VALVE}"/>` + T(72, 128, x.vs === "—" ? "—" : x.vs + " open", 13, P.text, 650, "middle"), ""],
  // 13 Glass card
  (x) => {
    const [g, d] = graphArea(x, 20, 110, 144, 0.45, 0.05, 0.8);
    return [g + `<rect x="10" y="44" width="124" height="60" rx="14" fill="${P.panel}" fill-opacity=".82" stroke="${X.white}" stroke-opacity=".08"/>`
      + T(72, 28, nm(x, 16, 128), 16, P.text, 650, "middle") + T(72, 84, x.word, sized(x.word, [30, 25, 21, 17], 112), x.c, 750, "middle") + T(72, 130, x.vs, 16, P.text, 700, "middle"), d];
  },
  // 14 Half dial
  (x) => {
    const [g, d] = graphArea(x, 36, 36, 76, 0.22, 0), a0 = Math.PI, a1 = Math.PI + Math.PI * x.v / 100;
    return [g + T(12, 26, nm(x, 16, 120), 16, P.text, 650) + T(12, 66, x.word, sized(x.word, [28, 24, 20, 17], 122), x.c, 750)
      + `<path d="${arc(72, 134, 40, Math.PI, Math.PI * 2)}" stroke="${P.line}" stroke-width="8" fill="none" stroke-linecap="round"/>`
      + (x.v > 0 ? `<path d="${arc(72, 134, 40, a0, Math.max(a0 + 0.01, a1))}" stroke="${VALVE}" stroke-width="8" fill="none" stroke-linecap="round"/>` : "")
      + T(72, 132, x.vs.replace(" ", ""), 18, P.text, 700, "middle"), d];
  },
  // 15 Wanted line
  (x) => {
    let g = "", d = "";
    if (x.h) {
      const w = x.m.wanted !== null && Number.isFinite(x.m.wanted) ? x.m.wanted : null;
      const lo = Math.min(...x.h) - 0.5, hi = Math.max(...x.h, w !== null ? Math.min(w, Math.max(...x.h) + 2) : -Infinity) + 0.5;
      const yy = (v: number) => 132 - (Math.max(lo, Math.min(v, hi)) - lo) / (hi - lo) * 64;
      const p: Pt[] = x.h.map((v, i) => [i * 144 / (x.h!.length - 1), yy(v)]), last = p[p.length - 1]!;
      g = `<path d="${area(p, 144)}" fill="url(#hg)"/>` + (w !== null ? `<line x1="0" x2="144" y1="${n(yy(w))}" y2="${n(yy(w))}" stroke="${x.c}" stroke-dasharray="4 4" stroke-opacity=".7"/>` : "")
        + `<path d="${smooth(p)}" stroke="${P.text}" stroke-opacity=".6" stroke-width="1.8" fill="none"/><circle cx="${n(last[0] - 3)}" cy="${n(last[1])}" r="3.5" fill="${P.text}"/>`;
      d = grad("hg", x.c, 0.2, 0);
    }
    return [g + T(12, 26, nm(x, 16, 80), 16, P.text, 650) + T(12, 60, x.word, sized(x.word, [28, 24, 20, 17], 122), x.c, 750) + T(132, 26, x.vs.replace(" ", ""), 15, VALVE, 700, "end"), d];
  },
  // 16 Glyph tile
  (x) => {
    const [g, d] = graphArea(x, 96, 40, 144, 0.25, 0);
    return [g + T(12, 28, nm(x, 17, 120), 17, P.text, 650)
      + `<rect x="12" y="42" width="44" height="44" rx="12" fill="${x.c}" fill-opacity=".18"/>` + icon(x.glyph, 21, 51, 26, x.c, 2.2)
      + T(132, 74, x.vn, x.vn.length > 2 ? 30 : 34, P.text, 750, "end") + T(132, 90, "% valve", 11, P.dim, 600, "end") + T(12, 112, fit(x.Word, 20, 120, 700), 20, x.c, 700), d];
  },
  // 17 Flame size
  (x) => {
    const [g, d] = graphArea(x, 92, 44, 144, 0.2, 0), s = 18 + 26 * x.v / 100;
    return [g + T(12, 28, nm(x, 16, 120), 16, P.text, 650) + T(12, 72, x.word, sized(x.word, [34, 29, 24, 20], 122), x.c, 750)
      + icon("flame", 124 - s, 112 - s, s, x.v > 0 ? P.orange : P.muted, 2.2) + T(12, 126, x.vs.replace(" ", ""), 18, P.text, 700), d];
  },
  // 18 Edge frame
  (x) => {
    const [g, d] = graphArea(x, 84, 46, 138, 0.22, 0, 0, 132, 6);
    return [g + `<rect x="4" y="4" width="136" height="136" rx="22" fill="none" stroke="${P.line}" stroke-width="5"/>`
      + (x.v > 0 ? `<rect x="4" y="4" width="136" height="136" rx="22" fill="none" stroke="${VALVE}" stroke-width="5" pathLength="100" stroke-dasharray="${x.v} 100"/>` : "")
      + T(72, 34, nm(x, 16, 116), 16, P.text, 650, "middle") + T(72, 80, x.word, sized(x.word, [34, 29, 24, 20], 116), x.c, 750, "middle") + T(72, 122, x.vs, 16, P.text, 700, "middle"), d];
  },
  // 19 Two halves
  (x) => {
    const [g, d] = graphArea(x, 92, 44, 144, 0.25, 0, 0.6);
    return [g + T(72, 26, nm(x, 17, 128), 17, P.text, 650, "middle") + `<line x1="72" x2="72" y1="40" y2="86" stroke="${P.line}" stroke-width="2"/>`
      + icon(x.glyph, 27, 40, 18, x.c, 2) + T(36, 80, x.word, sized(x.word, [19, 16, 13, 11], 62), x.c, 750, "middle")
      + icon("drop", 99, 40, 18, VALVE, 2) + T(108, 80, x.vs.replace(" ", ""), 19, P.text, 750, "middle"), d];
  },
  // 20 Neon
  (x) => [graphLine(x, 112, 26, x.c, 1, 'filter="url(#hglow)"')
    + T(72, 28, nm(x, 16, 128), 16, P.text, 650, "middle") + T(72, 74, x.word, sized(x.word, [38, 32, 27, 22], 130, 800), x.c, 800, "middle", 'filter="url(#hglow)"')
    + T(72, 104, x.vs, 15, VALVE, 700, "middle", 'filter="url(#hglow)"'),
  `<filter id="hglow" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="2.2" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>`, X.night],
];

/** For the tests: what a look says, its words in order (the name, the mode, the valve). */
export function heatWords(svg: string): string[] {
  return [...svg.matchAll(/<text[^>]*>([^<]*)<\/text>/g)].map((m) => m[1]!).map((s) => s.replace(/&amp;/g, "&"));
}

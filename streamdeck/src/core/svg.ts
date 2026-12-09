import { iconMarkup } from "./icons.js";
import { FONT, P } from "./palette.js";

/**
 * (1.3.6) A small unit after a number: "4.3" + UNIT_MARK + "W" is drawn as "4.3" and then a smaller, grey
 * "W" on the same baseline (the watts' "W small, grey"). Every text a key draws goes through text() and
 * mixLine() here, so a value that carries the mark is drawn so in every look, wherever the look puts it;
 * textWidth and fit measure it as drawn. Anything that is not SVG takes plainUnit() of it ("4.3 W").
 */
export const UNIT_MARK = "\uE0A0";
/** The unit's size beside a number `size` px big: three quarters in a line of small text (never under 8.5 px, still legible), from there on not under 0.42 (as a reading's unit). */
export const unitSizeBy = (size: number): number => Math.max(Math.min(size * 0.74, 11), size * 0.42, Math.min(size, 8.5));
/** The gap before a small unit: a hair, not a space. */
const unitGap = (size: number): number => Math.max(1, size * 0.07);

/** The text with its small unit said plainly ("4.3 W"), for what is not drawn here. */
export function plainUnit(t: string): string {
  return t.includes(UNIT_MARK) ? t.split(UNIT_MARK).join(" ") : t;
}

/** A text that carries a small unit: what is before it, the unit (to the next space), what follows it ("" mostly); null without. */
export function splitUnit(t: string): { head: string; unit: string; rest: string } | null {
  const i = t.indexOf(UNIT_MARK);
  if (i < 0) return null;
  const sp = t.indexOf(" ", i);
  const end = sp < 0 ? t.length : sp;
  return { head: t.slice(0, i), unit: t.slice(i + 1, end), rest: t.slice(end) };
}

/** How bright a colour is (0..1); null for one that is not #RRGGBB. */
function brightness(c: string): number | null {
  const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(c);
  if (!m) return null;
  return (0.299 * parseInt(m[1]!, 16) + 0.587 * parseInt(m[2]!, 16) + 0.114 * parseInt(m[3]!, 16)) / 255;
}

/**
 * The small unit as a tspan after its number, at `size` (the number's): grey beside light words (on the dark
 * keys), the words' own colour, fainter, beside dark ones (on the paper and lit keys) - muted either way.
 * It says the role of its words (tests): it is sized with them, by their size row.
 */
export function unitTspan(unit: string, size: number, fill: string, role?: TextRole): string {
  const b = brightness(fill);
  const paint = b === null || b < 0.3 ? `fill="${fill}" fill-opacity="0.62"` : b < 0.45 ? `fill="${fill}" fill-opacity="0.85"` : `fill="${P.dim}"`;
  return `<tspan dx="${n(unitGap(size))}" font-size="${n(unitSizeBy(size))}" ${paint}${roleAttr(role)}>${esc(unit)}</tspan>`;
}

/** Text content, its small unit (if it carries one) a tspan of its own. */
function content(t: string, size: number, fill: string, role?: TextRole): string {
  const u = splitUnit(t);
  return u ? esc(u.head) + (u.unit ? unitTspan(u.unit, size, fill, role) : "") + content(u.rest, size, fill, role) : esc(t);
}

/** Escapes text for SVG/XML text and attribute values. Everything from the server goes through it. */
export function esc(v: unknown): string {
  return String(v ?? "")
    .split(UNIT_MARK).join(" ")
    .replace(/[\u0000-\u0008\u000b\u000c\u000e-\u001f\u007f\u200e\u200f\u202a-\u202e\u2066-\u2069\ufffe\uffff]/g, "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&#39;");
}

/** A number for an SVG attribute: finite, at most 2 decimals. */
export function n(v: number): string {
  if (!Number.isFinite(v)) return "0";
  return String(Math.round(v * 100) / 100);
}

const NARROW = new Set([..."iljI.,:;'!|`"]);
const SEMI = new Set([..."frt()[]{}-/\\ °"]);
const WIDE = new Set([..."mwMW@%"]);

/** Roughly how wide text is in Segoe UI / Inter, in px. Good enough to keep text inside a key. */
export function textWidth(text: string, size: number, weight = 600): number {
  let w = 0;
  // (1.3.6) after a unit mark: the small unit, at its size, after its gap
  let k = 1;
  for (const ch of text) {
    if (ch === UNIT_MARK) {
      k = unitSizeBy(size) / size;
      w += unitGap(size) / size;
      continue;
    }
    if (ch === " ") k = 1;
    const base = ch.normalize("NFD")[0] ?? ch;
    let c: number;
    if (NARROW.has(base)) c = 0.27;
    else if (SEMI.has(base)) c = 0.36;
    else if (WIDE.has(base)) c = 0.86;
    else if (/[A-Z]/.test(base)) c = 0.66;
    else if (/[0-9]/.test(base)) c = 0.6;
    else if (/[a-z]/.test(base)) c = 0.55;
    else c = 0.62;
    w += c * k;
  }
  return w * size * (weight >= 650 ? 1.06 : weight >= 550 ? 1.02 : 1);
}

/** Text cut with an ellipsis to fit maxWidth. */
export function fit(text: string, size: number, maxWidth: number, weight = 600): string {
  if (textWidth(text, size, weight) <= maxWidth) return text;
  // (1.3.6) a number and its small unit: the number alone where both do not fit - never a number cut short before its unit
  const u = splitUnit(text);
  if (u) return fit(u.head + u.rest, size, maxWidth, weight);
  const chars = [...text];
  while (chars.length > 1 && textWidth(chars.join("") + "…", size, weight) > maxWidth) chars.pop();
  return chars.join("").trimEnd() + "…";
}

/** The largest size from `sizes` at which text fits, else the smallest with an ellipsis. */
export function fitSize(text: string, sizes: number[], maxWidth: number, weight = 700): { text: string; size: number } {
  for (const s of sizes) if (textWidth(text, s, weight) <= maxWidth) return { text, size: s };
  const s = sizes[sizes.length - 1]!;
  return { text: fit(text, s, maxWidth, weight), size: s };
}

/** Up to two lines: words wrapped at maxWidth, the second ellipsized. */
export function wrap2(text: string, size: number, maxWidth: number, weight = 600): string[] {
  if (textWidth(text, size, weight) <= maxWidth) return [text];
  const words = text.split(" ");
  let first = "";
  let i = 0;
  for (; i < words.length; i++) {
    const t = first ? first + " " + words[i] : words[i]!;
    if (textWidth(t, size, weight) > maxWidth) break;
    first = t;
  }
  if (!first) return [fit(text, size, maxWidth, weight)];
  const rest = words.slice(i).join(" ");
  return rest ? [first, fit(rest, size, maxWidth, weight)] : [first];
}

/**
 * Two lines that break where a name breaks: after a space, a hyphen, an underscore, a dot or a
 * slash ("Light-Loznice-Main" -> "Light-Loznice-" / "Main"); a word too long for a line is cut
 * between letters. The second line ends with an ellipsis only when even that does not fit.
 */
export function smartWrap(text: string, size: number, maxWidth: number, weight = 600): string[] {
  if (textWidth(text, size, weight) <= maxWidth) return [text];
  const tokens = text.split(/(?<=[\s\-_./])/);
  let first = "";
  let i = 0;
  for (; i < tokens.length; i++) {
    const t = first + tokens[i];
    if (textWidth(t.trimEnd(), size, weight) > maxWidth) break;
    first = t;
  }
  let rest: string;
  if (!first) {
    // one long word: as many letters as fit
    const chars = [...text];
    let k = 1;
    while (k < chars.length && textWidth(chars.slice(0, k + 1).join(""), size, weight) <= maxWidth) k++;
    first = chars.slice(0, k).join("");
    rest = chars.slice(k).join("");
  } else rest = tokens.slice(i).join("");
  first = first.trimEnd();
  rest = rest.trim();
  return rest ? [first, fit(rest, size, maxWidth, weight)] : [first];
}

export type NameFit = "cut" | "fit" | "wrap";

/**
 * A name laid out for `maxWidth`: cut = one line with an ellipsis; wrap = up to two lines at
 * `size`; fit = one line at the largest of a few smaller sizes, else two lines, smaller still if need be.
 */
export function nameLines(text: string, mode: NameFit, size: number, maxWidth: number, weight = 650, maxLines = 2): { lines: string[]; size: number } {
  if (mode === "cut") return { lines: [fit(text, size, maxWidth, weight)], size };
  if (maxLines < 2) {
    // one line only: smaller before it is cut
    for (const f of [1, 0.9, 0.8, 0.72]) if (textWidth(text, size * f, weight) <= maxWidth) return { lines: [text], size: size * f };
    return { lines: [fit(text, size * 0.72, maxWidth, weight)], size: size * 0.72 };
  }
  if (mode === "wrap") return { lines: smartWrap(text, size, maxWidth, weight), size };
  for (const f of [1, 0.9, 0.8]) if (textWidth(text, size * f, weight) <= maxWidth) return { lines: [text], size: size * f };
  for (const f of [1, 0.9, 0.8, 0.72]) {
    const l = smartWrap(text, size * f, maxWidth, weight);
    if (!l[1] || !l[1].endsWith("…")) return { lines: l, size: size * f };
  }
  return { lines: smartWrap(text, size * 0.72, maxWidth, weight), size: size * 0.72 };
}

/**
 * (1.3) What a piece of text on a key is, for its size: the big state or value, the name (or the
 * label), the room, the second value (the W under a light, the target, the trend, "1/3 as set"),
 * a mode or preset, the unit beside the value, and the small words of a badge (an unread count).
 */
export const TEXT_ROLES = ["value", "name", "room", "detail", "mode", "unit", "badge"] as const;
export type TextRole = (typeof TEXT_ROLES)[number];
/** Each role's size as a factor (1 = as drawn before 1.3). */
export type TextScale = Readonly<Record<TextRole, number>>;
export const ONE: TextScale = Object.freeze({ value: 1, name: 1, room: 1, detail: 1, mode: 1, unit: 1, badge: 1 });

/** Every factor is 1: nothing is drawn any differently. */
export function unscaled(t: TextScale | undefined): boolean {
  return !t || TEXT_ROLES.every((r) => t[r] === 1);
}

let tagging = false;
/** Tests only: each piece of text says its role (data-role), so its size can be checked. Off, the SVG is as before. */
export function tagRoles(on: boolean): void {
  tagging = on;
}
/** The role attribute of a text or tspan, when tagging. */
export function roleAttr(role: TextRole | undefined): string {
  return tagging && role ? ` data-role="${role}"` : "";
}

/**
 * A size scaled by its role's factor `k`. Bigger is held to `cap` (the room the layout has for it,
 * never below the size itself); a factor of 1 gives the very same number.
 */
export function grow(size: number, k: number, cap?: number): number {
  if (k === 1) return size;
  const s = size * k;
  return k > 1 && cap !== undefined ? Math.min(s, Math.max(size, cap)) : s;
}

/** The candidate sizes of a fitSize scaled alike, each held to `cap(size)` (the same array when k is 1). */
export function growAll(sizes: number[], k: number, cap?: (s: number) => number | undefined): number[] {
  if (k === 1) return sizes;
  const g = sizes.map((s) => grow(s, k, cap?.(s)));
  // bigger: the sizes at 100 % stay among the candidates, so a long text is never drawn smaller than it was
  return k > 1 ? [...new Set([...g, ...sizes])].sort((a, b) => b - a) : g;
}

/**
 * (1.3) fitSize over the candidates scaled by `k`. Smaller, the text is never bigger than `k` times
 * what it is at 100 % (a long text held back by its width at 100 % does not grow back at 50 %).
 */
export function fitSizeK(text: string, sizes: number[], k: number, maxWidth: number, weight = 700, cap?: (s: number) => number | undefined): { text: string; size: number } {
  if (k >= 1) return fitSize(text, growAll(sizes, k, cap), maxWidth, weight);
  return fitSize(text, smallerThan(growAll(sizes, k), fitSize(text, sizes, maxWidth, weight).size * k), maxWidth, weight);
}

/** Candidates no bigger than `most` (the smallest of them, if none is). */
export function smallerThan(sizes: number[], most: number): number[] {
  const l = sizes.filter((z) => z <= most + 1e-9);
  return l.length ? l : [Math.min(...sizes)];
}

/** One piece of a line of text and what it is. */
export type Part = [string, TextRole];

/**
 * (1.3) A line made of pieces of different roles - a detail and a mode ("→ 22.0 °C · Comfort"), a
 * value and its unit ("23.6 °C"). While their factors agree it is one text, fitted exactly as it was
 * (the largest of `cands` that fits, else the smallest with an ellipsis), tagged with the first
 * piece's role. Else each later piece is a tspan of its own size; the line goes a little smaller,
 * then the last piece is cut (or dropped) to keep it within maxWidth. `cap(size)` holds a bigger size.
 * Returns the svg and the size of the first piece.
 */
export function mixLine(x: number, y: number, parts: Part[], cands: number[], maxWidth: number, o: Omit<TextOpts, "size" | "role">, t: TextScale,
  cap?: (s: number) => number | undefined): { svg: string; size: number } {
  // nothing but empty pieces: an empty text, as the line was drawn before (none at all without pieces)
  const ps = parts.some((p) => p[0]) ? parts.filter((p) => p[0]) : parts.slice(0, 1);
  if (!ps.length) return { svg: "", size: 0 };
  const weight = o.weight ?? 600;
  const k0 = t[ps[0]![1]];
  if (ps.every((p) => t[p[1]] === k0)) {
    const f = fitSizeK(ps.map((p) => p[0]).join(""), cands, k0, maxWidth, weight, cap);
    let svg = text(x, y, f.text, { ...o, size: f.size, role: ps[0]![1] });
    // (tests) one text that holds several roles says so
    const roles = [...new Set(ps.map((p) => p[1]))];
    if (tagging && roles.length > 1) svg = svg.replace(roleAttr(roles[0]), ` data-role="${roles.join(" ")}"`);
    return { svg, size: f.size };
  }
  // each candidate size in turn, every piece at its own factor of it; then smaller still
  const at = (c: number) => ps.map((p) => grow(c, t[p[1]], cap?.(c)));
  let words = ps.map((p) => p[0]);
  let z = at(cands[0]!);
  const width = (ts: string[]) => ts.reduce((a, s, i) => a + textWidth(s, z[i]!, weight), 0);
  for (const c of cands.slice(1)) {
    if (width(words) <= maxWidth) break;
    z = at(c);
  }
  const last0 = at(cands[cands.length - 1]!);
  for (const f of [0.9, 0.8, 0.72]) {
    if (width(words) <= maxWidth) break;
    z = last0.map((b) => b * f);
  }
  // a first piece asked to be no smaller is never smaller than the whole line was at 100 %
  const b0 = fitSize(words.join(""), cands, maxWidth, weight).size;
  if (t[ps[0]![1]] >= 1 && z[0]! < b0) z = ps.map((p) => b0 * Math.min(1, t[p[1]]));
  while (words.length > 1 && width(words) > maxWidth) {
    const last = words.length - 1;
    const left = maxWidth - width(words.slice(0, last));
    if (left >= textWidth(" W…", z[last]!, weight)) words[last] = fit(words[last]!, z[last]!, left, weight);
    else words = words.slice(0, last);
  }
  if (words.length === 1) words[0] = fit(words[0]!, z[0]!, maxWidth, weight);
  const head = text(x, y, words[0]!, { ...o, size: z[0]!, role: ps[0]![1] });
  const tail = words.slice(1).map((w, i) => `<tspan font-size="${n(z[i + 1]!)}"${roleAttr(ps[i + 1]![1])}>${content(w, z[i + 1]!, o.fill, ps[i + 1]![1])}</tspan>`).join("");
  return { svg: tail ? head.slice(0, -7) + tail + "</text>" : head, size: z[0]! };
}

/** The detail and the mode as the pieces of one line. */
export function pairParts(d: string, m: string): Part[] {
  return d && m ? [[d, "detail"], [" · " + m, "mode"]] : d ? [[d, "detail"]] : m ? [[m, "mode"]] : [];
}

export interface TextOpts {
  size: number;
  /** (1.3) What the text is, for its size (shown only to the tests, see tagRoles). */
  role?: TextRole;
  weight?: number;
  fill: string;
  anchor?: "start" | "middle" | "end";
  family?: string;
  opacity?: number;
  spacing?: number;
}

export function text(x: number, y: number, body: string, o: TextOpts): string {
  return `<text x="${n(x)}" y="${n(y)}" font-family="${esc(o.family ?? FONT)}" font-size="${n(o.size)}" font-weight="${o.weight ?? 600}" fill="${o.fill}"`
    + (o.anchor && o.anchor !== "start" ? ` text-anchor="${o.anchor}"` : "")
    + (o.opacity !== undefined ? ` fill-opacity="${n(o.opacity)}"` : "")
    + (o.spacing ? ` letter-spacing="${n(o.spacing)}"` : "")
    + roleAttr(o.role)
    + `>${content(body, o.size, o.fill, o.role)}</text>`;
}

/** A 24x24 stroke icon placed at x,y with the given size. */
export function icon(name: string, x: number, y: number, size: number, stroke: string, width = 1.7, fallback?: string): string {
  const s = size / 24;
  return `<g transform="translate(${n(x)} ${n(y)}) scale(${String(Math.round(s * 10000) / 10000)})" fill="none" stroke="${stroke}" stroke-width="${n(width)}" stroke-linecap="round" stroke-linejoin="round">${iconMarkup(name, fallback)}</g>`;
}

/** An arc of a circle from a0 to a1 (degrees, 0 = up, clockwise). */
export function arcPath(cx: number, cy: number, r: number, a0: number, a1: number): string {
  const sweep = Math.max(0, Math.min(359.99, a1 - a0));
  const p = (a: number) => {
    const rad = ((a - 90) * Math.PI) / 180;
    return [cx + r * Math.cos(rad), cy + r * Math.sin(rad)] as const;
  };
  const [x0, y0] = p(a0);
  const [x1, y1] = p(a0 + sweep);
  return `M ${n(x0)} ${n(y0)} A ${n(r)} ${n(r)} 0 ${sweep > 180 ? 1 : 0} 1 ${n(x1)} ${n(y1)}`;
}

export function svgDoc(w: number, h: number, body: string, defs = ""): string {
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">`
    + (defs ? `<defs>${defs}</defs>` : "") + body + `</svg>`;
}

export function dataUri(svg: string): string {
  const B = (globalThis as { Buffer?: { from(s: string, e: string): { toString(e: string): string } } }).Buffer;
  if (B) return "data:image/svg+xml;base64," + B.from(svg, "utf8").toString("base64");
  return "data:image/svg+xml;charset=utf8," + encodeURIComponent(svg);
}

/** A colour with alpha as #RRGGBBAA would not survive every renderer: use opacity attributes instead. */
export function rect(x: number, y: number, w: number, h: number, r: number, fill: string, extra = ""): string {
  return `<rect x="${n(x)}" y="${n(y)}" width="${n(w)}" height="${n(h)}" rx="${n(r)}" fill="${fill}" ${extra}/>`;
}

// ------------------------------------------------------------------ (1.3) element sizes

/**
 * (1.3) The graphic elements of a key that have a size of their own: the item's icon (the glyph and
 * the tile or disc it sits on), the small badges at the top right (lock, offline, battery, hold,
 * taken, the unread pill), the graph (a sparkline's or the columns' height), the gauge (a ring's or
 * an arc's stroke) and the level bar (a thin bar or line that fills).
 */
export const ELEM_ROLES = ["icon", "badges", "graph", "meter", "bar"] as const;
export type ElemRole = (typeof ELEM_ROLES)[number];
/** Each element's size as a factor (1 = as drawn before). */
export type ElemScale = Readonly<Record<ElemRole, number>>;
export const EONE: ElemScale = Object.freeze({ icon: 1, badges: 1, graph: 1, meter: 1, bar: 1 });

/** Every factor is 1: nothing is drawn any differently. */
export function elemsUnscaled(e: ElemScale | undefined): boolean {
  return !e || ELEM_ROLES.every((r) => e[r] === 1);
}

/** A box on the key: x, y, width, height. */
export interface Box { x: number; y: number; w: number; h: number }
/** An element drawn at some factor, and the box it takes. */
export interface Drawn { svg: string; box: Box }
export interface ElemOpts {
  /** Drawn behind the words on purpose (a faint giant icon): words over it are not a collision. */
  behind?: boolean;
}

interface Pending { role: ElemRole; draw: (k: number) => Drawn; o: ElemOpts }
/** The factors of the key being drawn (withElems sets them; drawing is synchronous). */
let ES: ElemScale = EONE;
/** The elements of the key being drawn, while withElems places them; null: drawn at once, as before. */
let pending: Pending[] | null = null;
let tagEls = false;
/** The roles drawn, while elemsDrawn() listens. */
let heard: Set<ElemRole> | null = null;

/** Tests only: each element is wrapped in a group that says what it is and where (data-el, data-box, data-base). */
export function tagElems(on: boolean): void {
  tagEls = on;
}

/** The factor an element of this role is asked to be drawn at, on the key being drawn (1 outside withElems). */
export function ek(role: ElemRole): number {
  return ES[role];
}

/** The elements are being sized (some factor is not 1): a look may lay out round the asked sizes. */
export function elemsOn(): boolean {
  return ES !== EONE;
}

/**
 * (1.3) An element of the key, drawn by `draw(k)` at a factor k of its size. Outside withElems (every
 * factor 1, not tagged) it is draw(1) at once - the very same svg as before. Inside, it is placed once
 * the rest of the key is drawn: at its factor, else - bigger - at the largest factor down to 1 at
 * which it stays on the key and runs into no more of the words or the other elements than at 1.
 */
export function element(role: ElemRole, draw: (k: number) => Drawn, o: ElemOpts = {}): string {
  heard?.add(role);
  if (!pending) return draw(1).svg;
  pending.push({ role, draw, o });
  return `\u0001${pending.length - 1}\u0001`;
}

/** Where an element grows from: an edge it is near (it grows into the key), else its middle. */
function anchorOf(at: number, size: number): number {
  const mid = at + size / 2;
  return mid < 44 ? at : mid > 100 ? at + size : mid;
}

/**
 * (1.3) An element scaled as a whole about an anchor (by default the key edge it is near, else its
 * middle): an icon with its tile, the badges. `box` is where it is at 1.
 */
export function scaled(role: ElemRole, svg: string, box: Box, o: ElemOpts & { ax?: number; ay?: number; max?: number } = {}): string {
  if (!svg) return svg;
  const ax = o.ax ?? anchorOf(box.x, box.w), ay = o.ay ?? anchorOf(box.y, box.h);
  return element(role, (k0) => {
    // (no bigger than `max`, where the layout has room for no more)
    const k = o.max !== undefined && k0 > o.max ? Math.max(1, o.max) : k0;
    return k === 1 ? { svg, box }
    : {
      svg: `<g transform="matrix(${n(k)} 0 0 ${n(k)} ${n(ax * (1 - k))} ${n(ay * (1 - k))})">${svg}</g>`,
      box: { x: ax + (box.x - ax) * k, y: ay + (box.y - ay) * k, w: box.w * k, h: box.h * k },
    };
  }, o);
}

/** An icon as an element: the glyph (and what is drawn behind it, inside `box`), scaled about its anchor. */
export function iconEl(name: string, x: number, y: number, size: number, stroke: string, width = 1.7, o: ElemOpts & { under?: string; box?: Box; ax?: number; ay?: number; max?: number } = {}): string {
  return scaled("icon", (o.under ?? "") + icon(name, x, y, size, stroke, width), o.box ?? { x, y, w: size, h: size }, o);
}

/**
 * (1.3) A ring or an arc as the gauge element: its stroke `sw` thicker or thinner at the gauge's size,
 * the inner edge kept where it was (what is inside stays clear), drawn by `draw(r, sw)`.
 */
export function ringEl(cx: number, cy: number, r: number, sw: number, draw: (r: number, sw: number) => string, behind = false, a0 = 0, a1 = 360): string {
  return element("meter", (k) => {
    const swk = k === 1 ? sw : sw * k, rk = k === 1 ? r : r - sw / 2 + swk / 2;
    return { svg: draw(rk, swk), box: arcBox(cx, cy, rk, swk, a0, a1) };
  }, { behind });
}

/** The box an arc from a0 to a1 (degrees, 0 = up, clockwise) of stroke `sw` takes (a whole ring: its square). */
export function arcBox(cx: number, cy: number, r: number, sw: number, a0 = 0, a1 = 360): Box {
  let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
  for (let a = a0; a <= a1 + 1e-9; a += Math.min(5, a1 - a0 || 5)) {
    const rad = ((a - 90) * Math.PI) / 180, x = cx + r * Math.cos(rad), y = cy + r * Math.sin(rad);
    x0 = Math.min(x0, x), y0 = Math.min(y0, y), x1 = Math.max(x1, x), y1 = Math.max(y1, y);
  }
  const m = sw / 2;
  return { x: x0 - m, y: y0 - m, w: x1 - x0 + sw, h: y1 - y0 + sw };
}

/** (1.3) A bar as the level-bar element: thicker or thinner about its middle line, drawn by `draw(y, h)`. */
export function barEl(x: number, y: number, w: number, h: number, draw: (y: number, h: number) => string, role: "bar" | "graph" = "bar", at: "mid" | "top" | "foot" = "mid"): string {
  return element(role, (k) => {
    const hk = k === 1 ? h : h * k, yk = k === 1 ? y : at === "top" ? y : at === "foot" ? y + h - hk : y + (h - hk) / 2;
    return { svg: draw(yk, hk), box: { x, y: yk, w, h: hk } };
  });
}

const area = (a: Box, b: Box): number => Math.max(0, Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x)) * Math.max(0, Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y));
/** How far a box runs off the 144 px key. */
export function boxOff(b: Box): number {
  return Math.max(-b.x, b.x + b.w - 144, -b.y, b.y + b.h - 144, 0);
}
/** How much two boxes overlap (px²). */
export const overlapArea = area;

/**
 * (1.3) Draws a key with its elements at the factors `e`: the drawing in `draw` puts its elements in
 * with element() / scaled(), and they are placed here, the badges first, then the icon, the gauge, the
 * graph and the level bar. With every factor 1 (and not tagged) it is just draw().
 */
export function withElems(e: ElemScale | undefined, draw: () => string): string {
  if (pending) return draw();
  const sized = !!e && !elemsUnscaled(e);
  if (!sized && !tagEls) return draw();
  const was = ES;
  ES = sized ? e! : EONE;
  pending = [];
  const list = pending;
  try {
    return place(draw(), list);
  } finally {
    ES = was;
    pending = null;
  }
}

/**
 * (1.3) Draws with the elements' factors known (ek) but nothing placed: the Stream Deck + strip, whose
 * pictures are drawn at their sizes straight away, each within its own place on the strip.
 */
export function withFactors<R>(e: ElemScale | undefined, draw: () => R): R {
  if (!e || elemsUnscaled(e) || pending) return draw();
  const was = ES;
  ES = e;
  try {
    return draw();
  } finally {
    ES = was;
  }
}

/** Which elements a drawing puts on the key (for the inspector's rows). */
/** (1.4.4) An element drawn by a look that sizes it itself (the heating looks): its size row is offered. */
export function elemHeard(role: ElemRole): void {
  heard?.add(role);
}

export function elemsDrawn(draw: () => unknown): ElemRole[] {
  const was = heard;
  heard = new Set();
  try {
    draw();
    return ELEM_ROLES.filter((r) => heard!.has(r));
  } finally {
    heard = was;
  }
}

const ORDER: Record<ElemRole, number> = { badges: 0, icon: 1, meter: 2, graph: 3, bar: 4 };
const boxAttr = (b: Box) => [b.x, b.y, b.w, b.h].map(n).join(" ");

function place(svg: string, list: Pending[]): string {
  const bare = svg.replace(/\u0001\d+\u0001/g, "");
  const words: Box[] = textBoxesOf(bare).map((t) => ({ x: t.left, y: t.top, w: t.right - t.left, h: t.bottom - t.top }));
  const placed: Box[] = [];
  const out: string[] = [];
  const order = list.map((_, i) => i).sort((a, b) => ORDER[list[a]!.role] - ORDER[list[b]!.role] || a - b);
  for (const i of order) {
    const p = list[i]!;
    const base = p.draw(1);
    const want = ES[p.role];
    let d = base;
    if (want < 1) d = p.draw(want);
    else if (want > 1) {
      const ok = (c: Drawn) => boxOff(c.box) <= boxOff(base.box) + 0.5
        && (p.o.behind || words.every((w) => area(c.box, w) <= area(base.box, w) + 3))
        && placed.every((q) => area(c.box, q) <= area(base.box, q) + 3);
      for (let k = want; k > 1.001; k = Math.round((k - 0.05) * 100) / 100) {
        const c = p.draw(k);
        if (ok(c)) {
          d = c;
          break;
        }
      }
    }
    if (!p.o.behind) placed.push(d.box);
    out[i] = tagEls ? `<g data-el="${p.role}" data-box="${boxAttr(d.box)}" data-base="${boxAttr(base.box)}"${p.o.behind ? ' data-behind=""' : ""}>${d.svg}</g><g data-end=""/>` : d.svg;
  }
  return svg.replace(/\u0001(\d+)\u0001/g, (_, i: string) => out[Number(i)] ?? "");
}

/** Where a <text> lies on a key, as measured here: for keeping elements off the words (and for the tests). */
export interface TextBox { left: number; right: number; top: number; bottom: number; text: string; size: number; roles: string[] }

const unesc = (s: string) => s.replace(/<[^>]+>/g, "").replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"').replace(/&#39;/g, "'");

/** Every <text> outside a transformed group (those are placed by the transform), with its box. */
export function textBoxesOf(svg: string): TextBox[] {
  const flat = svg.replace(/<g [^>]*transform="[^"]*"[^>]*>(?:(?!<\/g>).)*?<text[\s\S]*?<\/g>/g, "");
  const out: TextBox[] = [];
  for (const m of flat.matchAll(/<text ([^>]*)>(.*?)<\/text>/gs)) {
    const a = m[1]!;
    const num = (k: string) => Number(new RegExp(`(?:^| )${k}="([\\d.-]+)"`).exec(a)?.[1] ?? NaN);
    const x = num("x"), y = num("y"), size = num("font-size"), weight = num("font-weight") || 600;
    if (!Number.isFinite(x) || !Number.isFinite(size) || !Number.isFinite(y)) continue;
    const anchor = /text-anchor="(\w+)"/.exec(a)?.[1] ?? "start";
    const body = m[2]!;
    const main = unesc(body.replace(/<tspan[\s\S]*$/, ""));
    let w = textWidth(main, size, weight);
    let big = size;
    for (const t of body.matchAll(/<tspan([^>]*)>(.*?)<\/tspan>/g)) {
      const ts = Number(/font-size="([\d.]+)"/.exec(t[1]!)?.[1] ?? size);
      const dx = Number(/dx="([\d.-]+)"/.exec(t[1]!)?.[1] ?? 0);
      w += textWidth(unesc(t[2]!), ts, 600) + dx;
      big = Math.max(big, ts);
    }
    const spacing = Number(/letter-spacing="([\d.-]+)"/.exec(a)?.[1] ?? 0);
    w += spacing * [...main].length;
    const left = anchor === "middle" ? x - w / 2 : anchor === "end" ? x - w : x;
    const roles = (/data-role="([^"]*)"/.exec(a)?.[1] ?? "").split(" ").filter(Boolean);
    // below the baseline only what has a tail (g, j, p, q, y, commas, brackets)
    const tail = /[gjpqyQ,;()[\]{}]/.test(unesc(body)) ? 0.22 : 0.04;
    out.push({ left, right: left + w, top: y - big * 0.74, bottom: y + big * tail, text: main, size, roles });
  }
  return out;
}

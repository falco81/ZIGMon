/**
 * (1.3.6, ZIGMon 5.63) A switch's way to off, on its key: ZIGMon tells when a light or socket goes
 * off by itself (off_due / off_total / off_by - a sensor rule's "then wait", an "on for N" timer,
 * the socket's own auto-off), or that a rule will once its sensor clears (off_held / off_held_wait).
 * Drawn over whatever the key's look drew, so every look and every action that shows a switch
 * gets it alike:
 *  - the frame: the key's border as a countdown - the part still to go in the key's colour,
 *    swept away clockwise from the top centre, the part gone a faint track; "held" is the whole
 *    frame with a small hourglass on a tab at the top;
 *  - the time: "0:12" on that tab (and the hourglass's wait, "0:15", while held).
 * Each of the two may be switched off per key (or for every key); with both off nothing changes.
 * The plugin counts down by itself from off_due - ZIGMon sends nothing more until it changes.
 *
 * (after ZIGMon 5.63) off_by "sensor" with off_est: an estimate - a rule that switches it off when
 * its motion sensor clears by itself, from the sensor's hold time (as it says it, or as ZIGMon
 * learned it) after its last motion: the same frame, the time as "≈0:42"; once the estimate has run
 * out (the sensor late, somebody still there) it is "held" with off_held_wait. A held light with no
 * wait of its own (0) shows the hourglass alone, never a "0:00" that does not move.
 */
import { colourOf, P, X } from "./palette.js";
import { countdown } from "./kinds.js";
import { esc, icon, n, roleAttr } from "./svg.js";
import type { ItemState } from "./protocol.js";

/** What a key's state says of its way to off; null when nothing (or the switch is not on). */
export type Countdown = { due: number; total: number; by: string; est?: boolean } | { held: true; wait: number };

/** The two parts the user may switch off: the frame and the time. */
export interface CountdownShow {
  frame: boolean;
  text: boolean;
}

/** The border the countdown runs round: the 144-px key's own frame (x 3..141, corners of 20). */
const E = 3, S = 144 - 2 * E, R = 20;
/** Its length: four straight sides and four quarter circles. */
export const FRAME_LENGTH = 4 * (S - 2 * R) + 2 * Math.PI * R;

/**
 * A frame as one path from the top centre, ANTI-clockwise round the key: a dash of length L from
 * its start is the part from the clock hand (swept clockwise) back up to twelve.
 */
function framePath(e: number, r: number): string {
  const a = e, b = 144 - e, c = 72;
  return `M${c} ${a}H${a + r}A${r} ${r} 0 0 0 ${a} ${a + r}V${b - r}A${r} ${r} 0 0 0 ${a + r} ${b}H${b - r}`
    + `A${r} ${r} 0 0 0 ${b} ${b - r}V${a + r}A${r} ${r} 0 0 0 ${b - r} ${a}Z`;
}

/** Where a look's countdown runs: the key's edge - or (Outline) the look's own thick border, which it
 * then replaces, so the key has one border, and that one drains. */
interface Ring { e: number; r: number; width: number; own?: RegExp }
const EDGE: Ring = { e: E, r: R, width: 3.5 };
const RINGS: Record<string, Ring> = {
  outline: { e: 8, r: 26, width: 9, own: /<rect x="8" y="8" width="128" height="128" rx="26" fill="none"[^>]*\/>/g },
};

function num(v: unknown): number | null {
  return typeof v === "number" && Number.isFinite(v) ? v : null;
}

/** The countdown in a state (ZIGMon 5.63), only while the switch is on and the time still to come. */
export function countdownOf(st: Pick<ItemState, "on" | "attrs"> | null | undefined, now: number): Countdown | null {
  if (!st || st.on !== true) return null;
  const a = st.attrs ?? {};
  const due = num(a.off_due);
  const est = a.off_est === true;
  if (due !== null) {
    // an estimate run out: still on, so held - for its rule's own wait once the sensor clears
    if (due <= now) return est ? { held: true, wait: Math.max(0, num(a.off_held_wait) ?? 0) } : null;
    // (a total of nothing, from any ZIGMon: what is left, so the frame drains rather than stays full)
    const t = num(a.off_total);
    const total = Math.max(1, t !== null && t > 0 ? t : due - now);
    return est ? { due, total, by: typeof a.off_by === "string" ? a.off_by : "", est: true } : { due, total, by: typeof a.off_by === "string" ? a.off_by : "" };
  }
  if (a.off_held === true) return { held: true, wait: Math.max(0, num(a.off_held_wait) ?? 0) };
  return null;
}

/** How much of the frame is left: 1 at the start, 0 when it goes off. */
export function frameFraction(cd: Countdown, now: number): number {
  if ("held" in cd) return 1;
  return Math.max(0, Math.min(1, (cd.due - now) / cd.total));
}

/** "0:12", "4:05", "1:02:03" - what is left ("≈0:42" when it is an estimate); a held light's own
 * wait the same way - none when it has none (it goes off as the sensor clears: a "0:00" would never move). */
export function countdownText(cd: Countdown, now: number): string {
  if ("held" in cd) return cd.wait > 0 ? countdown(cd.wait) : "";
  return (cd.est ? "≈" : "") + countdown(cd.due - now);
}

/** The looks drawn on a light ground or filled with the key's colour: the track and tab in dark ink. */
const LIGHT_GROUND = new Set(["light", "pastel", "note"]);
const FILLED = new Set(["fill", "aurora", "wave", "sign"]);

export interface OverlayOpts {
  /** The key's On colour (an accent id or #RRGGBB already resolved to a colour). */
  accent: string;
  /** The look the key is drawn in (themes.ts), for the colours of the track and the tab. */
  theme?: string;
  show: CountdownShow;
  now: number;
  /** (1.3.6) The time's size as a factor (the key's "Countdown time" size, 0.5-2); none = 1. */
  scale?: number;
  /** Where the tab sits: at the top centre (the frame's start, the default), the top right corner, or the bottom edge. */
  place?: "top" | "corner" | "bottom";
}

/** The tab's place for a look whose top centre holds something of its own: its name from the very top
 * (then the top right corner, the name being centred), or a band along the top (then the bottom edge). */
const TAB_BOTTOM = new Set<string>(["tab", "namebar", "marquee"]);
const TAB_CORNER = new Set<string>(["tworows", "halves", "glow", "ticker"]);

/** Where the tab goes on a look. */
export function tabPlace(theme: string | undefined): "top" | "corner" | "bottom" {
  return TAB_BOTTOM.has(theme ?? "") ? "bottom" : TAB_CORNER.has(theme ?? "") ? "corner" : "top";
}

/**
 * A key's SVG with its countdown over it. The original is kept whole (wrapped as it is), so a look
 * draws exactly what it drew; nothing is added when neither part is shown.
 */
export function withCountdown(svg: string, cd: Countdown | null, o: OverlayOpts): string {
  if (!cd || (!o.show.frame && !o.show.text)) return svg;
  const ring = RINGS[o.theme ?? ""] ?? EDGE;
  let inner = svg.replace(/^<svg[^>]*>/, "").replace(/<\/svg>$/, "");
  // the look's own border goes where the countdown takes its place
  if (o.show.frame && ring.own) inner = inner.replace(ring.own, "");
  const head = svg.match(/^<svg[^>]*>/)?.[0] ?? `<svg xmlns="http://www.w3.org/2000/svg" width="144" height="144" viewBox="0 0 144 144">`;
  const light = LIGHT_GROUND.has(o.theme ?? "");
  const filled = FILLED.has(o.theme ?? "");
  const acc = colourOf(o.accent) ?? o.accent;
  // the colour still to go: the key's own, white on a key filled with it, ink on paper
  const ink = filled ? X.white : light ? X.ink : acc;
  let out = "";
  let tag = "";
  if (o.show.frame) {
    const f = frameFraction(cd, o.now);
    const d = framePath(ring.e, ring.r);
    const len = 4 * (144 - 2 * ring.e - 2 * ring.r) + 2 * Math.PI * ring.r;
    const left = f * len;
    tag = ` data-left="${n(left)}" data-len="${n(len)}"`;
    if (ring.own) {
      // the look's own track: its colour, faint, as it draws a level
      out += `<path d="${d}" fill="none" stroke="${ink}" stroke-opacity="0.22" stroke-width="${ring.width}"/>`;
    } else {
      // the track: what is gone, faint - over the look's own frame, which it covers
      out += `<path d="${d}" fill="none" stroke="${light ? X.paperLine : P.bg}" stroke-opacity="${light ? 1 : 0.85}" stroke-width="5"/>`;
      out += `<path d="${d}" fill="none" stroke="${light ? X.ink : P.line}" stroke-opacity="${light ? 0.18 : 1}" stroke-width="2"/>`;
    }
    if (left >= len - 0.01) {
      out += `<path d="${d}" fill="none" stroke="${ink}" stroke-width="${ring.width}"/>`;
    } else if (left > 0.5) {
      out += `<path d="${d}" fill="none" stroke="${ink}" stroke-width="${ring.width}" stroke-linecap="round" stroke-dasharray="${n(left)} ${n(len)}"/>`;
    }
  }
  out += tab(cd, o, ink, light, filled);
  return head + inner + `<g class="countdown"${tag}>${out}</g></svg>`;
}

/** The tab at the frame's top centre (or bottom): the hourglass while held, the time when shown. */
function tab(cd: Countdown, o: OverlayOpts, ink: string, light: boolean, filled: boolean): string {
  const held = "held" in cd;
  const words = o.show.text ? countdownText(cd, o.now) : "";
  if (!held && !words) return "";
  // (at most 130 %: bigger, it would reach what the look has below and beside it)
  const k = Math.max(0.6, Math.min(1.3, o.scale ?? 1));
  const size = 11.5 * k;
  const glyph = held ? 11 * k : 0;
  // the words' width in Segoe UI semibold digits (tabular: every digit alike), the colon narrower
  const tw = [...words].reduce((w, ch) => w + (ch === ":" ? 0.3 : ch === "≈" ? 0.5 : 0.56) * size, 0);
  const pad = 7, gap = held && words ? 3 : 0;
  const w = Math.max(held && !words ? 22 : 34, pad * 2 + glyph + gap + tw);
  // 14 px at 100 %: inside the 14 px margin every look keeps at its top
  const h = 14 * k;
  const place = o.place ?? tabPlace(o.theme);
  let x = place === "corner" ? 144 - 14 - w : 72 - w / 2;
  // taller than that margin (a bigger time): moved clear of the icon at the top left, as far as the right allows
  if (place === "top" && h > 14.5) x = Math.min(144 - 14 - w, Math.max(x, 64));
  const y = place === "bottom" ? 144 - h : 0;
  const ground = light ? X.paper : filled ? P.bg : P.bg;
  let g = `<rect x="${n(x)}" y="${n(y)}" width="${n(w)}" height="${n(h)}" rx="${n(h / 2)}" fill="${ground}" fill-opacity="${light ? 1 : 0.92}"`
    + ` stroke="${ink}" stroke-opacity="${light ? 0.5 : 0.6}" stroke-width="1.2"/>`;
  let cx = x + pad;
  if (held) {
    g += icon("hourglass", cx - 1, y + (h - glyph) / 2, glyph, ink, 2.2);
    cx += glyph + gap;
  }
  if (words) {
    g += `<text x="${n(cx + tw / 2)}" y="${n(y + h / 2 + size * 0.36)}" font-family="Segoe UI, Inter, Arial, sans-serif" font-size="${n(size)}" font-weight="700"`
      + ` fill="${light ? X.ink : P.text}" text-anchor="middle"${roleAttr("badge")}>${esc(words)}</text>`;
  }
  return g;
}

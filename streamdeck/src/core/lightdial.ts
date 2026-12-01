/**
 * (1.3.6) The Light dial: a Stream Deck + dial over one light, a room's lights or a scene's.
 *
 *   turn          brightness (or the colour temperature, when the key is set so)
 *   push + turn   the other one: colour temperature while brightness is turned, and the other way
 *   push          on / off (a push that turned something is not a push)
 *   touch         on / off
 *
 * Every tick moves the strip at once; ZIGMon is sent the value reached, never every tick: a quiet
 * DIAL_SETTLE_MS after the last tick, at the latest DIAL_MAX_WAIT_MS after the first one of a long
 * turn, and never two commands within DIAL_GAP_MS (at most about three a second, one at a time).
 * What is sent is the final value itself (set, not step), so a lost or slow answer never adds up.
 *
 * A light is set through its own item (set brightness / color_temp in its own units); a room or a
 * scene through ZIGMon 5.63's "dim" (brightness in %, colour temperature in K) and "lights" - each light
 * by its own permission in ZIGMon. The strip says the name, the brightness, and for a scene the power
 * its devices draw (ZIGMon's power_w), for a room how many of its lights are on. A light that cannot be
 * dimmed says so, and its push still switches it.
 */
import type { Command } from "./client.js";
import { fmtPower } from "./extra.js";
import { HoldPress } from "./hold.js";
import type { CommandResult, Hub, HubView } from "./hub.js";
import { kelvinOf, lightAttrs, miredOf } from "./light.js";
import { phaseNotice } from "./notice.js";
import { P } from "./palette.js";
import type { Item, ItemAction, ItemState } from "./protocol.js";
import { cleanLabel } from "./settings.js";
import { iconPix, noticeFeedback, pairFeedback, pillArt, holdArt, type Feedback } from "./strip.js";
import { dataUri, n, rect, svgDoc, text } from "./svg.js";

export const DIAL_SETTLE_MS = 150;
export const DIAL_MAX_WAIT_MS = 400;
export const DIAL_GAP_MS = 300;
/** How long the value turned to stays on the strip after it was sent, before ZIGMon's state is shown again. */
export const DIAL_SHOW_MS = 2500;
export const STEP_DEFAULT = 5;
export const STEP_MOST = 25;
/** The colour temperature a group is turned through, warm to cold. */
export const GROUP_KELVIN: [number, number] = [2200, 6500];
export const DIAL_MODES = ["brightness", "ct"] as const;
export type DialMode = (typeof DIAL_MODES)[number];

/**
 * Values pushed fast, sent slowly: the last one only, after a quiet `settleMs` (at most `maxWaitMs`
 * after the first one waiting), never within `gapMs` of the one before, one at a time.
 */
export class Coalescer<T> {
  private pending: T | null = null;
  private since = 0;
  private lastSent = Number.NEGATIVE_INFINITY;
  private timer: ReturnType<typeof setTimeout> | null = null;
  private inFlight = false;
  /** How many were sent, for the tests and the PI. */
  sent = 0;

  constructor(
    private readonly send: (v: T) => Promise<unknown>,
    private readonly settleMs = DIAL_SETTLE_MS,
    private readonly gapMs = DIAL_GAP_MS,
    private readonly maxWaitMs = DIAL_MAX_WAIT_MS,
    private readonly now: () => number = Date.now,
  ) {}

  get busy(): boolean {
    return this.pending !== null || this.inFlight;
  }

  push(v: T): void {
    if (this.pending === null) this.since = this.now();
    this.pending = v;
    this.schedule();
  }

  private schedule(): void {
    if (this.inFlight) return; // sent once the one on its way is answered
    if (this.timer) clearTimeout(this.timer);
    const t = this.now();
    const due = Math.max(Math.min(t + this.settleMs, this.since + this.maxWaitMs), this.lastSent + this.gapMs);
    this.timer = setTimeout(() => void this.flush(), Math.max(0, due - t));
    (this.timer as { unref?: () => void }).unref?.();
  }

  private async flush(): Promise<void> {
    this.timer = null;
    const v = this.pending;
    if (v === null || this.inFlight) return;
    this.pending = null;
    this.inFlight = true;
    this.lastSent = this.now();
    this.sent++;
    try {
      await this.send(v);
    } catch {
      /* the caller shows its own errors */
    } finally {
      this.inFlight = false;
      if (this.pending !== null) this.schedule();
    }
  }

  cancel(): void {
    if (this.timer) clearTimeout(this.timer);
    this.timer = null;
    this.pending = null;
  }
}

// ---------------------------------------------------------------- what the dial is over

export type DialTargetKind = "light" | "room" | "scene";

export interface DialSettings {
  item?: string;
  /** Brightness % per tick (1-25). */
  step?: number;
  /** What a plain turn changes; a turn with the dial pushed in changes the other. */
  dialMode?: DialMode;
  /** A name of the user's own on the strip. */
  label?: string;
}

export function normalizeDial(raw: unknown): DialSettings {
  const o = raw && typeof raw === "object" && !Array.isArray(raw) ? (raw as Record<string, unknown>) : {};
  const s: DialSettings = {};
  if (typeof o.item === "string" && o.item.length > 0 && o.item.length <= 160) s.item = o.item;
  const step = typeof o.step === "number" ? o.step : typeof o.step === "string" && o.step.trim() ? Number(o.step) : NaN;
  if (Number.isFinite(step) && step >= 1 && step <= STEP_MOST) s.step = Math.round(step);
  if (o.dialMode === "ct") s.dialMode = "ct";
  const label = cleanLabel(o.label);
  if (label) s.label = label;
  return s;
}

/** Which items a Light dial may be set to: a light (dimmable or not), a room, a scene. */
export function dialFits(it: Pick<Item, "kind" | "actions" | "attrs" | "cap">): boolean {
  if (it.kind === "room" || it.kind === "scene") return true;
  if (it.kind === "light") return true;
  return it.kind === "dimmer" && it.cap === "dim" && it.attrs.some((a) => a.type === "number" && /^brightness$/i.test(a.key));
}

export function targetKind(it: Item): DialTargetKind {
  return it.kind === "room" ? "room" : it.kind === "scene" ? "scene" : "light";
}

const num = (v: unknown): number | null => (typeof v === "number" && Number.isFinite(v) ? v : null);

export interface Level {
  kind: DialTargetKind;
  /** Brightness 0-100 % (null: not known). */
  pct: number | null;
  /** Colour temperature in K (null: not known, or none). */
  kelvin: number | null;
  on: boolean | null;
  dimmable: boolean;
  hasCt: boolean;
  /** The colour temperature it can be turned through, warm to cold (K). */
  kRange: [number, number];
}

/** Where a light, a room's lights or a scene's stand. */
export function levelOf(it: Item, st: ItemState): Level {
  const kind = targetKind(it);
  if (kind !== "light") {
    const dimmable = it.actions.includes("dim");
    const pct = num(st.attrs.dim_pct);
    const n0 = num(st.attrs.dim_n);
    const onN = num(st.attrs.dim_on);
    return {
      kind, pct, kelvin: num(st.attrs.dim_k), dimmable, hasCt: dimmable, kRange: GROUP_KELVIN,
      on: onN !== null && n0 !== null ? onN > 0 : st.on,
    };
  }
  const a = lightAttrs(it);
  const can = it.actions.includes("set") || it.actions.includes("step");
  const raw = a.bright ? num(st.attrs[a.bright.key]) ?? (it.kind === "dimmer" ? st.value : null) : null;
  const lo = a.bright?.min ?? 0, hi = a.bright?.max ?? 254;
  const pct = raw === null || hi <= lo ? null : Math.round(Math.max(0, Math.min(1, (raw - lo) / (hi - lo))) * 100);
  const mired = a.ct ? num(st.attrs[a.ct.key]) : null;
  const kRange: [number, number] = a.ct ? [kelvinOf(a.ct.max ?? 500), kelvinOf(a.ct.min ?? 153)] : GROUP_KELVIN;
  return {
    kind, pct, kelvin: mired ? kelvinOf(mired) : null, dimmable: !!a.bright && can, hasCt: !!a.ct && can, kRange,
    on: it.kind === "dimmer" ? (raw === null ? null : raw > lo) : st.on,
  };
}

/** The command that sets the brightness (0-100 %) or the colour temperature (K) - the value itself. */
export function levelCommand(it: Item, mode: DialMode, value: number): Omit<Command, "deck"> | null {
  if (targetKind(it) !== "light") {
    if (!it.actions.includes("dim")) return null;
    return mode === "ct" ? { id: it.id, action: "dim", attr: "color_temp", value: Math.round(value) } : { id: it.id, action: "dim", attr: "brightness", value: Math.round(value) };
  }
  const a = lightAttrs(it);
  const action: ItemAction = "set";
  if (mode === "ct") {
    if (!a.ct) return null;
    const m = Math.max(a.ct.min ?? 153, Math.min(a.ct.max ?? 500, miredOf(value)));
    return { id: it.id, action, attr: a.ct.key, value: m };
  }
  if (!a.bright) return null;
  const lo = a.bright.min ?? 0, hi = a.bright.max ?? 254;
  let raw = Math.round(lo + ((hi - lo) * Math.max(0, Math.min(100, value))) / 100);
  if (value > 0 && raw <= lo) raw = lo + 1; // 1 % is still on
  return { id: it.id, action, attr: a.bright.key, value: raw };
}

/** What a push or a touch does: switch the light, the room's lights, or the scene. */
export function toggleCommand(it: Item, st: ItemState): Omit<Command, "deck"> | null {
  const k = targetKind(it);
  if (k === "room") return it.actions.includes("lights") ? { id: it.id, action: "lights", value: "toggle" } : null;
  if (it.actions.includes("toggle")) return { id: it.id, action: "toggle" };
  if (k === "scene") return it.actions.includes("run") ? { id: it.id, action: "run" } : null;
  if (it.actions.includes("on") && it.actions.includes("off")) return { id: it.id, action: st.on ? "off" : "on" };
  return null;
}

/** One turn: `ticks` from `from`, kept in range. */
export function turned(mode: DialMode, from: number, ticks: number, step: number, kRange: [number, number]): number {
  if (mode === "ct") return Math.max(kRange[0], Math.min(kRange[1], Math.round((from + ticks * step * 20) / 50) * 50));
  return Math.max(0, Math.min(100, Math.round(from + ticks * step)));
}

// ---------------------------------------------------------------- the strip

const AMBER = P.warn;
const WARM = "#FFB45C", COLD = "#CFE4FF";

/** The look's paper behind the strip: the key's own panel, a breath of the accent when lit. */
function paper(accent: string, lit: boolean): string {
  const defs = `<linearGradient id="p" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${P.panel2}"/><stop offset="1" stop-color="${P.bg}"/></linearGradient>`
    + (lit ? `<radialGradient id="g" cx="0.15" cy="0.2" r="0.9"><stop offset="0" stop-color="${accent}" stop-opacity="0.22"/><stop offset="1" stop-color="${accent}" stop-opacity="0"/></radialGradient>` : "");
  return dataUri(svgDoc(200, 100, `<rect width="200" height="100" fill="url(#p)"/>` + (lit ? `<rect width="200" height="100" fill="url(#g)"/>` : ""), defs));
}

/** The brightness as a bar: its track, the share lit (warm to the accent), the knob, a tick every quarter. */
export function brightArt(f: number | null, lit: boolean, accent: string = AMBER): string {
  const w = 176, h = 30, y = 15, t = 10, r = t / 2;
  let s = rect(0, y - r, w, t, r, P.line);
  for (const q of [0.25, 0.5, 0.75]) s += rect(w * q - 0.75, y - r + 2, 1.5, t - 4, 0.75, P.bg, `fill-opacity="0.55"`);
  if (f !== null) {
    const x = Math.max(t, w * f);
    s += rect(0, y - r, x, t, r, lit ? "url(#b)" : P.muted);
    s += `<circle cx="${n(Math.min(w - 10, Math.max(10, x)))}" cy="${n(y)}" r="10" fill="${P.text}" stroke="${lit ? accent : P.muted}" stroke-width="3"/>`;
  }
  const defs = `<linearGradient id="b" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="${accent}" stop-opacity="0.45"/><stop offset="1" stop-color="${accent}"/></linearGradient>`;
  return dataUri(svgDoc(w, h, s, defs));
}

/** The colour temperature as a bar from warm to cold, the knob where it stands. */
export function kelvinArt(k: number | null, range: [number, number], lit: boolean): string {
  const w = 176, h = 30, y = 15, t = 10, r = t / 2;
  let s = rect(0, y - r, w, t, r, "url(#k)", lit ? "" : `fill-opacity="0.45"`);
  if (k !== null) {
    const f = Math.max(0, Math.min(1, (k - range[0]) / Math.max(1, range[1] - range[0])));
    const x = Math.min(w - 10, Math.max(10, w * f));
    s += `<circle cx="${n(x)}" cy="${n(y)}" r="10" fill="${P.text}" stroke="${P.bg}" stroke-width="3"/>`;
  }
  const defs = `<linearGradient id="k" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="${WARM}"/><stop offset="0.5" stop-color="#FFF3E0"/><stop offset="1" stop-color="${COLD}"/></linearGradient>`;
  return dataUri(svgDoc(w, h, s, defs));
}

export interface DialModel {
  name: string;
  kind: DialTargetKind;
  level: Level;
  /** What the dial turns now, and the value it shows for it (turned, or ZIGMon's). */
  mode: DialMode;
  shown: number | null;
  /** The value shown is one just turned to (not yet ZIGMon's): drawn lit as it will be. */
  turning: boolean;
  /** Beside the value: a scene's power ("125 W"), a room's "2/4 on", a light's colour temperature. */
  note: string;
  allowed: boolean;
}

export function dialIcon(m: DialModel): string {
  const lit = m.level.on === true || (m.turning && (m.shown ?? 0) > 0 && m.mode === "brightness");
  return m.kind === "scene" ? "scene" : m.kind === "room" ? "sofa" : lit ? "bulbOn" : "bulb";
}

/** What the strip shows: the name, the value big, the note beside it, the bar (brightness or warm to cold). */
export function dialFeedback(m: DialModel): Feedback {
  const lit = m.mode === "brightness" && m.turning ? (m.shown ?? 0) > 0 : m.level.on === true;
  const accent: string = m.kind === "scene" ? P.purple : AMBER;
  const fb: Feedback = {
    bg: paper(accent, lit),
    icon: iconPix(dialIcon(m), lit ? accent : P.dim, 36, lit ? accent : undefined),
    name: { value: m.name, color: P.dim },
    sub: { value: m.note, color: lit ? accent : P.dim },
  };
  if (!m.allowed) {
    fb.value = { value: "Not allowed", color: P.crit };
    fb.art = pillArt(176, 30, "Grant it in ZIGMon", P.crit, false);
    return fb;
  }
  if (!m.level.dimmable) {
    fb.value = { value: lit ? "On" : m.level.on === false ? "Off" : "—", color: lit ? P.text : P.dim };
    fb.art = pillArt(176, 30, "Not dimmable", P.dim, false);
    return fb;
  }
  if (m.mode === "ct") {
    fb.value = { value: m.shown === null ? "—" : Math.round(m.shown) + " K", color: lit ? P.text : P.dim };
    fb.art = kelvinArt(m.shown, m.level.kRange, lit);
    return fb;
  }
  const pct = m.shown;
  const word = lit ? (pct === null ? "On" : Math.round(pct) + "%") : m.level.on === false || m.turning ? "Off" : "—";
  fb.value = { value: word, color: lit ? P.text : P.dim };
  fb.art = brightArt(lit ? (pct === null ? 1 : pct / 100) : pct === null ? null : pct / 100, lit, accent);
  return fb;
}

/** Nothing to show yet: a quiet word, its line, an empty track. */
export function dialNotice(title: string, line: string, iconName: string): Feedback {
  return {
    bg: paper(P.info, false), icon: iconPix(iconName, P.dim, 36, P.muted), name: { value: line, color: P.dim },
    value: { value: title, color: P.dim }, sub: { value: "" }, art: brightArt(null, false),
  };
}

/** The note beside the value. */
export function dialNote(kind: DialTargetKind, level: Level, st: ItemState, mode: DialMode): string {
  if (kind === "scene") {
    const w = num(st.attrs.power_w);
    if (w !== null) {
      const p = fmtPower(w);
      return p.num + " " + p.unit;
    }
    return "";
  }
  if (kind === "room") {
    const on = num(st.attrs.dim_on), all = num(st.attrs.dim_n);
    return on !== null && all !== null && all > 0 ? on + "/" + all + " on" : "";
  }
  if (mode === "ct") return level.on === true && level.pct !== null ? level.pct + "%" : "";
  return level.on === true && level.kelvin !== null && level.hasCt ? level.kelvin + " K" : "";
}

// ---------------------------------------------------------------- the view

export interface DialSurface {
  readonly deckId: string;
  setFeedback(fb: Feedback): Promise<void> | void;
  setTriggerDescription?(d: { push?: string; rotate?: string; touch?: string }): Promise<void> | void;
  showAlert(): Promise<void> | void;
}

export class LightDialView implements HubView {
  settings: DialSettings;
  private coalescer: Coalescer<{ mode: DialMode; value: number; id: string }>;
  /** The value turned to, shown until ZIGMon's state has caught up (or DIAL_SHOW_MS after it was sent). */
  private local: { mode: DialMode; value: number; id: string; at: number } | null = null;
  private pressed = false;
  private turnedWhilePressed = false;
  private press: HoldPress | null = null;
  private holdProgress: number | null = null;
  private toast: { title: string; line: string; tone: "warn" | "crit" | "ok"; until: number } | null = null;
  private toastTimer: ReturnType<typeof setTimeout> | null = null;
  private lastFeedback = "";
  private disposed = false;

  constructor(private readonly hub: Hub, readonly surface: DialSurface, settings: unknown, opts: { settleMs?: number; gapMs?: number; maxWaitMs?: number } = {}) {
    this.settings = normalizeDial(settings);
    this.coalescer = new Coalescer((v) => this.sendLevel(v), opts.settleMs ?? DIAL_SETTLE_MS, opts.gapMs ?? DIAL_GAP_MS, opts.maxWaitMs ?? DIAL_MAX_WAIT_MS);
    void surface.setTriggerDescription?.(this.triggers());
  }

  /** How many commands the turns became (for the tests). */
  get commandsSent(): number {
    return this.coalescer.sent;
  }

  ids(): string[] {
    return this.settings.item ? [this.settings.item] : [];
  }

  refresh(): void {
    if (!this.disposed) this.draw();
  }

  setSettings(s: unknown): void {
    const before = this.settings.item;
    this.settings = normalizeDial(s);
    this.coalescer.cancel();
    this.local = null;
    if (before !== this.settings.item) this.hub.resubscribe();
    void this.surface.setTriggerDescription?.(this.triggers());
    this.draw(true);
  }

  dispose(): void {
    this.disposed = true;
    this.coalescer.cancel();
    this.press?.cancel();
    if (this.toastTimer) clearTimeout(this.toastTimer);
  }

  private get item(): Item | undefined {
    return this.hub.item(this.settings.item);
  }

  private get st(): ItemState | undefined {
    const it = this.item;
    return it ? this.hub.state(it.id) ?? it.state : undefined;
  }

  private mode(pressed: boolean): DialMode {
    const base = this.settings.dialMode ?? "brightness";
    return pressed ? (base === "ct" ? "brightness" : "ct") : base;
  }

  private triggers(): { push: string; rotate: string; touch: string } {
    const base = this.settings.dialMode === "ct" ? "Colour temperature" : "Brightness";
    return { push: "On / off", rotate: base + " (push + turn: " + (this.settings.dialMode === "ct" ? "brightness" : "colour temperature") + ")", touch: "On / off" };
  }

  model(): DialModel | null {
    const it = this.item, st = this.st;
    if (!it || !st) return null;
    const level = levelOf(it, st);
    // what is shown: the value turned to while it is fresh, else ZIGMon's for what a plain turn changes
    const turning = !!this.local && this.local.id === it.id && this.fresh();
    let mode = turning ? this.local!.mode : this.mode(false);
    if (mode === "ct" && !level.hasCt) mode = "brightness";
    const shown = turning && this.local!.mode === mode ? this.local!.value : mode === "ct" ? level.kelvin : level.pct;
    return {
      name: this.settings.label || it.name, kind: level.kind, level, mode, shown, turning: turning && this.local!.mode === mode,
      note: dialNote(level.kind, level, st, mode), allowed: it.allowed || it.kind === "room" || this.grantedGroup(it),
    };
  }

  /** A room's lights are each done by their own grant: the room itself is only seen. */
  private grantedGroup(it: Item): boolean {
    return it.kind === "scene" && it.actions.includes("dim");
  }

  private fresh(): boolean {
    const l = this.local;
    if (!l) return false;
    if (this.coalescer.busy) return true;
    return Date.now() - l.at < DIAL_SHOW_MS;
  }

  draw(force = false): void {
    if (this.disposed) return;
    let fb: Feedback;
    const n0 = phaseNotice(this.hub, this.surface.deckId);
    if (n0 && "pair" in n0) fb = { ...pairFeedback("dimmer", n0.pair), bg: paper(P.info, false), sub: { value: "" } };
    else if (n0) fb = { ...noticeFeedback("dimmer", n0.title, n0.lines.join(" "), n0.tone === "ok" ? "info" : n0.tone), bg: paper(P.info, false), sub: { value: "" } };
    else if (!this.settings.item) fb = dialNotice("Choose", "a light, room or scene", "dial");
    else {
      const m = this.model();
      if (!m) fb = dialNotice("Not found", "ZIGMon does not show it here", "search");
      else fb = dialFeedback(m);
    }
    if (this.toast && this.toast.until > Date.now()) {
      fb.value = { value: this.toast.title, color: this.toast.tone === "ok" ? P.ok : this.toast.tone === "warn" ? P.warn : P.crit };
      fb.name = { value: this.toast.line, color: P.dim };
      fb.sub = { value: "" };
    }
    if (this.holdProgress !== null) {
      fb.art = holdArt(176, 30, this.holdProgress, P.warn);
      fb.value = { value: this.holdProgress >= 1 ? "Confirmed" : "Hold…", color: P.text };
    }
    const key = JSON.stringify(fb);
    if (force || key !== this.lastFeedback) {
      this.lastFeedback = key;
      void this.surface.setFeedback(fb);
    }
  }

  private showToast(title: string, line: string, tone: "warn" | "crit" | "ok", ms = 1800): void {
    this.toast = { title, line, tone, until: Date.now() + ms };
    if (this.toastTimer) clearTimeout(this.toastTimer);
    this.toastTimer = setTimeout(() => {
      this.toast = null;
      this.draw();
    }, ms);
    (this.toastTimer as { unref?: () => void }).unref?.();
    this.draw();
  }

  private usable(): Item | null {
    if (phaseNotice(this.hub, this.surface.deckId)) {
      void this.surface.showAlert();
      return null;
    }
    const it = this.item;
    if (!it) {
      void this.surface.showAlert();
      return null;
    }
    return it;
  }

  // ------------------------------------------------------------ SDK events

  rotate(ticks: number, pressed = this.pressed): void {
    if (pressed) {
      this.turnedWhilePressed = true;
      this.press?.cancel();
      this.press = null;
      this.holdProgress = null;
    }
    const it = this.usable();
    if (!it || ticks === 0) return;
    const st = this.st ?? it.state;
    const level = levelOf(it, st);
    let mode = this.mode(pressed);
    if (mode === "ct" && !level.hasCt) mode = "brightness";
    if (!level.dimmable) {
      this.showToast("Not dimmable", it.name, "warn");
      return;
    }
    const step = this.settings.step ?? STEP_DEFAULT;
    const fromLocal = this.local && this.local.id === it.id && this.local.mode === mode && this.fresh() ? this.local.value : null;
    const from = fromLocal ?? (mode === "ct" ? level.kelvin ?? Math.round((level.kRange[0] + level.kRange[1]) / 2) : level.on === false ? 0 : level.pct ?? 0);
    const value = turned(mode, from, ticks, step, level.kRange);
    this.local = { mode, value, id: it.id, at: Date.now() };
    this.draw();
    if (value === from && fromLocal === null) return;
    this.coalescer.push({ mode, value, id: it.id });
  }

  private async sendLevel(v: { mode: DialMode; value: number; id: string }): Promise<void> {
    const it = this.hub.item(v.id);
    if (!it || this.disposed) return;
    const cmd = levelCommand(it, v.mode, v.value);
    if (!cmd) return;
    const r = await this.hub.command({ deck: this.surface.deckId, ...cmd });
    if (this.local && this.local.id === v.id) this.local.at = Date.now();
    if (!r.ok) this.failed(r);
    this.draw();
  }

  private failed(r: Extract<CommandResult, { ok: false }>): void {
    this.local = null;
    void this.surface.showAlert();
    const words: Record<string, [string, string, "warn" | "crit"]> = {
      hold: ["Hold to confirm", "push and hold the dial", "warn"],
      deck: ["Approve this deck", "in ZIGMon first", "warn"],
      denied: ["Not allowed", "grant it in ZIGMon", "crit"],
      rate: ["Too fast", "wait a moment", "warn"],
      offline: ["Not connected", "", "crit"],
    };
    const w = words[r.why] ?? ["Failed", r.message, "crit"];
    this.showToast(w[0], w[1], w[2]);
  }

  dialDown(): void {
    this.pressed = true;
    this.turnedWhilePressed = false;
    const it = this.item;
    // a push that must be held (ZIGMon asks it for this light): the ring fills while it is held
    if (it && it.hold && !phaseNotice(this.hub, this.surface.deckId)) {
      this.press = new HoldPress(true, {
        progress: (p) => {
          this.holdProgress = p;
          this.draw();
        },
        fire: (held) => {
          setTimeout(() => {
            this.holdProgress = null;
            this.draw();
          }, 350);
          void this.toggle(held);
        },
        tooShort: () => {
          this.holdProgress = null;
          if (!this.turnedWhilePressed) this.showToast("Hold to confirm", "keep it pushed 1.5 s", "warn");
        },
      });
      this.press.down();
    }
  }

  dialUp(): void {
    const wasPressed = this.pressed;
    this.pressed = false;
    if (this.press) {
      const p = this.press;
      this.press = null;
      p.up();
      return;
    }
    if (wasPressed && !this.turnedWhilePressed) void this.toggle();
  }

  touch(): void {
    const it = this.item;
    if (it?.hold) {
      this.showToast("Hold to confirm", "push and hold the dial", "warn");
      return;
    }
    void this.toggle();
  }

  private async toggle(held?: number): Promise<void> {
    const it = this.usable();
    if (!it) return;
    const cmd = toggleCommand(it, this.st ?? it.state);
    if (!cmd) {
      this.showToast("Nothing to switch", it.name, "warn");
      return;
    }
    this.coalescer.cancel();
    this.local = null;
    const r = await this.hub.command({ deck: this.surface.deckId, ...cmd, ...(held !== undefined ? { held_ms: Math.round(held) } : {}) });
    if (!r.ok) this.failed(r);
    this.draw();
  }
}

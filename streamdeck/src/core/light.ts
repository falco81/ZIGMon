import type { Attr, Item, ItemAction, ItemState } from "./protocol.js";

/**
 * (1.3.3, ZIGMon 5.61) Lights beyond on/off and brightness, for every light alike - a Zigbee bulb, a
 * gateway's lamp of the Light remotes module: its colour temperature (mired, as ZIGMon and Zigbee
 * keep it; shown in kelvin) and its colour (a hue 0-359, or #rrggbb where the light takes that), its
 * night and white modes, and what a key press, a dial turn and a dial push do with them.
 * A light whose state is assumed (the lamp does not report: attrs.assumed) moves its assumed value
 * with each relative step, as ZIGMon does.
 */

/** What the dial of a Light turns. */
export const LIGHT_DIALS = ["brightness", "ct", "hue"] as const;
export type LightDial = (typeof LIGHT_DIALS)[number];
/** What a push of a Light's dial does: switch it, switch what the dial turns, its night light, full. */
export const LIGHT_PUSHES = ["toggle", "cycle", "night", "full"] as const;
/** What a press of a Light key does, beyond toggle / on / off. */
export const LIGHT_PRESSES = ["brighter", "dimmer", "warmer", "cooler", "full", "night", "white", "setbright", "setct", "setcolor"] as const;
export type LightPress = (typeof LIGHT_PRESSES)[number];
export const KELVIN_MIN = 2000, KELVIN_MAX = 6500;

export interface LightAttrs {
  bright: Attr | null;
  ct: Attr | null;
  hue: Attr | null;
  /** #rrggbb straight to the light (a gateway's lamp); else colour goes as its hue */
  color: Attr | null;
  mode: Attr | null;
}

const isNum = (a: Attr) => a.type === "number";

export function lightAttrs(it: Item | undefined): LightAttrs {
  const at = it?.attrs ?? [];
  return {
    bright: at.find((a) => isNum(a) && /^brightness$/i.test(a.key)) ?? at.find((a) => isNum(a) && /bright|level|dim/i.test(a.key)) ?? null,
    ct: at.find((a) => isNum(a) && /^colou?r_?temp/i.test(a.key)) ?? null,
    hue: at.find((a) => isNum(a) && /^hue$/i.test(a.key)) ?? null,
    color: at.find((a) => /^colou?r$/i.test(a.key) && a.type !== "number") ?? null,
    mode: at.find((a) => a.type === "enum" && /^mode$/i.test(a.key)) ?? null,
  };
}

/** The dials a light has, in order: brightness first. */
export function lightDials(it: Item | undefined): LightDial[] {
  const a = lightAttrs(it);
  const out: LightDial[] = [];
  if (a.bright) out.push("brightness");
  if (a.ct) out.push("ct");
  if (a.hue) out.push("hue");
  return out;
}

/** The attribute a dial turns: the one asked for when the light has it, else its brightness (or the first there is). */
export function dialTarget(it: Item | undefined, want: string | undefined): { dial: LightDial; attr: Attr } | null {
  const a = lightAttrs(it);
  const by: Record<LightDial, Attr | null> = { brightness: a.bright, ct: a.ct, hue: a.hue };
  if (want && (LIGHT_DIALS as readonly string[]).includes(want) && by[want as LightDial]) return { dial: want as LightDial, attr: by[want as LightDial]! };
  for (const d of LIGHT_DIALS) if (by[d]) return { dial: d, attr: by[d]! };
  return null;
}

/** The next dial (a push set to "cycle"): brightness → colour temperature → colour → brightness. */
export function nextDial(it: Item | undefined, cur: LightDial): LightDial {
  const all = lightDials(it);
  if (!all.length) return "brightness";
  const i = all.indexOf(cur);
  return all[(i + 1) % all.length]!;
}

export const kelvinOf = (mired: number): number => Math.round(1e6 / Math.max(1, mired));
export const miredOf = (kelvin: number): number => Math.round(1e6 / Math.max(1, kelvin));

/** The hue (0-359) of #rrggbb, or null. */
export function hueOfHex(hex: string): number | null {
  const m = /^#?([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(hex.trim());
  if (!m) return null;
  const [r, g, b] = [m[1]!, m[2]!, m[3]!].map((x) => parseInt(x, 16) / 255) as [number, number, number];
  const mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn;
  if (d < 1e-9) return 0;
  let h = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4;
  h *= 60;
  return Math.round(h < 0 ? h + 360 : h) % 360;
}

/** #rrggbb of a hue at full saturation and value. */
export function hexOfHue(hue: number): string {
  const h = (((hue % 360) + 360) % 360) / 60, x = 1 - Math.abs((h % 2) - 1);
  const [r, g, b] = h < 1 ? [1, x, 0] : h < 2 ? [x, 1, 0] : h < 3 ? [0, 1, x] : h < 4 ? [0, x, 1] : h < 5 ? [x, 0, 1] : [1, 0, x];
  const hx = (v: number) => Math.round(v * 255).toString(16).padStart(2, "0");
  return "#" + hx(r) + hx(g) + hx(b);
}

const num = (v: unknown): number | null => (typeof v === "number" && Number.isFinite(v) ? v : null);
const clamp = (v: number, a: Attr) => Math.max(a.min ?? -Infinity, Math.min(a.max ?? Infinity, v));

export interface LightCmd {
  id: string;
  action: ItemAction;
  attr?: string;
  value?: number | string;
  delta?: number;
}

/**
 * What a press of a Light key does, set to `press` (one of LIGHT_PRESSES): the command, or null when this
 * light cannot (a colour on a white-only lamp). `step` is the brightness step (%, of its range), `value`
 * the brightness (%) / kelvin / #rrggbb a "set…" press sets.
 */
export function lightPressCommand(it: Item, st: ItemState, press: LightPress, opts: { step?: number; bright?: number; kelvin?: number; color?: string }): LightCmd | null {
  const a = lightAttrs(it);
  const set = (attr: Attr, value: number | string): LightCmd => ({ id: it.id, action: "set", attr: attr.key, value });
  const pctOf = (attr: Attr, pct: number) => Math.round((attr.min ?? 0) + ((attr.max ?? 100) - (attr.min ?? 0)) * Math.max(0, Math.min(100, pct)) / 100);
  const can = it.actions.includes("set") || it.actions.includes("step");
  switch (press) {
    case "brighter":
    case "dimmer": {
      if (!a.bright || !can) return null;
      const span = (a.bright.max ?? 100) - (a.bright.min ?? 0);
      const d = Math.max(a.bright.step ?? 1, Math.round(span * (opts.step ?? 10) / 100));
      return { id: it.id, action: it.actions.includes("step") ? "step" : "set", attr: a.bright.key, delta: press === "brighter" ? d : -d };
    }
    case "warmer":
    case "cooler": {
      if (!a.ct || !can) return null;
      // warmer is more mired; a step of about a tenth of its range
      const span = (a.ct.max ?? 370) - (a.ct.min ?? 153);
      const d = Math.max(a.ct.step ?? 1, Math.round(span / 10));
      return { id: it.id, action: it.actions.includes("step") ? "step" : "set", attr: a.ct.key, delta: press === "warmer" ? d : -d };
    }
    case "full":
      return a.bright && can ? set(a.bright, a.bright.max ?? 100) : null;
    case "setbright":
      return a.bright && can ? set(a.bright, pctOf(a.bright, opts.bright ?? 50)) : null;
    case "setct": {
      if (!a.ct || !can) return null;
      return set(a.ct, clamp(miredOf(opts.kelvin ?? 3000), a.ct));
    }
    case "setcolor": {
      const hex = (opts.color ?? "").toLowerCase();
      if (!/^#[0-9a-f]{6}$/.test(hex) || !can) return null;
      if (a.color) return set(a.color, hex);
      const h = hueOfHex(hex);
      return a.hue && h !== null ? set(a.hue, h) : null;
    }
    case "night":
    case "white": {
      if (a.mode && a.mode.values.includes(press)) return set(a.mode, press);
      if (press === "white" && a.ct && can) return set(a.ct, num(st.attrs[a.ct.key]) ?? clamp(miredOf(4000), a.ct));
      return null;
    }
  }
}

/** The words of a dial's value: "3300 K", "200°", "47%". */
export function dialWords(dial: LightDial, v: number | null, attr: Attr | null): string {
  if (v === null) return "—";
  if (dial === "ct") return kelvinOf(v) + " K";
  if (dial === "hue") return Math.round(v) + "°";
  const lo = attr?.min ?? 0, hi = attr?.max ?? 100;
  return Math.round(((v - lo) / (hi > lo ? hi - lo : 100)) * 100) + "%";
}

/** Where the dial's value stands for its bar (0..1): the colour temperature from warm (0) to cold (1). */
export function dialLevel(dial: LightDial, v: number | null, attr: Attr | null): number | null {
  if (v === null || !attr) return null;
  const lo = attr.min ?? (dial === "hue" ? 0 : dial === "ct" ? 153 : 0), hi = attr.max ?? (dial === "hue" ? 359 : dial === "ct" ? 500 : 100);
  if (!(hi > lo)) return null;
  const f = Math.max(0, Math.min(1, (v - lo) / (hi - lo)));
  return dial === "ct" ? 1 - f : f;
}

/** Whether the state is assumed (the lamp does not report). */
export const isAssumed = (st: ItemState | undefined): boolean => st?.attrs?.assumed === true;

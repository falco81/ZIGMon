/**
 * (1.3.6) Watts, said one way on every key: a socket's, a light's, a scene's devices' together, the
 * house's, a computed value of power. One formatter; the user picks how it says them, for every key
 * (the plugin's global settings) and per key (its own choice wins):
 *  - decimals: "auto" - one below 10 W, none from there ("4.2 W", "87 W", "262 W"; "0 W", never
 *    "0.0"); "none" - whole watts ("4 W"); "one" - always one ("4.2 W", "87.4 W", "1.8 kW"); kilowatts
 *    otherwise keep three figures ("1.84 kW", "12.3 kW") - "2 kW" for 1840 W would say too little;
 *  - unit: "small" - the W after the number, smaller and grey (where a key draws a big number;
 *    in a line of small text it is that text's size); "same" - "4.2 W" all one size; "hidden" -
 *    the number alone;
 *  - kW: "auto" - from 1000 W in kW ("1.23 kW", "12.3 kW", "123 kW"); "never" - always W ("1234 W").
 * Other parts of the plugin call formatWatts / wattsParts / wattsText and nothing else.
 */

import { UNIT_MARK } from "./svg.js";

export const POWER_DECIMALS =["auto", "none", "one"] as const;
export const POWER_UNITS = ["small", "same", "hidden"] as const;
export const POWER_KWS = ["auto", "never"] as const;
export type PowerDecimals = (typeof POWER_DECIMALS)[number];
export type PowerUnit = (typeof POWER_UNITS)[number];
export type PowerKw = (typeof POWER_KWS)[number];

export interface PowerStyle {
  decimals: PowerDecimals;
  unit: PowerUnit;
  kw: PowerKw;
}

/** As every key says watts unless the user chose otherwise: the look most keys had. */
export const POWER_STYLE_DEFAULT: Readonly<PowerStyle> = Object.freeze({ decimals: "auto", unit: "small", kw: "auto" });

/** A partial style from settings: only known values (global or a key's own). */
export function cleanPowerStyle(v: unknown): Partial<PowerStyle> {
  const o = v && typeof v === "object" && !Array.isArray(v) ? (v as Record<string, unknown>) : {};
  const out: Partial<PowerStyle> = {};
  if ((POWER_DECIMALS as readonly unknown[]).includes(o.decimals)) out.decimals = o.decimals as PowerDecimals;
  if ((POWER_UNITS as readonly unknown[]).includes(o.unit)) out.unit = o.unit as PowerUnit;
  if ((POWER_KWS as readonly unknown[]).includes(o.kw)) out.kw = o.kw as PowerKw;
  return out;
}

/** The style a key draws with: its own choices over every key's, over the default. */
export function powerStyleOf(own: Partial<PowerStyle> | null | undefined, global: Partial<PowerStyle> | null | undefined): PowerStyle {
  return { ...POWER_STYLE_DEFAULT, ...(global ?? {}), ...(own ?? {}) };
}

/** A number with `d` decimals, never "-0". */
function fixed(v: number, d: number): string {
  const r = Number(v.toFixed(d));
  return (Object.is(r, -0) ? 0 : r).toFixed(d);
}

/** The number and its unit word ("W" / "kW"); null watts: "—" and no unit. */
export function formatWatts(w: number | null | undefined, style: PowerStyle = POWER_STYLE_DEFAULT): { num: string; unit: "W" | "kW" | "" } {
  if (w === null || w === undefined || !Number.isFinite(w)) return { num: "—", unit: "" };
  // the watts as they would be shown: rounded first, so 999.6 W is 1000 W - and so 1.00 kW
  const wd = style.decimals === "one" ? 1 : style.decimals === "none" ? 0 : Math.abs(w) < 9.95 ? 1 : 0;
  const shown = Number(fixed(w, wd));
  if (style.kw === "auto" && Math.abs(shown) >= 1000) {
    const k = w / 1000;
    // kilowatts keep three figures ("1.84 kW", "12.3 kW", "123 kW") - "None" is whole watts, and "2 kW" for
    // 1840 W would say less than the key knows; "One" is one decimal in kW as in W
    let d = style.decimals === "one" ? 1 : Math.abs(k) < 9.995 ? 2 : Math.abs(k) < 99.95 ? 1 : 0;
    // 9.999 kW is "10.0 kW", not "10.00 kW": the band of the rounded value
    if (style.decimals !== "one" && d > 0 && Math.abs(Number(fixed(k, d))) >= (d === 2 ? 10 : 100)) d -= 1;
    return { num: fixed(k, d), unit: "kW" };
  }
  if (style.decimals === "auto" && shown === 0) return { num: "0", unit: "W" };
  return { num: fixed(w, wd), unit: "W" };
}

/**
 * The words a key draws as its big value and its unit: "small" - the two apart (the unit drawn
 * smaller and grey); "same" - one string, the unit in it; "hidden" - the number alone.
 */
export function wattsParts(w: number | null | undefined, style: PowerStyle = POWER_STYLE_DEFAULT): { value: string; unit: string } {
  const f = formatWatts(w, style);
  if (!f.unit || style.unit === "hidden") return { value: f.num, unit: "" };
  if (style.unit === "same") return { value: f.num + " " + f.unit, unit: "" };
  return { value: f.num, unit: f.unit };
}

/** The watts as one line of text ("4.2 W", or "4.2" with the unit hidden). */
export function wattsText(w: number | null | undefined, style: PowerStyle = POWER_STYLE_DEFAULT): string {
  const f = formatWatts(w, style);
  return f.unit && style.unit !== "hidden" ? f.num + " " + f.unit : f.num;
}

/**
 * The watts as one value a key draws wherever it puts it: with "W small, grey" the number, the unit mark
 * and the unit (svg.ts draws the unit smaller and grey, right after the number, in every look); with "W
 * same size" "4.2 W"; hidden, "4.2".
 */
export function wattsLabel(w: number | null | undefined, style: PowerStyle = POWER_STYLE_DEFAULT): string {
  const f = formatWatts(w, style);
  if (!f.unit || style.unit === "hidden") return f.num;
  return f.num + (style.unit === "same" ? " " : UNIT_MARK) + f.unit;
}

const WATTS_RE = /^([-+]?\d[\d.,]*)\s?(k?)W$/;

/** Whether a value text says watts: "42 W", "1.2 kW" (what ZIGMon writes for a socket's or light's power). */
export function saysWatts(t: string | null | undefined): boolean {
  return typeof t === "string" && WATTS_RE.test(t.trim());
}

/** The watts a value text says ("4.3 W" 4.3, "4,3 W" 4.3, "1.2 kW" 1200); null for anything else (a temperature, "on", "47 %"). */
export function wattsIn(t: string | null | undefined): number | null {
  const m = typeof t === "string" ? WATTS_RE.exec(t.trim()) : null;
  if (!m) return null;
  let num = m[1]!;
  // "1,234.5" - thousands; "4,3" - a decimal comma
  num = num.includes(".") ? num.replace(/,/g, "") : num.replace(",", ".");
  const v = Number(num);
  return Number.isFinite(v) ? (m[2] ? v * 1000 : v) : null;
}

/**
 * (1.3) Sizes: each kind of text on a key (svg.ts TEXT_ROLES) and each graphic element (svg.ts
 * ELEM_ROLES: the icon, the badges, the graph, the gauge, the level bar) has a setting of its own,
 * a percentage 50-200 in steps of 5; none is 100 %. Shared by the plugin and the property inspector.
 */
import { ELEM_ROLES, TEXT_ROLES, type ElemRole, type ElemScale, type TextRole, type TextScale } from "./svg.js";

/** (1.3) The setting of each text role's size. */
export const TEXT_KEYS: Readonly<Record<TextRole, string>> = {
  value: "textValue", name: "textName", room: "textRoom", detail: "textDetail", mode: "textMode", unit: "textUnit", badge: "textBadge",
};
/** (1.3) The setting of each element's size. */
export const ELEM_KEYS: Readonly<Record<ElemRole, string>> = {
  icon: "sizeIcon", badges: "sizeBadges", graph: "sizeGraph", meter: "sizeMeter", bar: "sizeBar",
};
/** Every size setting: the texts', then the elements'. */
export const SIZE_KEYS: readonly string[] = [...Object.values(TEXT_KEYS), ...Object.values(ELEM_KEYS)];
export const TEXT_MIN = 50;
export const TEXT_MAX = 200;
export const TEXT_STEP = 5;

/** (1.3) A size as stored: a whole multiple of 5 from 50 to 200, but 100 (the default) - else nothing. */
export function cleanTextSize(v: unknown): number | undefined {
  if (typeof v !== "number" || !Number.isInteger(v) || v < TEXT_MIN || v > TEXT_MAX || v % TEXT_STEP !== 0 || v === 100) return undefined;
  return v;
}
/** The same rule for the elements' sizes. */
export const cleanSize = cleanTextSize;

/** (1.3) The text sizes among some settings, by their keys (only the valid ones, 100 left out). */
export function textSizesOf(o: Record<string, unknown>): Record<string, number> {
  const out: Record<string, number> = {};
  for (const r of TEXT_ROLES) {
    const v = cleanTextSize(o[TEXT_KEYS[r]]);
    if (v !== undefined) out[TEXT_KEYS[r]] = v;
  }
  return out;
}

/** (1.3) Every size among some settings - the texts' and the elements' - by their keys (valid ones only, 100 left out). */
export function sizesOf(o: Record<string, unknown>): Record<string, number> {
  const out: Record<string, number> = {};
  for (const k of SIZE_KEYS) {
    const v = cleanSize(o[k]);
    if (v !== undefined) out[k] = v;
  }
  return out;
}

/** (1.3) The factors a key draws its text at: its own sizes, else its action type's defaults, else 100 %. */
export function textScaleOf(own: Record<string, unknown>, defaults?: Record<string, unknown> | null): TextScale {
  const k = {} as Record<TextRole, number>;
  for (const r of TEXT_ROLES) {
    const key = TEXT_KEYS[r];
    const v = cleanTextSize(own[key]) ?? cleanTextSize(defaults?.[key]) ?? 100;
    k[r] = v === 100 ? 1 : v / 100;
  }
  return k;
}

/** (1.3) The factors a key draws its elements at: its own sizes, else its action type's defaults, else 100 %. */
export function elemScaleOf(own: Record<string, unknown>, defaults?: Record<string, unknown> | null): ElemScale {
  const k = {} as Record<ElemRole, number>;
  for (const r of ELEM_ROLES) {
    const key = ELEM_KEYS[r];
    const v = cleanSize(own[key]) ?? cleanSize(defaults?.[key]) ?? 100;
    k[r] = v === 100 ? 1 : v / 100;
  }
  return k;
}

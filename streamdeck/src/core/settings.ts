import { randomBytes } from "node:crypto";
import { cleanHex } from "./colour.js";
import { DEBOUNCE_DEFAULT, DEBOUNCE_MAX, DEBOUNCE_MIN } from "./hold.js";
import { cleanGlyph } from "./glyphs.js";
import { isAppTopic } from "./deckapp.js";
import { cleanRecipient, NEW_KINDS } from "./kinds.js";
import { KELVIN_MAX, KELVIN_MIN, LIGHT_DIALS, LIGHT_PRESSES, LIGHT_PUSHES } from "./light.js";
import { sizesOf } from "./textsizes.js";
import { heatLookOf } from "./heat-render.js";
import { cleanPowerStyle, POWER_DECIMALS, POWER_KWS, POWER_UNITS } from "./power-format.js";
import { normalizePin, type Pins } from "./tls.js";
import { DIAL_PUSH, isAppId, isKeyCode, PAD_PLACES, TV_KINDS, TV_POWERS } from "./tv.js";

/**
 * The plugin's global settings, kept by the Stream Deck app. The key itself is only ever
 * stored as a DPAPI blob (`tokenBlob`); everything else here is not secret.
 */
export interface GlobalSettings {
  [k: string]: string | number | boolean | Pins | SizeDefaults | CountdownDefaults | Record<string, string> | null | undefined;
  /** The dashboard address as the user typed it (normalised). */
  address?: string;
  /** Random 32 hex, made once per installation. */
  install?: string;
  /** "dpapi:<base64>" - the deck key, encrypted for this Windows user. */
  tokenBlob?: string;
  /**
   * (1.4, ZIGMon 5.67) A rotation's new token, made here and given to ZIGMon but not yet in use - encrypted as the
   * token is; kept until it is (or ZIGMon refuses it), so a restart half-way loses nothing.
   */
  nextTokenBlob?: string;
  /** host:port -> SHA-256 of a certificate the user chose to trust. */
  pins?: Pins;
  /**
   * (1.3) The sizes each action type draws with, unless a key sets its own: kind -> { textValue: 150,
   * sizeIcon: 120, ... } - the texts' and the elements'. (Kept as `textSizes` before the elements had
   * sizes: read as these, and written back here.)
   */
  sizes?: SizeDefaults;
  /** (1.3.6) A switch's way to off on every key, unless a key sets its own: the frame, the time (each on unless false). */
  countdown?: CountdownDefaults;
  /** (1.3.6) How every key says watts unless a key sets its own (power-format.ts): decimals, unit, kW. */
  power?: Record<string, string>;
}

/** (1.3.6) The countdown's two parts, for every key: false switches one off; none = on. */
export type CountdownDefaults = { [k in "frame" | "text"]?: boolean } & Record<string, boolean>;

/** (1.3.6) Only true / false of the two, anything else dropped; null when nothing is left. */
export function cleanCountdownDefaults(v: unknown): CountdownDefaults | null {
  if (!v || typeof v !== "object" || Array.isArray(v)) return null;
  const o = v as Record<string, unknown>;
  const out = {} as CountdownDefaults;
  if (typeof o.frame === "boolean") out.frame = o.frame;
  if (typeof o.text === "boolean") out.text = o.text;
  return Object.keys(out).length ? out : null;
}

export type SizeDefaults = Record<string, Record<string, number>>;
/** (1.3) The action types (as the views name them) that may have default sizes. */
export const ACTION_KINDS = ["control", "reading", "thermostat", "dimmer", "blinds", "scene", "status", ...NEW_KINDS, "computed", ...TV_KINDS] as const;

export function normalizeGlobal(raw: unknown): GlobalSettings {
  const o = raw && typeof raw === "object" && !Array.isArray(raw) ? (raw as Record<string, unknown>) : {};
  const g: GlobalSettings = {};
  if (typeof o.address === "string" && o.address.length <= 300) g.address = o.address;
  if (typeof o.install === "string" && /^[0-9a-f]{32}$/.test(o.install)) g.install = o.install;
  if (typeof o.tokenBlob === "string" && /^(dpapi|fake):[A-Za-z0-9+/=]{8,4096}$/.test(o.tokenBlob)) g.tokenBlob = o.tokenBlob;
  if (g.tokenBlob && typeof o.nextTokenBlob === "string" && /^(dpapi|fake):[A-Za-z0-9+/=]{8,4096}$/.test(o.nextTokenBlob)) {
    g.nextTokenBlob = o.nextTokenBlob;
  }
  const pins: Pins = {};
  if (o.pins && typeof o.pins === "object" && !Array.isArray(o.pins)) {
    for (const [k, v] of Object.entries(o.pins as Record<string, unknown>)) {
      const n = normalizePin(v);
      if (n && /^[a-z0-9.:[\]-]{1,300}$/.test(k)) pins[k] = n;
    }
  }
  g.pins = pins;
  // (1.3) the sizes' defaults; the text sizes alone, as kept before, are read too (a type in both: `sizes` wins)
  const t: SizeDefaults = {};
  for (const src of [o.textSizes, o.sizes]) {
    if (!src || typeof src !== "object" || Array.isArray(src)) continue;
    for (const k of ACTION_KINDS) {
      const v = Object.prototype.hasOwnProperty.call(src, k) ? (src as Record<string, unknown>)[k] : undefined;
      if (!v || typeof v !== "object" || Array.isArray(v)) continue;
      const sz = sizesOf(v as Record<string, unknown>);
      if (Object.keys(sz).length) t[k] = sz;
      else delete t[k];
    }
  }
  if (Object.keys(t).length) g.sizes = t;
  const cd = cleanCountdownDefaults(o.countdown);
  if (cd) g.countdown = cd;
  const pw = cleanPowerStyle(o.power);
  if (Object.keys(pw).length) g.power = pw as Record<string, string>;
  return g;
}

export function newInstallId(): string {
  return randomBytes(16).toString("hex");
}

/** What each action keeps in its own settings (written by its property inspector). */
export interface ActionSettings {
  [k: string]: string | number | boolean | null | undefined | string[];
  item?: string;
  /** Control: what a press does (toggle/on/off/run/open/close/stop). Blinds: push. Thermostat: push. */
  press?: string;
  /** Dial step for one tick (dimmer %, thermostat °C, blinds %). */
  step?: number;
  /** Reading: a label instead of the item's name. */
  label?: string;
  /** Reading thresholds: outside them the value turns amber / red. */
  warnBelow?: number | null;
  warnAbove?: number | null;
  critBelow?: number | null;
  critAbove?: number | null;
  /** Reading: decimals to show (-1 = as ZIGMon formats it). */
  decimals?: number;
  /** Show the room on the key. */
  showRoom?: boolean;
  /** (1.1) The look (themes.ts THEMES); none = Classic, as 1.0 drew. */
  theme?: string;
  /** (1.1) An accent colour by name (palette.ts ACCENTS); none = Auto, the item's own.
   * (1.3) Also the user's own colour, "#RRGGBB" (kept uppercased). It is the On colour. */
  accent?: string;
  /** (1.3) The Off colour: what an off key is drawn in, the same values as accent; none = the look's own off style. */
  accentOff?: string;
  /** (1.3.4) The Working colour: a lock's key while its command is on its way, the same values as accent; none = amber. */
  accentBusy?: string;
  /** (1.3.4) Ignore repeated presses: a press within `debounceMs` (else DEBOUNCE_DEFAULT) of the last one taken is not sent. Off unless true. */
  debounce?: boolean;
  debounceMs?: number;
  /** (1.1) Long names: cut (one line, as 1.0), fit (smaller, then two lines) or wrap (two lines). */
  nameFit?: string;
  /** (1.1) What the key shows - each on unless switched off (room: showRoom above). */
  showIcon?: boolean;
  showName?: boolean;
  showState?: boolean;
  showDetail?: boolean;
  showMode?: boolean;
  showGraph?: boolean;
  showBattery?: boolean;
  /** (1.1) The graph: its span in seconds, min/max labels, the target as a dashed line. */
  span?: number;
  showScale?: boolean;
  showTarget?: boolean;
  /** (1.1) Hold the key / dial 1.5 s before it acts, even where ZIGMon does not ask for it. */
  hold?: boolean;
  /** (1.4.2) Thermostat, Pick, hold to set: how long the mode offered stays on the key, 2-30 s (none = PICK_SECONDS). */
  pickSeconds?: number;
  /** (1.4.2) Thermostat on a key: "mode" = the room's mode big, as a Reading of it shows; none = the dial. */
  thermoShow?: string;
  /** (1.4.3) Reading / Thermostat of a heated room or head, on a key: one of the twenty heating looks (1..20); none = the key's own. */
  heatLook?: number;
  /** (1.3) Next mode / Next preset goes round only these (a comma list of the item's own values); none = all. */
  cycleOnly?: string;
  /** (1.2) "By hand", as ZIGMon's buttons have it: a press that leaves it on takes it over - rules and
   * schedules leave it alone - and one that leaves it off gives it back. */
  byHand?: boolean;
  /** (1.3) Timer (and a Control key's Timer press): on for this many minutes, 1-720. */
  minutes?: number;
  /** (1.3) Away / Home: the switches turned off too when going Away, each by its own capability. */
  awayOff?: string[];
  /** (1.3) SMS: what the key is - the latest SMS, a new one, or the SMS status. */
  smsMode?: string;
  /** (1.3) SMS, Write new: whom to (numbers, group:<name>, contact:<id>), at most 20. */
  smsTo?: string[];
  /** (1.3) SMS status: how long a held press hushes the alerts, 15-240 minutes. */
  muteMinutes?: number;
  /** (1.3) Text sizes, each role its own: a percentage 50-200 in steps of 5; none = 100 (or this action type's default). */
  textValue?: number;
  textName?: number;
  textRoom?: number;
  textDetail?: number;
  textMode?: number;
  textUnit?: number;
  textBadge?: number;
  /** (1.3) Element sizes, alike: the icon, the badges, the graph, the gauge / ring, the level bar. */
  sizeIcon?: number;
  sizeBadges?: number;
  sizeGraph?: number;
  sizeMeter?: number;
  sizeBar?: number;
  /** (1.3.2) TV Power: what a press does - toggle (the default), on or off. */
  tvPower?: string;
  /** (1.3.2) TV Key: the key, a Samsung KEY_* code. */
  tvKey?: string;
  /** (1.3.2) TV Key / TV Remote: a volume or arrow key held down is sent again and again (on unless switched off). */
  tvRepeat?: boolean;
  /** (1.3.2) TV App: the app's id on the TV, and its name as it was when picked (the key says it while the TV is off). */
  tvApp?: string;
  tvAppName?: string;
  /** (1.3.2) TV Remote on a key: its place on the d-pad, or the key beside it (volup, mute, home...). */
  tvPad?: string;
  /** (1.3.2) TV Remote on a dial: what a push does - mute (the default), OK, Home or Play. */
  tvPush?: string;
  /** (1.3.3) Light on a dial: what turning it changes - brightness (the default), ct (colour temperature) or hue. */
  lightDial?: string;
  /** (1.3.3) Light on a dial: what a push does - toggle (the default), cycle (what the dial turns), night, full. */
  lightPush?: string;
  /** (1.3.3) Light, a press that sets one: the brightness (1-100 %), the colour temperature (2000-6500 K), the colour (#RRGGBB). */
  lightBright?: number;
  lightKelvin?: number;
  lightColor?: string;
  /** (1.3.5) The icon (glyphs.ts GLYPHS), apart from the look; none = Automatic, the glyph the kind has always had. */
  glyph?: string;
  /** (1.3.5) A Scene key: what its middle shows - none = the scene's own (its icon, its name and state, as before),
   * "power" = the watts its sockets and lights draw together (ZIGMon's power_w). */
  sceneShow?: string;
  /** (1.3.6) An informational or TV key: "app" = a press opens its window in ZIGMon Notifier on this computer (pressed
   * again, it closes); none = what a press always did. */
  onPress?: string;
  /** (1.3.6) ZIGMon status, Room, SMS: which topic window a press opens (deckapp.ts APP_TOPICS); none = the key's own. */
  appTopic?: string;
  /** (1.3.6, ZIGMon 5.63) A switch's way to off on the key: the frame as a countdown, the time left - each on
   * unless false (none = every key's default); ZIGMon sends it only with "Show switch-off countdowns on keys". */
  countdownFrame?: boolean;
  countdownText?: boolean;
  /** (1.3.6) A Control key on a switch: a long press turns it on for this many minutes (1-720), ZIGMon's timer;
   * a long press while that runs calls it off. None = a long press is a press, as before. */
  longMinutes?: number;
  /** (1.3.6) How this key says watts (power-format.ts); none = every key's choice. */
  powerDecimals?: string;
  powerUnit?: string;
  powerKw?: string;
  /** (1.3.6) A Scene key's state: "run" - a run's tick or cross, the scene's on as a tick (as before); "control" -
   * on / off as a Control key draws it; "hidden" - nothing of it. None = "run", or "hidden" for a key whose
   * "Run / done" was switched off before. */
  sceneState?: string;
}

/** (1.3.6) A Scene key's state, as the inspector offers it. */
export const SCENE_STATES = ["run", "control", "hidden"] as const;

/** (1.3.5) What a Scene key may show in its middle besides its own picture. */
export const SCENE_SHOWS = ["power"] as const;

export { cleanSize, cleanTextSize, ELEM_KEYS, elemScaleOf, SIZE_KEYS, sizesOf, TEXT_KEYS, TEXT_MAX, TEXT_MIN, TEXT_STEP, textScaleOf, textSizesOf } from "./textsizes.js";

/** (1.3) The SMS key's modes, and the item each one is. */
export const SMS_MODES = ["last", "compose", "status"] as const;
/** (1.3) The Timer's ready choices of minutes (any whole number 1-720 may be typed). */
export const TIMER_MINUTES = [5, 10, 15, 30, 60, 120] as const;
export const TIMER_MOST = 720;
/** (1.3) The hush a held SMS status key sets. */
export const MUTE_MINUTES = [15, 30, 60, 120, 240] as const;
export const AWAY_MOST = 20;
export { DEBOUNCE_DEFAULT, DEBOUNCE_MAX, DEBOUNCE_MIN };
/** (1.3.4) The wait after a press taken during which another is ignored; null when switched off (the default). */
export function debounceOf(s: ActionSettings): number | null {
  return s.debounce === true ? s.debounceMs ?? DEBOUNCE_DEFAULT : null;
}
export const SMS_TO_MOST = 20;


/** (1.4.2) Pick, hold to set: the seconds the mode offered stays (default, bounds), and how long a hold sets it. */
export const PICK_SECONDS = 5;
export const PICK_SECONDS_MIN = 2;
export const PICK_SECONDS_MAX = 30;
export const PICK_HOLD_MS = 900;

/** The modes of a heated room, as the dashboard names them; a press may set one outright. */
export const ROOM_MODES = ["plan", "comfort", "eco", "night", "max", "off", "manual"] as const;
const PRESS = ["toggle", "on", "off", "run", "open", "close", "stop", "unlock", "lock", "refresh", "press", "cycle", "mode", "preset", "boost", "openclose", "details",
  // (1.4.2) Thermostat: a press offers the next mode over the key, a hold sets it
  "pick",
  ...ROOM_MODES.map((m) => "set:" + m),
  // (1.3) a Control key on a switch: on for `minutes`, a press again cancels it
  "timer",
  // (1.3.3) a Light key: brighter, dimmer, warmer, cooler, full, night, white, or one brightness / colour temperature / colour
  ...LIGHT_PRESSES];
export const THEME_IDS = ["classic", "minimal", "bigvalue", "fill", "neon", "ring", "split", "glass", "label", "dot", "light", "contrast",
  "huge", "pill", "orb", "tile", "gauge", "bars", "wave", "aurora", "outline", "mono",
  "diagonal", "hex", "stripe", "switch", "lcd", "dial", "ticket", "bubble", "frame", "shadow", "line", "tube", "stamp", "pastel", "carbon", "grid", "tab", "rise", "spot", "button",
  // (1.3) the name-first looks
  "namebar", "caption", "led", "tworows", "plate", "ticker", "card", "halves", "stacked", "corner", "lined", "terminal", "marquee", "widget", "sign", "note", "pass", "glow"] as const;
export const ACCENT_IDS = ["blue", "green", "amber", "red", "purple", "orange", "teal", "pink", "yellow", "silver",
  "indigo", "sky", "cyan", "mint", "lime", "gold", "peach", "coral", "rose", "magenta", "lavender", "brown", "slate", "white"] as const;

/** (1.3) A colour setting: one of ACCENT_IDS, or exactly "#RRGGBB" (uppercased); anything else is dropped. */
export function cleanColourSetting(v: unknown): string | undefined {
  if (typeof v !== "string") return undefined;
  if ((ACCENT_IDS as readonly string[]).includes(v)) return v;
  return cleanHex(v) ?? undefined;
}
export const NAME_FITS = ["cut", "fit", "wrap"] as const;
export const SPANS = [3600, 6 * 3600, 24 * 3600, 7 * 86400] as const;
export const LABEL_MOST = 40;
const SHOW = ["showIcon", "showName", "showState", "showDetail", "showMode", "showGraph", "showBattery", "showScale", "showTarget", "hold", "byHand",
  "countdownFrame", "countdownText"] as const;

/** (1.3) The values Next mode / Next preset goes round: at most 16 distinct words of the item's own values. */
export function cleanCycleOnly(v: unknown): string {
  if (typeof v !== "string" || v.length > 400) return "";
  const out: string[] = [];
  for (const t of v.split(",")) {
    const w = t.trim();
    if (/^[A-Za-z0-9_+-]{1,24}$/.test(w) && !out.includes(w) && out.length < 16) out.push(w);
  }
  return out.join(",");
}

/** A label as the user typed it: no control or direction characters, spaces folded, at most LABEL_MOST characters. */
export function cleanLabel(v: unknown): string {
  if (typeof v !== "string") return "";
  const t = v.replace(/[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁦-⁩﻿￾￿]/g, " ").replace(/\s+/g, " ").trim();
  return [...t].slice(0, LABEL_MOST).join("").trim();
}

function finiteOrNull(v: unknown): number | null {
  if (v === "" || v === null || v === undefined) return null;
  const n = typeof v === "number" ? v : Number(v);
  return Number.isFinite(n) ? n : null;
}

export function normalizeAction(raw: unknown): ActionSettings {
  const o = raw && typeof raw === "object" && !Array.isArray(raw) ? (raw as Record<string, unknown>) : {};
  const s: ActionSettings = {};
  if (typeof o.item === "string" && o.item.length > 0 && o.item.length <= 160) s.item = o.item;
  if (typeof o.press === "string" && PRESS.includes(o.press)) s.press = o.press;
  const step = finiteOrNull(o.step);
  if (step !== null && step > 0 && step <= 1000) s.step = step;
  const ps = finiteOrNull(o.pickSeconds);
  if (ps !== null && Number.isInteger(ps) && ps >= PICK_SECONDS_MIN && ps <= PICK_SECONDS_MAX) s.pickSeconds = ps;
  if (o.thermoShow === "mode") s.thermoShow = "mode";
  { const k = heatLookOf(o.heatLook); if (k) s.heatLook = k; }
  const only = cleanCycleOnly(o.cycleOnly);
  if (only) s.cycleOnly = only;
  const label = cleanLabel(o.label);
  if (label) s.label = label;
  for (const k of ["warnBelow", "warnAbove", "critBelow", "critAbove"] as const) {
    const n = finiteOrNull(o[k]);
    if (n !== null) s[k] = n;
  }
  const d = finiteOrNull(o.decimals);
  if (d !== null && d >= -1 && d <= 3) s.decimals = Math.round(d);
  if (typeof o.showRoom === "boolean") s.showRoom = o.showRoom;
  if (typeof o.theme === "string" && (THEME_IDS as readonly string[]).includes(o.theme) && o.theme !== "classic") s.theme = o.theme;
  const accent = cleanColourSetting(o.accent);
  if (accent) s.accent = accent;
  const accentOff = cleanColourSetting(o.accentOff);
  if (accentOff) s.accentOff = accentOff;
  const accentBusy = cleanColourSetting(o.accentBusy);
  if (accentBusy) s.accentBusy = accentBusy;
  // (1.3.4) Ignore repeated presses: off unless switched on; its wait only as a whole number of ms in range
  if (o.debounce === true) s.debounce = true;
  const dms = finiteOrNull(o.debounceMs);
  if (dms !== null && Number.isInteger(dms) && dms >= DEBOUNCE_MIN && dms <= DEBOUNCE_MAX) s.debounceMs = dms;
  if (typeof o.nameFit === "string" && (NAME_FITS as readonly string[]).includes(o.nameFit)) s.nameFit = o.nameFit;
  for (const k of SHOW) if (typeof o[k] === "boolean") s[k] = o[k] as boolean;
  const span = finiteOrNull(o.span);
  if (span !== null && (SPANS as readonly number[]).includes(span)) s.span = span;
  // (1.3) the new actions' own choices
  const min = finiteOrNull(o.minutes);
  if (min !== null && Number.isInteger(min) && min >= 1 && min <= TIMER_MOST) s.minutes = min;
  const lm = finiteOrNull(o.longMinutes);
  if (lm !== null && Number.isInteger(lm) && lm >= 1 && lm <= TIMER_MOST) s.longMinutes = lm;
  if (Array.isArray(o.awayOff)) {
    const ids = [...new Set(o.awayOff.filter((x): x is string => typeof x === "string" && x.length > 0 && x.length <= 160 && !/[\u0000-\u001f\u007f]/.test(x)))];
    if (ids.length) s.awayOff = ids.slice(0, AWAY_MOST);
  }
  if (typeof o.smsMode === "string" && (SMS_MODES as readonly string[]).includes(o.smsMode)) s.smsMode = o.smsMode;
  if (Array.isArray(o.smsTo)) {
    const to = [...new Set(o.smsTo.map(cleanRecipient).filter((x): x is string => x !== null))];
    if (to.length) s.smsTo = to.slice(0, SMS_TO_MOST);
  }
  const mute = finiteOrNull(o.muteMinutes);
  if (mute !== null && (MUTE_MINUTES as readonly number[]).includes(mute)) s.muteMinutes = mute;
  // (1.3.2) the TV actions' own choices, each from its own list or shape
  if (typeof o.tvPower === "string" && (TV_POWERS as readonly string[]).includes(o.tvPower)) s.tvPower = o.tvPower;
  if (isKeyCode(o.tvKey)) s.tvKey = o.tvKey;
  if (typeof o.tvRepeat === "boolean") s.tvRepeat = o.tvRepeat;
  if (isAppId(o.tvApp)) {
    s.tvApp = o.tvApp;
    const an = cleanLabel(o.tvAppName);
    if (an) s.tvAppName = an;
  }
  if (typeof o.tvPad === "string" && (PAD_PLACES as readonly string[]).includes(o.tvPad)) s.tvPad = o.tvPad;
  if (typeof o.tvPush === "string" && (DIAL_PUSH as readonly string[]).includes(o.tvPush)) s.tvPush = o.tvPush;
  // (1.3.3) the Light's dial and its presses that set a value
  if (typeof o.lightDial === "string" && (LIGHT_DIALS as readonly string[]).includes(o.lightDial)) s.lightDial = o.lightDial;
  if (typeof o.lightPush === "string" && (LIGHT_PUSHES as readonly string[]).includes(o.lightPush)) s.lightPush = o.lightPush;
  const lb = finiteOrNull(o.lightBright);
  if (lb !== null && lb >= 1 && lb <= 100) s.lightBright = Math.round(lb);
  const lk = finiteOrNull(o.lightKelvin);
  if (lk !== null && lk >= KELVIN_MIN && lk <= KELVIN_MAX) s.lightKelvin = Math.round(lk);
  const lc = cleanHex(o.lightColor);
  if (lc) s.lightColor = lc;
  // (1.3.5) the icon, and what a scene shows: only known values; none (an older key) = Automatic, the scene's own
  const glyph = cleanGlyph(o.glyph);
  if (glyph) s.glyph = glyph;
  if (typeof o.sceneShow === "string" && (SCENE_SHOWS as readonly string[]).includes(o.sceneShow)) s.sceneShow = o.sceneShow;
  // (1.3.6) a press opens the key's window in the desktop app: only "app" is kept, only a known topic
  if (o.onPress === "app") s.onPress = "app";
  if (isAppTopic(o.appTopic)) s.appTopic = o.appTopic;
  if (typeof o.sceneState === "string" && (SCENE_STATES as readonly string[]).includes(o.sceneState)) s.sceneState = o.sceneState;
  // (1.3.6) the watts: only known values; none = every key's choice
  if ((POWER_DECIMALS as readonly unknown[]).includes(o.powerDecimals)) s.powerDecimals = o.powerDecimals as string;
  if ((POWER_UNITS as readonly unknown[]).includes(o.powerUnit)) s.powerUnit = o.powerUnit as string;
  if ((POWER_KWS as readonly unknown[]).includes(o.powerKw)) s.powerKw = o.powerKw as string;
  // (1.3) the sizes of the texts and the elements: 50-200 in steps of 5; 100, the default, is not kept
  Object.assign(s, sizesOf(o));
  return s;
}

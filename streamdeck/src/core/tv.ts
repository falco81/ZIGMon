/**
 * (1.3.2) The TVs of ZIGMon (1.3.3: a Samsung, an Apple TV or an LG): the four TV actions, the remote's keys as a person picks them
 * (their codes, friendly names and icons), the TV block of a catalogue item parsed strictly, and
 * what each key or pad place sends. Shared by the plugin and the property inspector (no Node, no
 * SDK here). ZIGMon talks to the TV; the plugin only ever names a key, an app or a power.
 */

export const TV_KINDS = ["tvpower", "tvkey", "tvapp", "tvremote"] as const;
export type TvKind = (typeof TV_KINDS)[number];

export function isTvKind(k: string): k is TvKind {
  return (TV_KINDS as readonly string[]).includes(k);
}

/** What hello's features must say for the TV actions: a ZIGMon with TVs (and the extended catalogue they come in). */
export const TV_NEEDS = ["extended", "tv"] as const;

/** How each is called, and its line in the action list. */
export const TV_TITLES: Readonly<Record<TvKind, { name: string; line: string; icon: string }>> = {
  tvpower: { name: "TV Power", line: "on / off", icon: "power" },
  tvkey: { name: "TV Key", line: "a remote key", icon: "remote" },
  tvapp: { name: "TV App", line: "start an app", icon: "apps" },
  tvremote: { name: "TV Remote", line: "volume · pad", icon: "remote" },
};

export interface TvKey {
  code: string;
  /** What the inspector's list says. */
  name: string;
  /** What the key says big (short: "Vol +", "OK", "5"). */
  short: string;
  icon: string;
  group: "power" | "pad" | "sound" | "channel" | "nav" | "media" | "colour" | "number" | "input" | "picture";
  /** Held down, it is sent again and again (the volume, the channel, the arrows). */
  repeat?: boolean;
}

/** The keys of a Samsung remote that the inspector offers, in its order. Any other KEY_* is still sent as it is. */
export const TV_KEYS: readonly TvKey[] = [
  { code: "KEY_POWER", name: "Power", short: "Power", icon: "power", group: "power" },
  { code: "KEY_VOLUP", name: "Volume up", short: "Vol +", icon: "volUp", group: "sound", repeat: true },
  { code: "KEY_VOLDOWN", name: "Volume down", short: "Vol −", icon: "volDown", group: "sound", repeat: true },
  { code: "KEY_MUTE", name: "Mute", short: "Mute", icon: "mute", group: "sound" },
  { code: "KEY_UP", name: "Up", short: "Up", icon: "up", group: "pad", repeat: true },
  { code: "KEY_DOWN", name: "Down", short: "Down", icon: "down", group: "pad", repeat: true },
  { code: "KEY_LEFT", name: "Left", short: "Left", icon: "left", group: "pad", repeat: true },
  { code: "KEY_RIGHT", name: "Right", short: "Right", icon: "right", group: "pad", repeat: true },
  { code: "KEY_ENTER", name: "OK / Enter", short: "OK", icon: "okKey", group: "pad" },
  { code: "KEY_RETURN", name: "Back", short: "Back", icon: "back", group: "nav" },
  { code: "KEY_HOME", name: "Home", short: "Home", icon: "home", group: "nav" },
  { code: "KEY_SOURCE", name: "Source / input", short: "Source", icon: "source", group: "nav" },
  { code: "KEY_MENU", name: "Menu", short: "Menu", icon: "menu", group: "nav" },
  { code: "KEY_EXIT", name: "Exit", short: "Exit", icon: "close", group: "nav" },
  { code: "KEY_INFO", name: "Info", short: "Info", icon: "info", group: "nav" },
  { code: "KEY_TOOLS", name: "Tools", short: "Tools", icon: "gear", group: "nav" },
  { code: "KEY_CHUP", name: "Channel up", short: "CH +", icon: "chUp", group: "channel", repeat: true },
  { code: "KEY_CHDOWN", name: "Channel down", short: "CH −", icon: "chDown", group: "channel", repeat: true },
  { code: "KEY_PRECH", name: "Previous channel", short: "Pre-CH", icon: "back", group: "channel" },
  { code: "KEY_CH_LIST", name: "Channel list", short: "List", icon: "menu", group: "channel" },
  { code: "KEY_GUIDE", name: "Guide", short: "Guide", icon: "calendar", group: "channel" },
  { code: "KEY_PLAY", name: "Play", short: "Play", icon: "play", group: "media" },
  { code: "KEY_PAUSE", name: "Pause", short: "Pause", icon: "pause", group: "media" },
  { code: "KEY_STOP", name: "Stop", short: "Stop", icon: "stopMedia", group: "media" },
  { code: "KEY_REWIND", name: "Rewind", short: "Rew", icon: "rewind", group: "media", repeat: true },
  { code: "KEY_FF", name: "Fast forward", short: "FF", icon: "forward", group: "media", repeat: true },
  { code: "KEY_REC", name: "Record", short: "Rec", icon: "rec", group: "media" },
  { code: "KEY_SUB_TITLE", name: "Subtitles", short: "Subs", icon: "message", group: "media" },
  { code: "KEY_RED", name: "Red", short: "Red", icon: "dotKey", group: "colour" },
  { code: "KEY_GREEN", name: "Green", short: "Green", icon: "dotKey", group: "colour" },
  { code: "KEY_YELLOW", name: "Yellow", short: "Yellow", icon: "dotKey", group: "colour" },
  { code: "KEY_CYAN", name: "Blue", short: "Blue", icon: "dotKey", group: "colour" },
  { code: "KEY_HDMI", name: "HDMI (next)", short: "HDMI", icon: "source", group: "input" },
  { code: "KEY_HDMI1", name: "HDMI 1", short: "HDMI 1", icon: "source", group: "input" },
  { code: "KEY_HDMI2", name: "HDMI 2", short: "HDMI 2", icon: "source", group: "input" },
  { code: "KEY_HDMI3", name: "HDMI 3", short: "HDMI 3", icon: "source", group: "input" },
  { code: "KEY_HDMI4", name: "HDMI 4", short: "HDMI 4", icon: "source", group: "input" },
  { code: "KEY_TV", name: "Live TV", short: "TV", icon: "tv", group: "input" },
  { code: "KEY_PICTURE_SIZE", name: "Picture size", short: "Size", icon: "grid", group: "picture" },
  { code: "KEY_SLEEP", name: "Sleep timer", short: "Sleep", icon: "moon", group: "picture" },
  // (1.3.3) an Apple TV's own, and an LG's: ZIGMon names them in the same KEY_ way
  { code: "KEY_PLAYPAUSE", name: "Play / Pause", short: "Play/Pause", icon: "play", group: "media" },
  { code: "KEY_SKIP_BACK", name: "Skip back 10 s", short: "−10 s", icon: "rewind", group: "media" },
  { code: "KEY_SKIP_FWD", name: "Skip forward 10 s", short: "+10 s", icon: "forward", group: "media" },
  { code: "KEY_PREV", name: "Previous", short: "Prev", icon: "rewind", group: "media" },
  { code: "KEY_NEXT", name: "Next", short: "Next", icon: "forward", group: "media" },
  { code: "KEY_APP_SWITCHER", name: "App switcher", short: "Apps", icon: "grid", group: "nav" },
  { code: "KEY_SCREENSAVER", name: "Screensaver", short: "Saver", icon: "moon", group: "nav" },
  { code: "KEY_PAGEUP", name: "Page up", short: "Page ↑", icon: "up", group: "nav" },
  { code: "KEY_PAGEDOWN", name: "Page down", short: "Page ↓", icon: "down", group: "nav" },
  { code: "KEY_RECENT", name: "Recent apps", short: "Recent", icon: "apps", group: "nav" },
  { code: "KEY_AD", name: "Audio description", short: "AD", icon: "message", group: "media" },
  ...[1, 2, 3, 4, 5, 6, 7, 8, 9, 0].map((i): TvKey => ({ code: "KEY_" + i, name: "Number " + i, short: String(i), icon: "remote", group: "number" })),
];

export const TV_GROUP_WORDS: Readonly<Record<TvKey["group"], string>> = {
  power: "Power", pad: "Arrows & OK", sound: "Sound", channel: "Channels", nav: "Navigation", media: "Playback",
  colour: "Colour keys", number: "Numbers", input: "Inputs", picture: "Picture",
};

/** The colour keys' own colours (the palette's, so they pass the colour checks). */
export const KEY_COLOUR: Readonly<Record<string, string>> = { KEY_RED: "#F85149", KEY_GREEN: "#3FB950", KEY_YELLOW: "#D29922", KEY_CYAN: "#58A6FF" };

const KEY_RE = /^KEY_[A-Z0-9_]{1,30}$/;
const APP_RE = /^[A-Za-z0-9._-]{1,64}$/;

export function isKeyCode(v: unknown): v is string {
  return typeof v === "string" && KEY_RE.test(v);
}
export function isAppId(v: unknown): v is string {
  return typeof v === "string" && APP_RE.test(v);
}

/** A key by its code: from the list, else a plain one named by its code. */
export function tvKeyOf(code: string | undefined): TvKey {
  const k = TV_KEYS.find((x) => x.code === code);
  if (k) return k;
  const c = isKeyCode(code) ? code : "KEY_ENTER";
  const word = c.slice(4).replace(/_/g, " ").toLowerCase();
  return { code: c, name: word.charAt(0).toUpperCase() + word.slice(1), short: word.slice(0, 8), icon: "remote", group: "nav" };
}

/** (1.3.3) The TV brands ZIGMon has, and what a brand calls a key its own way (an Apple TV's OK is Select). */
export const TV_BRANDS = ["samsung", "apple", "lg"] as const;
export type TvBrand = (typeof TV_BRANDS)[number];
const BRAND_NAMES: Readonly<Record<TvBrand, Readonly<Record<string, [string, string]>>>> = {
  samsung: {},
  apple: {
    KEY_ENTER: ["Select", "Select"], KEY_MENU: ["Menu (Back)", "Menu"], KEY_RETURN: ["Back (Menu)", "Back"], KEY_HOME: ["Home (TV)", "Home"],
    KEY_POWER: ["Power (wake / sleep)", "Power"], KEY_TV: ["TV app (Home)", "TV"],
    KEY_REWIND: ["Rewind (back 10 s)", "Rew"], KEY_FF: ["Fast forward (on 10 s)", "FF"],
  },
  lg: { KEY_SOURCE: ["Inputs", "Inputs"], KEY_MENU: ["Settings menu", "Menu"], KEY_PICTURE_SIZE: ["Aspect ratio", "Aspect"] },
};

/** A key as a brand's TV calls it. */
export function brandKey(k: TvKey, brand: TvBrand | undefined): TvKey {
  const w = brand ? BRAND_NAMES[brand][k.code] : undefined;
  return w ? { ...k, name: w[0], short: w[1] } : k;
}

/** (1.3.3) The keys a TV has (ZIGMon says which), in the list's order; an older ZIGMon says none: a Samsung's. */
export function keysFor(tv: TvInfo | undefined): TvKey[] {
  const brand = tv?.brand ?? "samsung";
  const has = tv?.keys;
  const base = has === undefined ? TV_KEYS.slice(0, TV_KEYS.findIndex((k) => k.code === "KEY_PLAYPAUSE")).concat(TV_KEYS.filter((k) => /^KEY_\d$/.test(k.code)))
    : TV_KEYS.filter((k) => has.includes(k.code));
  return base.map((k) => brandKey(k, brand));
}

/** A key by its code, as this TV calls it. */
export function tvKeyFor(code: string | undefined, tv: TvInfo | undefined): TvKey {
  return brandKey(tvKeyOf(code), tv?.brand);
}

/** The keys matching what was typed in the inspector's search: by name, short word, code or group - of this TV's keys. */
export function searchKeys(q: string, tv?: TvInfo): TvKey[] {
  const t = q.trim().toLowerCase();
  const keys = tv ? keysFor(tv) : [...TV_KEYS];
  if (!t) return keys;
  return keys.filter((k) => [k.name, k.short, k.code, TV_GROUP_WORDS[k.group]].some((s) => s.toLowerCase().includes(t)));
}

/** (1.3.2) TV Remote on keys: the place of a d-pad (or a remote's key beside it) each key is. */
export const PAD_PLACES = ["up", "left", "ok", "right", "down", "back", "home", "volup", "voldown", "mute", "chup", "chdown", "power", "source"] as const;
export type PadPlace = (typeof PAD_PLACES)[number];
export const PAD_KEY: Readonly<Record<PadPlace, string>> = {
  up: "KEY_UP", down: "KEY_DOWN", left: "KEY_LEFT", right: "KEY_RIGHT", ok: "KEY_ENTER", back: "KEY_RETURN", home: "KEY_HOME",
  volup: "KEY_VOLUP", voldown: "KEY_VOLDOWN", mute: "KEY_MUTE", chup: "KEY_CHUP", chdown: "KEY_CHDOWN", power: "KEY_POWER", source: "KEY_SOURCE",
};
/** The places that are the pad itself (drawn as its ring, the place lit). */
export const PAD_RING: ReadonlySet<string> = new Set(["up", "down", "left", "right", "ok"]);

/** What a TV Remote dial's push does (1.3.3: play / pause too - an Apple TV's, which has no mute). */
export const DIAL_PUSH = ["mute", "ok", "home", "play", "playpause"] as const;
export const DIAL_PUSH_KEY: Readonly<Record<(typeof DIAL_PUSH)[number], string>> = {
  mute: "KEY_MUTE", ok: "KEY_ENTER", home: "KEY_HOME", play: "KEY_PLAY", playpause: "KEY_PLAYPAUSE",
};

/** (1.3.3) The places a TV has: those whose key it has (the power always). */
export function padPlacesFor(tv: TvInfo | undefined): PadPlace[] {
  const has = new Set(keysFor(tv).map((k) => k.code));
  return PAD_PLACES.filter((p) => p === "power" || has.has(PAD_KEY[p]));
}

/** (1.3.3) The pushes a TV's dial may have: those whose key it has. */
export function dialPushesFor(tv: TvInfo | undefined): (typeof DIAL_PUSH)[number][] {
  const has = new Set(keysFor(tv).map((k) => k.code));
  return DIAL_PUSH.filter((p) => has.has(DIAL_PUSH_KEY[p]) || (p === "playpause" && has.has("KEY_PLAY")));
}

/** (1.3.3) The key a dial's push sends: the one chosen, or - a TV without it (an Apple TV has no mute) - play / pause, else OK. */
export function dialPushKey(push: string | undefined, tv: TvInfo | undefined): string {
  const want = DIAL_PUSH_KEY[(push ?? "mute") as (typeof DIAL_PUSH)[number]] ?? "KEY_MUTE";
  if (!tv?.keys) return want;
  if (tv.keys.includes(want) || (want === "KEY_PLAYPAUSE" && tv.brand !== "apple")) return want;
  return tv.keys.includes("KEY_PLAYPAUSE") ? "KEY_PLAYPAUSE" : "KEY_ENTER";
}
export const TV_POWERS = ["toggle", "on", "off"] as const;

export interface TvApp {
  id: string;
  name: string;
  fav: boolean;
}
export interface TvInfo {
  apps: TvApp[];
  /** (1.3.3) Which kind of TV; an older ZIGMon says none: a Samsung. */
  brand?: TvBrand;
  /** (1.3.3) The key codes it has; an older ZIGMon says none (a Samsung's, every one). */
  keys?: string[];
}

function clean(v: unknown, max: number): string {
  if (typeof v !== "string") return "";
  let s = v.replace(/[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁠-⁩﻿￹-￻]/g, " ").replace(/\s+/g, " ").trim();
  if ([...s].length > max) s = [...s].slice(0, Math.max(0, max - 1)).join("").trimEnd() + "…";
  return s;
}

/**
 * An item's `tv` block, strictly: at most 200 apps, each an id as ZIGMon makes them (letters,
 * digits, . _ -, 64 at most) with a name (cleaned, 40 at most) and whether it is a favourite;
 * repeats and anything else left out. None (an older ZIGMon, or not a TV): undefined.
 */
export function parseTv(v: unknown): TvInfo | undefined {
  if (v === null || typeof v !== "object" || Array.isArray(v)) return undefined;
  const raw = (v as Record<string, unknown>).apps;
  const apps: TvApp[] = [];
  const seen = new Set<string>();
  if (Array.isArray(raw)) {
    for (const a of raw.slice(0, 400)) {
      if (apps.length >= 200) break;
      if (a === null || typeof a !== "object" || Array.isArray(a)) continue;
      const o = a as Record<string, unknown>;
      if (!isAppId(o.id) || seen.has(o.id)) continue;
      seen.add(o.id);
      apps.push({ id: o.id, name: clean(o.name, 40) || o.id, fav: o.fav === true });
    }
  }
  const out: TvInfo = { apps };
  const o = v as Record<string, unknown>;
  if (typeof o.brand === "string" && (TV_BRANDS as readonly string[]).includes(o.brand)) out.brand = o.brand as TvBrand;
  if (Array.isArray(o.keys)) {
    const keys: string[] = [];
    for (const k of o.keys.slice(0, 200)) if (isKeyCode(k) && !keys.includes(k)) keys.push(k);
    out.keys = keys;
  }
  return out;
}

/** "On", "Standby", "Off" - the TV's power as the keys say it (an Apple TV is "Asleep", or "Away" when not reachable). */
export function powerWord(p: unknown, brand?: unknown): string {
  if (brand === "apple") return p === "on" ? "On" : p === "standby" ? "Asleep" : p === "off" ? "Away" : "—";
  return p === "on" ? "On" : p === "standby" ? "Standby" : p === "off" ? "Off" : "—";
}

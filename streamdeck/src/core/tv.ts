/**
 * (1.3.2) The Samsung TVs of ZIGMon: the four TV actions, the remote's keys as a person picks them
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

/** The keys matching what was typed in the inspector's search: by name, short word, code or group. */
export function searchKeys(q: string): TvKey[] {
  const t = q.trim().toLowerCase();
  if (!t) return [...TV_KEYS];
  return TV_KEYS.filter((k) => [k.name, k.short, k.code, TV_GROUP_WORDS[k.group]].some((s) => s.toLowerCase().includes(t)));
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

/** What a TV Remote dial's push does. */
export const DIAL_PUSH = ["mute", "ok", "home", "play"] as const;
export const DIAL_PUSH_KEY: Readonly<Record<(typeof DIAL_PUSH)[number], string>> = { mute: "KEY_MUTE", ok: "KEY_ENTER", home: "KEY_HOME", play: "KEY_PLAY" };
export const TV_POWERS = ["toggle", "on", "off"] as const;

export interface TvApp {
  id: string;
  name: string;
  fav: boolean;
}
export interface TvInfo {
  apps: TvApp[];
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
  return { apps };
}

/** "On", "Standby", "Off" - the TV's power as the keys say it. */
export function powerWord(p: unknown): string {
  return p === "on" ? "On" : p === "standby" ? "Standby" : p === "off" ? "Off" : "—";
}

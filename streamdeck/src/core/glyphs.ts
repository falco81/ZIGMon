/**
 * (1.3.5) A key's icon, apart from its look: the look (themes.ts) says how a key is drawn, the
 * icon which glyph it is drawn with. "Automatic" - no setting, as every key had before - is the
 * glyph its kind has always had (a scene's clapperboard, a light's bulb, a lock's padlock...);
 * any other is one of GLYPHS, and every look, Classic and the dial's strip draw that one.
 *
 * One resolver decides it: resolveGlyph(choice, auto, lit). Where a glyph has a lit variant
 * (a bulb glowing, a window open, a lock open) the lit key draws that; any other is the same lit
 * or not and only its colours tell the state. While a key is being drawn, withGlyph() holds the
 * key's choice and keyGlyph() asks the resolver - the renderers that pick a glyph by state
 * (a thermostat's flame, a dimmer's bulb) ask it there.
 */
import { ICONS } from "./icons.js";

export type GlyphGroup = "lights" | "power" | "scenes" | "security" | "climate" | "media" | "other";

export const GLYPH_GROUPS: readonly { id: GlyphGroup; name: string }[] = [
  { id: "lights", name: "Lights" },
  { id: "power", name: "Power" },
  { id: "scenes", name: "Scenes & rooms" },
  { id: "security", name: "Security" },
  { id: "climate", name: "Climate" },
  { id: "media", name: "Media" },
  { id: "other", name: "Other" },
];

export interface GlyphDef {
  /** The icon's name in icons.ts, and what the setting keeps. */
  id: string;
  name: string;
  group: GlyphGroup;
  /** Other words it is found by. */
  words?: string;
  /** The glyph a lit key draws instead (a bulb glowing). */
  lit?: string;
}

/** Every icon a key may be given, in the picker's order. */
export const GLYPHS: readonly GlyphDef[] = [
  // Lights
  { id: "bulb", name: "Bulb", group: "lights", words: "light lamp", lit: "bulbOn" },
  { id: "tableLamp", name: "Table lamp", group: "lights", words: "lamp light floor desk", lit: "tableLampOn" },
  { id: "ceiling", name: "Ceiling light", group: "lights", words: "pendant chandelier", lit: "ceilingOn" },
  { id: "ledstrip", name: "LED strip", group: "lights", words: "led tape ambient" },
  { id: "dimmer", name: "Dimmer", group: "lights", words: "brightness" },
  { id: "sun", name: "Sun", group: "lights", words: "day bright lux" },
  { id: "sparkle", name: "Sparkle", group: "lights", words: "mood magic" },
  // Power
  { id: "plug", name: "Plug", group: "power", words: "socket outlet" },
  { id: "socket", name: "Socket", group: "power", words: "outlet wall" },
  { id: "powerstrip", name: "Socket strip", group: "power", words: "extension power bar multi" },
  { id: "switch", name: "Switch", group: "power", words: "toggle relay" },
  { id: "power", name: "Power button", group: "power", words: "on off" },
  { id: "bolt", name: "Bolt", group: "power", words: "energy electricity watts" },
  { id: "battery", name: "Battery", group: "power", words: "charge" },
  // Scenes & rooms
  { id: "scene", name: "Scene", group: "scenes", words: "clapperboard movie" },
  { id: "home", name: "Home", group: "scenes", words: "house" },
  { id: "sofa", name: "Living room", group: "scenes", words: "sofa couch lounge" },
  { id: "moon", name: "Night", group: "scenes", words: "moon sleep bedroom" },
  { id: "star", name: "Star", group: "scenes", words: "favourite favorite" },
  { id: "layers", name: "Group", group: "scenes", words: "layers stack" },
  { id: "sequence", name: "Sequence", group: "scenes", words: "steps arrows" },
  { id: "rule", name: "Rule", group: "scenes", words: "automation" },
  { id: "clock", name: "Clock", group: "scenes", words: "schedule time" },
  { id: "calendar", name: "Calendar", group: "scenes", words: "date" },
  { id: "suitcase", name: "Away", group: "scenes", words: "suitcase travel holiday" },
  { id: "person", name: "Person", group: "scenes", words: "presence user" },
  { id: "people", name: "People", group: "scenes", words: "family guests" },
  // Security
  { id: "lock", name: "Lock", group: "security", words: "padlock locked", lit: "unlock" },
  { id: "key", name: "Key", group: "security" },
  { id: "door", name: "Door", group: "security", words: "entrance" },
  { id: "window", name: "Window", group: "security", lit: "windowOpen" },
  { id: "garage", name: "Garage", group: "security", words: "gate" },
  { id: "blinds", name: "Blinds", group: "security", words: "cover shutter curtain" },
  { id: "alarm", name: "Alarm", group: "security", words: "siren" },
  { id: "shield", name: "Shield", group: "security", words: "secure protect" },
  { id: "motion", name: "Motion", group: "security", words: "movement pir" },
  { id: "bell", name: "Bell", group: "security", words: "doorbell notify" },
  // Climate
  { id: "thermostat", name: "Thermostat", group: "climate", words: "heating radiator" },
  { id: "thermo", name: "Thermometer", group: "climate", words: "temperature heating" },
  { id: "flame", name: "Flame", group: "climate", words: "heating fire boiler" },
  { id: "snow", name: "Snowflake", group: "climate", words: "cooling cold air conditioner" },
  { id: "fan", name: "Fan", group: "climate", words: "ventilation" },
  { id: "drop", name: "Drop", group: "climate", words: "water humidity leak" },
  { id: "wind", name: "Wind", group: "climate", words: "air" },
  { id: "leaf", name: "Leaf", group: "climate", words: "eco air quality garden" },
  // Media
  { id: "tv", name: "TV", group: "media", words: "television screen" },
  { id: "remote", name: "Remote", group: "media", words: "controller" },
  { id: "apps", name: "Apps", group: "media" },
  { id: "play", name: "Play", group: "media", words: "start" },
  { id: "volUp", name: "Volume", group: "media", words: "sound speaker audio" },
  { id: "mute", name: "Mute", group: "media", words: "silent sound" },
  // Other
  { id: "message", name: "Message", group: "other", words: "sms text" },
  { id: "send", name: "Send", group: "other" },
  { id: "inbox", name: "Inbox", group: "other" },
  { id: "gear", name: "Gear", group: "other", words: "settings system" },
  { id: "sensor", name: "Sensor", group: "other", words: "signal" },
  { id: "gauge", name: "Gauge", group: "other", words: "meter reading" },
  { id: "pulse", name: "Pulse", group: "other", words: "activity" },
  { id: "heart", name: "Heart", group: "other", words: "health" },
  { id: "mesh", name: "Zigbee", group: "other", words: "mesh network" },
  { id: "router", name: "Router", group: "other", words: "gateway network" },
  { id: "globe", name: "Globe", group: "other", words: "internet web" },
  { id: "stopwatch", name: "Timer", group: "other", words: "stopwatch" },
  { id: "sigma", name: "Sum", group: "other", words: "computed total" },
  { id: "terminal", name: "Terminal", group: "other", words: "script" },
  { id: "info", name: "Info", group: "other" },
  { id: "alert", name: "Warning", group: "other", words: "alert" },
  { id: "zigmon", name: "ZIGMon", group: "other" },
];

const BY_ID: ReadonlyMap<string, GlyphDef> = new Map(GLYPHS.map((g) => [g.id, g]));

/** A glyph's definition, or none (an icon not offered, or "Automatic"). */
export function glyphDef(id: unknown): GlyphDef | undefined {
  return typeof id === "string" ? BY_ID.get(id) : undefined;
}

/** The setting as kept: one of GLYPHS by id; anything else (none, "auto", a stray name) is Automatic. */
export function cleanGlyph(v: unknown): string | undefined {
  return glyphDef(v)?.id;
}

/**
 * THE resolver: the glyph a key draws. No choice (Automatic): `auto`, exactly what the key drew
 * before 1.3.5. A choice: that glyph - its lit variant while the key is lit, if it has one.
 */
export function resolveGlyph(choice: unknown, auto: string, lit = false): string {
  const g = glyphDef(choice);
  if (!g) return auto;
  return lit && g.lit ? g.lit : g.id;
}

/** The glyphs whose name, id, group or other words hold every word of the query (case and accents aside). */
export function searchGlyphs(query: string): GlyphDef[] {
  const fold = (s: string) => s.normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase();
  const words = fold(query).split(/\s+/).filter(Boolean);
  if (!words.length) return [...GLYPHS];
  return GLYPHS.filter((g) => {
    const hay = fold([g.id, g.name, g.words ?? "", GLYPH_GROUPS.find((x) => x.id === g.group)?.name ?? ""].join(" "));
    return words.every((w) => hay.includes(w));
  });
}

// ------------------------------------------------------------------ the key being drawn

let current: string | undefined;

/** Draws with this key's icon choice known to keyGlyph(); nested calls keep the outer one's. */
export function withGlyph<R>(choice: unknown, draw: () => R): R {
  const was = current;
  current = cleanGlyph(choice);
  try {
    return draw();
  } finally {
    current = was;
  }
}

/** The glyph for the key being drawn, given the one its kind draws (`auto`) and whether it is lit. */
export function keyGlyph(auto: string, lit = false): string {
  return resolveGlyph(current, auto, lit);
}

/** Every glyph the picker offers is one icons.ts draws (checked by the tests). */
export function glyphsDrawn(): boolean {
  return GLYPHS.every((g) => Object.prototype.hasOwnProperty.call(ICONS, g.id) && (!g.lit || Object.prototype.hasOwnProperty.call(ICONS, g.lit)));
}

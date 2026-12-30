/**
 * ZIGMon's gateway decks (an M5Stack Core2's touch tiles, a Raspberry Pi's Pirate Audio screen) draw each tile as
 * this plugin draws a key: the same ActionView, the same looks, the same settings - not a look-alike. This module
 * is the one door to that drawing, with no Stream Deck SDK, no network and no Node: ZIGMon's web page loads it as a
 * browser script (web/deck-render.js, the editor's previews) and ZIGMon's daemon runs it in a Node helper
 * (deckrender/helper.mjs) that turns the drawing into the tile's pixels.
 *
 * In: an item as ZIGMon's deck catalogue sends it (extended), the action kind the tile is (Control, Reading,
 * Thermostat ... as the key would be dragged in), its settings (ActionSettings, as a key keeps them) and the item's
 * series for the graphs. Out: the key's SVG, exactly what the plugin hands Stream Deck for that key.
 */
import type { Hub } from "../core/hub.js";
import { parseItem, type Item } from "../core/protocol.js";
import { ACCENT_IDS, cleanColourSetting, LABEL_MOST, NAME_FITS, normalizeAction, SPANS, THEME_IDS, type ActionSettings } from "../core/settings.js";
import { ACTION_KINDS } from "../core/settings.js";
import { ActionView, fits, type ActionKind, type Surface } from "../core/views.js";
import { THEMES } from "../core/themes.js";
import { ACCENTS, colourOf, FONT, P } from "../core/palette.js";
import { ELEM_KEYS, SIZE_KEYS, TEXT_KEYS, TEXT_MAX, TEXT_MIN, TEXT_STEP, cleanSize } from "../core/textsizes.js";
import { ELEM_ROLES, TEXT_ROLES } from "../core/svg.js";
import { COUNTDOWN_KINDS, textRolesNow, WATTS_KINDS } from "../core/size-rows.js";
import { ACTION_WORDS, AUTO_WORDS, COLOUR_TAB_WORDS, colourTabsOf, ELEM_WORDS, INFO, SPAN_WORDS, SWATCH_ORDER } from "../core/look-words.js";
import { GLYPH_GROUPS, GLYPHS } from "../core/glyphs.js";
import { HEAT_LOOKS } from "../core/heat-render.js";
import { iconMarkup } from "../core/icons.js";
import { lookFor, readingAccent } from "../core/render.js";
import { isExtraKind } from "../core/kinds.js";
import { POWER_DECIMALS, POWER_KWS, POWER_UNITS } from "../core/power-format.js";
import { SCENE_STATES, SMS_MODES, TIMER_MOST } from "../core/settings.js";

export { ACCENT_IDS, ACCENTS, ACTION_KINDS, ACTION_WORDS, AUTO_WORDS, COLOUR_TAB_WORDS, COUNTDOWN_KINDS, ELEM_KEYS, ELEM_ROLES, ELEM_WORDS, FONT,
  GLYPH_GROUPS, GLYPHS, HEAT_LOOKS, INFO, LABEL_MOST, NAME_FITS, SIZE_KEYS, SPAN_WORDS, SPANS, SWATCH_ORDER, TEXT_KEYS, TEXT_MAX, TEXT_MIN,
  TEXT_ROLES, TEXT_STEP, THEME_IDS, THEMES, WATTS_KINDS, cleanColourSetting, cleanSize, colourOf, colourTabsOf, iconMarkup, textRolesNow };

/**
 * What a gateway's tile keeps of a key's settings: everything that changes how the key looks (the property inspector's
 * Look card, a Reading's decimals and colours, a Thermostat's "key shows", a Scene's state, the watts, the sizes); not
 * what a press does - the gateway runs the item's own action with the deck's grants.
 */
export const TILE_KEYS: readonly string[] = ["theme", "accent", "accentOff", "accentBusy", "label", "nameFit",
  "showIcon", "showName", "showRoom", "showState", "showDetail", "showMode", "showGraph", "showBattery", "showScale", "showTarget",
  "countdownFrame", "countdownText", "span", "decimals", "warnBelow", "warnAbove", "critBelow", "critAbove",
  "glyph", "sceneShow", "sceneState", "thermoShow", "heatLook", "powerDecimals", "powerUnit", "powerKw", "smsMode", "minutes",
  ...SIZE_KEYS,
  // (5.96.3) what a press does, as a key's options: the gateway holds, ZIGMon runs the rest
  "hold", "byHand", "debounce", "debounceMs", "longMinutes"];
export { POWER_DECIMALS, POWER_KWS, POWER_UNITS, SCENE_STATES, SMS_MODES, TIMER_MOST };

/** This module's version: the editor and the helper say which drawing they have (it follows the plugin's). */
export { PLUGIN_VERSION } from "../core/version.js";

export interface TileInput {
  /** The item, as ZIGMon's deck catalogue (extended) sends it. */
  item: unknown;
  /** The action the tile is; none = the one a key of this item would most likely be (kindFor). */
  kind?: string;
  /** The tile's settings (a key's ActionSettings); cleaned by the plugin's own rules. */
  settings?: unknown;
  /** The item's values over its span, oldest first (ZIGMon's history), for the graphs. */
  series?: number[] | null;
  /** The clock, ms since 1970 (what a countdown is drawn against); none = now. */
  now?: number;
  /** Other items the drawing may look up (a room's members); the item itself is always there. */
  items?: unknown[];
}

/** One key, ready to draw: the view and the surface it draws on. */
interface Keyed {
  view: ActionView;
  surface: CaptureSurface;
  item: Item;
}

class CaptureSurface implements Surface {
  readonly controller = "Keypad" as const;
  readonly deckId = "zigmon-gateway";
  image = "";
  setImage(i: string): void {
    this.image = i;
  }
  setFeedback(): void {}
  showAlert(): void {}
  showOk(): void {}
}

/** The SVG inside a data: URI the plugin made (base64 under Node, URI-encoded in a browser). */
export function svgOfUri(uri: string): string {
  const comma = uri.indexOf(",");
  if (comma < 0) return "";
  const head = uri.slice(0, comma), body = uri.slice(comma + 1);
  if (head.endsWith(";base64")) {
    const B = (globalThis as { Buffer?: { from(s: string, e: string): { toString(e: string): string } } }).Buffer;
    if (B) return B.from(body, "base64").toString("utf8");
    const bin = atob(body);
    const bytes = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
    return new TextDecoder().decode(bytes);
  }
  return decodeURIComponent(body);
}

/** A hub that only answers: the items given, online, approved, every feature, no defaults of its own. */
function stubHub(items: Map<string, Item>, series: number[] | null | undefined): Hub {
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string | undefined) => (id ? items.get(id) : undefined),
    state: (id: string | undefined) => (id ? items.get(id)?.state : undefined),
    history: () => [],
    series: () => (series && series.length >= 2 ? series.slice() : null),
    supports: () => true,
    sizeDefaults: () => null,
    countdownDefaults: () => ({ frame: true, text: true }),
    powerDefaults: () => ({}),
    smsBook: () => null,
    deckIsApproved: () => true,
    resubscribe: () => undefined,
    retryNow: () => undefined,
    openDashboard: () => false,
    command: async () => ({ ok: true, said: "", state: null }),
  } as unknown as Hub;
}

/** The action kinds a key of this item can be, the likeliest first. */
export function kindsFor(rawItem: unknown): ActionKind[] {
  const it = parseItem(rawItem);
  const all = (ACTION_KINDS as readonly string[]).filter((k) => fits(k as ActionKind, it)) as ActionKind[];
  const first = kindFor(rawItem);
  return [first, ...all.filter((k) => k !== first)];
}

/** The action a key of this item most likely is: its own summary, a TV's power, a thermostat, a light's dimmer... */
export function kindFor(rawItem: unknown): ActionKind {
  const it = parseItem(rawItem);
  if (isExtraKind(it.kind) && (it.kind as string) !== "timer" && fits(it.kind as ActionKind, it)) return it.kind as ActionKind;
  if (it.kind === "tv") return "tvpower";
  if (it.kind === "calc" && fits("computed", it)) return "computed";
  if (fits("status", it)) return "status";
  if (fits("thermostat", it)) return "thermostat";
  if (fits("blinds", it)) return "blinds";
  if (it.cap === "dim" && fits("dimmer", it)) return "dimmer";
  if (["scene", "sequence", "group", "rule", "schedule", "message", "system"].includes(it.kind) && fits("scene", it)) return "scene";
  if (fits("control", it)) return "control";
  if (fits("reading", it)) return "reading";
  return "control";
}

function keyed(inp: TileInput): Keyed {
  const item = parseItem(inp.item);
  const map = new Map<string, Item>();
  for (const o of inp.items ?? []) {
    try {
      const x = parseItem(o);
      map.set(x.id, x);
    } catch {
      /* an item that does not parse is not there */
    }
  }
  map.set(item.id, item);
  const kinds = (ACTION_KINDS as readonly string[]);
  const kind = (typeof inp.kind === "string" && kinds.includes(inp.kind) ? inp.kind : kindFor(inp.item)) as ActionKind;
  const settings = { ...cleanSettings(inp.settings), item: item.id };
  const surface = new CaptureSurface();
  const view = new ActionView(kind, stubHub(map, inp.series), surface, settings);
  return { view, surface, item };
}

/** Runs `f` with Date.now() at `now` (the drawing is then the same each time for the same input). */
function at<R>(now: number | undefined, f: () => R): R {
  if (now === undefined || !Number.isFinite(now)) return f();
  const real = Date.now;
  Date.now = () => now;
  try {
    return f();
  } finally {
    Date.now = real;
  }
}

/** A tile's settings as a key keeps them: the plugin's own rules (normalizeAction), without its item (ZIGMon's slot has it). */
export function cleanSettings(raw: unknown): ActionSettings {
  const s = normalizeAction(raw);
  const out: ActionSettings = {};
  for (const k of TILE_KEYS) if (s[k] !== undefined) out[k] = s[k];
  return out;
}

/** The key's SVG, exactly as the plugin draws it on a Stream Deck key (144 x 144). */
export function renderTile(inp: TileInput): string {
  return at(inp.now, () => {
    const k = keyed(inp);
    try {
      k.view.draw(true);
      return svgOfUri(k.surface.image);
    } finally {
      k.view.dispose();
    }
  });
}

export interface TileLooks {
  kind: ActionKind;
  /** The key now, as it will be drawn. */
  svg: string;
  /** Every look (THEMES), drawn with the item as it is now; empty while the key shows a notice. */
  themes: { id: string; name: string; hint: string; svg: string }[];
  /** Lit and unlit, in its own look, and the words for them. */
  on: string;
  off: string;
  words: [string, string];
  /** A heated room's twenty heating looks (1..20). */
  heat: { id: number; name: string; svg: string }[];
  /** The elements its look draws (a size row each), and its kinds of text (a row each), in the inspector's words. */
  elems: { role: string; key: string; word: string }[];
  texts: { role: string; key: string; word: string }[];
  /** What the key may show (the chips), the colour tabs, and the item's own colours (Auto). */
  info: { key: string; word: string; icon: string; on: boolean }[];
  colourTabs: string[];
  autoOn: string;
  /** Whether the Countdown and the Watts sections apply. */
  countdown: boolean;
  watts: boolean;
}

/**
 * The property inspector's Look card for this tile: the key in every look, lit and unlit, the heating looks, which
 * size rows and chips it has - by the same code that draws the key (ActionView.previewSet, elems).
 */
export function tileLooks(inp: TileInput): TileLooks {
  return at(inp.now, () => {
    const k = keyed(inp);
    try {
      k.view.draw(true);
      const svg = svgOfUri(k.surface.image);
      const ps = k.view.previewSet();
      const s = k.view.settings as Record<string, unknown>;
      const kind = k.view.kind;
      const info = INFO[kind].map(([key, word, icon]) => {
        const v = s[key];
        return { key, word, icon, on: typeof v === "boolean" ? v : key === "showGraph" ? kind !== "thermostat" : key !== "showScale" };
      });
      return {
        kind, svg,
        themes: ps ? ps.themes.map((t) => ({ id: t.id, name: t.name, hint: THEMES.find((x) => x.id === t.id)?.hint ?? "", svg: svgOfUri(t.image) })) : [],
        on: ps ? svgOfUri(ps.on) : "", off: ps ? svgOfUri(ps.off) : "", words: ps ? ps.words : ["On", "Off"],
        heat: ps?.heat ? ps.heat.map((x) => ({ id: x.id, name: HEAT_LOOKS[x.id - 1] ?? String(x.id), svg: svgOfUri(x.image) })) : [],
        elems: k.view.elems().map((r) => ({ role: r, key: ELEM_KEYS[r], word: ELEM_WORDS[r] })),
        texts: textRolesNow(kind, s).map(([r, w]) => ({ role: r, key: TEXT_KEYS[r], word: w })),
        info,
        colourTabs: colourTabsOf(kind, k.item.kind),
        autoOn: autoColour(kind, k.item),
        countdown: COUNTDOWN_KINDS.has(kind),
        watts: WATTS_KINDS.has(kind),
      };
    } finally {
      k.view.dispose();
    }
  });
}

/** The item's own On colour (what Auto means), as the inspector's chip shows it. */
function autoColour(kind: ActionKind, it: Item): string {
  if (kind === "dimmer") return P.warn;
  if (kind === "thermostat") return P.orange;
  if (kind === "blinds") return P.purple;
  if (kind === "reading" || kind === "computed") {
    const a = it.attrs[0];
    return readingAccent(a?.key ?? "", a?.unit ?? "").accent;
  }
  return lookFor(it.kind, it.icon).accent;
}

/** The key drawn with another icon (null = Automatic), lit and unlit, for the icon picker. */
export function glyphLooks(inp: TileInput, glyph: string | null): { on: string; off: string } | null {
  return at(inp.now, () => {
    const k = keyed(inp);
    try {
      const g = k.view.glyphPreview(glyph);
      return g ? { on: svgOfUri(g.on), off: svgOfUri(g.off) } : null;
    } finally {
      k.view.dispose();
    }
  });
}

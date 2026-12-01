/**
 * (1.3.6) A key that opens a window of ZIGMon Notifier, the desktop app on this computer - a topic overview
 * (Network security, Windows & doors, Batteries, the Zigbee network, House power, Heating) or one TV's remote -
 * and closes it when pressed again. Local only, and nothing listens anywhere:
 *
 *   * the key launches zigmon-notifier://toggle/<topic> or zigmon-notifier://toggle/tv?id=<tv id>, a URI the app
 *     registers for this Windows user (HKCU\Software\Classes) while ZIGMon allows it; the app takes only these fixed
 *     names and a TV id of a fixed shape from it (windows/README.md, "Stream Deck windows");
 *   * it is launched with explorer.exe, as the update's package is opened: no browser, no console window;
 *   * the app writes which of its windows are open into %LOCALAPPDATA%\ZIGMon Notifier\deck-open.json; the plugin
 *     watches that one file (only while a key is set to open a window) and marks those keys - read strictly, at most
 *     4 KB, only the known names and well-formed ids.
 *
 * No Node, no SDK here: the plugin wires the launcher and the file watch (plugin.ts), the tests fakes of both.
 */

/** The topic windows of the app (windows/ZigmonNotifier.Core/Topics.cs TopicNames). */
export const APP_TOPICS = ["security", "openings", "batteries", "zigbee", "power", "heating"] as const;
export type AppTopic = (typeof APP_TOPICS)[number];

export const APP_TOPIC_WORDS: Readonly<Record<AppTopic, string>> = {
  security: "Network security", openings: "Windows & doors", batteries: "Batteries", zigbee: "Zigbee network",
  power: "House power", heating: "Heating",
};

/** The informational keys that may open a topic window instead, and the window each opens unless chosen. */
export const APP_DEFAULT_TOPIC: Readonly<Record<string, AppTopic>> = {
  security: "security", openings: "openings", batteries: "batteries", zigbee: "zigbee", power: "power",
  heatgroup: "heating", away: "heating", status: "security", room: "heating", sms: "security",
  // the house keys: Security alerts, Power & cost, Gateway health
  alerts: "security", energy: "power", gateways: "zigbee",
};
/** The keys whose window may be chosen (the others always open their own). */
export const APP_TOPIC_CHOOSABLE = new Set(["status", "room", "sms"]);
/** The TV keys that may open the TV's own remote in the app. */
export const APP_TV_KINDS = new Set(["tvremote", "tvpower"]);

export const URI_PREFIX = "zigmon-notifier://toggle/";

/** A TV's id as ZIGMon gives it to the app and the deck: tv:<12 hex> or remote:<12 hex>:<1-8 of a-z 0-9>. */
export const TV_ID_RE = /^(?:tv:[0-9a-f]{12}|remote:[0-9a-f]{12}:[a-z0-9]{1,8})$/;

export function isAppTopic(s: unknown): s is AppTopic {
  return typeof s === "string" && (APP_TOPICS as readonly string[]).includes(s);
}

/** Whether this kind of key may open a window of the app at all. */
export function opensApp(kind: string): boolean {
  return kind in APP_DEFAULT_TOPIC || APP_TV_KINDS.has(kind);
}

/** The topic a key opens: its own, or (status, room, sms) the one chosen. */
export function topicFor(kind: string, chosen?: unknown): AppTopic | null {
  const own = APP_DEFAULT_TOPIC[kind];
  if (!own) return null;
  return APP_TOPIC_CHOOSABLE.has(kind) && isAppTopic(chosen) ? chosen : own;
}

export function topicUri(topic: AppTopic): string {
  if (!isAppTopic(topic)) throw new Error("not a topic");
  return URI_PREFIX + topic;
}

export function tvUri(id: string): string | null {
  return TV_ID_RE.test(id) ? URI_PREFIX + "tv?id=" + id.replace(/:/g, "%3A") : null;
}

/** What a press of this key launches, or null when it does what it always did (the default). */
export function appPressUri(kind: string, settings: { onPress?: unknown; appTopic?: unknown }, itemId: string | undefined): string | null {
  if (settings.onPress !== "app") return null;
  if (APP_TV_KINDS.has(kind)) return itemId ? tvUri(itemId) : null;
  const t = topicFor(kind, settings.appTopic);
  return t ? topicUri(t) : null;
}

/** The key's mark: its window is open now (by the app's file). */
export function appOpenNow(kind: string, settings: { onPress?: unknown; appTopic?: unknown }, itemId: string | undefined, open: OpenWindows): boolean {
  if (settings.onPress !== "app") return false;
  if (APP_TV_KINDS.has(kind)) return !!itemId && open.tvs.has(itemId);
  const t = topicFor(kind, settings.appTopic);
  return !!t && open.topics.has(t);
}

export interface OpenWindows {
  topics: Set<string>;
  tvs: Set<string>;
}

export const NONE_OPEN: OpenWindows = { topics: new Set(), tvs: new Set() };

/** The app's deck-open.json, strictly: {"v":1,"topics":[...],"tvs":[...]} - anything else reads as nothing open. */
export function parseOpenFile(text: string | null | undefined): OpenWindows {
  if (typeof text !== "string" || text.length > 4096) return { topics: new Set(), tvs: new Set() };
  let o: unknown;
  try {
    o = JSON.parse(text);
  } catch {
    return { topics: new Set(), tvs: new Set() };
  }
  const r = o && typeof o === "object" && !Array.isArray(o) ? (o as Record<string, unknown>) : {};
  if (r.v !== 1) return { topics: new Set(), tvs: new Set() };
  const list = (v: unknown, ok: (s: string) => boolean) =>
    new Set(Array.isArray(v) ? v.filter((x): x is string => typeof x === "string" && ok(x)).slice(0, 64) : []);
  return { topics: list(r.topics, isAppTopic), tvs: list(r.tvs, (s) => TV_ID_RE.test(s)) };
}

// ------------------------------------------------------------------ the plugin's wiring (set by plugin.ts)

type Launcher = (uri: string) => void;
let launcher: Launcher | null = null;
let openNow: OpenWindows = NONE_OPEN;
const listeners = new Set<() => void>();
let watching: (() => void) | null = null;
let startWatch: ((changed: (text: string | null) => void) => () => void) | null = null;

/** How a URI is launched (plugin.ts: explorer.exe; the tests: a list). */
export function setLauncher(l: Launcher | null): void {
  launcher = l;
}

/** How the app's file is watched (plugin.ts: fs.watch on its folder); started only once a key needs it. */
export function setOpenWatcher(w: ((changed: (text: string | null) => void) => () => void) | null): void {
  watching?.();
  watching = null;
  startWatch = w;
}

/** Launches the URI; false when there is no launcher (not on Windows) or it is not one of ours. */
export function launchApp(uri: string): boolean {
  if (!launcher || !uri.startsWith(URI_PREFIX) || uri.length > 120) return false;
  try {
    launcher(uri);
    return true;
  } catch {
    return false;
  }
}

/** A key set to open a window listens for the marks (the watch starts with the first such key, stops with the last). */
export function listenOpen(fn: () => void): () => void {
  listeners.add(fn);
  if (!watching && startWatch) {
    watching = startWatch((text) => {
      openNow = parseOpenFile(text);
      for (const l of [...listeners]) l();
    });
  }
  return () => {
    listeners.delete(fn);
    if (listeners.size === 0 && watching) {
      watching();
      watching = null;
      openNow = NONE_OPEN;
    }
  };
}

export function openWindows(): OpenWindows {
  return openNow;
}

/** The mark drawn over a key whose window is open: a small dot with a ring, top right, in the info blue. */
export function openMark(svg: string, colour = "#58A6FF"): string {
  const i = svg.lastIndexOf("</svg>");
  if (i < 0) return svg;
  const mark = `<g><circle cx="128" cy="16" r="9" fill="#0D1117" opacity="0.85"/><circle cx="128" cy="16" r="5.5" fill="${colour}"/>` +
    `<circle cx="128" cy="16" r="8" fill="none" stroke="${colour}" stroke-opacity="0.45" stroke-width="1.5"/></g>`;
  return svg.slice(0, i) + mark + svg.slice(i);
}

/**
 * (1.3.6) A key that opens a window of ZIGMon Notifier, the desktop app on this computer - a topic overview
 * (Network security, Windows & doors, Batteries, the Zigbee network, House power, Heating) or one TV's remote -
 * and closes it when pressed again. Local only, and nothing listens anywhere:
 *
 *   * the key launches zigmon-notifier://toggle/<topic> or zigmon-notifier://toggle/tv?id=<tv id>, a URI the app
 *     registers for this Windows user (HKCU\Software\Classes) while ZIGMon allows it; the app takes only these fixed
 *     names and a TV id of a fixed shape from it (windows/README.md, "Stream Deck windows");
 *   * (1.3.7) it is handed straight to the app's own exe - the one the app registered under
 *     HKCU\Software\Classes\zigmon-notifier\shell\open\command (read with `reg query`, no shell) - as
 *     `"<exe>" --deck <uri>`: an argument list, no shell and no protocol handler in between (explorer.exe with a custom
 *     scheme proved unreliable); no key registered: the app does not allow it (or is not set up), and the key says so;
 *   * (1.3.7) the app answers in its open file within a moment - the window opened or closed, or why not ("said"); no
 *     answer within APP_ANSWER_MS, the key says "App not answering";
 *   * the app writes which of its windows are open into %LOCALAPPDATA%\ZIGMon Notifier\deck-open.json; the plugin
 *     watches that one file (only while a key is set to open a window) and marks those keys - read strictly, at most
 *     4 KB, only the known names and well-formed ids.
 *
 * No Node, no SDK here: the plugin wires the launcher and the file watch (plugin.ts), the tests fakes of both.
 */

/** The topic windows of the app (windows/ZigmonNotifier.Core/Topics.cs TopicNames). */
export const APP_TOPICS = ["security", "openings", "batteries", "zigbee", "power", "heating", "zigbeemap", "gateways", "energy", "smoke"] as const;
export type AppTopic = (typeof APP_TOPICS)[number];

export const APP_TOPIC_WORDS: Readonly<Record<AppTopic, string>> = {
  security: "Network security", openings: "Windows & doors", batteries: "Batteries", zigbee: "Zigbee network",
  power: "House power", heating: "Heating",
  // (1.3.9, ZIGMon Notifier 1.6.0) the Zigbee network as a map, and the ESP32 gateways' own window
  zigbeemap: "Zigbee map", gateways: "Gateways",
  // (1.4.1, ZIGMon Notifier 1.7.0) what the house's energy costs: used, paid, heading, the prices
  energy: "Energy & prices",
  // (1.6.0, ZIGMon Notifier 1.10.0) the smoke, gas and CO detectors
  smoke: "Smoke detectors",
};

/** The informational keys that may open a topic window instead, and the window each opens unless chosen. */
export const APP_DEFAULT_TOPIC: Readonly<Record<string, AppTopic>> = {
  security: "security", openings: "openings", batteries: "batteries", zigbee: "zigbee", power: "power",
  heatgroup: "heating", away: "heating", status: "security", room: "heating", sms: "security",
  // the house keys: Security alerts, Power & cost, Gateway health
  // (1.3.9) Gateway health opens the gateways' own window (1.3.8 opened the Zigbee network's)
  alerts: "security", energy: "power", gateways: "gateways", radio: "gateways", smoke: "smoke",
};
/** The keys whose window may be chosen (the others always open their own). */
export const APP_TOPIC_CHOOSABLE = new Set(["status", "room", "sms", "zigbee", "energy"]);
/**
 * (1.3.9) What each choosable key may open: the Zigbee network its list or its map; (1.4.1) Power & cost the house's
 * power now (as before) or the Energy & prices window; the rest any of the six overviews.
 */
export const APP_TOPIC_CHOICES: Readonly<Record<string, readonly AppTopic[]>> = {
  zigbee: ["zigbee", "zigbeemap"],
  energy: ["power", "energy"],
};
export function topicChoices(kind: string): readonly AppTopic[] {
  return APP_TOPIC_CHOICES[kind] ?? ["security", "openings", "batteries", "zigbee", "power", "heating"];
}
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
  return APP_TOPIC_CHOOSABLE.has(kind) && isAppTopic(chosen) && topicChoices(kind).includes(chosen) ? chosen : own;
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
  /** (1.3.7) What the app made of the last press: its time (ms), the URI's view and TV id, and why not when refused. */
  said?: AppSaid | null;
}

export interface AppSaid {
  at: number;
  view: string;
  id: string | null;
  ok: boolean;
  why: AppWhy | null;
}

/** (1.3.7) Why the app did not open a window, in its file: a word, read against this list only. */
export const APP_WHYS = ["notallowed", "notv", "notconnected", "old", "starting"] as const;
export type AppWhy = (typeof APP_WHYS)[number];

export const NONE_OPEN: OpenWindows = { topics: new Set(), tvs: new Set(), said: null };

/**
 * (1.3.7) How long a press waits for the app's answer before the key says "App not answering". (1.3.8) 8 s, not 3: the
 * press starts a second copy of the app's single-file exe only to hand the request over, and on a real Windows (a cold
 * cache, the virus scanner looking at the exe) that copy alone can take longer than 3 s - the window opened or closed
 * all the same, and the key said the app was not answering.
 */
export const APP_ANSWER_MS = 8000;

/** (1.3.7) Where the app registers its URI, as `reg query` is asked for it (the command's default value). */
export const HANDLER_KEY = "HKCU\\Software\\Classes\\zigmon-notifier\\shell\\open\\command";

/**
 * (1.3.7) The app's exe from `reg query <HANDLER_KEY> /ve`: only a command of exactly the shape the app writes -
 * `"<drive>:\...\<name>.exe" --deck "%1"` (a downloaded copy may be "ZigmonNotifier (1).exe") - anything else is null
 * (and nothing is started).
 */
export function handlerExe(regOutput: string | null | undefined): string | null {
  if (typeof regOutput !== "string" || regOutput.length > 4096) return null;
  for (const line of regOutput.split(/\r?\n/)) {
    const m = /^\s*\(\S[^)]*\)\s+REG_(?:EXPAND_)?SZ\s+(.*?)\s*$/.exec(line);
    if (!m) continue;
    const c = /^"([A-Za-z]:\\[^"<>|?*\r\n]+\\[^"<>|?*\\\r\n]+\.exe)" --deck "%1"$/i.exec(m[1]!);
    return c && !c[1]!.includes("\\..\\") ? c[1]! : null;
  }
  return null;
}

/** (1.3.7) What is started for a press: the app's own exe with `--deck <uri>` (an argument list - no shell), or null. */
export function launchPlan(uri: string, exe: string | null): { file: string; args: string[] } | null {
  if (!exe || !uri.startsWith(URI_PREFIX) || uri.length > 120 || !/^[\x21-\x7e]+$/.test(uri) || /["'`\\^&|<>]/.test(uri)) return null;
  return { file: exe, args: ["--deck", uri] };
}

/** The app's deck-open.json, strictly: {"v":1,"topics":[...],"tvs":[...]} - anything else reads as nothing open. */
export function parseOpenFile(text: string | null | undefined): OpenWindows {
  if (typeof text !== "string" || text.length > 4096) return { topics: new Set(), tvs: new Set() };
  let o: unknown;
  try {
    // (1.3.8) the app 1.4.8 wrote the file with a UTF-8 byte order mark, and JSON.parse refused all of it: no key ever
    // heard back (the press said "App not answering") and none showed its window open
    o = JSON.parse(text.charCodeAt(0) === 0xfeff ? text.slice(1) : text);
  } catch {
    return { topics: new Set(), tvs: new Set() };
  }
  const r = o && typeof o === "object" && !Array.isArray(o) ? (o as Record<string, unknown>) : {};
  if (r.v !== 1) return { topics: new Set(), tvs: new Set() };
  const list = (v: unknown, ok: (s: string) => boolean) =>
    new Set(Array.isArray(v) ? v.filter((x): x is string => typeof x === "string" && ok(x)).slice(0, 64) : []);
  return { topics: list(r.topics, isAppTopic), tvs: list(r.tvs, (s) => TV_ID_RE.test(s)), said: saidOf(r.said) };
}

function saidOf(v: unknown): AppSaid | null {
  const o = v && typeof v === "object" && !Array.isArray(v) ? (v as Record<string, unknown>) : null;
  if (!o || typeof o.at !== "number" || !Number.isFinite(o.at) || typeof o.ok !== "boolean") return null;
  const view = typeof o.view === "string" && (isAppTopic(o.view) || o.view === "tv") ? o.view : null;
  if (!view) return null;
  const id = typeof o.id === "string" && TV_ID_RE.test(o.id) ? o.id : null;
  const why = typeof o.why === "string" && (APP_WHYS as readonly string[]).includes(o.why) ? (o.why as AppWhy) : null;
  return { at: o.at, view, id, ok: o.ok, why };
}

/** (1.3.7) What a press's URI asks for, as the app's "said" names it: [view, tv id]. */
export function uriAsks(uri: string): [string, string | null] | null {
  if (!uri.startsWith(URI_PREFIX)) return null;
  const rest = uri.slice(URI_PREFIX.length);
  if (isAppTopic(rest)) return [rest, null];
  const m = /^tv\?id=(.+)$/.exec(rest);
  const id = m ? m[1]!.replace(/%3A/gi, ":") : "";
  return TV_ID_RE.test(id) ? ["tv", id] : null;
}

/** (1.3.7) The key's toast for what came back (or did not): null when the window opened or closed. */
export function answerWords(r: AppAnswer): [string, string] | null {
  switch (r) {
    case "ok": return null;
    case "notregistered": return ["App not set up", "allow it in ZIGMon"];
    case "noanswer": return ["App not answering", "is it running?"];
    case "notallowed": return ["Not allowed", "in the app's key"];
    case "notv": return ["Not allowed for this TV", "in the app's key"];
    case "notconnected": return ["App not connected", "to ZIGMon"];
    case "old": return ["ZIGMon too old", "for app windows"];
    case "starting": return ["App starting", "opens once connected"];
    default: return ["App not answering", ""];
  }
}

export type AppAnswer = "ok" | "notregistered" | "noanswer" | AppWhy;

// ------------------------------------------------------------------ the plugin's wiring (set by plugin.ts)

/** (1.3.7) Starts the app for a URI; calls `failed("notregistered")` when the app has not registered itself. */
type Launcher = (uri: string, failed: (why: AppAnswer) => void) => void;
let launcher: Launcher | null = null;
let openNow: OpenWindows = NONE_OPEN;
const listeners = new Set<() => void>();
let watching: (() => void) | null = null;
let startWatch: ((changed: (text: string | null) => void) => () => void) | null = null;
/** (1.3.8) Reads the app's file once more, as it is now (plugin.ts); a change the watch did not hear is still seen. */
let readOpen: (() => Promise<string | null>) | null = null;
const waitingAnswers = new Set<() => void>();

/** How a URI is launched (plugin.ts: explorer.exe; the tests: a list). */
export function setLauncher(l: Launcher | null): void {
  launcher = l;
}

/** (1.3.8) How the app's file is read once, on demand (plugin.ts: readFile; the tests: a fake). */
export function setOpenReader(r: (() => Promise<string | null>) | null): void {
  readOpen = r;
}

/** How the app's file is watched (plugin.ts: fs.watch on its folder); started only once a key needs it. */
export function setOpenWatcher(w: ((changed: (text: string | null) => void) => () => void) | null): void {
  for (const c of [...waitingAnswers]) c();          // (1.3.7) a press still waiting for its answer is let go
  watching?.();
  watching = null;
  startWatch = w;
}

/**
 * Launches the URI; false when there is no launcher (not on Windows) or it is not one of ours. (1.3.7) `answer` hears
 * once what came of it: "ok" when the app's file says the window opened or closed (or answers this URI), the app's
 * reason when it refused, "notregistered" when it is not registered, "noanswer" after APP_ANSWER_MS of silence.
 */
export function launchApp(uri: string, answer?: (r: AppAnswer) => void, waitMs = APP_ANSWER_MS): boolean {
  if (!launcher || !uri.startsWith(URI_PREFIX) || uri.length > 120) return false;
  const asks = uriAsks(uri);
  const before = openNow;
  const sent = Date.now();
  let done = false;
  let unlisten: (() => void) | null = null;
  let timer: ReturnType<typeof setTimeout> | null = null;
  const finish = (r: AppAnswer | null) => {
    if (done) return;
    done = true;
    if (timer) clearTimeout(timer);
    unlisten?.();
    waitingAnswers.delete(cancel);
    if (r) answer?.(r);
  };
  const cancel = () => finish(null);
  if (answer) waitingAnswers.add(cancel);
  if (answer) {
    // the app's answer: what it said of this press, or the window's mark turned over
    const heard = (now: OpenWindows): AppAnswer | null => {
      const s = now.said;
      if (s && asks && s.view === asks[0] && (s.id ?? null) === asks[1] && s.at >= sent - 1500) return s.ok ? "ok" : s.why ?? "noanswer";
      if (asks && (asks[0] === "tv" ? now.tvs.has(asks[1]!) !== before.tvs.has(asks[1]!) : now.topics.has(asks[0]) !== before.topics.has(asks[0]))) return "ok";
      return null;
    };
    unlisten = listenOpen(() => {
      const r = heard(openNow);
      if (r) finish(r);
    });
    // (1.3.8) the wait run out: the file read once more before the key says the app is not answering - a Windows
    // directory watch can miss the app's write (a file replaced by a rename), and the window was toggled all the same
    timer = setTimeout(() => {
      timer = null;
      if (done) return;
      const read = readOpen;
      if (!read) {
        finish("noanswer");
        return;
      }
      read().then((t) => (t === null ? null : parseOpenFile(t)), () => null).then((now) => {
        if (done) return;
        if (now) {
          openNow = now;
          for (const l of [...listeners]) l();
        }
        finish((now && heard(now)) || "noanswer");
      });
    }, waitMs);
    (timer as { unref?: () => void }).unref?.();
  }
  try {
    launcher(uri, (why) => finish(why));
    return true;
  } catch {
    cancel();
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

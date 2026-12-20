/**
 * The property inspectors of ZIGMon for Stream Deck: one script for all seven actions
 * (the page's <body data-action="..."> says which). It talks to the Stream Deck app over its
 * WebSocket, to the plugin with sendToPlugin, and never to ZIGMon itself. Everything shown
 * that came from the server is put in with textContent, never as HTML.
 */
import { ICONS, iconMarkup } from "../core/icons.js";
import { cleanHex, hexToHsv, hsvToHex, type Hsv } from "../core/colour.js";
import { ACCENTS, colourOf, P } from "../core/palette.js";
import { DEBOUNCE_DEFAULT, DEBOUNCE_MAX, DEBOUNCE_MIN } from "../core/hold.js";
import { BUSY_COLOUR, lookFor, readingAccent } from "../core/render.js";
import { glyphSection, sceneShowSection, type GlyphPickerState } from "./icon-picker.js";
import { chipValue, longMinutesOf } from "./pi-values.js";
import { THEMES } from "../core/themes.js";
import { HEAT_LOOKS } from "../core/heat-render.js";
import { APP_TOPIC_CHOOSABLE, APP_TOPIC_WORDS, APP_TV_KINDS, opensApp, topicChoices, topicFor, type AppTopic } from "../core/deckapp.js";
import { cleanRecipient, FIXED_ITEM, isExtraKind, isHouseKind, itemFor, NEEDS_ZIGMON, NEW_TITLES, needs, type ExtraKind, type NewKind } from "../core/kinds.js";
import { dialPushesFor, isTvKind, KEY_COLOUR, PAD_KEY, padPlacesFor, searchKeys, TV_GROUP_WORDS, TV_TITLES, tvKeyFor, type TvInfo, type TvKey, type TvKind } from "../core/tv.js";
import { chosenOf, fold, parseSmsBook, searchBook, SMS_TO_MOST, toggled, typedNumber, type SmsBook } from "../core/smsbook.js";
import { cleanSize, ELEM_KEYS, SIZE_KEYS, TEXT_KEYS, TEXT_MAX, TEXT_MIN, TEXT_STEP } from "../core/textsizes.js";
import { ELEM_ROLES, type ElemRole } from "../core/svg.js";
import { COUNTDOWN_KINDS, textRolesNow, WATTS_KINDS } from "../core/size-rows.js";
import {
  builderView, CALC_NEEDS, CALC_PRESETS, calcEntries, calcLook, choiceOf, fnWord, KIND_WORDS, METRIC_WORDS, NO_CHOICE, parseCalcId, pick, PLACE_WORDS,
  presetId, scopeWords, type CalcChoice, type CalcEntry,
} from "../core/calc.js";

type Kind = "control" | "reading" | "thermostat" | "dimmer" | "blinds" | "scene" | "status" | NewKind | "computed" | TvKind;

interface PiAttr { key: string; label: string; type: string; unit: string; min: number | null; max: number | null; step: number | null; values: string[] }
interface PiItem {
  id: string; name: string; room: string | null; kind: string; icon: string; cap: string; allowed: boolean; hold: boolean;
  actions: string[]; attrs: PiAttr[]; valueText: string; on: boolean | null; online: boolean;
  /** (1.3) An action granted under a capability of its own (ack / mute / unmute under system). */
  act?: Record<string, { cap: string; allowed: boolean; hold: boolean }> | null;
  /** (1.3) A computed value's block (checked again by calcEntries: the id must say the same). */
  calc?: unknown;
  /** (1.3.2) A TV's apps (shown with textContent only). */
  tv?: TvInfo | null;
  /** (1.3.3) A lamp whose state is assumed (it does not report). */
  assumed?: boolean;
}
/** (1.3) A switch an Away key may turn off as well. */
interface PiExtra { id: string; name: string; room: string | null; kind: string; icon: string; cap: string; allowed: boolean; hold: boolean }
interface CapGrant { on: boolean; all: boolean; targets: string[]; hold: boolean }
interface Status {
  phase: string; message: string; plugin: string; address: string; house: string; zigmon: string; features?: string[];
  install: { name: string; hint: string; caps: Record<string, CapGrant> } | null;
  decks: { id: string; name: string; type: number; cols: number; rows: number; approved: boolean | null }[];
  pair: { code: string; expires: number } | null;
  cert: { fingerprint: string; subject: string; issuer: string; validTo: string; verdict: string; scope: string } | null;
  pinned: string | null;
  update: { version: string } | null;
  updating: { state: string; message: string };
  retryInMs: number | null;
  items: number;
}
type Settings = Record<string, string | number | boolean | null | undefined | string[]>;

const KIND = (document.body.dataset.action || "control") as Kind;

let ws: WebSocket | null = null;
let ctx = "";
let actionUuid = "";
let deviceId = "";
let settings: Settings = {};
let status: Status | null = null;
let items: PiItem[] = [];
let catalogLoaded = false;
let preview = "";
/** (1.1) The Look section's pictures, drawn by the plugin from the item's real state. */
interface Looks { themes: { id: string; name: string; image: string }[]; on: string; off: string; words: [string, string]; heat: { id: number; image: string }[] }
let looks: Looks | null = null;
/** (1.3) What the item says now beyond the key (the plugin's words, shown as text). */
let facts: [string, string][] = [];
/** (1.3) Away / Home: the switches it may turn off too. */
let extras: PiExtra[] = [];
let extraQuery = "";
let smsDraft = "";
let smsError = "";
/** (1.3) SMS, Write new: ZIGMon's address book (no numbers), null when it sent none; the picker's search. */
let book: SmsBook | null = null;
let smsQuery = "";
let query = "";
let pickerOpen = false;
/** (1.3.5) The Icon section: open or not, what is searched, the icon pointed at and its preview. */
const glyphState: GlyphPickerState = { open: false, query: "", hover: null, preview: null };
let connOpen = false;
let addressDraft: string | null = null;
let connectError = "";
let busy = false;
let confirmDisconnect = false;

// ------------------------------------------------------------------ tiny DOM helpers

function h<K extends keyof HTMLElementTagNameMap>(tag: K, cls?: string, kids?: (Node | string | null | undefined | false)[]): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  for (const k of kids ?? []) if (k !== null && k !== undefined && k !== false) e.append(typeof k === "string" ? document.createTextNode(k) : k);
  return e;
}

/** One of our own icons (constant markup from core/icons.ts - never server text). */
function ic(name: string, cls = "", fallback = "sensor"): SVGSVGElement {
  const s = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", ("i " + cls).trim());
  s.setAttribute("aria-hidden", "true");
  s.innerHTML = iconMarkup(name, fallback);
  return s;
}

function rgba(hex: string, a: number): string {
  const v = parseInt(hex.slice(1), 16);
  return `rgba(${(v >> 16) & 255}, ${(v >> 8) & 255}, ${v & 255}, ${a})`;
}

function tile(iconName: string, colour: string, small = false): HTMLElement {
  const t = h("div", "tile" + (small ? " sm" : ""), [ic(iconName, small ? "sm" : "")]);
  t.style.setProperty("--c", colour);
  t.style.setProperty("--cb", rgba(colour, 0.15));
  t.style.setProperty("--cl", rgba(colour, 0.4));
  return t;
}

function btn(label: string, cls: string, iconName: string | null, onClick: () => void, key?: string): HTMLButtonElement {
  const b = h("button", "btn " + cls, [iconName ? ic(iconName, "sm") : null, label]);
  b.type = "button";
  if (key) b.dataset.key = key;
  b.addEventListener("click", onClick);
  return b;
}

// ------------------------------------------------------------------ Stream Deck

function sd(o: unknown): void {
  if (ws && ws.readyState === 1) ws.send(JSON.stringify(o));
}

function toPlugin(payload: Record<string, unknown>): void {
  sd({ action: actionUuid, event: "sendToPlugin", context: ctx, payload });
}

function saveSettings(patch: Settings): void {
  settings = { ...settings, ...patch };
  for (const k of Object.keys(settings)) if (settings[k] === undefined) delete settings[k];
  sd({ event: "setSettings", context: ctx, payload: settings });
  render();
}

function onMessage(ev: MessageEvent): void {
  let m: { event?: string; payload?: Record<string, unknown> };
  try {
    m = JSON.parse(String(ev.data));
  } catch {
    return;
  }
  if (m.event === "didReceiveSettings") {
    // (1.3) while a colour is being dragged, this page's own settings are the newer ones
    if (dragging) return;
    settings = ((m.payload?.settings as Settings) ?? {});
    render();
  } else if (m.event === "sendToPropertyInspector") {
    const p = m.payload ?? {};
    if (p.t === "status") {
      const was = status?.phase;
      status = p.status as Status;
      if (status.phase !== "pairing") busy = false;
      // just connected (or reconnected): fetch what may be picked, and the key's look
      if (status.phase === "online" && was !== "online") toPlugin({ t: "catalog" });
      if (status.phase !== was) toPlugin({ t: "preview" });
    } else if (p.t === "catalog") {
      items = (p.items as PiItem[]) ?? [];
      extras = Array.isArray(p.extras) ? (p.extras as PiExtra[]) : [];
      // (1.3) parsed again here, as strictly as the plugin did
      const sb = p.sms && typeof p.sms === "object" ? (p.sms as Record<string, unknown>) : null;
      book = sb ? parseSmsBook({ sms_contacts: sb.contacts, sms_groups: sb.groups }) : null;
      catalogLoaded = true;
    } else if (p.t === "preview") {
      preview = typeof p.image === "string" && p.image.startsWith("data:image/svg+xml") ? p.image : "";
      looks = cleanLooks(p.looks);
      facts = cleanFacts(p.facts);
      // (1.3) the elements this key's look draws: a size row for each
      elemRows = Array.isArray(p.elems) ? ELEM_ROLES.filter((r) => (p.elems as unknown[]).includes(r)) : elemRows;
      // (1.3) mid-pick the page is not rebuilt (it would drop the pointer, or what is half typed): only the pictures change
      if (picking()) {
        patchPictures();
        return;
      }
    } else if (p.t === "glyph") {
      // (1.3.5) the key drawn with an icon, for the Icon section's preview: only our own pictures, patched in place
      const pic = (x: unknown) => (typeof x === "string" && x.startsWith("data:image/svg+xml") ? x : "");
      const g = typeof p.glyph === "string" ? p.glyph : "";
      if (!g || !pic(p.on) || !pic(p.off)) return;
      glyphState.preview = { glyph: g, on: pic(p.on), off: pic(p.off) };
      patchGlyphPreview();
      return;
    } else if (p.t === "lookDefaults") {
      // (1.3.6) every key's countdown and watts, as the plugin keeps them
      const c = p.countdown && typeof p.countdown === "object" ? (p.countdown as Record<string, unknown>) : {};
      const w = p.power && typeof p.power === "object" ? (p.power as Record<string, unknown>) : {};
      lookDefaults = {
        countdown: { frame: c.frame !== false, text: c.text !== false },
        power: Object.fromEntries(["decimals", "unit", "kw"].flatMap((k) => (typeof w[k] === "string" ? [[k, w[k] as string]] : []))),
      };
      if (picking()) return;
    } else if (p.t === "sizeDefaults") {
      // (1.3) this action type's default sizes (the texts' and the elements'), as the plugin keeps them
      const sz = p.sizes && typeof p.sizes === "object" ? (p.sizes as Record<string, unknown>) : {};
      sizeDefaults = Object.fromEntries(SIZE_KEYS.flatMap((k) => (cleanSize(sz[k]) !== undefined ? [[k, sz[k] as number]] : [])));
      if (picking()) return;
    } else if (p.t === "connect") {
      busy = false;
      connectError = p.ok ? "" : String(p.error ?? "");
      if (p.ok) addressDraft = null;
    } else if (p.t === "pin") {
      connectError = p.ok ? "" : String(p.error ?? "");
    }
    render();
  }
}

(window as unknown as Record<string, unknown>).connectElgatoStreamDeckSocket = (port: string, uuid: string, registerEvent: string, _info: string, actionInfo: string) => {
  ctx = uuid;
  try {
    const ai = JSON.parse(actionInfo) as { action: string; device: string; payload?: { settings?: Settings } };
    actionUuid = ai.action;
    deviceId = ai.device;
    settings = ai.payload?.settings ?? {};
  } catch {
    /* keep the defaults */
  }
  ws = new WebSocket("ws://127.0.0.1:" + port);
  ws.onopen = () => {
    sd({ event: registerEvent, uuid });
    toPlugin({ t: "hello" });
  };
  ws.onmessage = onMessage;
  render();
};

/** (1.3) The "Now" rows: pairs of short strings, nothing else (shown with textContent). */
function cleanFacts(v: unknown): [string, string][] {
  if (!Array.isArray(v)) return [];
  return v.slice(0, 48).flatMap((r) => (Array.isArray(r) && typeof r[0] === "string" && typeof r[1] === "string" ? [[r[0].slice(0, 40), r[1].slice(0, 200)] as [string, string]] : []));
}

/** (1.3) The item this key shows: a new action's fixed summary (or SMS mode's item), else the one picked. */
function currentId(): string | undefined {
  return isExtraKind(KIND) ? itemFor(KIND, settings) : typeof settings.item === "string" ? settings.item : undefined;
}

/** (1.3) This ZIGMon is too old for a new action: what it is, or "" when it offers what is needed. */
function tooOld(): string {
  if ((!isExtraKind(KIND) && KIND !== "computed") || !status || status.phase !== "online") return "";
  const f = status.features ?? [];
  const need: readonly string[] = KIND === "computed" ? CALC_NEEDS : needs(KIND as ExtraKind);
  return need.every((x) => f.includes(x)) ? "" : status.zigmon || "older";
}

/** Only pictures we drew (data:image/svg+xml) and our own look names get onto the page. */
function cleanLooks(v: unknown): Looks | null {
  if (!v || typeof v !== "object") return null;
  const o = v as Record<string, unknown>;
  const pic = (x: unknown) => (typeof x === "string" && x.startsWith("data:image/svg+xml") ? x : "");
  const known = new Map(THEMES.map((t) => [t.id, t.name]));
  const themes = Array.isArray(o.themes)
    ? o.themes.flatMap((t) => {
      const r = t as Record<string, unknown>;
      return typeof r.id === "string" && known.has(r.id) && pic(r.image) ? [{ id: r.id, name: known.get(r.id)!, image: pic(r.image) }] : [];
    })
    : [];
  const w = Array.isArray(o.words) ? o.words.map((x) => (typeof x === "string" ? x.slice(0, 20) : "")) : [];
  // (1.4.3) a heated room's twenty heating looks, by their numbers
  const heat = Array.isArray(o.heat)
    ? o.heat.flatMap((t) => {
      const r = t as Record<string, unknown>;
      return typeof r.id === "number" && Number.isInteger(r.id) && r.id >= 1 && r.id <= HEAT_LOOKS.length && pic(r.image) ? [{ id: r.id, image: pic(r.image) }] : [];
    })
    : [];
  return { themes, on: pic(o.on), off: pic(o.off), words: [w[0] || "On", w[1] || "Off"], heat };
}

// ------------------------------------------------------------------ words

const PHASE: Record<string, { title: string; tone: "ok" | "warn" | "crit" | "info" | "mute"; icon: string }> = {
  setup: { title: "Not connected", tone: "mute", icon: "zigmon" },
  unpaired: { title: "Not paired yet", tone: "info", icon: "zigmon" },
  pairing: { title: "Waiting for approval", tone: "info", icon: "hourglass" },
  connecting: { title: "Connecting…", tone: "info", icon: "refresh" },
  online: { title: "Connected", tone: "ok", icon: "zigmon" },
  offline: { title: "ZIGMon is not answering", tone: "crit", icon: "wifiOff" },
  cert: { title: "Check the certificate", tone: "warn", icon: "shieldAlert" },
  off: { title: "Switched off in ZIGMon", tone: "warn", icon: "lock" },
  revoked: { title: "Disconnected by ZIGMon", tone: "crit", icon: "unlink" },
  denied: { title: "Pairing was denied", tone: "crit", icon: "close" },
};

const CAP_WORDS: [string, string, string, string][] = [
  ["view", "States & readings", "pulse", P.water],
  ["switch", "Switching", "power", P.ok],
  ["dim", "Dimming & colour", "sun", P.warn],
  ["climate", "Heating", "thermostat", P.orange],
  ["cover", "Blinds", "blinds", P.purple],
  ["scenes", "Scenes", "scene", P.purple],
  ["automations", "Automations", "rule", P.pink],
  ["messages", "Messages", "message", P.info],
  ["system", "System", "gear", P.crit],
  ["status", "ZIGMon status", "heart", P.ok],
];

const DECK_TYPES: Record<number, string> = {
  0: "Stream Deck", 1: "Stream Deck Mini", 2: "Stream Deck XL", 3: "Stream Deck Mobile", 4: "Corsair G-Keys", 5: "Stream Deck Pedal",
  6: "Corsair Voyager", 7: "Stream Deck +", 8: "SCUF controller", 9: "Stream Deck Neo", 10: "Stream Deck Studio", 11: "Virtual Stream Deck",
};

const TITLES: Record<Kind, [string, string]> = {
  control: ["What this key controls", "Any item ZIGMon allows this deck to use"],
  reading: ["The reading to show", "Big value, trend and a sparkline"],
  thermostat: ["The thermostat", "Turn: setpoint · push: mode · touch: boost"],
  dimmer: ["The light", "Turn: brightness · push: on / off"],
  blinds: ["The blinds", "Turn: position · push: stop / open / close"],
  scene: ["The scene to run", "Scenes, sequences and groups of actions"],
  status: ["What to watch", "ZIGMon's own health"],
  // (1.3, ZIGMon 5.59.4)
  power: ["House power", "Watts now, today's kWh and a graph · dial: turn for the span"],
  security: ["Network security", "Alerts and addresses kept out · hold to acknowledge"],
  heatgroup: ["Heating in every room", "How many heat, the common mode · press: next mode for all"],
  away: ["Away / Home", "The heating's away switch, and what to switch off with it"],
  openings: ["Windows & doors", "How many are open, and which"],
  batteries: ["Batteries", "How many are low, and the lowest"],
  zigbee: ["Zigbee network", "Online, offline, the one that dropped off last"],
  timer: ["The switch to time", "Press: on for the minutes · again: off · dial: turn for the minutes"],
  room: ["The room", "Temperature, humidity, what is on · dial: its items one by one"],
  sms: ["SMS", "In the desktop app linked to this Stream Deck"],
  alerts: ["Security alerts", "The open alerts, by the most serious · press: open it · hold: mute 1 h"],
  energy: ["Power & cost", "Watts now and the last hour · press: today's kWh and cost"],
  gateways: ["Gateway health", "The ESP32 gateways and their radios · press: which one, and why"],
  radio: ["Zigbee & radio", "Interference, jamming and the Zigbee devices the gateways hear · press: a quieter channel"],
  smoke: ["Smoke detectors", "Every smoke, gas and CO detector: Clear, or ALARM and which one"],
  computed: ["The value to compute", "What, how and where - ZIGMon adds it up over the house"],
  // (1.3.2) the Samsung TVs
  tvpower: ["The TV", "Press: on or off (Wake-on-LAN turns it on) · its state on the key"],
  tvkey: ["The TV", "A key of its remote, picked below"],
  tvapp: ["The TV", "An app of it, picked below - a press starts it"],
  tvremote: ["The TV", "Dial: turn for the volume, push to mute, touch for power · keys: a d-pad place"],
};

// ------------------------------------------------------------------ the deck pictures

function deckPic(type: number, cols: number, rows: number): SVGSVGElement {
  const s = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  s.setAttribute("class", "pic");
  s.setAttribute("width", "56");
  s.setAttribute("height", "40");
  s.setAttribute("viewBox", "0 0 56 40");
  let body = `<rect x="1" y="1" width="54" height="38" rx="6" fill="${P.bg}" stroke="${P.line}" stroke-width="1.5"/>`;
  if (type === 7) {
    for (let r = 0; r < 2; r++) for (let c = 0; c < 4; c++) body += `<rect x="${7 + c * 11}" y="${4 + r * 9}" width="8" height="7" rx="1.6" fill="${P.panel2}" stroke="${P.info}" stroke-opacity=".55"/>`;
    body += `<rect x="6" y="23" width="44" height="4" rx="2" fill="${P.info}" fill-opacity=".35"/>`;
    for (let c = 0; c < 4; c++) body += `<circle cx="${11 + c * 11.3}" cy="33" r="3.4" fill="${P.panel2}" stroke="${P.dim}"/>`;
  } else {
    const C = Math.max(1, Math.min(10, cols || 5)), R = Math.max(1, Math.min(6, rows || 3));
    const gw = 46 / C, gh = 30 / R, k = Math.min(gw, gh) - 1.6;
    for (let r = 0; r < R; r++) for (let c = 0; c < C; c++) {
      body += `<rect x="${(5 + c * gw + (gw - k) / 2).toFixed(1)}" y="${(5 + r * gh + (gh - k) / 2).toFixed(1)}" width="${k.toFixed(1)}" height="${k.toFixed(1)}" rx="1.4" fill="${P.panel2}" stroke="${P.info}" stroke-opacity=".55"/>`;
    }
  }
  s.innerHTML = body;
  return s;
}

// ------------------------------------------------------------------ the connection card

function codeBlock(code: string): HTMLElement {
  const [a, b] = code.split("-");
  const k = h("div", "k", [a ?? "", h("span", "dash", ["-"]), b ?? ""]);
  return h("div", "code", [k, h("div", "l", ["Also shown on every ZIGMon key"])]);
}

function timer(expires: number): HTMLElement {
  const bar = h("i");
  const words = h("span");
  const t = h("div", "timer", [ic("clock", "sm"), h("div", "bar", [bar]), words]);
  const tick = () => {
    const left = Math.max(0, Math.round(expires - Date.now() / 1000));
    bar.style.width = Math.min(100, (left / 900) * 100) + "%";
    words.textContent = Math.floor(left / 60) + ":" + String(left % 60).padStart(2, "0") + " left";
  };
  tick();
  t.dataset.expires = String(expires);
  return t;
}

function connectForm(st: Status | null): HTMLElement[] {
  const input = h("input", "in" + (connectError ? " bad" : "")) as HTMLInputElement;
  input.type = "url";
  input.placeholder = "https://zigmon.example.net";
  input.spellcheck = false;
  input.dataset.key = "address";
  input.value = addressDraft ?? st?.address ?? "";
  input.addEventListener("input", () => {
    addressDraft = input.value;
    connectError = "";
  });
  const go = () => {
    busy = true;
    connectError = "";
    toPlugin({ t: "connect", address: input.value });
    render();
  };
  input.addEventListener("keydown", (e) => {
    if (e.key === "Enter") go();
  });
  const b = btn(busy ? "Connecting…" : "Connect", "primary", "link", go, "connect");
  if (busy) b.disabled = true;
  const out: HTMLElement[] = [
    h("label", "f", ["Address of your ZIGMon dashboard"]),
    h("div", "row", [input, b]),
  ];
  if (connectError) out.push(h("div", "err", [connectError]));
  out.push(h("div", "note", [ic("info", "sm"), h("span", "", [
    "In ZIGMon, switch on ", h("b", "", ["Settings → Messages → Stream Deck → Allow Stream Deck control"]),
    " first. Connecting shows a code here and on your keys; approve it in ZIGMon.",
  ])]));
  return out;
}

function capsSummary(caps: Record<string, CapGrant>): HTMLElement {
  const wrap = h("div", "caps");
  let any = false;
  for (const [key, label, iconName, colour] of CAP_WORDS) {
    const g = caps[key];
    if (!g || !g.on) continue;
    any = true;
    const scope = key === "status" || key === "view" && g.all ? "" : g.all ? "all" : g.targets.length + (g.targets.length === 1 ? " item" : " items");
    const c = h("span", "cap", [ic(iconName, "sm"), label, scope ? h("span", "sc", [scope]) : null, g.hold ? ic("hand", "sm") : null]);
    c.style.setProperty("--c", colour);
    if (g.hold) c.title = "Hold the key 1.5 s to confirm";
    wrap.append(c);
  }
  if (!any) wrap.append(h("span", "cap off", [ic("lock", "sm"), "Nothing granted yet"]));
  return wrap;
}

function decksList(st: Status): HTMLElement {
  const list = h("div", "decks");
  for (const d of st.decks) {
    const tag = d.approved === true ? h("span", "tag ok", [ic("check", "sm"), "Approved"])
      : d.approved === false ? h("span", "tag warn", [ic("hourglass", "sm"), "Approve in ZIGMon"])
        : h("span", "tag mute", ["Not known yet"]);
    const here = d.id === deviceId;
    list.append(h("div", "deck", [
      deckPic(d.type, d.cols, d.rows),
      h("div", "grow", [h("div", "n", [d.name || DECK_TYPES[d.type] || "Stream Deck"]), h("div", "ty", [(DECK_TYPES[d.type] ?? "Stream Deck") + (d.cols && d.type !== 7 ? " · " + d.cols + "×" + d.rows : "") + (here ? " · this key" : "")]), tag]),
    ]));
  }
  if (st.decks.length === 0) list.append(h("div", "muted small", ["No Stream Deck is plugged in."]));
  return list;
}

function connectionCard(): HTMLElement {
  const st = status;
  const ph = PHASE[st?.phase ?? "setup"] ?? PHASE.setup!;
  const card = h("div", "card" + (ph.tone !== "mute" && ph.tone !== "ok" ? " tint-" + ph.tone : ""));
  const online = st?.phase === "online";
  const sub = online ? (st!.house || "ZIGMon") + (st!.zigmon ? " · ZIGMon " + st!.zigmon : "") : st?.message || (st?.address ? st.address : "ZIGMon for Stream Deck");
  const head = h("div", "head" + (online ? " collapse" : ""), [
    h("div", "mark " + (ph.tone === "mute" ? "" : ph.tone), [ic(ph.icon, "lg")]),
    h("div", "grow", [h("div", "t", [ph.title]), h("div", "s", [sub])]),
    h("span", "dot " + (ph.tone === "mute" ? "" : ph.tone)),
    online ? ic("down", "sm chev") : null,
  ]);
  card.append(head);
  if (online) {
    if (connOpen) card.classList.add("open");
    head.addEventListener("click", () => {
      connOpen = !connOpen;
      render();
    });
  }
  if (!st) {
    card.append(h("p", "muted small", ["Waiting for the plugin…"]));
    return card;
  }
  switch (st.phase) {
    case "setup":
    case "unpaired":
      card.append(...connectForm(st));
      break;
    case "pairing":
      if (st.pair) {
        card.append(codeBlock(st.pair.code));
        card.append(h("ol", "steps", [
          h("li", "", ["Open ZIGMon → ", h("b", "", ["Settings → Messages → Stream Deck"])]),
          h("li", "", ["Check the request shows ", h("b", "", [st.pair.code])]),
          h("li", "", ["Choose what this deck may do and ", h("b", "", ["Approve"])]),
        ]));
        card.append(timer(st.pair.expires));
      } else card.append(h("p", "muted", ["Asking ZIGMon for a code…"]));
      card.append(h("div", "btns", [btn("Cancel", "", "close", () => toPlugin({ t: "cancel" }))]));
      break;
    case "cert":
      if (st.cert) {
        const mismatch = st.cert.verdict === "pin-mismatch";
        card.append(h("p", "", [mismatch
          ? "The server shows a different certificate than the one you trusted. If ZIGMon's certificate was renewed, compare the new fingerprint with ZIGMon's Settings → Security; otherwise someone may be in the way."
          : "Windows does not trust this server's certificate (self-signed?). Compare its fingerprint with the one in ZIGMon before trusting it."]));
        const fpParts = st.cert.fingerprint.split(":");
        card.append(h("div", "fp", [0, 8, 16, 24].flatMap((i) => [fpParts.slice(i, i + 8).join(":"), i < 24 ? h("br") : ""])));
        const kv = h("dl", "kv", [
          h("dt", "", ["Issued to"]), h("dd", "", [st.cert.subject || "—"]),
          h("dt", "", ["Issued by"]), h("dd", "", [st.cert.issuer || "—"]),
          h("dt", "", ["Valid until"]), h("dd", "", [st.cert.validTo || "—"]),
          h("dt", "", ["For"]), h("dd", "", [st.cert.scope]),
        ]);
        card.append(kv);
        card.append(h("div", "btns", [
          btn("Trust this certificate", "warn", "shieldOk", () => toPlugin({ t: "pin", fingerprint: st.cert!.fingerprint })),
        ]));
        if (mismatch) card.append(h("div", "btns", [btn("Forget the old one", "danger", "trash", () => toPlugin({ t: "unpin" }))]));
      } else card.append(h("p", "muted", [st.message]));
      if (connectError) card.append(h("div", "err", [connectError]));
      card.append(h("div", "btns", [btn("Change address", "ghost", "edit", () => toPlugin({ t: "cancel" }))]));
      break;
    case "offline":
    case "connecting":
      if (st.retryInMs !== null) card.append(h("p", "muted small", ["Trying again in " + Math.ceil(st.retryInMs / 1000) + " s. Keys keep their last state until then."]));
      card.append(h("div", "btns", [btn("Try now", "", "refresh", () => toPlugin({ t: "retry" })), btn("Disconnect", "danger", "unlink", () => toPlugin({ t: "disconnect" }))]));
      break;
    case "off":
      card.append(h("p", "", ["The administrator has switched Stream Deck control off. In ZIGMon: ", h("b", "", ["Settings → Messages → Stream Deck → Allow Stream Deck control"]), "."]));
      card.append(h("div", "btns", [btn("Check again", "", "refresh", () => toPlugin({ t: "retry" })), btn("Disconnect", "danger", "unlink", () => toPlugin({ t: "disconnect" }))]));
      break;
    case "revoked":
    case "denied":
      card.append(h("p", "", [st.message]));
      card.append(...connectForm(st));
      break;
    case "online": {
      if (!connOpen) break;
      card.append(h("div", "facts", [
        h("div", "fact", [h("div", "a", ["House"]), h("div", "b", [st.house || "—"])]),
        h("div", "fact", [h("div", "a", ["ZIGMon"]), h("div", "b", [st.zigmon || "—"])]),
        h("div", "fact", [h("div", "a", ["Name in ZIGMon"]), h("div", "b", [st.install?.name || "—"])]),
        h("div", "fact", [h("div", "a", ["Items"]), h("div", "b", [String(st.items)])]),
      ]));
      card.append(h("div", "sep"));
      card.append(h("h2", "", [ic("deck", "sm"), "Stream Decks", h("span", "count", [String(st.decks.length)])]));
      card.append(decksList(st));
      card.append(h("div", "sep"));
      card.append(h("h2", "", [ic("key", "sm"), "Allowed by ZIGMon"]));
      card.append(capsSummary(st.install?.caps ?? {}));
      card.append(h("p", "muted small", ["Only what is allowed here can be used. The administrator changes it in ZIGMon → Settings → Messages → Stream Deck."]));
      card.append(h("div", "sep"));
      const addr = h("div", "muted small mono", [st.address]);
      card.append(addr);
      if (st.pinned) card.append(h("div", "muted small", [ic("shieldOk", "sm"), " Trusted certificate ", h("span", "mono", [st.pinned.slice(0, 23) + "…"])]));
      if (confirmDisconnect) {
        card.append(h("div", "note crit", [ic("alert", "sm"), "Forget this deck's key? You will need to pair again (and ZIGMon still lists it until revoked there)."]));
        card.append(h("div", "btns", [btn("Keep", "", null, () => { confirmDisconnect = false; render(); }), btn("Disconnect", "danger", "unlink", () => { confirmDisconnect = false; toPlugin({ t: "disconnect" }); })]));
      } else card.append(h("div", "btns", [btn("Disconnect", "danger", "unlink", () => { confirmDisconnect = true; render(); })]));
      break;
    }
  }
  return card;
}

function updateCard(): HTMLElement | null {
  const st = status;
  if (!st || (!st.update && st.updating.state === "idle")) return null;
  const u = st.updating;
  const tone = u.state === "failed" ? "tint-crit" : u.state === "done" ? "tint-ok" : "tint-info";
  const card = h("div", "card " + tone);
  const right = u.state === "working"
    ? h("span", "tag mute", [ic("hourglass", "sm"), "Working"])
    : u.state === "done" ? h("span", "tag ok", [ic("check", "sm"), "Opened"])
      : btn("Update", "primary", "download", () => toPlugin({ t: "update" }));
  card.append(h("div", "update", [
    tile("download", P.info),
    h("div", "grow", [
      h("div", "t", [st.update ? "Update to " + st.update.version : "Update"]),
      h("div", "muted small", [u.message || "Signed by ZIGMon's release key; checked before it is opened."]),
    ]),
    right,
  ]));
  return card;
}

// ------------------------------------------------------------------ the item picker

function itemColour(it: PiItem): string {
  return lookFor(it.kind, it.icon, it.on).accent;
}

function itemIcon(it: PiItem): string {
  const l = lookFor(it.kind, it.icon, it.on);
  return l.icon in ICONS || it.icon === "" ? l.icon : l.icon;
}

function highlight(text: string): (Node | string)[] {
  if (!query) return [text];
  const i = text.toLowerCase().indexOf(query.toLowerCase());
  if (i < 0) return [text];
  return [text.slice(0, i), h("mark", "", [text.slice(i, i + query.length)]), text.slice(i + query.length)];
}

function stateWord(it: PiItem): HTMLElement {
  if (!it.online) return h("span", "st", ["offline"]);
  if (it.on === true) return h("span", "st on", [it.valueText || "on"]);
  if (it.on === false) return h("span", "st", [it.valueText || "off"]);
  return h("span", "st", [it.valueText]);
}

/** (1.3) A new action that shows one of the house's summaries: no picking, just what it is and whether ZIGMon has it. */
function fixedCard(): HTMLElement {
  const card = h("div", "card");
  const [title, lede] = TITLES[KIND];
  const nt = NEW_TITLES[KIND as NewKind];
  card.append(h("h2", "", [ic(nt?.icon ?? "grid", "sm"), title, h("span", "count", ["1.3"])]));
  if (KIND === "sms") {
    const mode = String(settings.smsMode ?? "last");
    // three equal chips on one row (the full words as their tooltips)
    const [lab, wrap] = chips("What the key does", [["last", "Latest", "inbox"], ["compose", "Write", "send"], ["status", "Status", "bellOff"]], mode, "smsMode");
    wrap!.classList.add("trio");
    const tips = ["Show the latest SMS", "Write a new SMS", "Status & mute the alerts"];
    wrap!.querySelectorAll("button").forEach((b, i) => (b.title = tips[i]!));
    card.append(lab!, wrap!);
  }
  const st = status;
  const id = currentId();
  const it = items.find((i) => i.id === id);
  if (!st || st.phase !== "online") {
    card.append(h("div", "empty", [ic("link"), st && (st.phase === "offline" || st.phase === "connecting") ? "Waiting for ZIGMon…" : "Connect to ZIGMon above."]));
    return card;
  }
  const old = tooOld();
  if (old) {
    card.append(h("div", "note warn", [ic("download", "sm"), h("span", "", isHouseKind(KIND) ? ["Needs ", h("b", "", ["a newer ZIGMon"]), " (one with Security alerts, Power & cost and Gateway health). This one is " + old + ": the key says so until ZIGMon is updated."] : ["Needs ", h("b", "", ["ZIGMon " + NEEDS_ZIGMON]), " or newer. This one is " + old + ": the key says so until ZIGMon is updated."])]));
    return card;
  }
  if (!it) {
    card.append(h("div", "note", [ic("search", "sm"), KIND === "sms"
      ? "ZIGMon shows this deck no such SMS item: SMS may not be set up, or the administrator has not granted SMS (or status) to this deck."
      : "ZIGMon shows this deck no such item yet (none in the house, or not granted to this deck)."]));
    return card;
  }
  card.append(h("div", "picked", [
    tile(nt?.icon ?? itemIcon(it), autoColour("on", it)),
    h("div", "grow", [h("div", "n", [it.name]), h("div", "s", [it.valueText || kindWord(it.kind)])]),
    stateWord(it),
  ]));
  grantNotes(card, it);
  if (preview) {
    card.append(h("div", "sep"), h("div", "preview", [picture(preview, "", "preview"), h("div", "muted small", [lede])]));
  }
  return card;
}

/** (1.3) The grant of what a press does: an `act` grant (System) where the item has one, else the item's own. */
function pressGrant(it: PiItem): { allowed: boolean; hold: boolean; cap: string } {
  const a = KIND === "security" ? "ack" : (KIND === "sms" && settings.smsMode === "status") || KIND === "alerts" ? "mute" : "";
  const g = a ? it.act?.[a] : undefined;
  return g ? { allowed: g.allowed, hold: g.hold, cap: g.cap } : { allowed: it.allowed, hold: it.hold, cap: it.cap };
}

function grantNotes(card: HTMLElement, it: PiItem): void {
  if (KIND === "power" || KIND === "openings" || KIND === "batteries" || KIND === "zigbee" || KIND === "energy" || KIND === "gateways" || KIND === "radio" || KIND === "smoke") return;
  const g = pressGrant(it);
  if (KIND === "alerts") {
    // the count is seen; only the long press (hushing) needs a permission of its own
    card.append(g.allowed
      ? h("div", "note", [ic("hand", "sm"), "A quick press opens the alert in ZIGMon. Hold 1.5 s to mute the alert notifications for 1 hour (hold again to unmute) - the alerts are still recorded."])
      : h("div", "note warn", [ic("lock", "sm"), h("span", "", ["A quick press opens the alert in ZIGMon. Muting by a long press needs ", h("b", "", ["Hush the alerts"]),
        " for this deck in ZIGMon (Settings → Messages → Stream Deck → Permissions)."])]));
    return;
  }
  if (!g.allowed) card.append(h("div", "note crit", [ic("lock", "sm"), h("span", "", [g.cap === "system" && it.cap === "status"
    ? "This deck may watch it, but a press needs " : "ZIGMon does not allow this deck to use it. The administrator can grant it in ",
  h("b", "", [g.cap === "system" && it.cap === "status" ? "System" : "Settings → Messages → Stream Deck → Permissions"]),
  g.cap === "system" && it.cap === "status" ? " - for everything, or for " + it.id + " by name." : "."])]));
  else if (g.hold) card.append(h("div", "note warn", [ic("hand", "sm"), KIND === "security" || KIND === "sms"
    ? "Always held: keep the key (or the dial) pressed 1.5 s - it changes how the house behaves."
    : "ZIGMon asks for a confirmation: hold the key (or the dial) for 1.5 s - a ring fills while you hold."]));
}

function picker(): HTMLElement {
  if (FIXED_ITEM[KIND as NewKind] || KIND === "sms") return fixedCard();
  if (KIND === "computed") return builderCard();
  const card = h("div", "card");
  const [title, lede] = TITLES[KIND];
  const old = tooOld();
  if (old) {
    card.append(h("h2", "", [ic(NEW_TITLES[KIND as NewKind]?.icon ?? (isTvKind(KIND) ? TV_TITLES[KIND].icon : "grid"), "sm"), title]));
    card.append(h("div", "note warn", [ic("download", "sm"), isTvKind(KIND)
      ? h("span", "", ["Needs ", h("b", "", ["a ZIGMon with Samsung TVs"]), ". This one is " + old + ": the key says so until ZIGMon is updated."])
      : h("span", "", ["Needs ", h("b", "", ["ZIGMon " + NEEDS_ZIGMON]), " or newer. This one is " + old + ": the key says so until ZIGMon is updated."])]));
    return card;
  }
  card.append(h("h2", "", [ic(KIND === "reading" ? "gauge" : KIND === "status" ? "heart" : "grid", "sm"), title, catalogLoaded ? h("span", "count", [String(items.length)]) : null]));
  const chosen = items.find((i) => i.id === currentId());
  const st = status;
  if (!st || st.phase !== "online") {
    if (!catalogLoaded || items.length === 0) {
      card.append(h("div", "empty", [ic("link"), st && (st.phase === "offline" || st.phase === "connecting") ? "Waiting for ZIGMon…" : "Connect to ZIGMon above to choose."]));
      return card;
    }
  }
  if (settings.item && !pickerOpen) {
    const it = chosen;
    const row = h("div", "picked", [
      it ? tile(itemIcon(it), itemColour(it)) : tile("search", P.muted),
      h("div", "grow", [
        h("div", "n", [it ? it.name : String(settings.item)]),
        h("div", "s", [it ? [it.room, kindWord(it.kind)].filter(Boolean).join(" · ") : "Not shown to this deck by ZIGMon"]),
      ]),
      btn("Change", "", "edit", () => { pickerOpen = true; query = ""; render(); }, "change"),
    ]);
    card.append(row);
    if (it && !it.allowed) card.append(h("div", "note crit", [ic("lock", "sm"), h("span", "", ["ZIGMon does not allow this deck to control it. The administrator can grant it in ", h("b", "", ["Settings → Messages → Stream Deck → Permissions"]), "."])]));
    else if (it && it.hold) card.append(h("div", "note warn", [ic("hand", "sm"), "ZIGMon asks for a confirmation: hold the key (or the dial) for 1.5 s - a ring fills while you hold."]));
    if (preview) {
      const img = h("img") as HTMLImageElement;
      img.src = preview;
      img.alt = "";
      img.dataset.pic = "preview";
      card.append(h("div", "sep"), h("div", "preview", [img, h("div", "muted small", [lede])]));
    }
    return card;
  }
  card.append(h("p", "muted small", [lede]));
  const search = h("input", "in") as HTMLInputElement;
  search.type = "search";
  search.placeholder = "Search by name, room or kind";
  search.dataset.key = "search";
  search.value = query;
  search.addEventListener("input", () => {
    query = search.value;
    renderList();
  });
  const box = h("div", "search", [ic("search", "sm"), search]);
  card.append(box);
  const list = h("div", "list");
  list.id = "list";
  card.append(list);
  if (settings.item) card.append(h("div", "btns", [btn("Keep the current one", "ghost", "close", () => { pickerOpen = false; render(); })]));
  queueMicrotask(renderList);
  return card;
}

function kindWord(k: string): string {
  const w: Record<string, string> = {
    socket: "socket", light: "light", switch: "switch", dimmer: "dimmer", thermostat: "thermostat", cover: "blinds", scene: "scene",
    sequence: "sequence", group: "group of actions", rule: "rule", schedule: "schedule", message: "message", system: "system",
    sensor: "sensor", reading: "reading", status: "ZIGMon status", tv: "Samsung TV",
    power: "house power", security: "network security", heatgroup: "heating", away: "away / home", openings: "windows & doors",
    batteries: "batteries", zigbee: "Zigbee network", room: "room", sms: "SMS",
  };
  return w[k] ?? k;
}

function renderList(): void {
  const list = document.getElementById("list");
  if (!list) return;
  list.replaceChildren();
  const q = query.trim().toLowerCase();
  const hits = items.filter((i) => !q || [i.name, i.room ?? "", kindWord(i.kind), i.id].some((s) => s.toLowerCase().includes(q)));
  if (hits.length === 0) {
    list.append(h("div", "empty", [ic("search"), q ? "Nothing matches “" + query + "”" : "ZIGMon shows nothing of this kind to this deck."]));
    return;
  }
  const groups = new Map<string, PiItem[]>();
  for (const it of hits) {
    const r = it.room ?? "";
    if (!groups.has(r)) groups.set(r, []);
    groups.get(r)!.push(it);
  }
  const names = [...groups.keys()].sort((a, b) => (a === "" ? 1 : b === "" ? -1 : a.localeCompare(b)));
  for (const r of names) {
    const g = groups.get(r)!.sort((a, b) => Number(b.allowed) - Number(a.allowed) || a.name.localeCompare(b.name));
    list.append(h("div", "room", [ic(r ? "door" : "grid", "sm"), r || "Elsewhere", h("span", "c", [String(g.length)])]));
    for (const it of g) {
      const o = h("div", "opt" + (it.id === settings.item ? " sel" : "") + (it.allowed ? "" : " locked"), [
        tile(itemIcon(it), it.allowed ? itemColour(it) : P.muted, true),
        h("div", "grow", [h("div", "n", highlight(it.name)), h("div", "s", [kindWord(it.kind)])]),
        stateWord(it),
        !it.allowed ? h("span", "badge", [ic("lock", "sm")]) : it.hold ? h("span", "badge hold", [ic("hand", "sm")]) : null,
      ]);
      o.title = it.allowed ? (it.hold ? "Hold to confirm" : "") : "Not allowed by ZIGMon for this deck";
      o.addEventListener("click", () => {
        pickerOpen = false;
        preview = "";
        saveSettings({ item: it.id });
      });
      list.append(o);
    }
  }
}

// ------------------------------------------------------------------ (1.3) Computed: the builder

/** The builder's choice while nothing that exists is picked yet (once one is, the key's item says it). */
let calcDraft: CalcChoice = NO_CHOICE;

/** The computed values ZIGMon offers this deck. */
function calcItems(): CalcEntry[] {
  return calcEntries(items);
}

/** What the builder shows as chosen: the key's item, else the choice so far. */
function calcChoice(entries: CalcEntry[]): CalcChoice {
  const cur = typeof settings.item === "string" ? entries.find((e) => e.id === settings.item) : undefined;
  return cur ? choiceOf(cur) : calcDraft;
}

/** A choice made: the nearest item that exists becomes the key's. */
function calcPick(entries: CalcEntry[], patch: Partial<CalcChoice>): void {
  const next = pick(entries, calcChoice(entries), patch);
  calcDraft = next;
  const e = entries.find((x) => x.metric === next.metric && x.fn === next.fn && x.scope.place === next.place && x.scope.kind === next.kind && x.scope.room === next.room);
  if (e && e.id !== settings.item) {
    preview = "";
    saveSettings({ item: e.id });
  } else render();
}

/** A chip of the builder: on when chosen, greyed out and not pressable when the catalogue has nothing for it. */
function bchip(word: string, iconName: string | null, on: boolean, enabled: boolean, click: () => void, key: string): HTMLButtonElement {
  const c = h("button", "chip" + (on ? " on" : "") + (enabled ? "" : " off"), [iconName ? ic(iconName, "sm") : null, word]);
  c.type = "button";
  c.dataset.key = key;
  c.disabled = !enabled;
  c.setAttribute("aria-pressed", on ? "true" : "false");
  if (!enabled) c.title = "ZIGMon computes no such value here";
  c.addEventListener("click", click);
  return c;
}

function builderCard(): HTMLElement {
  const card = h("div", "card builder");
  const [title, lede] = TITLES.computed;
  const old = tooOld();
  const entries = catalogLoaded ? calcItems() : [];
  card.append(h("h2", "", [ic("sigma", "sm"), title, entries.length ? h("span", "count", [String(entries.length)]) : h("span", "count", ["1.3"])]));
  const st = status;
  if (!st || st.phase !== "online") {
    card.append(h("div", "empty", [ic("link"), st && (st.phase === "offline" || st.phase === "connecting") ? "Waiting for ZIGMon…" : "Connect to ZIGMon above to choose."]));
    return card;
  }
  if (old) {
    card.append(h("div", "note warn", [ic("download", "sm"), h("span", "", ["Needs ", h("b", "", ["ZIGMon " + NEEDS_ZIGMON]), " or newer, which computes these values. This one is " + old + ": the key says so until ZIGMon is updated."])]));
    return card;
  }
  if (!entries.length) {
    card.append(h("div", "note", [ic("search", "sm"), catalogLoaded
      ? "ZIGMon offers this deck no computed values: none can be made from what the house has, or the administrator has not granted them (Settings → Stream Deck → Permissions → Computed)."
      : "Asking ZIGMon what it computes…"]));
    return card;
  }
  card.append(h("p", "muted small", [lede]));
  const c = calcChoice(entries);
  const v = builderView(entries, c);
  // Popular: one click
  card.append(h("label", "f", ["Popular"]));
  const pop = h("div", "presets");
  for (const p of CALC_PRESETS) {
    const id = presetId(entries, p);
    const e = id ? entries.find((x) => x.id === id) : undefined;
    const b = h("button", "preset" + (id && id === settings.item ? " on" : "") + (id ? "" : " off"), [
      ic(p.icon, "pi"), h("span", "pn", [p.name]),
    ]);
    b.style.setProperty("--c", id ? calcLook(e).accent : P.muted);
    b.type = "button";
    b.dataset.key = "preset:" + p.key;
    b.disabled = !id;
    b.title = id ? e!.name : "ZIGMon computes no such value here";
    b.addEventListener("click", () => {
      if (!e) return;
      calcDraft = choiceOf(e);
      preview = "";
      saveSettings({ item: e.id });
    });
    pop.append(b);
  }
  card.append(pop);
  card.append(h("div", "sep"));
  // What
  card.append(h("label", "f", [h("span", "step", ["1"]), "What"]));
  const mg = h("div", "metrics");
  for (const m of v.metrics) {
    const w = METRIC_WORDS[m.id];
    const on = c.metric === m.id;
    const b = h("button", "metric" + (on ? " on" : "") + (m.enabled ? "" : " off"), [ic(w.icon), h("span", "", [w.word])]);
    b.type = "button";
    b.dataset.key = "metric:" + m.id;
    b.disabled = !m.enabled;
    b.style.setProperty("--c", w.accent);
    b.style.setProperty("--cb", rgba(w.accent, 0.14));
    b.setAttribute("aria-pressed", on ? "true" : "false");
    if (!m.enabled) b.title = "Nothing in the house reports it";
    b.addEventListener("click", () => calcPick(entries, { metric: m.id }));
    mg.append(b);
  }
  card.append(mg);
  if (c.metric) {
    // How
    card.append(h("label", "f", [h("span", "step", ["2"]), "How"]));
    card.append(h("div", "chips", v.fns.map((f) => bchip(fnWord(f.id, c.metric), null, c.fn === f.id, f.enabled, () => calcPick(entries, { fn: f.id }), "fn:" + f.id))));
    // Where
    card.append(h("label", "f", [h("span", "step", ["3"]), "Where"]));
    const scoped = c.kind !== null || c.room !== null;
    card.append(h("div", "chips", v.places.map((p) => bchip(PLACE_WORDS[p.id].word, PLACE_WORDS[p.id].icon, !scoped && c.place === p.id, p.enabled, () => calcPick(entries, { place: p.id }), "place:" + p.id))));
    const kinds = v.kinds.filter((k) => k.id === null || k.enabled);
    if (kinds.length > 1) {
      card.append(h("label", "f lv2", ["Of what kind"]));
      card.append(h("div", "chips", v.kinds.map((k) => bchip(k.id ? KIND_WORDS[k.id].word : "Any kind", k.id ? KIND_WORDS[k.id].icon : null, c.kind === k.id && (k.id !== null || c.room !== null), k.enabled, () => calcPick(entries, { kind: k.id }), "kind:" + (k.id ?? "any")))));
    }
    const rooms = v.rooms.filter((r) => r.id !== null);
    if (rooms.length) {
      card.append(h("label", "f lv2", ["In which room"]));
      card.append(h("div", "chips", v.rooms.map((r) => bchip(r.name, r.id ? "door" : null, c.room === r.id && (r.id !== null || c.kind !== null), r.enabled, () => calcPick(entries, { room: r.id }), "room:" + (r.id ?? "any")))));
    }
  }
  // the result: the item it is, and what it says now
  const it = items.find((i) => i.id === settings.item);
  const e = v.item ?? (it ? entries.find((x) => x.id === it.id) ?? null : null);
  card.append(h("div", "sep"));
  if (e && it) {
    const look = calcLook(e);
    card.append(h("div", "picked result", [
      tile(look.icon, look.accent),
      h("div", "grow", [h("div", "n", [it.name]), h("div", "s", [fnWord(e.fn, e.metric) + " · " + METRIC_WORDS[e.metric].word + " · " + scopeWords(e.scope, e.room)])]),
      h("span", "st on big", [it.online ? it.valueText || "—" : "no value"]),
    ]));
    if (preview) card.append(h("div", "preview", [picture(preview, "", "preview"), h("div", "muted small", ["The key, live. Look, colours, thresholds and decimals are below, as for a Reading."])]));
  } else if (typeof settings.item === "string" && settings.item) {
    card.append(h("div", "note", [ic("search", "sm"), "ZIGMon no longer offers " + settings.item + " to this deck. Choose again above."]));
  } else {
    card.append(h("div", "note", [ic("sigma", "sm"), "Pick a popular one, or what to compute: the choices that ZIGMon cannot make here are greyed out."]));
  }
  return card;
}

// ------------------------------------------------------------------ per-action options


/** (1.3.3) What a light can do, as the Light key's choices need it: brightness, white, colour, its modes. */
function lightAttrsPi(it: PiItem | null | undefined) {
  const at = it?.attrs ?? [];
  return {
    bright: at.some((a) => a.type === "number" && /bright|level|dim/i.test(a.key)),
    ct: at.some((a) => a.type === "number" && /^colou?r_?temp/i.test(a.key)),
    hue: at.some((a) => a.type === "number" && /^hue$/i.test(a.key)),
    color: at.some((a) => /^colou?r$/i.test(a.key) && a.type !== "number"),
    modes: at.find((a) => a.type === "enum" && /^mode$/i.test(a.key))?.values ?? [],
    assumed: it?.assumed === true,
  };
}

/** (1.3.3) A few colours to pick for a Set colour key, each its own chip. */
function colourChips(current: string): HTMLElement[] {
  const cs: [string, string][] = [["#FF0000", "Red"], ["#FF8800", "Orange"], ["#FFD000", "Yellow"], ["#00C000", "Green"], ["#00C8FF", "Cyan"],
    ["#0040FF", "Blue"], ["#A000FF", "Purple"], ["#FF40B0", "Pink"]];
  const wrap = h("div", "chips");
  for (const [v, word] of cs) {
    const c = h("button", "chip" + (current.toUpperCase() === v ? " on" : ""), [h("span", "swatch"), word]);
    (c.firstChild as HTMLElement).style.cssText = "display:inline-block;width:12px;height:12px;border-radius:3px;margin-right:6px;background:" + v;
    c.type = "button";
    c.addEventListener("click", () => saveSettings({ lightColor: v }));
    wrap.append(c);
  }
  return [h("label", "f", ["Colour"]), wrap];
}

/** (1.4.3) Heating look: the key's own look, or one of the twenty, each drawn with the room as it is now. */
function heatLookSection(pics: { id: number; image: string }[]): HTMLElement[] {
  const cur = typeof settings.heatLook === "number" ? settings.heatLook : 0;
  const grid = h("div", "looks");
  const own = h("button", "look" + (cur === 0 ? " sel" : ""), [picture(preview || pics[0]!.image, "", cur === 0 ? "preview" : undefined), h("span", "", ["As the look above"])]);
  own.type = "button";
  own.title = "The key's own look, chosen above";
  own.addEventListener("click", () => saveSettings({ heatLook: undefined }));
  grid.append(own);
  for (const p of pics) {
    const name = HEAT_LOOKS[p.id - 1] ?? String(p.id);
    const b = h("button", "look" + (p.id === cur ? " sel" : ""), [picture(p.image, "", "heat:" + p.id), h("span", "", [`${p.id}. ${name}`])]);
    b.type = "button";
    b.title = `${p.id}. ${name} - the room, its mode now, how far its valves are open, its temperature behind`;
    b.addEventListener("click", () => saveSettings({ heatLook: p.id }));
    grid.append(b);
  }
  return [h("h2", "", [ic("flame", "sm"), "Heating look", h("span", "count", [cur ? HEAT_LOOKS[cur - 1] ?? "" : "Off"])]), grid,
    h("div", "note", [ic("info", "sm"), h("span", "", ["For a heated room: its name, the mode on now (eco, max...), how far its valves are open and its temperature behind. Off by default."])])];
}

function chips(label: string, options: [string, string, string?][], current: string | undefined, key: string): HTMLElement[] {
  const wrap = h("div", "chips");
  for (const [v, word, iconName] of options) {
    const c = h("button", "chip" + (current === v ? " on" : ""), [iconName ? ic(iconName, "sm") : null, word]);
    c.type = "button";
    c.addEventListener("click", () => saveSettings({ [key]: chipValue(key, v) }));
    wrap.append(c);
  }
  return [h("label", "f", [label]), wrap];
}

/** (1.3) Which values Next mode / Next preset goes round: every one (none ticked) or only those ticked. */
function ringChooser(values: readonly string[], words: Record<string, [string, string]>): HTMLElement[] {
  if (values.length < 3) return [];
  const chosen = (settings.cycleOnly as string | undefined ?? "").split(",").filter((w) => values.includes(w));
  const wrap = h("div", "chips");
  for (const v of values) {
    const on = chosen.includes(v);
    const c = h("button", "chip" + (on ? " on" : ""), [ic(on ? "check" : words[v]?.[1] ?? "refresh", "sm"), words[v]?.[0] ?? v]);
    c.type = "button";
    c.setAttribute("aria-pressed", on ? "true" : "false");
    c.addEventListener("click", () => {
      const next = on ? chosen.filter((w) => w !== v) : values.filter((w) => w === v || chosen.includes(w));
      saveSettings({ cycleOnly: next.length ? next.join(",") : undefined });
    });
    wrap.append(c);
  }
  const all = h("button", "chip" + (chosen.length === 0 ? " on" : ""), [ic("refresh", "sm"), "All of them"]);
  (all as HTMLButtonElement).type = "button";
  all.addEventListener("click", () => saveSettings({ cycleOnly: undefined }));
  wrap.prepend(all);
  return [h("label", "f", ["Go round only these"]), wrap];
}

function numberField(label: string, key: string, placeholder: string, step = "any"): HTMLElement {
  const i = h("input", "in") as HTMLInputElement;
  i.type = "number";
  i.step = step;
  i.placeholder = placeholder;
  i.dataset.key = key;
  const v = settings[key];
  i.value = v === undefined || v === null ? "" : String(v);
  i.addEventListener("change", () => saveSettings({ [key]: i.value === "" ? undefined : Number(i.value) }));
  return h("div", "", [h("label", "f", [label]), i]);
}

function toggle(label: string, key: string, def: boolean): HTMLElement {
  const on = settings[key] === undefined ? def : settings[key] === true;
  const s = h("div", "switch" + (on ? " on" : ""), [h("span", "", [label]), h("span", "k")]);
  s.addEventListener("click", () => saveSettings({ [key]: !on }));
  return s;
}

function optionsCard(): HTMLElement | null {
  const it = items.find((i) => i.id === currentId());
  const card = h("div", "card");
  card.append(h("h2", "", [ic("gear", "sm"), "Options"]));
  const press = settings.press as string | undefined;
  switch (KIND) {
    case "control": {
      const acts = (it?.actions ?? ["toggle", "on", "off"]).filter((a) => a !== "set" && a !== "step" && a !== "ack" && a !== "mute" && a !== "unmute");
      const words: Record<string, [string, string]> = {
        toggle: ["Toggle", "switch"], on: ["Turn on", "power"], off: ["Turn off", "power"], run: ["Run", "play"], open: ["Open", "blindsUp"], close: ["Close", "blindsDown"], stop: ["Stop", "stop"],
        unlock: ["Unlock", "lock"], lock: ["Lock", "lock"], refresh: ["Refresh", "refresh"], press: ["Press", "play"],
        timer: ["Timer", "stopwatch"],
      };
      if (acts.length) card.append(...chips("A press of the key / dial", acts.map((a) => [a, words[a]?.[0] ?? a, words[a]?.[1]] as [string, string, string?]), press ?? acts[0], "press"));
      // (1.3, ZIGMon 5.59.4) Timer: on for the minutes, a press again turns it off (and the timer with it)
      if (press === "timer" && it?.actions.includes("timer")) card.append(...minutesChooser());
      if (it?.attrs.some((a) => a.type === "number")) card.append(numberField("Dial: change per click (empty = automatic)", "step", "auto"));
      break;
    }
    case "reading":
    case "computed": {
      card.append(...chips("Decimals", [["-1", "As ZIGMon"], ["0", "0"], ["1", "0.0"], ["2", "0.00"]], String(settings.decimals ?? -1), "decimals"));
      card.append(h("label", "f", ["Colours: amber and red outside these"]));
      card.append(h("div", "grid2", [numberField("Amber below", "warnBelow", "—"), numberField("Amber above", "warnAbove", "—"), numberField("Red below", "critBelow", "—"), numberField("Red above", "critAbove", "—")]));
      break;
    }
    case "thermostat": {
      card.append(...chips("Push the dial / press the key", [["mode", "Next mode", "refresh"], ["preset", "Next preset", "layers"], ["pick", "Pick, hold to set", "hand"], ["boost", "Boost", "flame"], ["details", "Show details (3 s)", "info"]], press ?? "mode", "press"));
      // (1.4.2) Pick, hold to set: a press offers the next mode over the key, more presses the ones after, a hold sets it
      if (press === "pick") {
        card.append(...chips("The mode offered stays", [["3", "3 s"], ["5", "5 s"], ["8", "8 s"], ["12", "12 s"], ["20", "20 s"]], String(settings.pickSeconds ?? 5), "pickSeconds"));
        card.append(h("div", "note", [ic("info", "sm"), "A press shows the next mode over the whole key, each press the one after. Hold the key (about a second) to set the one shown; let it be and the key goes back after the seconds above, nothing changed. On a dial: turn it to go round, hold the push to set."]));
      }
      const modes = it?.attrs.find((a) => a.type === "enum" && /mode/i.test(a.key))?.values ?? [];
      const words: Record<string, [string, string]> = {
        plan: ["Plan", "calendar"], comfort: ["Comfort", "sun"], eco: ["Eco", "leaf"], night: ["Night", "moon"], max: ["Max", "flame"], off: ["Off", "power"], manual: ["By hand", "hand"],
      };
      const set = modes.filter((m) => m in words);
      if (set.length) card.append(...chips("…or set one mode", set.map((m) => ["set:" + m, words[m]![0], words[m]![1]] as [string, string, string]), press, "press"));
      // (1.3) Next mode / Next preset may go round a chosen few only
      const ringOf = (press ?? "mode") === "preset"
        ? it?.attrs.find((a) => a.type === "enum" && /preset/i.test(a.key))?.values ?? modes
        : modes.length ? modes : it?.attrs.find((a) => a.type === "enum" && /preset/i.test(a.key))?.values ?? [];
      if ((press ?? "mode") === "mode" || press === "preset" || press === "pick") card.append(...ringChooser(ringOf, words));
      // (1.4.2) on a key: the dial, or the room's mode big as a Reading of it shows it
      card.append(...chips("The key shows", [["dial", "Dial", "gauge"], ["mode", "Mode, big", "thermo"]], settings.thermoShow === "mode" ? "mode" : "dial", "thermoShow"));
      if (set.length) card.append(h("div", "note", [ic("info", "sm"), settings.cycleOnly ? "Next mode goes round only the ones ticked above, in this order. Turning the dial sets the room by hand, as the dashboard's slider does." : "Next mode goes round all of them, Plan and By hand included - or tick a few above to go round only those. Turning the dial sets the room by hand, as the dashboard's slider does."]));
      card.append(...chips("Setpoint per click", [["0.1", "0.1°"], ["0.5", "0.5°"], ["1", "1°"]], String(settings.step ?? "0.5"), "step"));
      card.append(h("div", "note", [ic("info", "sm"), "Touch the strip for boost (when the thermostat has one)."]));
      break;
    }
    case "dimmer": {
      // (1.3.3) what a press does - beyond on/off, a step or one value - and, on a dial, what it turns and its push
      const la = lightAttrsPi(it);
      const presses: [string, string, string?][] = [["toggle", "On / off", "switch"], ["on", "Turn on", "power"], ["off", "Turn off", "power"]];
      if (la.bright) presses.push(["brighter", "Brighter", "sun"], ["dimmer", "Dimmer", "sun"], ["full", "Full", "sun"], ["setbright", "Set brightness", "dial"]);
      if (la.ct) presses.push(["warmer", "Warmer", "thermo"], ["cooler", "Cooler", "thermo"], ["setct", "Set white", "thermo"]);
      if (la.hue || la.color) presses.push(["setcolor", "Set colour", "drop"]);
      if (la.modes.includes("night")) presses.push(["night", "Night light", "moon"]);
      if (la.modes.includes("white")) presses.push(["white", "White", "bulb"]);
      const press0 = presses.some((p) => p[0] === press) ? press : "toggle";
      card.append(...chips("A press of the key", presses, press0, "press"));
      if (press0 === "setbright") card.append(...chips("Brightness", [["10", "10%"], ["25", "25%"], ["50", "50%"], ["75", "75%"], ["100", "100%"]], String(settings.lightBright ?? 50), "lightBright"));
      if (press0 === "setct") card.append(...chips("White", [["2700", "2700 K warm"], ["3000", "3000 K"], ["4000", "4000 K"], ["5000", "5000 K"], ["6500", "6500 K cold"]], String(settings.lightKelvin ?? 3000), "lightKelvin"));
      if (press0 === "setcolor") card.append(...colourChips(String(settings.lightColor ?? "#FF0000")));
      const dials: [string, string, string?][] = [["brightness", "Brightness", "sun"]];
      if (la.ct) dials.push(["ct", "Colour temperature", "thermo"]);
      if (la.hue) dials.push(["hue", "Colour", "drop"]);
      if (dials.length > 1) card.append(...chips("On a dial: turning changes", dials, String(settings.lightDial ?? "brightness"), "lightDial"));
      const pushes: [string, string, string?][] = [["toggle", "On / off", "switch"], ["full", "Full", "sun"]];
      if (dials.length > 1) pushes.push(["cycle", "Brightness → white → colour", "refresh"]);
      if (la.modes.includes("night")) pushes.push(["night", "Night light", "moon"]);
      card.append(...chips("On a dial: a push", pushes, String(settings.lightPush ?? "toggle"), "lightPush"));
      card.append(...chips("Brightness per click", [["1", "1%"], ["5", "5%"], ["10", "10%"], ["20", "20%"]], String(settings.step ?? "5"), "step"));
      if (la.assumed) card.append(h("div", "note", [ic("info", "sm"), "This lamp does not report its state: ZIGMon assumes it from what was sent and what its own remote was heard to send. Its value shows as ~47%; steps move the assumed value."]));
      card.append(h("div", "note", [ic("dial", "sm"), "On a Stream Deck +: turn for the brightness (or as chosen), push as chosen, touch the strip to switch it on or off."]));
      break;
    }
    case "blinds":
      card.append(...chips("Push the dial / press the key", [["openclose", "Open / close", "blinds"], ["stop", "Stop", "stop"], ["open", "Open", "blindsUp"], ["close", "Close", "blindsDown"]], press ?? "openclose", "press"));
      card.append(...chips("Position per click", [["5", "5%"], ["10", "10%"], ["20", "20%"], ["25", "25%"]], String(settings.step ?? "10"), "step"));
      break;
    case "scene":
      // (1.3) ZIGMon 5.59.4: a scene is switched as a switch too
      if (it && it.actions.includes("toggle"))
        card.append(...chips("A press of the key / dial", [["run", "Run", "play"], ["toggle", "Toggle", "switch"], ["on", "Turn on", "power"], ["off", "Turn off", "power"]],
          press ?? "run", "press"));
      break;
    case "status":
      break;
    // (1.3, ZIGMon 5.59.4)
    case "power":
      card.append(h("div", "note", [ic("info", "sm"), "On a Stream Deck +, turn the dial for 1 h, 6 h, 24 h or 7 days; the key keeps the span chosen under Look."]));
      break;
    case "energy":
      card.append(h("div", "note", [ic("info", "sm"), "A press shows today: kWh since midnight from the plugs' meters and its cost at the price per kWh set in ZIGMon (Settings → Energy & charts). A press again goes back to the power now."]));
      break;
    case "smoke":
      card.append(h("div", "note", [ic("info", "sm"), "Every smoke, gas and carbon monoxide detector ZIGMon hears (5.79 or newer). Red: an alarm, with the detector's name. Orange: a detector offline. Green: all clear. A press asks again; set it to open the desktop app's Smoke detectors window instead."]));
      break;
    case "radio":
      card.append(h("div", "note", [ic("info", "sm"), "From the ESP32 gateways' EFR32 radio: its Zigbee monitor and Interference guard (switch them on in the gateway). Red: jamming. Orange: interference on the Zigbee channel, the network open for joining, or a device it does not know. A press shows the quietest channel."]));
      break;
    case "gateways":
      card.append(h("div", "note", [ic("info", "sm"), "Red: a gateway offline, another certificate, or its radio down. Orange: not reached yet, stale, reconnecting, an update failed or waiting, low memory, weak Wi-Fi. A press shows each problem gateway by name for about 5 s."]));
      break;
    case "security":
      card.append(h("div", "note", [ic("hand", "sm"), "A held press (1.5 s) acknowledges the latest alert, as the dashboard's “seen” does; older ones stay. It needs System for this deck in ZIGMon."]));
      break;
    case "heatgroup": {
      const modes = it?.attrs.find((a) => a.type === "enum" && /mode/i.test(a.key))?.values ?? ["plan", "comfort", "eco", "night", "max", "off", "manual"];
      const set = modes.filter((m) => m in MODE_CHIPS);
      card.append(...chips("A press of the key / dial", [["mode", "Next mode", "refresh"], ...set.map((m) => ["set:" + m, MODE_CHIPS[m]![0], MODE_CHIPS[m]![1]] as [string, string, string])], press ?? "mode", "press"));
      if ((press ?? "mode") === "mode") card.append(...ringChooser(modes, MODE_CHIPS));
      card.append(h("div", "note", [ic("info", "sm"), "Every heated room gets the mode, one after another. Next mode is sent once the presses stop (from Mixed it starts at Plan); turning the dial steps it too."]));
      break;
    }
    case "away":
      card.append(awayExtras());
      break;
    case "timer":
      card.append(...minutesChooser());
      card.append(h("div", "note", [ic("info", "sm"), "A press turns it on now and ZIGMon turns it off after the minutes - even if this PC sleeps. A press while it runs turns it off at once. On a dial: turn for the minutes, push to start."]));
      break;
    case "room":
      card.append(h("div", "note", [ic("dial", "sm"), "On a Stream Deck +, turn the dial through the room's items; the strip shows the one chosen, and a push switches or runs it - each by its own permission and hold."]));
      break;
    // (1.3.2) the TVs (1.3.3: a Samsung, an Apple TV or an LG - the keys each has)
    case "tvpower":
      card.append(...chips("A press of the key / dial", it?.tv?.brand === "apple" ? [["toggle", "Wake / sleep", "power"], ["on", "Wake", "power"], ["off", "Sleep", "power"]]
        : [["toggle", "On / off", "power"], ["on", "Turn on", "power"], ["off", "Turn off", "power"]], String(settings.tvPower ?? "toggle"), "tvPower"));
      card.append(h("div", "note", [ic("info", "sm"), it?.tv?.brand === "apple"
        ? "ZIGMon wakes an Apple TV and puts it to sleep over its own network connection. The key shows On or Asleep, and the app ZIGMon started."
        : "ZIGMon turns a TV that is off on with Wake-on-LAN (the TV must allow it), and off with its power key. The key shows On, Standby or Off, and the app in front."]));
      break;
    case "tvkey":
      card.append(...tvKeyPicker(it?.tv ?? undefined));
      card.append(toggle("Held down, repeat it (the volume, the channel, the arrows)", "tvRepeat", true));
      break;
    case "tvapp":
      card.append(...tvAppPicker(it));
      break;
    case "tvremote":
      card.append(...tvPushChips(it?.tv ?? undefined));
      card.append(...tvPadPicker(it?.tv ?? undefined));
      card.append(toggle("Held down, repeat it (the volume, the channel, the arrows)", "tvRepeat", true));
      card.append(h("div", "note", [ic("dial", "sm"), "On a Stream Deck +: turn for the volume, push as chosen above, touch the strip to turn the TV on or off. On keys: put five TV Remote keys in a cross - Up, Left, OK, Right, Down - and they draw one d-pad."]));
      break;
    case "sms": {
      const mode = String(settings.smsMode ?? "last");
      if (mode === "compose") card.append(...recipients());
      if (mode === "status") {
        card.append(...chips("A held press mutes the alerts for", [["15", "15 min"], ["30", "30 min"], ["60", "1 h"], ["120", "2 h"], ["240", "4 h"]], String(settings.muteMinutes ?? 60), "muteMinutes"));
        card.append(h("div", "note", [ic("bellOff", "sm"), "While muted, ZIGMon sends no alert by any road (the events still record everything). A held press while muted unmutes. It needs System for this deck."]));
      } else card.append(h("div", "note", [ic("deck", "sm"), "ZIGMon hands this to the desktop app linked to this Stream Deck (Settings → Messages → Stream Deck). When none is running, the key says so."]));
      break;
    }
  }
  // (1.3.6) a press may open the key's window in ZIGMon Notifier on this computer instead (off unless chosen)
  if (opensApp(KIND)) card.append(...appPressChooser());
  if (KIND !== "reading" && KIND !== "computed" && KIND !== "status" && KIND !== "power" && KIND !== "openings" && KIND !== "batteries" && KIND !== "zigbee" && KIND !== "alerts" && KIND !== "energy" && KIND !== "gateways" && !(KIND === "security" || (KIND === "sms" && settings.smsMode === "status"))) card.append(holdSwitch(it));
  if ((KIND === "control" || KIND === "dimmer" || KIND === "timer") && it && it.cap === "switch") card.append(byHandSwitch());
  if (KIND === "control" && it && it.cap === "switch" && (it.actions.includes("timer") || it.actions.includes("toggle"))) card.append(...longPressSwitch());
  // (1.3.4) every key that sends something on a press: Ignore repeated presses (off unless switched on)
  if (!(["reading", "computed", "status", "power", "openings", "batteries", "zigbee"] as Kind[]).includes(KIND)) card.append(...debounceSwitch());
  if (card.childElementCount <= 1) return null;
  return card;
}

// ------------------------------------------------------------------ (1.3.6) a press opens the app's window

/** What a press does: as always (the default), or open the key's window in ZIGMon Notifier - pressed again, it closes. */
function appPressChooser(): HTMLElement[] {
  const tv = APP_TV_KINDS.has(KIND);
  const app = settings.onPress === "app";
  const wrap = h("div", "chips");
  const same = h("button", "chip" + (app ? "" : " on"), [ic("check", "sm"), tv ? "Send to the TV" : "As it always did"]);
  const open = h("button", "chip" + (app ? " on" : ""), [ic("deck", "sm"), tv ? "Open its remote in ZIGMon app" : "Open in ZIGMon app"]);
  (same as HTMLButtonElement).type = (open as HTMLButtonElement).type = "button";
  same.dataset.key = "onPress-default";
  open.dataset.key = "onPress-app";
  same.addEventListener("click", () => saveSettings({ onPress: undefined }));
  open.addEventListener("click", () => saveSettings({ onPress: "app" }));
  wrap.append(same, open);
  const out: HTMLElement[] = [h("label", "f", ["A press of the key"]), wrap];
  if (app && APP_TOPIC_CHOOSABLE.has(KIND)) {
    out.push(...chips(KIND === "zigbee" || KIND === "energy" ? "What it opens" : "The window it opens",
      topicChoices(KIND).map((t) => [t, appTopicChoiceWord(KIND, t)] as [string, string]),
      String(topicFor(KIND, settings.appTopic)), "appTopic"));
    if (KIND === "energy" && topicFor(KIND, settings.appTopic) === "energy")
      out.push(h("div", "note", [ic("bolt", "sm"), "Energy & prices: today, this month and this year in kWh and money, where the month is heading, the sockets that used the most and the spot price's cheapest hours. It needs ZIGMon Notifier 1.7.0 or newer and its key's Energy & prices in ZIGMon (Settings → Messages → Desktop app)."]));
  }
  if (app) {
    out.push(h("div", "note", [ic("deck", "sm"), h("span", "", [tv
      ? "A press opens this TV's own remote in ZIGMon Notifier on this computer; pressed again while it is in front, it closes. The app needs "
      : "A press opens " + (APP_TOPIC_WORDS[topicFor(KIND, settings.appTopic) ?? "security"]) + " in ZIGMon Notifier on this computer; pressed again while it is in front, it closes. The app needs ",
    h("b", "", [tv ? "TV remote" : "Topic windows"]), " for its key in ZIGMon (Settings → Messages → Desktop app). Only this computer is asked - nothing goes over the network. A dot in the key's corner says its window is open."])]));
  }
  return out;
}

/** The words of a choosable key's window chips. */
function appTopicChoiceWord(kind: string, t: AppTopic): string {
  if (kind === "zigbee") return t === "zigbeemap" ? "Network map" : "Device list";
  if (kind === "energy") return t === "energy" ? "Energy & prices" : "Power now";
  return APP_TOPIC_WORDS[t];
}

// ------------------------------------------------------------------ (1.3.2) the TV pickers

let keyQuery = "";

/** TV Key: every key of the remote with its name and icon, searchable, grouped; the one chosen marked. */
/** (1.3.3) A dial's push: the pushes this TV has (an Apple TV: no mute; Select, Home, Play / Pause). */
function tvPushChips(tv: TvInfo | undefined): HTMLElement[] {
  const words: Record<string, [string, string]> = {
    mute: ["Mute", "mute"], ok: [tv?.brand === "apple" ? "Select" : "OK", "okKey"], home: ["Home", "home"], play: ["Play", "play"], playpause: ["Play / Pause", "play"],
  };
  const have = dialPushesFor(tv);
  const cur = String(settings.tvPush ?? (have.includes("mute") ? "mute" : "playpause"));
  return chips("On a dial: a push", have.map((p) => [p, words[p]![0], words[p]![1]] as [string, string, string]), have.includes(cur as never) ? cur : have[0] ?? "ok", "tvPush");
}

function tvKeyPicker(tv?: TvInfo): HTMLElement[] {
  const cur = typeof settings.tvKey === "string" ? settings.tvKey : "";
  const search = h("input", "in") as HTMLInputElement;
  search.type = "search";
  search.placeholder = "Search: volume, OK, HDMI, 5…";
  search.dataset.key = "keysearch";
  search.value = keyQuery;
  const list = h("div", "list keys");
  const paint = () => {
    list.replaceChildren();
    const hits = searchKeys(keyQuery, tv);
    if (!hits.length) list.append(h("div", "empty", [ic("search"), "No key is called “" + keyQuery + "”"]));
    let group = "";
    for (const k of hits) {
      if (k.group !== group) {
        group = k.group;
        list.append(h("div", "room", [ic("remote", "sm"), TV_GROUP_WORDS[k.group]]));
      }
      list.append(keyRow(k, k.code === cur));
    }
  };
  search.addEventListener("input", () => {
    keyQuery = search.value;
    paint();
  });
  paint();
  const chosen = cur ? tvKeyFor(cur, tv) : null;
  return [
    h("label", "f", ["The key"]),
    chosen ? h("div", "picked", [tile(chosen.icon, KEY_COLOUR[chosen.code] ?? P.purple), h("div", "grow", [h("div", "n", [chosen.name]), h("div", "s", [chosen.code + (chosen.repeat ? " · repeats while held" : "")])])]) : h("div", "note", [ic("remote", "sm"), "Pick the key this Stream Deck key presses."]),
    h("div", "search", [ic("search", "sm"), search]), list,
  ];
}

function keyRow(k: TvKey, on: boolean): HTMLElement {
  const o = h("div", "opt" + (on ? " sel" : ""), [tile(k.icon, KEY_COLOUR[k.code] ?? P.purple, true), h("div", "grow", [h("div", "n", [k.name]), h("div", "s", [k.code])]), k.repeat ? h("span", "st", ["repeats"]) : null]);
  o.addEventListener("click", () => saveSettings({ tvKey: k.code }));
  return o;
}

/** TV App: the TV's apps, the favourites first, each with a generic icon; the one chosen marked. */
function tvAppPicker(it: PiItem | undefined): HTMLElement[] {
  const apps = (it?.tv?.apps ?? []).filter((a) => typeof a.id === "string" && typeof a.name === "string");
  const cur = typeof settings.tvApp === "string" ? settings.tvApp : "";
  if (!it) return [h("div", "note", [ic("search", "sm"), "Pick the TV above first."])];
  if (!apps.length) return [h("div", "note warn", [ic("apps", "sm"), "ZIGMon knows no app of this TV yet: in ZIGMon, Settings → Devices → TVs, read its apps while it is on."]),
    ...(cur ? [h("div", "picked", [tile("apps", P.purple), h("div", "grow", [h("div", "n", [String(settings.tvAppName ?? cur)]), h("div", "s", [cur])])])] : [])];
  const list = h("div", "list");
  const favs = apps.filter((a) => a.fav), rest = apps.filter((a) => !a.fav);
  for (const [word, group] of [["Favourites", favs], ["Every app", rest]] as [string, typeof apps][]) {
    if (!group.length) continue;
    list.append(h("div", "room", [ic(word === "Favourites" ? "star" : "apps", "sm"), word, h("span", "c", [String(group.length)])]));
    for (const a of group) {
      const o = h("div", "opt" + (a.id === cur ? " sel" : ""), [tile("apps", P.purple, true), h("div", "grow", [h("div", "n", [a.name]), h("div", "s", [a.id])])]);
      o.addEventListener("click", () => saveSettings({ tvApp: a.id, tvAppName: a.name }));
      list.append(o);
    }
  }
  return [h("label", "f", ["The app"]), list];
}

/** TV Remote on keys: the place of the d-pad (or a key beside it), chosen on a little remote. */
function tvPadPicker(tv?: TvInfo): HTMLElement[] {
  const cur = String(settings.tvPad ?? "ok");
  const apple = tv?.brand === "apple";
  const words: Record<string, string> = { up: "Up", left: "Left", ok: apple ? "Select" : "OK", right: "Right", down: "Down", back: apple ? "Menu" : "Back", home: "Home", volup: "Vol +", voldown: "Vol −",
    mute: "Mute", chup: "CH +", chdown: "CH −", power: "Power", source: tv?.brand === "lg" ? "Inputs" : "Source" };
  const places = padPlacesFor(tv);
  const cell = (pl: string) => {
    const k = tvKeyFor(PAD_KEY[pl as keyof typeof PAD_KEY], tv);
    const b = h("button", "chip" + (cur === pl ? " on" : ""), [ic(pl === "power" ? "power" : k.icon, "sm"), words[pl] ?? pl]);
    b.type = "button";
    b.addEventListener("click", () => saveSettings({ tvPad: pl }));
    return b;
  };
  const pad = h("div", "padgrid", [h("span"), cell("up"), h("span"), cell("left"), cell("ok"), cell("right"), h("span"), cell("down"), h("span")]);
  const more = h("div", "chips", places.filter((x) => !["up", "down", "left", "right", "ok"].includes(x)).map(cell));
  return [h("label", "f", ["On a key: its place"]), pad, more];
}

const MODE_CHIPS: Record<string, [string, string]> = {
  plan: ["Plan", "calendar"], comfort: ["Comfort", "sun"], eco: ["Eco", "leaf"], night: ["Night", "moon"], max: ["Max", "flame"], off: ["Off", "power"], manual: ["By hand", "hand"],
};

/** (1.3) The Timer's minutes: the ready choices, or a number of the user's own (1-720). */
function minutesChooser(): HTMLElement[] {
  const m = typeof settings.minutes === "number" ? settings.minutes : 30;
  const ready = ["5", "10", "15", "30", "60", "120"];
  const out = chips("On for", ready.map((v) => [v, Number(v) >= 60 ? Number(v) / 60 + " h" : v + " min"] as [string, string]), ready.includes(String(m)) ? String(m) : "", "minutes");
  const own = h("input", "in") as HTMLInputElement;
  own.type = "number";
  own.min = "1";
  own.max = "720";
  own.step = "1";
  own.placeholder = "minutes";
  own.dataset.key = "minutesOwn";
  own.value = ready.includes(String(m)) ? "" : String(m);
  own.addEventListener("change", () => {
    const v = Math.round(Number(own.value));
    saveSettings({ minutes: Number.isFinite(v) && v >= 1 && v <= 720 ? v : undefined });
  });
  return [...out, h("div", "row", [h("span", "muted small", ["or minutes of your own (1-720)"]), own])];
}

/** (1.3) Away / Home: the switches turned off too when going Away, each under its own permission. */
function awayExtras(): HTMLElement {
  const wrap = h("div", "");
  const chosen = new Set(Array.isArray(settings.awayOff) ? settings.awayOff : []);
  wrap.append(h("label", "f", ["Going Away also turns off", h("span", "count", [String(chosen.size)])]));
  if (extras.length > 8) {
    const s = h("input", "in") as HTMLInputElement;
    s.type = "search";
    s.placeholder = "Search switches and lights";
    s.dataset.key = "extraSearch";
    s.value = extraQuery;
    s.addEventListener("input", () => {
      extraQuery = s.value;
      render();
    });
    wrap.append(h("div", "search", [ic("search", "sm"), s]));
  }
  const q = extraQuery.trim().toLowerCase();
  const list = h("div", "list extras");
  const shownList = extras.filter((x) => chosen.has(x.id) || !q || [x.name, x.room ?? "", x.id].some((t) => t.toLowerCase().includes(q)))
    .sort((a, b) => Number(chosen.has(b.id)) - Number(chosen.has(a.id)) || (a.room ?? "~").localeCompare(b.room ?? "~") || a.name.localeCompare(b.name));
  for (const x of shownList.slice(0, 120)) {
    const on = chosen.has(x.id);
    const o = h("div", "opt" + (on ? " sel" : "") + (x.allowed ? "" : " locked"), [
      tile(lookFor(x.kind, x.icon).icon, x.allowed ? lookFor(x.kind, x.icon).accent : P.muted, true),
      h("div", "grow", [h("div", "n", [x.name]), h("div", "s", [[x.room, kindWord(x.kind)].filter(Boolean).join(" · ")])]),
      !x.allowed ? h("span", "badge", [ic("lock", "sm")]) : x.hold ? h("span", "badge hold", [ic("hand", "sm")]) : null,
      h("span", "tick", [ic(on ? "check" : "close", "sm")]),
    ]);
    o.title = x.allowed ? (x.hold ? "Needs a hold: the Away key will need one too when going away" : "") : "Not allowed for this deck: it will be skipped";
    o.addEventListener("click", () => {
      const next = new Set(chosen);
      if (on) next.delete(x.id);
      else next.add(x.id);
      saveSettings({ awayOff: next.size ? [...next].slice(0, 20) : undefined });
    });
    list.append(o);
  }
  if (!extras.length) list.append(h("div", "empty", [ic("search"), "ZIGMon shows this deck nothing it could switch off."]));
  wrap.append(list);
  wrap.append(h("div", "note", [ic("info", "sm"), "Sent after the away switch, each as its own command under its own permission: one not allowed is skipped, and one that needs a hold makes the Away key need one when going away. Coming home turns nothing back on."]));
  return wrap;
}

/**
 * (1.3) SMS, Write new: whom the desktop app's new message is to. With ZIGMon's address book (names
 * and groups, no numbers): a search, the favourites and the groups as quick chips, every contact in
 * a list. It stores contact:<id> and group:<name>, at most 20; a typed number is the fallback, and
 * the only way when ZIGMon sent no book.
 */
function recipients(): HTMLElement[] {
  const to = Array.isArray(settings.smsTo) ? settings.smsTo.filter((x): x is string => typeof x === "string") : [];
  const has = new Set(to);
  const full = to.length >= SMS_TO_MOST;
  const pick = (r: string) => {
    const t = toggled(to, r);
    if (t.full) {
      smsError = "At most " + SMS_TO_MOST + " recipients: remove one first.";
      render();
      return;
    }
    smsError = "";
    saveSettings({ smsTo: t.to.length ? t.to : undefined });
  };
  const out: HTMLElement[] = [h("label", "f", ["To", h("span", "count", [to.length + " / " + SMS_TO_MOST])])];

  // who is chosen, each a chip that removes it
  const chosen = h("div", "chips to");
  let missing = 0;
  for (const r of to) {
    const c = chosenOf(r, book);
    if (c.missing) missing++;
    const chip = h("button", "chip rc " + c.kind + (c.missing ? " miss" : ""), [
      ic(c.missing ? "alert" : c.kind === "contact" ? "person" : c.kind === "group" ? "people" : "message", "sm"),
      h("span", "nm", [c.label]),
      c.kind === "group" && !c.missing ? h("span", "k", ["group"]) : c.missing && c.kind === "group" ? h("span", "k", ["missing group"]) : null,
      h("span", "x", [ic("close", "sm")]),
    ]);
    chip.type = "button";
    chip.title = c.missing
      ? (c.kind === "contact" ? "No longer in ZIGMon's address book" : "No contact is in this group now") + " - click to remove"
      : "Remove " + c.label;
    chip.addEventListener("click", () => pick(r));
    chosen.append(chip);
  }
  if (!to.length) chosen.append(h("span", "muted small none", ["Nobody yet - the message opens empty and you choose in the desktop app."]));
  out.push(chosen);
  if (missing) {
    out.push(h("div", "note warn", [ic("alert", "sm"), h("span", "", [missing === 1 ? "One recipient is " : missing + " recipients are ",
      "no longer in ZIGMon's address book. Remove ", missing === 1 ? "it" : "them", ", or the key is refused with ", h("b", "", ["Unknown recipient"]), "."])]));
  }

  if (book) out.push(...bookPicker(book, has, full, pick));
  else {
    const noCap = status?.install && status.install.caps.sms?.on !== true;
    out.push(h("div", "note", [ic("info", "sm"), h("span", "", [noCap
      ? "ZIGMon sends this deck no contacts: the administrator has not granted it SMS. "
      : "This ZIGMon sends the Stream Deck no contacts (it is older than its SMS address book). ",
    "Type a phone number, or ", h("b", "", ["group:"]), " and a group's name as ZIGMon's SMS tab has it."])]));
  }

  // the fallback: a number typed by hand (and, without a book, group:<name>)
  const input = h("input", "in" + (smsError && smsDraft ? " bad" : "")) as HTMLInputElement;
  input.placeholder = book ? "+420 777 123 456" : "+420 777 123 456 or group:Work";
  input.inputMode = book ? "tel" : "text";
  input.dataset.key = "smsTo";
  input.value = smsDraft;
  const add = () => {
    const r = book ? typedNumber(input.value) : cleanRecipient(input.value);
    smsDraft = input.value;
    if (!r) {
      smsError = book ? "A phone number: + at the start, then digits." : "A phone number (+ and digits) or group:<name>.";
      render();
      return;
    }
    if (has.has(r)) {
      smsDraft = "";
      smsError = "";
      render();
      return;
    }
    smsDraft = "";
    pick(r);
  };
  input.addEventListener("input", () => {
    smsDraft = input.value;
    smsError = "";
  });
  input.addEventListener("keydown", (e) => {
    if (e.key === "Enter") add();
  });
  out.push(h("div", "sub", [ic("message", "sm"), book ? "Or a phone number" : "A phone number or group"]));
  out.push(h("div", "row", [input, btn("Add", "", "check", add, "smsAdd")]));
  if (smsError) out.push(h("div", "err", [smsError]));
  return out;
}

/** (1.3) The address book's part of the picker: the search, favourites and groups as chips, the contacts. */
function bookPicker(b: SmsBook, has: Set<string>, full: boolean, pick: (r: string) => void): HTMLElement[] {
  const out: HTMLElement[] = [];
  if (!b.contacts.length && !b.groups.length) {
    out.push(h("div", "note", [ic("person", "sm"), "ZIGMon's address book is empty: add contacts in its SMS tab, or type a number below."]));
    return out;
  }
  const s = h("input", "in") as HTMLInputElement;
  s.type = "search";
  s.placeholder = "Search " + b.contacts.length + (b.contacts.length === 1 ? " contact" : " contacts") + (b.groups.length ? " and groups" : "");
  s.dataset.key = "smsSearch";
  s.value = smsQuery;
  s.addEventListener("input", () => {
    smsQuery = s.value;
    render();
  });
  out.push(h("div", "search", [ic("search", "sm"), s]));
  const q = smsQuery.trim();
  const found = searchBook(b, q);
  const mark = (text: string) => {
    if (!q) return [text];
    const i = fold(text).indexOf(fold(q));
    return i < 0 ? [text] : [text.slice(0, i), h("mark", "", [text.slice(i, i + q.length)]), text.slice(i + q.length)];
  };
  const quick = (r: string, iconName: string, label: string, cls: string, title: string) => {
    const on = has.has(r);
    const c = h("button", "chip " + cls + (on ? " on" : "") + (full && !on ? " dis" : ""), [ic(on ? "check" : iconName, "sm"), ...mark(label)]);
    c.type = "button";
    c.title = on ? "Chosen - click to remove" : title;
    c.addEventListener("click", () => pick(r));
    return c;
  };
  const favs = found.contacts.filter((c) => c.favourite);
  if (!q && favs.length) {
    out.push(h("div", "sub", [ic("star", "sm"), "Favourites"]));
    out.push(h("div", "chips", favs.slice(0, 24).map((c) => quick("contact:" + c.id, "star", c.name, "fav", c.group ? c.name + " · " + c.group : c.name))));
  }
  if (found.groups.length) {
    out.push(h("div", "sub", [ic("people", "sm"), "Groups", h("span", "c", [String(found.groups.length)])]));
    out.push(h("div", "chips", found.groups.slice(0, 40).map((g) => {
      const n = b.contacts.filter((c) => c.group !== null && c.group.toLowerCase() === g.toLowerCase()).length;
      return quick("group:" + g, "people", g, "grp", "Everyone in " + g + (n ? " (" + n + ")" : ""));
    })));
  }
  out.push(h("div", "sub", [ic("person", "sm"), q ? "Contacts found" : "All contacts", h("span", "c", [String(found.contacts.length)])]));
  const list = h("div", "list contacts");
  list.id = "list";
  for (const c of found.contacts.slice(0, 200)) {
    const r = "contact:" + c.id;
    const on = has.has(r);
    const o = h("div", "opt" + (on ? " sel" : "") + (full && !on ? " dis" : ""), [
      h("span", "ava", [initials(c.name)]),
      h("div", "grow", [h("div", "n", mark(c.name)), h("div", "s", c.group ? mark(c.group) : ["no group"])]),
      c.favourite ? h("span", "fv", [ic("star", "sm")]) : null,
      h("span", "tick", [on ? ic("check", "sm") : null]),
    ]);
    o.title = on ? "Chosen - click to remove" : full ? "At most " + SMS_TO_MOST : "Add " + c.name;
    o.addEventListener("click", () => pick(r));
    list.append(o);
  }
  if (found.contacts.length > 200) list.append(h("div", "empty small", ["… and " + (found.contacts.length - 200) + " more - search for them"]));
  if (!found.contacts.length) list.append(h("div", "empty", [ic("search"), q ? "No contact matches “" + q + "”" : "No contacts"]));
  out.push(list);
  return out;
}

/** "JN" for Jana Nováková: the avatar's letters (text, never markup). */
function initials(name: string): string {
  const w = name.split(/\s+/).filter((x) => /\p{L}|\p{N}/u.test(x));
  const first = (x: string | undefined) => (x ? [...x.replace(/^[^\p{L}\p{N}]+/u, "")][0] ?? "" : "");
  return (first(w[0]) + (w.length > 1 ? first(w[w.length - 1]) : "")).toUpperCase() || "?";
}

/** (1.3) "Now": what the item says beyond the key - every window open, the whole latest alert, the room's items. */
function factsCard(): HTMLElement | null {
  if ((!isExtraKind(KIND) && KIND !== "computed") || !facts.length) return null;
  const card = h("div", "card");
  card.append(h("h2", "", [ic("pulse", "sm"), "Now"]));
  const kv = h("dl", "kv");
  let list: HTMLElement | null = null;
  for (const [k, v] of facts) {
    if (k === "·") {
      if (!list) {
        list = h("ul", "names");
        kv.append(h("dt", "", [KIND === "room" ? "Items" : "Names"]), h("dd", "", [list]));
      }
      list.append(h("li", "", [v]));
      continue;
    }
    list = null;
    kv.append(h("dt", "", [k]), h("dd", "", [v]));
  }
  card.append(kv);
  return card;
}

// ------------------------------------------------------------------ (1.1) the look

/** What each action calls its pieces of information, and which it has. */
const INFO: Record<Kind, [string, string, string][]> = {
  control: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "On / off", "power"], ["showDetail", "Value (W…)", "bolt"], ["showGraph", "Level bar", "dial"], ["showBattery", "Battery", "battery"]],
  reading: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "gauge"], ["showDetail", "Trend", "trendUp"], ["showGraph", "Graph", "pulse"], ["showBattery", "Battery", "battery"]],
  thermostat: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Measured", "thermo"], ["showDetail", "Target", "thermostat"], ["showMode", "Mode / preset", "layers"], ["showGraph", "Temperature graph", "pulse"]],
  dimmer: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "On / off", "power"], ["showDetail", "Brightness %", "sun"], ["showGraph", "Level bar", "dial"]],
  blinds: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "Position", "blinds"], ["showDetail", "Moving", "down"], ["showGraph", "Window", "window"]],
  scene: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"]],
  status: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "heart"], ["showDetail", "Detail", "info"]],
  // (1.3, ZIGMon 5.59.4)
  power: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Power now", "bolt"], ["showDetail", "kWh today", "sun"], ["showGraph", "Graph", "pulse"], ["showMode", "Span", "clock"]],
  security: [["showIcon", "Shield", "shield"], ["showName", "Name", "edit"], ["showState", "Alerts", "bell"], ["showDetail", "Blocked", "wall"], ["showMode", "New today", "clock"], ["showGraph", "Alert dots", "grid"]],
  heatgroup: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Rooms heating", "flame"], ["showMode", "Mode", "layers"], ["showDetail", "Min – max °C", "thermo"], ["showGraph", "Rooms bar", "dial"]],
  away: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Away / Home", "home"], ["showDetail", "Lights & heating", "bulbOn"], ["showMode", "By the dates", "calendar"]],
  openings: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "How many open", "windowOpen"], ["showDetail", "Which", "door"], ["showMode", "Heat escaping", "flame"], ["showGraph", "Sensors bar", "dial"]],
  batteries: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "How many low", "batteryLow"], ["showDetail", "The lowest", "battery"], ["showGraph", "Its level", "dial"]],
  zigbee: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Online / offline", "mesh"], ["showDetail", "Last dropped", "wifiOff"], ["showGraph", "Online bar", "dial"]],
  alerts: [["showIcon", "Shield", "shield"], ["showName", "Name", "edit"], ["showState", "Open alerts", "bell"], ["showDetail", "Where / muted", "bellOff"], ["showMode", "Severity", "alert"], ["showGraph", "Severity bars", "gauge"]],
  energy: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Power / kWh", "bolt"], ["showDetail", "Cost today", "calendar"], ["showGraph", "Last hour", "pulse"], ["showMode", "Span / today", "clock"]],
  gateways: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Fine / all", "router"], ["showDetail", "The problem", "alert"], ["showGraph", "Gateways bar", "dial"]],
  smoke: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Alarm / clear", "alert"], ["showDetail", "Which / how many", "edit"], ["showGraph", "Detectors bar", "dial"]],
  radio: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "State / devices", "radio"], ["showDetail", "Noise / channel", "alert"], ["showGraph", "Noise meter", "dial"], ["showMode", "Channel", "dial"]],
  timer: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "Countdown", "stopwatch"], ["showDetail", "Off at", "clock"], ["showGraph", "Ring", "dial"], ["showBattery", "Battery", "battery"]],
  room: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Temperature", "thermo"], ["showDetail", "Humidity & on", "drop"], ["showMode", "Heating", "flame"]],
  sms: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Count / word", "message"], ["showDetail", "From / to", "person"], ["showMode", "Unread", "inbox"]],
  computed: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "sigma"], ["showDetail", "Trend", "trendUp"], ["showGraph", "Graph", "pulse"]],
  // (1.3.2) the Samsung TVs
  tvpower: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "On / off", "power"], ["showDetail", "App", "apps"], ["showMode", "Press", "hand"], ["showGraph", "Small TV", "tv"]],
  tvkey: [["showIcon", "Key icon", "remote"], ["showName", "Name", "edit"], ["showState", "Key", "edit"], ["showDetail", "App / power", "apps"], ["showMode", "Power word", "power"], ["showGraph", "Small TV", "tv"]],
  tvapp: [["showIcon", "Icon", "apps"], ["showName", "Name", "edit"], ["showState", "App", "apps"], ["showDetail", "On screen", "tv"], ["showMode", "Power word", "power"], ["showGraph", "Small TV", "tv"]],
  tvremote: [["showIcon", "Pad / icon", "remote"], ["showName", "Name", "edit"], ["showState", "App / key", "apps"], ["showDetail", "Detail", "info"], ["showMode", "Push", "hand"], ["showGraph", "Small TV", "tv"]],
};
const SPAN_WORDS: [number, string][] = [[3600, "1 h"], [21600, "6 h"], [86400, "24 h"], [604800, "7 d"]];

function shown(key: string): boolean {
  const v = settings[key];
  if (typeof v === "boolean") return v;
  return key === "showGraph" ? KIND !== "thermostat" : key !== "showScale";
}

function picture(src: string, cls: string, pic?: string): HTMLImageElement {
  const img = h("img", cls) as HTMLImageElement;
  img.src = src;
  img.alt = "";
  if (pic) img.dataset.pic = pic;
  return img;
}

function lookCard(): HTMLElement {
  const it = items.find((i) => i.id === currentId());
  const card = h("div", "card look-card");
  const theme = String(settings.theme ?? "classic");
  card.append(h("h2", "", [ic("sparkle", "sm"), "Look", h("span", "count", [THEMES.find((t) => t.id === theme)?.name ?? "Classic"])]));
  // lit and unlit, side by side
  if (looks && looks.on && looks.off) {
    card.append(h("div", "pair", [
      h("figure", "", [picture(looks.on, "big", "on"), h("figcaption", "", [h("span", "dot ok"), looks.words[0]])]),
      h("figure", "", [picture(looks.off, "big", "off"), h("figcaption", "", [h("span", "dot"), looks.words[1]])]),
    ]));
  }
  // every look, drawn with the item as it is now
  const grid = h("div", "looks");
  for (const t of THEMES) {
    const pic = looks?.themes.find((x) => x.id === t.id)?.image;
    const b = h("button", "look" + (t.id === theme ? " sel" : ""), [pic ? picture(pic, "", "look:" + t.id) : h("div", "ph", [ic("hourglass", "sm")]), h("span", "", [t.name])]);
    b.type = "button";
    b.title = t.name + " - " + t.hint;
    b.addEventListener("click", () => saveSettings({ theme: t.id === "classic" ? undefined : t.id }));
    grid.append(b);
  }
  card.append(grid);
  // (1.4.3) a heated room: the twenty heating looks - its name, the mode on now, the valves, its temperature behind
  if (looks && looks.heat.length) card.append(h("div", "sep"), ...heatLookSection(looks.heat));
  // (1.3.5) the icon, apart from the look: Automatic (the key's own) or one of ours
  card.append(h("div", "sep"));
  card.append(glyphSection({
    current: typeof settings.glyph === "string" ? settings.glyph : undefined, auto: autoGlyph(it), accent: colourOf(settings.accent) ?? autoColour("on", it),
    state: glyphState, look: looks, save: (patch) => saveSettings(patch), redraw: () => render(), ask: (g) => toPlugin({ t: "glyph", glyph: g }),
  }));
  // (1.3.5) a Scene key: its name and state in the middle, or what its devices draw
  if (KIND === "scene") card.append(...sceneShowSection(typeof settings.sceneShow === "string" ? settings.sceneShow : undefined, (patch) => saveSettings(patch)));
  // (1.3.6) a Scene key's state: Run / done (as it was), On / off as a Control key, or hidden
  if (KIND === "scene") card.append(...sceneStateSection());
  // (1.3.6) a switch's way to off, and how watts are said
  if (COUNTDOWN_KINDS.has(KIND)) card.append(h("div", "sep"), ...countdownSection());
  if (WATTS_KINDS.has(KIND)) card.append(h("div", "sep"), ...wattsSection());
  card.append(h("div", "sep"));
  // (1.3) the colours: On and Off, by name or the user's own
  card.append(colourSection(it));
  // the label
  const lab = h("input", "in") as HTMLInputElement;
  lab.placeholder = it?.name ?? "The item's name";
  lab.maxLength = 40;
  lab.dataset.key = "label";
  lab.value = String(settings.label ?? "");
  lab.addEventListener("change", () => saveSettings({ label: lab.value.trim() || undefined }));
  card.append(h("label", "f", ["Label on the key (empty = the item's name)"]), lab);
  const fitNow = String(settings.nameFit ?? (theme === "classic" ? "cut" : "fit"));
  card.append(...chips("Long names", [["fit", "Shrink to fit", "search"], ["wrap", "Two lines", "layers"], ["cut", "One line", "edit"]], fitNow, "nameFit"));
  // (1.3) the size of each kind of text
  card.append(h("div", "sep"));
  card.append(sizesSection());
  // what is shown
  card.append(h("div", "sep"));
  card.append(h("h2", "", [ic("info", "sm"), "Shown on the key"]));
  const wrap = h("div", "chips");
  for (const [key, word, iconName] of INFO[KIND]) {
    const on = shown(key);
    const c = h("button", "chip tog" + (on ? " on" : ""), [ic(on ? "check" : iconName, "sm"), word]);
    c.type = "button";
    c.addEventListener("click", () => saveSettings({ [key]: !on }));
    wrap.append(c);
  }
  card.append(wrap);
  const keys = INFO[KIND].map((x) => x[0]);
  card.append(h("div", "btns", [
    btn("Everything", "ghost", "grid", () => saveSettings(Object.fromEntries(keys.map((k) => [k, k === "showGraph" && KIND === "thermostat" ? true : undefined])))),
    btn("Icon only", "ghost", "sparkle", () => saveSettings(Object.fromEntries(keys.map((k) => [k, k === "showIcon"])))),
  ]));
  if ((KIND === "reading" || KIND === "computed" || KIND === "thermostat" || KIND === "power") && shown("showGraph")) {
    card.append(...chips("Graph over the last", SPAN_WORDS.map(([v, w]) => [String(v), w] as [string, string]), String(settings.span ?? 86400), "span"));
    card.append(toggle("Min / max on the graph", "showScale", false));
    if (KIND === "thermostat") card.append(toggle("The target as a dashed line", "showTarget", true));
    card.append(h("p", "muted small", ["ZIGMon sends the graph ready from its own history and the key adds the live values; it is fetched again every few minutes."]));
  }
  return card;
}

// ------------------------------------------------------------------ (1.3) the text sizes

/** What a key of each action type is called, for "every … key". */
const ACTION_WORDS: Record<Kind, string> = {
  control: "Control", reading: "Reading", thermostat: "Thermostat", dimmer: "Dimmer", blinds: "Blinds", scene: "Scene", status: "ZIGMon status",
  power: "House power", security: "Security", heatgroup: "Heating", away: "Away / Home", openings: "Windows & doors", batteries: "Batteries",
  zigbee: "Zigbee", timer: "Timer", room: "Room", sms: "SMS", computed: "Computed", alerts: "Security alerts", energy: "Power & cost", gateways: "Gateway health", radio: "Zigbee & radio", smoke: "Smoke detectors",
  tvpower: "TV Power", tvkey: "TV Key", tvapp: "TV App", tvremote: "TV Remote",
};

/** What each element is called in the rows. */
const ELEM_WORDS: Record<ElemRole, string> = { icon: "Icon", badges: "Badges", graph: "Graph", meter: "Gauge / ring", bar: "Level bar" };

/** This action type's default sizes (from the plugin's global settings), by their keys: the texts' and the elements'. */
let sizeDefaults: Record<string, number> = {};
/** (1.3) The elements this key's look draws (from the preview): a size row for each. */
let elemRows: ElemRole[] = ["icon", "badges"];
/** A size slider is being dragged: the page is not rebuilt meanwhile. */
let sizing = false;
let sizeTimer: ReturnType<typeof setTimeout> | null = null;

/** A size now (by its setting's key): the key's own, else the type's default, else 100; and where it comes from. */
function sizeOf(key: string): { v: number; from: "key" | "type" | "" } {
  const own = cleanSize(settings[key]);
  if (own !== undefined) return { v: own, from: "key" };
  const d = cleanSize(sizeDefaults[key]);
  return d !== undefined ? { v: d, from: "type" } : { v: 100, from: "" };
}

/** The key's own sizes, as they are stored. */
function ownSizes(): Record<string, number> {
  return Object.fromEntries(SIZE_KEYS.flatMap((k) => (cleanSize(settings[k]) !== undefined ? [[k, settings[k] as number]] : [])));
}

/** A size set: 100 (or the type's default) is "not set", the setting goes; sent at most every SEND_EVERY_MS while dragging. */
function setSize(key: string, v: number, live: boolean): void {
  const c = Math.max(TEXT_MIN, Math.min(TEXT_MAX, Math.round(v / TEXT_STEP) * TEXT_STEP));
  // 100 is not stored: the key then follows its type's default, if there is one
  settings = { ...settings, [key]: cleanSize(c) };
  for (const k of Object.keys(settings)) if (settings[k] === undefined) delete settings[k];
  paintSizes();
  if (!live) {
    if (sizeTimer) clearTimeout(sizeTimer);
    sizeTimer = null;
    lastSend = Date.now();
    sd({ event: "setSettings", context: ctx, payload: settings });
    return;
  }
  if (!sizeTimer) {
    sizeTimer = setTimeout(() => {
      sizeTimer = null;
      lastSend = Date.now();
      sd({ event: "setSettings", context: ctx, payload: settings });
    }, Math.max(0, SEND_EVERY_MS - (Date.now() - lastSend)));
  }
}

/** The rows brought up to date with the sizes now, without rebuilding them (a drag goes on). */
function paintSizes(): void {
  document.querySelectorAll<HTMLElement>(".tsz-row").forEach((row) => {
    const { v, from } = sizeOf(row.dataset.key!);
    const r = row.querySelector<HTMLInputElement>("input[type=range]");
    if (r && Number(r.value) !== v) r.value = String(v);
    row.style.setProperty("--p", String(((v - TEXT_MIN) / (TEXT_MAX - TEXT_MIN)) * 100));
    const pc = row.querySelector(".pc");
    if (pc) pc.textContent = v + " %";
    row.classList.toggle("set", from === "key");
    row.classList.toggle("dflt", from === "type");
    row.querySelector<HTMLButtonElement>(".rs")?.classList.toggle("hidden", from !== "key");
    row.querySelector<HTMLButtonElement>(".minus")?.toggleAttribute("disabled", v <= TEXT_MIN);
    row.querySelector<HTMLButtonElement>(".plus")?.toggleAttribute("disabled", v >= TEXT_MAX);
  });
  const any = Object.keys(ownSizes()).length > 0;
  document.querySelector(".tsz .rsall")?.classList.toggle("hidden", !any);
}

/** One size's row: its name, − / slider / +, the percentage and a Reset. `id` names its controls (the role). */
function sizeRow(key: string, id: string, word: string, what: string): HTMLElement {
  const { v } = sizeOf(key);
  const range = h("input", "") as HTMLInputElement;
  range.type = "range";
  range.min = String(TEXT_MIN);
  range.max = String(TEXT_MAX);
  range.step = String(TEXT_STEP);
  range.value = String(v);
  range.dataset.key = "tsz-" + id;
  range.setAttribute("aria-label", word + " " + what);
  range.addEventListener("pointerdown", () => (sizing = true));
  range.addEventListener("input", () => setSize(key, Number(range.value), true));
  range.addEventListener("change", () => {
    sizing = false;
    setSize(key, Number(range.value), false);
    patchPictures();
  });
  const step = (d: number) => setSize(key, sizeOf(key).v + d, false);
  const minus = btn("−", "ghost step minus", null, () => step(-TEXT_STEP), "tsz-m-" + id);
  minus.setAttribute("aria-label", "Smaller");
  const plus = btn("+", "ghost step plus", null, () => step(TEXT_STEP), "tsz-p-" + id);
  plus.setAttribute("aria-label", "Bigger");
  const reset = h("button", "lnk rs", ["Reset"]) as HTMLButtonElement;
  reset.type = "button";
  reset.title = "Back to " + (cleanSize(sizeDefaults[key]) ?? 100) + " %";
  reset.addEventListener("click", () => saveSettings({ [key]: undefined }));
  const row = h("div", "tsz-row", [h("span", "tl", [word]), minus, range, plus, h("span", "pc mono", [v + " %"]), reset]);
  row.dataset.key = key;
  return row;
}

/**
 * (1.3) The Look section's sizes: under Text a row per kind of text this action draws, under Elements a
 * row per element its look draws (the icon, the badges, a graph, a gauge, a level bar); the key live
 * beside them, Reset all, and the type's default for both.
 */
function sizesSection(): HTMLElement {
  const roles = textRolesNow(KIND, settings);
  const elems = elemRows.map((r) => [r, ELEM_WORDS[r]] as const);
  const wrap = h("div", "tsz");
  const all = h("button", "lnk rsall", ["Reset all"]) as HTMLButtonElement;
  all.type = "button";
  all.addEventListener("click", () => saveSettings(Object.fromEntries(SIZE_KEYS.map((k) => [k, undefined]))));
  wrap.append(h("h2", "", [ic("edit", "sm"), "Sizes", all]));
  // the key, live, beside what the sizes do and the type's default (what every key of this type draws with, unless it sets its own)
  const has = Object.keys(sizeDefaults).length > 0;
  const word = ACTION_WORDS[KIND];
  const pic = preview ? picture(preview, "", "tpreview") : h("div", "ph", [ic("hourglass", "sm")]);
  const named = [...roles.map(([r, w]) => [TEXT_KEYS[r], w] as const), ...ELEM_ROLES.map((r) => [ELEM_KEYS[r], ELEM_WORDS[r]] as const)];
  const def = h("div", "tsz-def", [
    h("span", "muted small", [has
      ? "Default of every " + word + " key: " + named.filter(([k]) => sizeDefaults[k]).map(([k, w]) => w + " " + sizeDefaults[k] + " %").join(", ") + ". A size of this key's own wins."
      : "Each kind of text and each element, 50 – 200 %. Too big for its place, it shrinks to fit; what is beside it gives way."]),
    h("div", "tsz-btns", [
      btn("Use for every " + word + " key", "ghost", "layers", () => toPlugin({ t: "sizeDefaults", sizes: Object.fromEntries(named.map(([k]) => [k, sizeOf(k).v])) }), "tsz-def"),
      has ? btn("Clear the default", "ghost", "close", () => toPlugin({ t: "sizeDefaults", sizes: {} }), "tsz-undef") : null,
    ]),
  ]);
  wrap.append(h("div", "tsz-head", [h("div", "tsz-key", [pic]), def]));
  wrap.append(h("div", "tsz-sub", ["Text"]));
  wrap.append(h("div", "tsz-rows", roles.map(([r, w]) => sizeRow(TEXT_KEYS[r], r, w, "text size"))));
  if (elems.length) {
    wrap.append(h("div", "tsz-sub", ["Elements"]));
    wrap.append(h("div", "tsz-rows", elems.map(([r, w]) => sizeRow(ELEM_KEYS[r], r, w, "size"))));
  }
  queueMicrotask(paintSizes);
  return wrap;
}

// ------------------------------------------------------------------ (1.3) the colours

type ColourTab = "on" | "off" | "busy";
const COLOUR_KEY: Record<ColourTab, "accent" | "accentOff" | "accentBusy"> = { on: "accent", off: "accentOff", busy: "accentBusy" };
const COLOUR_TAB_WORDS: Record<ColourTab, string> = { on: "On colour", off: "Off colour", busy: "Working colour" };
/** (1.3.4) What Auto means on each tab, under the chip. */
const AUTO_WORDS: Record<ColourTab, string> = { on: "the item's own", off: "the look's own", busy: "amber" };
/** (1.3.4) The tabs this key has: a lock's Control key also the Working colour (drawn while its command is on its way). */
function colourTabs(it: PiItem | undefined): ColourTab[] {
  return KIND === "control" && it?.kind === "lock" ? ["on", "off", "busy"] : ["on", "off"];
}
/** Which of the two colours is being chosen, and whether the picker of the user's own colour is open. */
let colourTab: ColourTab = "on";
let customOpen = false;
/** The own-colour picker's colour (its hue kept through greys), and the colour it was taken from. */
let hsv: Hsv = { h: 210, s: 0.62, v: 1 };
let hsvFrom = "";
/** A pointer is dragging in the picker: the page is not rebuilt meanwhile. */
let dragging = false;
let sendTimer: ReturnType<typeof setTimeout> | null = null;
let lastSend = 0;
const SEND_EVERY_MS = 120;
/** The named colours as the grid shows them: round the colour wheel, the quiet ones last. */
const SWATCH_ORDER = ["red", "coral", "orange", "peach", "amber", "gold", "yellow", "lime", "green", "mint", "teal", "cyan", "sky", "blue",
  "indigo", "lavender", "purple", "magenta", "pink", "rose", "brown", "slate", "silver", "white"];

/** Dragging, or working in the picker with the keys: the plugin's new pictures are patched in, the page left as it is. */
function picking(): boolean {
  const a = document.activeElement;
  return dragging || sizing || (a instanceof HTMLElement && a.closest(".picker") !== null);
}

function colourSetting(tab: ColourTab): string | undefined {
  const v = settings[COLOUR_KEY[tab]];
  return typeof v === "string" ? v : undefined;
}

/** The colour Auto stands for: the item's own when on, the look's grey when off. */
function autoColour(tab: ColourTab, it: PiItem | undefined): string {
  if (tab === "off") return P.muted;
  if (tab === "busy") return BUSY_COLOUR;
  if (KIND === "dimmer") return P.warn;
  if (KIND === "thermostat") return P.orange;
  if (KIND === "blinds") return P.purple;
  if (KIND === "reading") return P.water;
  if (KIND === "computed") return calcLook(it && typeof it.calc === "object" ? parseCalcId(it.id) ?? undefined : undefined).accent;
  if (KIND === "status") return P.ok;
  // (1.3) the new actions' own colours, as their keys draw them
  const own: Partial<Record<Kind, string>> = {
    power: P.warn, security: P.crit, heatgroup: P.orange, away: ACCENTS.indigo!.colour, openings: P.warn, batteries: P.warn, zigbee: P.warn, timer: P.water, room: P.info,
    sms: settings.smsMode === "status" ? ACCENTS.indigo!.colour : P.info,
  };
  if (own[KIND]) return own[KIND]!;
  return it ? itemColour(it) : P.info;
}

/** What a setting is called: Auto, a colour's name, or the hex of the user's own. */
function colourWords(v: string | undefined): [string, string] {
  if (!v) return ["Auto", ""];
  const named = Object.prototype.hasOwnProperty.call(ACCENTS, v) ? ACCENTS[v] : undefined;
  if (named) return [named.name, named.colour];
  const hex = cleanHex(v);
  return hex ? ["Custom", hex] : ["Auto", ""];
}

/** A colour chosen: saved at once (a click), the page drawn again. */
function chooseColour(tab: ColourTab, v: string | undefined): void {
  if (v !== undefined && !colourOf(v)) return; // never send what the plugin would drop
  if (sendTimer) {
    clearTimeout(sendTimer);
    sendTimer = null;
  }
  saveSettings({ [COLOUR_KEY[tab]]: v });
}

/** A colour being picked (dragged, typed, nudged): sent at most every SEND_EVERY_MS, the page patched in place. */
function pickLive(tab: ColourTab, hex: string, from: "sv" | "hue" | "hex"): void {
  const c = cleanHex(hex);
  if (!c) return;
  settings = { ...settings, [COLOUR_KEY[tab]]: c };
  hsvFrom = c;
  if (!sendTimer) {
    sendTimer = setTimeout(() => {
      sendTimer = null;
      lastSend = Date.now();
      sd({ event: "setSettings", context: ctx, payload: settings });
    }, Math.max(0, SEND_EVERY_MS - (Date.now() - lastSend)));
  }
  paintColour(tab, from);
}

/** Sends what is waiting now (the drag ended). */
function flushColour(): void {
  if (!sendTimer) return;
  clearTimeout(sendTimer);
  sendTimer = null;
  lastSend = Date.now();
  sd({ event: "setSettings", context: ctx, payload: settings });
}

/** (1.3.5) The glyph a key of this action draws by itself - what "Automatic" is - for the Icon section's tile. */
function autoGlyph(it: PiItem | undefined): string {
  if (isExtraKind(KIND)) return NEW_TITLES[KIND as NewKind]?.icon ?? TV_TITLES[KIND as TvKind]?.icon ?? "sensor";
  if (KIND === "dimmer") return "bulb";
  if (KIND === "thermostat") return "thermostat";
  if (KIND === "blinds") return "blinds";
  if (KIND === "status") return "heart";
  if (KIND === "computed") return "sigma";
  if (!it) return "sensor";
  if (KIND === "reading") {
    const a = it.attrs.find((x) => x.type === "number");
    return a ? readingAccent(a.key, a.unit || it.valueText).icon : lookFor(it.kind, it.icon).icon;
  }
  return lookFor(it.kind, it.icon, it.on).icon;
}

/** (1.3.5) The Icon section's preview, put into the page as it is (the pointer and the search stay). */
function patchGlyphPreview(): void {
  const p = glyphState.preview;
  const want = glyphState.hover ?? (typeof settings.glyph === "string" ? settings.glyph : "auto");
  if (!p || p.glyph !== want) return;
  for (const k of ["on", "off"] as const) {
    const img = document.querySelector<HTMLImageElement>(`img[data-pic="glyph:${k}"]`);
    if (img && img.src !== p[k]) img.src = p[k];
  }
  const cap = document.querySelector<HTMLElement>(`[data-pic="glyph:name"]`);
  const name = document.querySelector<HTMLElement>(`.gl[data-glyph="${want}"] span`)?.textContent;
  if (cap && name) cap.textContent = "Preview: " + name;
}

/** The pictures the plugin sent, put into the page as it is (no rebuild). */
function patchPictures(): void {
  const set = (k: string, src: string | undefined) => {
    if (!src) return;
    const img = document.querySelector<HTMLImageElement>(`img[data-pic="${k}"]`);
    if (img && img.src !== src) img.src = src;
  };
  set("preview", preview);
  set("tpreview", preview);
  set("on", looks?.on);
  set("off", looks?.off);
  for (const t of looks?.themes ?? []) set("look:" + t.id, t.image);
  for (const t of looks?.heat ?? []) set("heat:" + t.id, t.image);
}

/** Brings the chip, the tab's dot, the swatches and the picker up to date with the colour now set. */
function paintColour(tab: ColourTab, from?: "sv" | "hue" | "hex"): void {
  const root = document.querySelector<HTMLElement>(".colours");
  if (!root) return;
  const it = items.find((i) => i.id === currentId());
  const v = colourSetting(tab);
  const [word, hex] = colourWords(v);
  const c = hex || autoColour(tab, it);
  root.querySelector<HTMLElement>(`.seg [data-tab="${tab}"] .cdot`)?.style.setProperty("--c", c);
  const chip = root.querySelector<HTMLElement>(".cchip");
  if (chip) {
    chip.style.setProperty("--c", c);
    chip.classList.toggle("auto", !v);
    const n = chip.querySelector(".cn"), x = chip.querySelector(".cx");
    if (n) n.textContent = word;
    if (x) x.textContent = v ? hex : AUTO_WORDS[tab];
  }
  const own = !!v && !!cleanHex(v);
  root.querySelectorAll<HTMLElement>(".sw").forEach((b) => {
    const sel = b.dataset.v === (v ?? "") || (b.dataset.v === "custom" && own);
    b.classList.toggle("sel", sel);
    b.setAttribute("aria-checked", String(sel));
  });
  const cust = root.querySelector<HTMLElement>(".sw.custom");
  if (cust) {
    cust.classList.toggle("set", own);
    if (own) cust.style.setProperty("--c", hex);
  }
  const pk = root.querySelector<HTMLElement>(".picker");
  if (!pk) return;
  pk.style.setProperty("--hue", String(Math.round(hsv.h)));
  pk.style.setProperty("--c", hsvToHex(hsv));
  const svk = pk.querySelector<HTMLElement>(".sv .knob"), huek = pk.querySelector<HTMLElement>(".hue .knob");
  if (svk) {
    svk.style.left = (hsv.s * 100).toFixed(2) + "%";
    svk.style.top = ((1 - hsv.v) * 100).toFixed(2) + "%";
  }
  if (huek) huek.style.left = ((hsv.h / 360) * 100).toFixed(2) + "%";
  const sv = pk.querySelector<HTMLElement>(".sv"), hue = pk.querySelector<HTMLElement>(".hue");
  sv?.setAttribute("aria-valuetext", `saturation ${Math.round(hsv.s * 100)} %, brightness ${Math.round(hsv.v * 100)} %`);
  hue?.setAttribute("aria-valuenow", String(Math.round(hsv.h)));
  const input = pk.querySelector<HTMLInputElement>("input.hex");
  if (input && from !== "hex") {
    input.value = hsvToHex(hsv);
    input.classList.remove("bad");
    pk.querySelector(".hexerr")?.classList.add("hidden");
  }
}

/** Takes the picker's colour from the one set (or shown) now, unless it is already that colour. */
function syncHsv(tab: ColourTab, it: PiItem | undefined): void {
  const c = colourOf(colourSetting(tab)) ?? autoColour(tab, it);
  if (c.toUpperCase() !== hsvFrom) {
    hsv = hexToHsv(c, hsv.h);
    hsvFrom = c.toUpperCase();
  }
}

/** Arrow keys move between the swatches as in a grid; Home / End to the first and the last. */
function swatchKeys(grid: HTMLElement, e: KeyboardEvent): void {
  const all = Array.from(grid.querySelectorAll<HTMLElement>(".sw"));
  const me = document.activeElement as HTMLElement;
  const i = all.indexOf(me);
  if (i < 0) return;
  let to = -1;
  if (e.key === "ArrowLeft") to = i - 1;
  else if (e.key === "ArrowRight") to = i + 1;
  else if (e.key === "Home") to = 0;
  else if (e.key === "End") to = all.length - 1;
  else if (e.key === "ArrowUp" || e.key === "ArrowDown") {
    // the nearest swatch in the row above / below
    const mid = (b: HTMLElement) => b.offsetLeft + b.offsetWidth / 2;
    const rows = [...new Set(all.map((b) => b.offsetTop))].sort((a, b) => a - b);
    const r = rows.indexOf(me.offsetTop) + (e.key === "ArrowUp" ? -1 : 1);
    if (r < 0 || r >= rows.length) return;
    const row = all.filter((b) => b.offsetTop === rows[r]);
    const best = row.reduce((a, b) => (Math.abs(mid(b) - mid(me)) < Math.abs(mid(a) - mid(me)) ? b : a));
    to = all.indexOf(best);
  } else return;
  e.preventDefault();
  all[Math.max(0, Math.min(all.length - 1, to))]!.focus();
}

/** A pointer-driven area: calls `at` with the pointer's place in it (0..1 across, 0..1 down) while pressed. */
function dragArea(el: HTMLElement, at: (x: number, y: number) => void): void {
  const place = (e: PointerEvent) => {
    const r = el.getBoundingClientRect();
    at(Math.max(0, Math.min(1, (e.clientX - r.left) / Math.max(1, r.width))), Math.max(0, Math.min(1, (e.clientY - r.top) / Math.max(1, r.height))));
  };
  el.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    e.preventDefault();
    el.focus();
    dragging = true;
    try {
      el.setPointerCapture(e.pointerId);
    } catch {
      /* not a real pointer (a test) */
    }
    place(e);
  });
  el.addEventListener("pointermove", (e) => {
    if (dragging) place(e);
  });
  const end = () => {
    if (!dragging) return;
    dragging = false;
    flushColour();
    patchPictures();
  };
  el.addEventListener("pointerup", end);
  el.addEventListener("pointercancel", end);
  el.addEventListener("lostpointercapture", end);
}

/** The picker of the user's own colour: a saturation / brightness square, a hue bar and the hex, all live. */
function ownPicker(tab: ColourTab): HTMLElement {
  const sv = h("div", "sv", [h("div", "knob")]);
  sv.tabIndex = 0;
  sv.dataset.key = "sv-" + tab;
  sv.setAttribute("role", "slider");
  sv.setAttribute("aria-label", "Saturation (left to right) and brightness (bottom to top) - arrow keys");
  dragArea(sv, (x, y) => {
    hsv = { ...hsv, s: x, v: 1 - y };
    pickLive(tab, hsvToHex(hsv), "sv");
  });
  sv.addEventListener("keydown", (e) => {
    const d = e.shiftKey ? 0.1 : 0.02;
    const k: Record<string, [number, number]> = { ArrowLeft: [-d, 0], ArrowRight: [d, 0], ArrowUp: [0, d], ArrowDown: [0, -d] };
    const m = k[e.key];
    if (!m) return;
    e.preventDefault();
    hsv = { ...hsv, s: Math.max(0, Math.min(1, hsv.s + m[0])), v: Math.max(0, Math.min(1, hsv.v + m[1])) };
    pickLive(tab, hsvToHex(hsv), "sv");
  });
  const hue = h("div", "hue", [h("div", "knob")]);
  hue.tabIndex = 0;
  hue.dataset.key = "hue-" + tab;
  hue.setAttribute("role", "slider");
  hue.setAttribute("aria-label", "Hue");
  hue.setAttribute("aria-valuemin", "0");
  hue.setAttribute("aria-valuemax", "360");
  dragArea(hue, (x) => {
    hsv = { ...hsv, h: Math.min(359.9, x * 360) };
    pickLive(tab, hsvToHex(hsv), "hue");
  });
  hue.addEventListener("keydown", (e) => {
    const d = e.shiftKey ? 15 : 2;
    const m = e.key === "ArrowLeft" || e.key === "ArrowDown" ? -d : e.key === "ArrowRight" || e.key === "ArrowUp" ? d : 0;
    if (!m) return;
    e.preventDefault();
    hsv = { ...hsv, h: (hsv.h + m + 360) % 360 };
    pickLive(tab, hsvToHex(hsv), "hue");
  });
  const input = h("input", "in hex mono") as HTMLInputElement;
  input.dataset.key = "hex-" + tab;
  input.maxLength = 7;
  input.spellcheck = false;
  input.autocomplete = "off";
  input.setAttribute("aria-label", "Colour as #RRGGBB");
  input.value = hsvToHex(hsv);
  const err = h("div", "hexerr err hidden", ["Six hex digits, like #3FB950"]);
  input.addEventListener("input", () => {
    const t = input.value.trim();
    const c = cleanHex(t.startsWith("#") ? t : "#" + t);
    // wrong as typed so far (a letter past F, too long), or complete and still not a colour
    const bad = !c && (!/^#?[0-9a-fA-F]{0,6}$/.test(t) || t.replace("#", "").length >= 6);
    input.classList.toggle("bad", bad);
    input.classList.toggle("good", !!c);
    err.classList.toggle("hidden", !bad);
    if (!c) return;
    hsv = hexToHsv(c, hsv.h);
    pickLive(tab, c, "hex");
  });
  input.addEventListener("change", () => {
    const t = input.value.trim();
    const c = cleanHex(t.startsWith("#") ? t : "#" + t);
    if (!c) {
      input.classList.add("bad");
      err.classList.remove("hidden");
      return;
    }
    input.value = c;
    flushColour();
  });
  input.addEventListener("keydown", (e) => {
    if (e.key === "Enter") input.dispatchEvent(new Event("change"));
  });
  const done = btn("Done", "ghost", "check", () => {
    customOpen = false;
    flushColour();
    render();
  }, "done-" + tab);
  const p = h("div", "picker", [sv, hue, h("div", "hexrow", [h("span", "now"), input, done]), err]);
  return p;
}

function colourSection(it: PiItem | undefined): HTMLElement {
  const tabs = colourTabs(it);
  if (!tabs.includes(colourTab)) colourTab = "on";
  const tab = colourTab;
  const v = colourSetting(tab);
  const wrap = h("div", "colours");
  // the two tabs, each with its colour now
  const seg = h("div", "seg");
  seg.setAttribute("role", "tablist");
  seg.setAttribute("aria-label", "Which colour");
  for (const [t, word] of tabs.map((x) => [x, COLOUR_TAB_WORDS[x]] as [ColourTab, string])) {
    const cv = colourSetting(t);
    const b = h("button", t === tab ? "on" : "", [h("span", "cdot" + (cv ? "" : " auto")), word]);
    b.type = "button";
    b.dataset.tab = t;
    b.dataset.key = "tab-" + t;
    b.setAttribute("role", "tab");
    b.setAttribute("aria-selected", String(t === tab));
    (b.firstChild as HTMLElement).style.setProperty("--c", colourOf(cv) ?? autoColour(t, it));
    b.addEventListener("click", () => {
      if (colourTab === t) return;
      colourTab = t;
      customOpen = false;
      render();
    });
    b.addEventListener("keydown", (e) => {
      if (e.key !== "ArrowLeft" && e.key !== "ArrowRight") return;
      e.preventDefault();
      colourTab = tabs[(tabs.indexOf(colourTab) + (e.key === "ArrowLeft" ? tabs.length - 1 : 1)) % tabs.length]!;
      customOpen = false;
      render();
    });
    seg.append(b);
  }
  wrap.append(h("div", "chead", [h("label", "f", ["Colours"]), seg]));
  // what is set now
  const [word, hex] = colourWords(v);
  const chip = h("div", "cchip" + (v ? "" : " auto"), [h("span", "sq"), h("span", "cn", [word]), h("span", "cx mono", [v ? hex : AUTO_WORDS[tab]])]);
  chip.style.setProperty("--c", hex || autoColour(tab, it));
  chip.setAttribute("aria-live", "polite");
  // Auto, the named colours, the user's own
  const grid = h("div", "sws");
  grid.setAttribute("role", "radiogroup");
  grid.setAttribute("aria-label", COLOUR_TAB_WORDS[tab]);
  const own = !!v && !!cleanHex(v);
  const sw = (cls: string, val: string, title: string, colour: string | null, kids: (Node | string)[] = []) => {
    const sel = val === "custom" ? own : (v ?? "") === val;
    const b = h("button", "sw " + cls + (sel ? " sel" : ""), kids);
    b.type = "button";
    b.title = title;
    b.dataset.v = val;
    b.setAttribute("role", "radio");
    b.setAttribute("aria-checked", String(sel));
    b.setAttribute("aria-label", title);
    if (colour) b.style.setProperty("--c", colour);
    return b;
  };
  const auto = sw("auto", "", tab === "on" ? "Auto - the item's own colour" : tab === "busy" ? "Auto - amber" : "Auto - the look's own off style", autoColour(tab, it), [h("span", "", ["Auto"])]);
  auto.addEventListener("click", () => {
    customOpen = false;
    chooseColour(tab, undefined);
  });
  grid.append(auto);
  for (const id of [...SWATCH_ORDER.filter((x) => x in ACCENTS), ...Object.keys(ACCENTS).filter((x) => !SWATCH_ORDER.includes(x))]) {
    const a = ACCENTS[id]!;
    const b = sw("", id, a.name, a.colour);
    b.addEventListener("click", () => {
      customOpen = false;
      chooseColour(tab, id);
    });
    grid.append(b);
  }
  const custom = sw("custom" + (own ? " set" : "") + (customOpen ? " open" : ""), "custom", own ? "Your own colour - " + hex : "Your own colour…", own ? hex : null, [ic("edit", "sm")]);
  custom.setAttribute("aria-expanded", String(customOpen));
  custom.addEventListener("click", () => {
    customOpen = !customOpen;
    if (customOpen) syncHsv(tab, it);
    render();
  });
  grid.append(custom);
  grid.addEventListener("keydown", (e) => swatchKeys(grid, e));
  const panel = h("div", "cpanel", [chip, grid]);
  panel.setAttribute("role", "tabpanel");
  if (customOpen) {
    syncHsv(tab, it);
    panel.append(ownPicker(tab));
  }
  const noOnOff = KIND === "reading" || KIND === "computed" || KIND === "scene" || KIND === "status";
  panel.append(h("p", "muted small chint", [tab === "busy"
    ? "Working: from the press until the lock answers (a few seconds), the key in this colour."
    : tab === "on"
    ? "Lit, on, heating, open: the key in this colour."
    : noOnOff
      ? "This item is not on or off: the On colour is its colour, the Off colour tints what is drawn grey while it is idle."
      : "Off: the border, icon and state in this colour, as each look draws them. Auto keeps the look's own grey."]));
  wrap.append(panel);
  queueMicrotask(() => paintColour(tab));
  return wrap;
}

/** Hold to confirm, per key - on and locked where ZIGMon asks for it. */
function holdSwitch(it: PiItem | undefined): HTMLElement {
  const forced = !!it?.hold;
  const on = forced || settings.hold === true;
  const s = h("div", "switch hold" + (on ? " on" : "") + (forced ? " locked" : ""), [
    h("span", "hl", [h("span", "hand", [ic("hand")]), h("span", "", [h("b", "", ["Hold to confirm (1.5 s)"]), h("span", "muted small", [forced
      ? "ZIGMon requires it for this item"
      : "A short press does nothing; keep it pressed while the ring fills"])])]),
    forced ? ic("lock", "sm") : h("span", "k"),
  ]);
  if (!forced) s.addEventListener("click", () => saveSettings({ hold: !on || undefined }));
  return s;
}

/** (1.2) "By hand", as ZIGMon's buttons have it: the rules leave alone what this key switched on. */
function byHandSwitch(): HTMLElement {
  const on = settings.byHand === true;
  const s = h("div", "switch hold byhand" + (on ? " on" : ""), [
    h("span", "hl", [h("span", "hand", [ic("person")]), h("span", "", [h("b", "", ["By hand"]), h("span", "muted small", [
      "Switched on from this key, rules and schedules leave it alone; switched off from it, they take over again"])])]),
    h("span", "k"),
  ]);
  s.addEventListener("click", () => saveSettings({ byHand: !on || undefined }));
  return s;
}

/** (1.3.6) Long press: on for N minutes - ZIGMon's timer, kept by ZIGMon (it runs on while this PC sleeps). */
function longPressSwitch(): HTMLElement[] {
  // (a chip's minutes are saved as a number now; one saved as a word by 1.3.6 still counts as on)
  const lm = longMinutesOf(settings);
  const on = lm !== null;
  const m = lm ?? 30;
  const s = h("div", "switch hold longpress" + (on ? " on" : ""), [
    h("span", "hl", [h("span", "hand", [ic("stopwatch")]), h("span", "", [h("b", "", ["Long press: on for " + minutesLabel(m)]), h("span", "muted small", [
      "Hold the key ¾ s: on now, and ZIGMon switches it off after the minutes - even while this PC sleeps. Hold again while it runs: the timer stops, the switch stays on. A short press does what it always did"])])]),
    h("span", "k"),
  ]);
  s.addEventListener("click", () => saveSettings({ longMinutes: on ? undefined : m }));
  if (!on) return [s];
  const ready = ["5", "10", "15", "30", "60", "120"];
  const out = chips("Long press: on for", ready.map((v) => [v, minutesLabel(Number(v))] as [string, string]), ready.includes(String(m)) ? String(m) : "", "longMinutes");
  const own = h("input", "in") as HTMLInputElement;
  own.type = "number";
  own.min = "1";
  own.max = "720";
  own.step = "1";
  own.placeholder = "minutes";
  own.dataset.key = "longMinutesOwn";
  own.value = ready.includes(String(m)) ? "" : String(m);
  own.addEventListener("change", () => {
    const v = Math.round(Number(own.value));
    if (Number.isFinite(v) && v >= 1 && v <= 720) saveSettings({ longMinutes: v });
  });
  return [s, ...out, h("div", "row", [h("span", "muted small", ["or minutes of your own (1-720)"]), own])];
}

function minutesLabel(m: number): string {
  return m >= 60 && m % 60 === 0 ? m / 60 + " h" : m + " min";
}

/** (1.3.6) A Scene key's state: one choice, where "Run / done" used to be a switch of "Shown on the key". */
function sceneStateSection(): HTMLElement[] {
  const now = String(settings.sceneState ?? (settings.showState === false ? "hidden" : "run"));
  const opts: [string, string, string][] = [["run", "Run / done", "play"], ["control", "On / off, like a Control key", "power"], ["hidden", "Hidden", "close"]];
  const wrap = h("div", "chips");
  for (const [v, word, iconName] of opts) {
    const c = h("button", "chip" + (now === v ? " on" : ""), [ic(iconName, "sm"), word]);
    c.type = "button";
    c.dataset.state = v;
    c.setAttribute("aria-pressed", now === v ? "true" : "false");
    // the old switch goes with it: "Run / done" back on is the default again
    c.addEventListener("click", () => saveSettings({ sceneState: v === "run" ? undefined : v, showState: undefined }));
    wrap.append(c);
  }
  return [h("label", "f", ["The scene's state"]), wrap, h("p", "muted small", [now === "control"
    ? "Lit with a full frame while the scene is on - a scene that only runs is lit for a moment after each run. With Total power, the watts stay in the middle."
    : now === "hidden" ? "Nothing of its state: no tick, no frame - just the scene." : "A tick after a run, a cross when it failed; a scene that is on shows a small tick."])];
}

/** (1.3.6) Every key's defaults of the countdown and the watts, as the plugin keeps them. */
let lookDefaults: { countdown: { frame: boolean; text: boolean }; power: Record<string, string> } = { countdown: { frame: true, text: true }, power: {} };

/** (1.3.6) A switch's way to off on the key: the frame, the time - each this key's, or every key's. */
function countdownSection(): HTMLElement[] {
  const d = lookDefaults.countdown;
  const frame = settings.countdownFrame === undefined ? d.frame : settings.countdownFrame === true;
  const words = settings.countdownText === undefined ? d.text : settings.countdownText === true;
  const sw = (label: string, hint: string, key: "countdownFrame" | "countdownText", on: boolean) => {
    const own = settings[key] !== undefined;
    const x = h("div", "switch hold" + (on ? " on" : ""), [
      h("span", "hl", [h("span", "hand", [ic(key === "countdownFrame" ? "hourglass" : "stopwatch")]), h("span", "", [h("b", "", [label]),
        h("span", "muted small", [hint + (own ? "" : " · as every key")])])]),
      h("span", "k"),
    ]);
    x.dataset.key = key;
    x.addEventListener("click", () => saveSettings({ [key]: !on }));
    return x;
  };
  const same = settings.countdownFrame === undefined && settings.countdownText === undefined;
  return [
    h("h2", "", [ic("hourglass", "sm"), "Switch-off countdown"]),
    sw("Countdown frame", "The frame drains as the time runs out; a full frame with an hourglass while a sensor still holds it on", "countdownFrame", frame),
    sw("Time left", "“0:12” on a small tab at the top of the frame", "countdownText", words),
    h("div", "btns", [
      btn("Use for every key", "ghost", "layers", () => toPlugin({ t: "lookDefaults", countdown: { frame, text: words } }), "cd-def"),
      same ? null : btn("As every key", "ghost", "refresh", () => saveSettings({ countdownFrame: undefined, countdownText: undefined }), "cd-own"),
    ]),
    // (1.3.9) said where it is switched on, plainly: ZIGMon sends no countdown at all until then
    h("div", "note", [ic("hourglass", "sm"), h("span", "", ["Shown when ZIGMon says when the switch goes off by itself - a sensor rule's “then wait”, an “on for N” timer, the socket's own auto-off. ",
      h("b", "", ["Switch it on in ZIGMon: Settings → Messages → Stream Deck → “Show switch-off countdowns on keys”"]), " (off as ZIGMon comes; until then no key shows a countdown)."])]),
  ];
}

/** (1.3.6) How the key says watts, with what each choice looks like. */
function wattsSection(): HTMLElement[] {
  const g = lookDefaults.power;
  const row = (label: string, key: "powerDecimals" | "powerUnit" | "powerKw", opts: [string, string][], def: string) => {
    const now = typeof settings[key] === "string" ? String(settings[key]) : "";
    const wrap = h("div", "chips");
    const all: [string, string][] = [["", "As every key (" + (opts.find(([v]) => v === (g[key.replace("power", "").toLowerCase()] ?? def))?.[1] ?? def) + ")"], ...opts];
    for (const [v, word] of all) {
      const c = h("button", "chip" + (now === v ? " on" : ""), [word]);
      c.type = "button";
      c.dataset.watts = key + ":" + (v || "default");
      c.addEventListener("click", () => saveSettings({ [key]: v || undefined }));
      wrap.append(c);
    }
    return [h("label", "f", [label]), wrap];
  };
  const own = ["powerDecimals", "powerUnit", "powerKw"].some((k) => settings[k] !== undefined);
  return [
    h("h2", "", [ic("bolt", "sm"), "Watts"]),
    ...row("Decimals", "powerDecimals", [["auto", "Auto · 4.2 · 87"], ["none", "None · 4"], ["one", "One · 4.2 · 87.4"]], "auto"),
    ...row("Unit", "powerUnit", [["small", "W small, grey"], ["same", "W same size"], ["hidden", "Hidden"]], "small"),
    ...row("Kilowatts", "powerKw", [["auto", "From 1000 W · 1.23 kW"], ["never", "Always W · 1234 W"]], "auto"),
    h("div", "btns", [
      own ? btn("Use for every key", "ghost", "layers", () => toPlugin({ t: "lookDefaults", power: {
        ...(settings.powerDecimals ? { decimals: settings.powerDecimals } : {}), ...(settings.powerUnit ? { unit: settings.powerUnit } : {}), ...(settings.powerKw ? { kw: settings.powerKw } : {}),
      } }), "w-def") : null,
      own ? btn("As every key", "ghost", "refresh", () => saveSettings({ powerDecimals: undefined, powerUnit: undefined, powerKw: undefined }), "w-own") : null,
    ]),
  ];
}

/** (1.3.4) Ignore repeated presses: a press within the wait after the last one taken is not sent (a double click no longer switches on and straight off). */
function debounceSwitch(): HTMLElement[] {
  const on = settings.debounce === true;
  const s = h("div", "switch hold debounce" + (on ? " on" : ""), [
    h("span", "hl", [h("span", "hand", [ic("hourglass")]), h("span", "", [h("b", "", ["Ignore repeated presses"]), h("span", "muted small", [
      "A press soon after the last one does nothing - an accidental double press is sent once"])])]),
    h("span", "k"),
  ]);
  s.addEventListener("click", () => saveSettings({ debounce: !on || undefined }));
  if (!on) return [s];
  const ms = typeof settings.debounceMs === "number" ? settings.debounceMs : DEBOUNCE_DEFAULT;
  const i = h("input", "in") as HTMLInputElement;
  i.type = "number";
  i.min = String(DEBOUNCE_MIN);
  i.max = String(DEBOUNCE_MAX);
  i.step = "50";
  i.dataset.key = "debounceMs";
  i.value = String(ms);
  i.addEventListener("change", () => {
    const v = Math.round(Number(i.value));
    saveSettings({ debounceMs: Number.isFinite(v) && v >= DEBOUNCE_MIN && v <= DEBOUNCE_MAX && v !== DEBOUNCE_DEFAULT ? v : undefined });
  });
  return [s, h("div", "row", [h("span", "muted small", ["Wait before reacting again, ms (" + DEBOUNCE_MIN + "-" + DEBOUNCE_MAX + ")"]), i])];
}

// ------------------------------------------------------------------ the page

function render(): void {
  const app = document.getElementById("app");
  if (!app) return;
  const a = document.activeElement as HTMLElement | null;
  const focusKey = a?.dataset?.key;
  const sel = a instanceof HTMLInputElement && a.type !== "number" ? [a.selectionStart, a.selectionEnd] : null;
  const scroll = document.getElementById("list")?.scrollTop ?? 0;
  const parts: (HTMLElement | null)[] = [updateCard(), connectionCard(), picker()];
  if (currentId() && !pickerOpen && !tooOld()) parts.push(factsCard(), lookCard(), optionsCard());
  parts.push(h("div", "foot", [ic("zigmon"), "ZIGMon for Stream Deck " + (status?.plugin ?? "")]));
  app.replaceChildren(...parts.filter((p): p is HTMLElement => p !== null));
  if (focusKey) {
    const e = app.querySelector<HTMLElement>(`[data-key="${focusKey}"]`);
    if (e) {
      e.focus();
      if (sel && e instanceof HTMLInputElement) try { e.setSelectionRange(sel[0] ?? null, sel[1] ?? null); } catch { /* not a text field */ }
    }
  }
  queueMicrotask(() => {
    const l = document.getElementById("list");
    if (l) l.scrollTop = scroll;
  });
}

setInterval(() => {
  const t = document.querySelector<HTMLElement>(".timer");
  if (t && t.dataset.expires) t.replaceWith(timer(Number(t.dataset.expires)));
}, 1000);

render();

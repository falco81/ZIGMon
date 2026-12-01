/**
 * (1.3.6) The property inspectors of the Light dial and the Room page keys (the page's
 * <body data-action="lightdial|roompage"> says which), in the other inspectors' look (pi.css):
 * the connection, then what is picked and how it behaves. It talks to the Stream Deck app over its
 * WebSocket and to the plugin with sendToPlugin - never to ZIGMon - and shows server text with
 * textContent only.
 */
import { iconMarkup } from "../core/icons.js";
import { P } from "../core/palette.js";

type Settings = Record<string, string | number | boolean | null | undefined>;
interface Status { phase: string; message: string; plugin: string; address: string; house: string; zigmon: string; pair: { code: string; expires: number } | null }
interface DialItem { id: string; name: string; room: string | null; kind: string; allowed: boolean; on: boolean | null; dimmable: boolean; ct: boolean; pct: number | null }
interface RoomRow { id: string; name: string; devices: number }

const KIND = document.body.dataset.action === "roompage" ? "roompage" : "lightdial";

let ws: WebSocket | null = null;
let ctx = "";
let actionUuid = "";
let settings: Settings = {};
let status: Status | null = null;
let items: DialItem[] = [];
let rooms: RoomRow[] = [];
let groupOk = true;
let loaded = false;
let query = "";
let addressDraft: string | null = null;

// ------------------------------------------------------------------ tiny DOM helpers (as pi.ts)

function h<K extends keyof HTMLElementTagNameMap>(tag: K, cls?: string, kids?: (Node | string | null | undefined | false)[]): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  for (const k of kids ?? []) if (k !== null && k !== undefined && k !== false) e.append(typeof k === "string" ? document.createTextNode(k) : k);
  return e;
}

function ic(name: string, cls = ""): SVGSVGElement {
  const s = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.setAttribute("class", ("i " + cls).trim());
  s.setAttribute("aria-hidden", "true");
  s.innerHTML = iconMarkup(name, "sensor");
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

function btn(label: string, cls: string, iconName: string | null, onClick: () => void): HTMLButtonElement {
  const b = h("button", "btn " + cls, [iconName ? ic(iconName, "sm") : null, label]);
  b.type = "button";
  b.addEventListener("click", onClick);
  return b;
}

function chip(label: string, on: boolean, onClick: () => void, iconName?: string): HTMLButtonElement {
  const b = h("button", "chip" + (on ? " on" : ""), [iconName ? ic(iconName, "sm") : null, label]);
  b.type = "button";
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

function save(patch: Settings): void {
  settings = { ...settings, ...patch };
  for (const k of Object.keys(settings)) if (settings[k] === undefined || settings[k] === null) delete settings[k];
  sd({ event: "setSettings", context: ctx, payload: settings });
  render();
}

const str = (v: unknown, most: number): string => (typeof v === "string" ? v.slice(0, most) : "");

function onMessage(ev: MessageEvent): void {
  let m: { event?: string; payload?: Record<string, unknown> };
  try {
    m = JSON.parse(String(ev.data));
  } catch {
    return;
  }
  if (m.event === "didReceiveSettings") {
    settings = (m.payload?.settings as Settings) ?? {};
  } else if (m.event === "sendToPropertyInspector") {
    const p = m.payload ?? {};
    if (p.t === "status" && p.status && typeof p.status === "object") {
      const was = status?.phase;
      status = p.status as Status;
      if (status.phase === "online" && was !== "online") toPlugin({ t: "catalog" });
    } else if (p.t === "catalog") {
      loaded = true;
      if (Array.isArray(p.items)) {
        items = (p.items as Record<string, unknown>[]).slice(0, 2000).map((x) => ({
          id: str(x.id, 160), name: str(x.name, 80), room: x.room ? str(x.room, 60) : null, kind: str(x.kind, 20), allowed: x.allowed === true,
          on: x.on === true ? true : x.on === false ? false : null, dimmable: x.dimmable === true, ct: x.ct === true, pct: typeof x.pct === "number" ? x.pct : null,
        })).filter((x) => x.id);
      }
      if (Array.isArray(p.rooms)) {
        rooms = (p.rooms as Record<string, unknown>[]).slice(0, 500).map((x) => ({ id: str(x.id, 60), name: str(x.name, 60), devices: typeof x.devices === "number" ? x.devices : 0 })).filter((x) => x.id);
      }
      groupOk = !(p.features && typeof p.features === "object" && (p.features as Record<string, unknown>).group === false);
    }
  }
  render();
}

(window as unknown as Record<string, unknown>).connectElgatoStreamDeckSocket = (port: string, uuid: string, registerEvent: string, _info: string, actionInfo: string) => {
  ctx = uuid;
  try {
    const ai = JSON.parse(actionInfo) as { action: string; payload?: { settings?: Settings } };
    actionUuid = ai.action;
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

// ------------------------------------------------------------------ the connection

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

function connectionCard(): HTMLElement {
  const st = status;
  const ph = PHASE[st?.phase ?? "setup"] ?? PHASE.setup!;
  const card = h("div", "card" + (ph.tone !== "mute" && ph.tone !== "ok" ? " tint-" + ph.tone : ""));
  const online = st?.phase === "online";
  const sub = online ? (st!.house || "ZIGMon") + (st!.zigmon ? " · ZIGMon " + st!.zigmon : "") : st?.message || "ZIGMon for Stream Deck";
  card.append(h("div", "head", [
    h("div", "mark " + (ph.tone === "mute" ? "" : ph.tone), [ic(ph.icon, "lg")]),
    h("div", "grow", [h("div", "t", [ph.title]), h("div", "s", [sub])]),
    h("span", "dot " + (ph.tone === "mute" ? "" : ph.tone)),
  ]));
  if (!st) {
    card.append(h("p", "muted small", ["Waiting for the plugin…"]));
    return card;
  }
  if (st.phase === "setup" || st.phase === "unpaired" || st.phase === "revoked" || st.phase === "denied") {
    const input = h("input", "in") as HTMLInputElement;
    input.type = "url";
    input.placeholder = "https://zigmon.example.net";
    input.spellcheck = false;
    input.value = addressDraft ?? st.address ?? "";
    input.addEventListener("input", () => (addressDraft = input.value));
    const go = () => toPlugin({ t: "connect", address: input.value });
    input.addEventListener("keydown", (e) => e.key === "Enter" && go());
    card.append(h("label", "f", ["Address of your ZIGMon dashboard"]), h("div", "row", [input, btn("Connect", "primary", "link", go)]));
    card.append(h("div", "note", [ic("info", "sm"), h("span", "", ["One connection serves every ZIGMon key. Connecting shows a code here and on your keys; approve it in ZIGMon → ",
      h("b", "", ["Settings → Messages → Stream Deck"]), "."])]));
  } else if (st.phase === "pairing" && st.pair) {
    const [a, b] = st.pair.code.split("-");
    card.append(h("div", "code", [h("div", "k", [a ?? "", h("span", "dash", ["-"]), b ?? ""]), h("div", "l", ["Approve this code in ZIGMon"])]));
    card.append(h("div", "btns", [btn("Cancel", "", "close", () => toPlugin({ t: "cancel" }))]));
  } else if (st.phase === "offline" || st.phase === "connecting" || st.phase === "off") {
    card.append(h("div", "btns", [btn("Try now", "", "refresh", () => toPlugin({ t: "retry" }))]));
  } else if (st.phase === "cert") {
    card.append(h("div", "note warn", [ic("shieldAlert", "sm"), h("span", "", ["Check and trust the certificate in the settings of any other ZIGMon key (Control, Light…)."])]));
  }
  return card;
}

// ------------------------------------------------------------------ the Light dial

const KIND_LOOK: Record<string, [string, string, string]> = {
  light: ["bulbOn", P.warn, "Lights"],
  dimmer: ["bulbOn", P.warn, "Lights"],
  room: ["sofa", P.info, "Rooms"],
  scene: ["scene", P.purple, "Scenes"],
};

function dialSub(it: DialItem): string {
  if (it.kind === "room") return it.dimmable ? "Every light in the room" : "No dimmable light";
  if (it.kind === "scene") return it.dimmable ? "The lights of the scene" : "No dimmable light";
  return (it.room ? it.room + " · " : "") + (it.dimmable ? (it.ct ? "brightness, colour temperature" : "brightness") : "not dimmable");
}

function dialState(it: DialItem): [string, boolean] {
  if (it.on === true) return [it.pct !== null && it.dimmable ? it.pct + "%" : "On", true];
  return [it.on === false ? "Off" : "", false];
}

function dialPicker(): HTMLElement {
  const card = h("div", "card");
  const sel = items.find((i) => i.id === settings.item);
  card.append(h("h2", "", [ic("dial", "sm"), "What the dial controls", loaded ? h("span", "count", [String(items.length)]) : null]));
  if (sel) {
    const [ico, col] = KIND_LOOK[sel.kind] ?? KIND_LOOK.light!;
    const [word, on] = dialState(sel);
    card.append(h("div", "picked", [tile(ico, col), h("div", "grow", [h("div", "n", [sel.name]), h("div", "s", [dialSub(sel)])]), word ? h("span", "tag " + (on ? "ok" : "mute"), [word]) : null]));
    if (!sel.dimmable) card.append(h("div", "note", [ic("info", "sm"), h("span", "", ["It cannot be dimmed: the strip says so, and a push still switches it."])]));
    if ((sel.kind === "room" || sel.kind === "scene") && !groupOk)
      card.append(h("div", "note warn", [ic("download", "sm"), h("span", "", ["This ZIGMon is too old to dim a room or a scene. Update ZIGMon, or pick a light."])]));
  }
  const search = h("input", "in") as HTMLInputElement;
  search.type = "search";
  search.placeholder = "Find a light, a room or a scene…";
  search.value = query;
  search.addEventListener("input", () => {
    query = search.value;
    renderList();
  });
  card.append(h("div", "search", [ic("search", "sm"), search]));
  const list = h("div", "list");
  list.id = "list";
  card.append(list);
  const renderList = () => {
    const q = query.trim().toLowerCase();
    const hits = items.filter((i) => !q || (i.name + " " + (i.room ?? "")).toLowerCase().includes(q));
    const kids: HTMLElement[] = [];
    for (const group of ["Lights", "Rooms", "Scenes"]) {
      const g = hits.filter((i) => (KIND_LOOK[i.kind] ?? KIND_LOOK.light!)[2] === group);
      if (!g.length) continue;
      kids.push(h("div", "room", [group, h("span", "c", [String(g.length)])]));
      for (const it of g) {
        const [ico, col] = KIND_LOOK[it.kind] ?? KIND_LOOK.light!;
        const [word, on] = dialState(it);
        const o = h("div", "opt" + (it.id === settings.item ? " sel" : "") + (it.dimmable ? "" : " locked"), [
          tile(ico, it.dimmable ? col : P.muted, true),
          h("div", "grow", [h("div", "n", [it.name]), h("div", "s", [dialSub(it)])]),
          word ? h("span", "st" + (on ? " on" : ""), [word]) : null,
        ]);
        o.addEventListener("click", () => save({ item: it.id }));
        kids.push(o);
      }
    }
    if (!kids.length) {
      kids.push(h("div", "empty", [ic(loaded ? "search" : "hourglass"), !loaded ? "Loading…" : status?.phase !== "online" ? "Connect to ZIGMon first." : q ? "Nothing matches." : "ZIGMon shows this deck no light, room or scene."]));
    }
    list.replaceChildren(...kids);
  };
  renderList();
  return card;
}

function dialOptions(): HTMLElement {
  const card = h("div", "card");
  card.append(h("h2", "", [ic("edit", "sm"), "The dial"]));
  const mode = settings.dialMode === "ct" ? "ct" : "brightness";
  const seg = h("div", "seg");
  for (const [v, label, ico] of [["brightness", "Brightness", "sun"], ["ct", "Colour temp.", "thermo"]] as const) {
    const b = h("button", mode === v ? "on" : "", [ic(ico, "sm"), label]);
    b.type = "button";
    b.addEventListener("click", () => save({ dialMode: v === "ct" ? "ct" : undefined }));
    seg.append(b);
  }
  card.append(h("label", "f", ["Turning changes"]), seg);
  const step = typeof settings.step === "number" ? settings.step : 5;
  card.append(h("label", "f", ["Brightness per click"]), h("div", "chips", [1, 2, 5, 10, 20].map((s) => chip(s + "%", step === s, () => save({ step: s === 5 ? undefined : s })))));
  const label = h("input", "in") as HTMLInputElement;
  label.placeholder = "The name in ZIGMon";
  label.maxLength = 40;
  label.value = typeof settings.label === "string" ? settings.label : "";
  label.addEventListener("change", () => save({ label: label.value.trim() || undefined }));
  card.append(h("label", "f", ["Name on the strip"]), label);
  card.append(h("ol", "steps", [
    h("li", "", [h("b", "", ["Turn"]), " for the " + (mode === "ct" ? "colour temperature" : "brightness") + "; ", h("b", "", ["push and turn"]), " for the " + (mode === "ct" ? "brightness" : "colour temperature") + "."]),
    h("li", "", [h("b", "", ["Push"]), " or ", h("b", "", ["touch"]), " the strip to switch it on or off."]),
    h("li", "", ["ZIGMon gets the value you stop at, at most about three times a second."]),
  ]));
  card.append(h("div", "note", [ic("key", "sm"), h("span", "", ["A room's or a scene's lights are each dimmed by their own permission in ZIGMon (", h("b", "", ["Dim"]), ", and ", h("b", "", ["Switch"]), " for on and off)."])]));
  return card;
}

// ------------------------------------------------------------------ the Room page

const ROLES: [string, string, string, string][] = [
  ["slot", "Slot", "grid", "Shows one device of the room. Slots fill row by row, left to right."],
  ["title", "Room title", "sofa", "The room's name, temperature and lights on. A press shows the next page."],
  ["prevRoom", "Previous room", "left", "Goes to the room before, in ZIGMon's order."],
  ["nextRoom", "Next room", "right", "Goes to the room after, in ZIGMon's order."],
  ["prevPage", "Previous page", "up", "More devices than slots: the page before."],
  ["nextPage", "Next page", "down", "More devices than slots: the page after."],
];

function roleCard(): HTMLElement {
  const role = typeof settings.role === "string" ? settings.role : "slot";
  const card = h("div", "card");
  card.append(h("h2", "", [ic("grid", "sm"), "This key is"]));
  const grid = h("div", "chips duo");
  for (const [id, label, ico] of ROLES) grid.append(chip(label, role === id, () => save({ role: id === "slot" ? undefined : id }), ico));
  card.append(grid);
  const r = ROLES.find((x) => x[0] === role) ?? ROLES[0]!;
  card.append(h("div", "note", [ic(r[2], "sm"), h("span", "", [r[3]])]));
  return card;
}

function startCard(): HTMLElement {
  const card = h("div", "card");
  card.append(h("h2", "", [ic("home", "sm"), "Start on", loaded ? h("span", "count", [String(rooms.length)]) : null]));
  const chosen = typeof settings.room === "string" ? settings.room : "";
  const list = h("div", "list");
  const first = h("div", "opt" + (!chosen ? " sel" : ""), [tile("sofa", P.info, true), h("div", "grow", [h("div", "n", ["The first room"]), h("div", "s", ["as ZIGMon orders them"])])]);
  first.addEventListener("click", () => save({ room: undefined }));
  list.append(first);
  for (const r of rooms) {
    const o = h("div", "opt" + (chosen === r.id ? " sel" : ""), [tile("sofa", P.info, true), h("div", "grow", [h("div", "n", [r.name]), h("div", "s", [r.devices + (r.devices === 1 ? " device" : " devices")])])]);
    o.addEventListener("click", () => save({ room: r.id }));
    list.append(o);
  }
  if (loaded && !rooms.length) list.append(h("div", "empty", [ic("sofa"), "No rooms yet. Make them in ZIGMon → Rooms & heating, and put devices in them."]));
  card.append(list);
  card.append(h("p", "muted small", ["Every Room page key on this deck shows the same room; the first key that names one decides where the page starts."]));
  return card;
}

function howCard(): HTMLElement {
  const card = h("div", "card");
  card.append(h("h2", "", [ic("info", "sm"), "Setting up a room page"]));
  card.append(h("ol", "steps", [
    h("li", "", ["Make a new ", h("b", "", ["page"]), " (or a profile) for this deck in Stream Deck."]),
    h("li", "", ["Fill it with ", h("b", "", ["Room Page"]), " keys - copy one and paste it onto the others."]),
    h("li", "", ["Set a few to ", h("b", "", ["Room title"]), ", ", h("b", "", ["Previous room"]), " and ", h("b", "", ["Next room"]), "; leave the rest as Slots."]),
    h("li", "", ["More devices than slots? Add ", h("b", "", ["Next page"]), ", or press the title."]),
  ]));
  card.append(h("p", "muted small", ["It works on any deck: an XL's 32 keys, a Stream Deck's 15, a Mini's 6 or a +'s 8. A slot works as that device's own key - a press switches it, a reading shows its value."]));
  return card;
}

// ------------------------------------------------------------------ the page

function render(): void {
  const app = document.getElementById("app");
  if (!app) return;
  const focused = document.activeElement instanceof HTMLInputElement && document.activeElement.type === "search";
  const scroll = document.getElementById("list")?.scrollTop ?? 0;
  const parts: HTMLElement[] = [connectionCard()];
  if (status?.phase === "online" || loaded) {
    if (KIND === "lightdial") {
      parts.push(dialPicker());
      if (settings.item) parts.push(dialOptions());
    } else {
      parts.push(roleCard());
      if (!settings.role || settings.role === "title" || settings.role === "slot") parts.push(startCard());
      parts.push(howCard());
    }
  }
  parts.push(h("div", "foot", [ic("zigmon"), "ZIGMon for Stream Deck " + (status?.plugin ?? "")]));
  app.replaceChildren(...parts);
  if (focused) app.querySelector<HTMLInputElement>('input[type="search"]')?.focus();
  queueMicrotask(() => {
    const l = document.getElementById("list");
    if (l) l.scrollTop = scroll;
  });
}

render();

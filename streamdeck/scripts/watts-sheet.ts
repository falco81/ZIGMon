/**
 * (1.3.6) A contact sheet of the watts on every kind of key that shows them, for looking at (not part of the
 * build): Control keys of a Shelly light, a light whose words alone say its watts, sockets with and
 * without metering, a monitor-only socket; a Reading of power, a Scene showing its devices' watts; and two
 * that are no watts (a brightness, a temperature) - each in the three Unit styles, in several looks.
 *   node out/scripts/watts-sheet.js <output png> [title]
 */
import { mkdirSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { pathToFileURL } from "node:url";
import type { Hub } from "../src/core/hub.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { esc } from "../src/core/svg.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "../test/fake-zigmon.js";

const require = createRequire(import.meta.url);
const png = process.argv[2] ?? "watts-sheet.png";
const title = process.argv[3] ?? "Watts on every key";
mkdirSync(dirname(png), { recursive: true });

const st = (o: Record<string, unknown>) => ({ on: null, value: null, value_text: "", attrs: {}, online: true, battery: null, at: 1700000000, ...o });
const sw = (id: string, name: string, kind: string, o: Record<string, unknown>, cap = "switch") =>
  ({ id, name, room: "Obyvak", kind, icon: kind === "light" ? "light" : "plug", cap, actions: cap === "switch" ? ["toggle", "on", "off", "timer"] : [], attrs: [], allowed: true, hold: false, state: st(o) });
const raw = [
  sw("loz", "Loznice", "light", { on: true, value: 4.3, value_text: "4.3 W", attrs: { power: 4.3 } }),
  sw("lozdim", "Loznice DIM", "light", { on: true, value_text: "4.3 W" }),
  sw("kuch", "Kuchyne", "light", { on: true, value: 87.4, value_text: "87.4 W", attrs: { power: 87.4 } }),
  sw("atv", "L-AppleTV", "socket", { on: false, value: 0, value_text: "0 W", attrs: { power: 0 } }),
  sw("kettle", "Kettle", "socket", { on: true, value: 1840, value_text: "1840 W", attrs: { power: 1840 } }),
  sw("plain", "L-XBox", "socket", { on: true }),
  sw("mon", "W-OldPC-L", "socket", { on: null, value: 262, value_text: "262 W", attrs: { power: 262 } }, "view"),
  { id: "read:p", name: "Pracka · Power", room: "Koupelna", kind: "reading", icon: "bolt", cap: "view", actions: [], allowed: true, hold: false,
    attrs: [{ key: "power", label: "Power", type: "number", unit: "W", min: null, max: null }], state: st({ value: 87.4, value_text: "87.4 W" }) },
  { id: "scene:tv", name: "L-TV", room: "Obyvak", kind: "scene", icon: "scene", cap: "scenes", actions: ["run", "toggle", "on", "off"], attrs: [], allowed: true, hold: false,
    state: st({ on: true, value_text: "on", attrs: { members: 3, as_set: 3, power_w: 87.4 } }) },
  { id: "zb:1:state", name: "Hall light", room: "Hall", kind: "light", icon: "light", cap: "switch", actions: ["toggle", "on", "off", "set"], allowed: true, hold: false,
    attrs: [{ key: "brightness", label: "Brightness", type: "number", unit: null, min: 0, max: 254 }], state: st({ on: true, value_text: "47 %", attrs: { brightness: 120 } }) },
  { id: "read:t", name: "Teplota", room: "Obyvak", kind: "reading", icon: "thermo", cap: "view", actions: [], allowed: true, hold: false,
    attrs: [{ key: "temperature", label: "Temperature", type: "number", unit: "°C", min: null, max: null }], state: st({ value: 21.5, value_text: "21.5 °C" }) },
];
const items: Item[] = raw.map((r) => parseItem(r));
const map = new Map(items.map((i) => [i.id, i]));
const hub = {
  currentPhase: "online", pairCode: null, currentMessage: "", item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [], series: () => null,
  supports: () => true, deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined, allItems: () => [...map.values()], allRooms: () => [],
  command: async () => ({ ok: true, said: "", state: null }), countdownDefaults: () => ({ frame: true, text: true }), powerDefaults: () => ({}),
} as unknown as Hub;

const CASES: [string, ActionKind, Record<string, unknown>][] = [
  ["Light 4.3 W (Shelly)", "control", { item: "loz" }],
  ["Light, words only", "control", { item: "lozdim" }],
  ["Light 87.4 W", "control", { item: "kuch" }],
  ["Socket 0 W, off", "control", { item: "atv" }],
  ["Socket 1840 W", "control", { item: "kettle" }],
  ["Socket, no metering", "control", { item: "plain" }],
  ["Monitor-only 262 W", "control", { item: "mon" }],
  ["Reading power 87.4", "reading", { item: "read:p" }],
  ["Scene, its watts", "scene", { item: "scene:tv", sceneShow: "power" }],
  ["Light 47 % (no watts)", "control", { item: "zb:1:state" }],
  ["21.5 °C (no watts)", "reading", { item: "read:t" }],
];
const LOOKS: [string, Record<string, unknown>][] = [
  ["Classic", {}], ["Classic, state hidden", { showState: false }], ["Big value", { theme: "bigvalue" }], ["Minimal", { theme: "minimal" }],
  ["Huge", { theme: "huge" }], ["Tile", { theme: "tile" }], ["Light", { theme: "light" }], ["High contrast", { theme: "contrast" }],
  ["Gauge", { theme: "gauge" }], ["Glass", { theme: "glass" }], ["LCD", { theme: "lcd" }], ["Dot", { theme: "dot" }],
];
const STYLES: [string, string][] = [["small", "W small, grey"], ["same", "W same size"], ["hidden", "Hidden"]];

function draw(kind: ActionKind, settings: Record<string, unknown>): string {
  const s = new MockSurface("Keypad", "XL-1");
  const v = new ActionView(kind, hub, s, settings);
  v.draw(true);
  v.dispose();
  return s.svg;
}
const img = (svg: string) => `<img class="k" src="data:image/svg+xml;base64,${Buffer.from(svg).toString("base64")}">`;

let blocks = "";
for (const [look, ls] of LOOKS) {
  let rows = `<tr><th></th>${STYLES.map(([, w]) => `<th>${esc(w)}</th>`).join("")}</tr>`;
  for (const [label, kind, cs] of CASES) {
    rows += `<tr><td class="lab">${esc(label)}</td>${STYLES.map(([u]) => `<td>${img(draw(kind, { ...cs, ...ls, powerUnit: u }))}</td>`).join("")}</tr>`;
  }
  blocks += `<div class="blk"><h2>${esc(look)}</h2><table>${rows}</table></div>`;
}
const page = `<!doctype html><html><head><meta charset="utf-8"><style>
  body{margin:0;background:#07090c;font-family:Inter,Segoe UI,sans-serif;color:#8B94A3;padding:20px 24px;width:2060px}
  h1{font-size:20px;color:#E6E9EF;margin:0 0 8px} h2{font-size:14px;color:#E6E9EF;margin:12px 0 6px}
  .grid{display:flex;flex-wrap:wrap;gap:10px 26px} table{border-spacing:4px} th{font-size:10.5px;font-weight:600}
  td.lab{font-size:11px;color:#C9D1D9;text-align:right;width:118px}
  img.k{width:96px;height:96px;border-radius:12px;box-shadow:0 0 0 2px #1b1f25;display:block}
  </style></head><body><h1>${esc(title)}</h1><div class="grid">${blocks}</div></body></html>`;
const html = png.replace(/\.png$/, "") + ".html";
writeFileSync(html, page);
const { chromium } = require("playwright");
const browser = await chromium.launch();
try {
  const pg = await browser.newPage({ viewport: { width: 2100, height: 900 }, deviceScaleFactor: 1 });
  await pg.goto(pathToFileURL(html).href);
  await pg.waitForTimeout(300);
  await pg.screenshot({ path: png, fullPage: true });
} finally {
  await browser.close();
}
console.log("watts sheet: " + png);

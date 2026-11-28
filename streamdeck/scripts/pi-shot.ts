/**
 * (1.3) Pictures of property inspectors, for looking at (not part of the build): each action's
 * inspector against the fake ZIGMon, full height, side by side.
 *   node out/scripts/pi-shot.js <output.png> [kind[:json settings]] ...
 * With no kinds, every action. Needs the bundle (npx rollup -c) for ui/pi.js.
 */
import { mkdirSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { catalogMessage, sizeDefaultsMessage } from "../src/core/piapi.js";
import { parseItem } from "../src/core/protocol.js";
import { parseSmsBook } from "../src/core/smsbook.js";
import { esc } from "../src/core/svg.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { extendedItems, MockSurface, sampleBook, sampleItems } from "../test/fake-zigmon.js";
import { sheetHub } from "./sheet.js";

const require = createRequire(import.meta.url);
const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, "..", "..");
const outPng = process.argv[2] ?? join(root, "out", "shots", "pi.png");
const outDir = dirname(outPng);
mkdirSync(outDir, { recursive: true });

const ALL: [ActionKind, Record<string, unknown>][] = [
  ["control", { item: "Lampa" }], ["reading", { item: "read:0xe5:temperature" }], ["thermostat", { item: "zb:0xc3:trv" }], ["dimmer", { item: "zb:0xb2:light" }],
  ["blinds", {}], ["scene", {}], ["status", {}], ["power", {}], ["security", {}], ["heatgroup", {}], ["away", {}], ["openings", {}], ["batteries", {}],
  ["zigbee", {}], ["timer", { item: "Lampa", minutes: 15 }], ["room", { item: "room:r2" }], ["sms", { smsMode: "last" }], ["sms", { smsMode: "compose" }], ["sms", { smsMode: "status" }],
  ["computed", {}],
];
const asked: [ActionKind, Record<string, unknown>][] = process.argv.slice(3).map((a) => {
  const i = a.indexOf(":");
  return i < 0 ? [a as ActionKind, {}] : [a.slice(0, i) as ActionKind, JSON.parse(a.slice(i + 1)) as Record<string, unknown>];
});
const list = asked.length ? asked : ALL;

const items = [...sampleItems(), ...extendedItems()].map((r) => parseItem(r));
const { chromium } = require("playwright");
const browser = await chromium.launch();
const shots: [string, string][] = [];
try {
  for (const [n, [kind, settings]] of list.entries()) {
    const hub = sheetHub(items);
    const book = parseSmsBook(sampleBook());
    Object.assign(hub, { sizeDefaults: () => null, smsBook: () => book });
    const v = new ActionView(kind, hub, new MockSurface("Keypad", "XL-1"), settings);
    const msgs = [{ t: "status", status: hub.status() }, catalogMessage(hub, kind), sizeDefaultsMessage(hub, kind),
      { t: "preview", image: v.previewImage(), looks: v.previewSet(), facts: v.facts() }];
    v.dispose();
    const pg = await browser.newPage({ viewport: { width: 350, height: 600 }, deviceScaleFactor: 2 });
    await pg.addInitScript((init: { msgs: unknown[] }) => {
      class MockWS {
        readyState = 1;
        onopen: (() => void) | null = null;
        onmessage: ((e: { data: string }) => void) | null = null;
        constructor() {
          setTimeout(() => this.onopen?.(), 5);
        }
        send(raw: string) {
          const m = JSON.parse(raw);
          if (m.event === "sendToPlugin" && m.payload?.t === "hello") {
            for (const p of init.msgs) setTimeout(() => this.onmessage?.({ data: JSON.stringify({ event: "sendToPropertyInspector", payload: p }) }), 5);
          }
        }
      }
      (window as unknown as { WebSocket: unknown }).WebSocket = MockWS;
    }, { msgs });
    await pg.goto(pathToFileURL(join(root, "com.zigmon.streamdeck.sdPlugin", "ui", kind + ".html")).href);
    await pg.evaluate(([st, k]: [Record<string, unknown>, string]) => {
      (window as unknown as { connectElgatoStreamDeckSocket: (...a: string[]) => void }).connectElgatoStreamDeckSocket(
        "1", "PI", "registerPropertyInspector", "{}", JSON.stringify({ action: "com.zigmon.streamdeck." + k, device: "XL-1", payload: { settings: st } }));
    }, [settings, kind] as [Record<string, unknown>, string]);
    await pg.waitForTimeout(300);
    if (process.env.GAPS) {
      // the gaps between the blocks of each card, for checking the rhythm by eye
      const gaps = await pg.evaluate(() => Array.from(document.querySelectorAll(".card")).map((c) => {
        const out: string[] = [];
        let prev: Element | null = null;
        for (const e of Array.from(c.children)) {
          const r = e.getBoundingClientRect();
          if (!r.height) continue;
          if (prev) out.push(`${Math.round(r.top - prev.getBoundingClientRect().bottom)} ${e.tagName.toLowerCase()}.${(e.className as string).replace(/ /g, ".")}`);
          prev = e;
        }
        return (c.querySelector("h2")?.textContent ?? "") + ": " + out.join(" | ");
      }));
      console.log(kind + " " + JSON.stringify(settings) + "\n  " + gaps.join("\n  "));
    }
    const file = join(outDir, `pi-${n}-${kind}.png`);
    await pg.screenshot({ path: file, fullPage: true });
    await pg.close();
    shots.push([kind + (Object.keys(settings).length ? " " + JSON.stringify(settings) : ""), file]);
  }
  const page = `<!doctype html><html><head><meta charset="utf-8"><style>
    body{background:#0D1117;color:#E6E9EF;font:13px "Segoe UI",Inter,sans-serif;margin:16px} .row{display:flex;gap:16px;align-items:flex-start;flex-wrap:wrap}
    h2{font-size:11.5px;color:#8B94A3;margin:0 0 6px;font-weight:600;max-width:350px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap} img{width:350px;box-shadow:0 0 0 1px #262C37}
    </style></head><body><div class="row">${shots.map(([t, f]) => `<div><h2>${esc(t)}</h2><img src="${pathToFileURL(f).href}"></div>`).join("")}</div></body></html>`;
  const html = join(outDir, "pi-shots.html");
  writeFileSync(html, page);
  const p2 = await browser.newPage({ viewport: { width: Math.min(6, shots.length) * 366 + 32, height: 900 } });
  await p2.goto(pathToFileURL(html).href);
  await p2.waitForTimeout(300);
  await p2.screenshot({ path: outPng, fullPage: true });
  await p2.close();
} finally {
  await browser.close();
}
console.log("inspectors: " + outPng);

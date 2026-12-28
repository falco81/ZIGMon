// (esp32 PROTOCOL.md 25.4) The three copies of the Stream Deck plugin's key drawing draw the same key: the plugin's
// own source as its tests build it (streamdeck/out, `npx tsc -p tsconfig.test.json`), the browser bundle ZIGMon's
// editor loads (web/deck-render.js) and the helper ZIGMon's daemon runs (deckrender/helper.mjs, spoken to as the
// daemon does: JSON lines on stdin/stdout). Every catalogue item of the plugin's tests, every kind it fits, every look,
// with settings. Prints "parity ok <n>" or the first difference and exits 1.
//
//   node test/deck_render_parity.mjs
import { spawn } from "node:child_process";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import vm from "node:vm";

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, "..");
const NOW = 1_767_000_000_000;

const plugin = await import(join(root, "streamdeck/out/src/render/tile.js"));
const fake = await import(join(root, "streamdeck/out/test/fake-zigmon.js"));
const ctx = { console, TextDecoder, TextEncoder, atob, crypto: globalThis.crypto, URL };
vm.createContext(ctx);
vm.runInContext(readFileSync(join(root, "web/deck-render.js"), "utf8") + ";this.Z = ZigmonDeckRender;", ctx);
const browser = ctx.Z;

const helper = spawn(process.execPath, [join(root, "deckrender/helper.mjs")], { stdio: ["pipe", "pipe", "inherit"] });
let buf = "";
const waiting = new Map();
helper.stdout.on("data", (d) => {
  buf += d;
  let i;
  while ((i = buf.indexOf("\n")) >= 0) {
    const line = buf.slice(0, i);
    buf = buf.slice(i + 1);
    const a = JSON.parse(line);
    waiting.get(a.id)?.(a);
    waiting.delete(a.id);
  }
});
let seq = 0;
function ask(q) {
  const id = ++seq;
  return new Promise((res) => {
    waiting.set(id, res);
    helper.stdin.write(JSON.stringify({ ...q, id }) + "\n");
  });
}

const items = [...fake.sampleItems(), ...fake.extendedItems(NOW / 1000)];
const settingsSets = [
  {},
  { accent: "teal", accentOff: "#203040", label: "My name", nameFit: "wrap" },
  { showIcon: false, showName: true, textValue: 150, textName: 70, sizeIcon: 130, decimals: 1, warnAbove: 10, critAbove: 20 },
  { glyph: "bulb", showRoom: false, showState: false, span: 3600, showScale: true },
];
let n = 0;
let bad = null;
const series = [3, 4, 4.5, 6, 5, 7, 8, 7.5];
outer: for (const item of items) {
  for (const kind of plugin.kindsFor(item)) {
    for (const theme of browser.THEME_IDS) {
      for (const s of settingsSets) {
        const tile = { item, kind, settings: { ...s, theme }, series, now: NOW };
        const a = plugin.renderTile(tile);
        const b = browser.renderTile(JSON.parse(JSON.stringify(tile)));
        const c = (await ask({ op: "svg", tile })).svg;
        n++;
        if (a !== b || a !== c) {
          bad = { id: item.id, kind, theme, s, plugin: a.slice(0, 300), browser: b.slice(0, 300), helper: String(c).slice(0, 300) };
          break outer;
        }
      }
    }
  }
}
// the settings as a tile keeps them: the same from all three
const corpus = [{ theme: "neon", press: "toggle", label: " x\u0007y ", textBadge: 105, accent: "red" }, { decimals: "2", warnBelow: true, heatLook: " 7 " }, { span: 7, minutes: 720.0 }];
for (const s of corpus) {
  const a = JSON.stringify(plugin.cleanSettings(s)), b = JSON.stringify(browser.cleanSettings(s)), c = JSON.stringify((await ask({ op: "clean", settings: s })).settings);
  if (a !== b || a !== c) bad = bad ?? { clean: s, a, b, c };
}
helper.stdin.end();
if (bad) {
  console.log("parity FAIL " + JSON.stringify(bad));
  process.exit(1);
}
console.log("parity ok " + n);

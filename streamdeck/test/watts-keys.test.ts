/**
 * 1.3.6 fix: the watts on EVERY key that shows them say them as the key's style says (its own choice over
 * every key's), in every look. 1.3.6 as released split "4.3" and a small grey "W" only in Classic's line
 * beside On / off: Classic with the state hidden (the user's keys: a small icon, a big "0 W", the name),
 * every other look, a monitor-only socket and a light whose words alone say "4.3 W" drew "4.3 W" all one
 * size whatever the Unit setting said. Every check of the table below fails on 1.3.6 as released.
 * Only what 1.3.6 already had is imported here, so the file runs against it too.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { normalizeGlobal } from "../src/core/settings.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "./fake-zigmon.js";

const views: ActionView[] = [];
after(() => {
  for (const v of views) v.dispose();
});

const st = (o: Record<string, unknown>) => ({ on: null, value: null, value_text: "", attrs: {}, online: true, battery: null, at: 1700000000, ...o });
const sw = (id: string, kind: string, o: Record<string, unknown>, cap = "switch") =>
  ({ id, name: "Key " + id, room: "Obyvak", kind, icon: kind === "light" ? "light" : "plug", cap, actions: cap === "switch" ? ["toggle", "on", "off", "timer"] : [], attrs: [], allowed: true, hold: false, state: st(o) });

/** A metered switch (a Shelly socket or light) drawing `w` watts, as ZIGMon sends it. */
const metered = (id: string, kind: string, w: number, on: boolean | null = true, cap = "switch") =>
  sw(id, kind, { on, value: w, value_text: `${w} W`, attrs: { power: w } }, cap);

const RAW = [
  metered("light", "light", 4.3),
  metered("light0", "light", 0, false),
  metered("light87", "light", 87.4),
  metered("sock0", "socket", 0, false),
  metered("sock87", "socket", 87.4),
  metered("kettle", "socket", 1840),
  metered("monitor", "socket", 262, null, "view"),
  // a light whose words alone say its watts (no number beside them)
  sw("words", "light", { on: true, value_text: "4.3 W" }),
  // no watts at all: a socket without metering, a dimmed Zigbee light, a temperature
  sw("plain", "socket", { on: true }),
  { id: "zb:1:state", name: "Hall light", room: "Hall", kind: "light", icon: "light", cap: "switch", actions: ["toggle", "on", "off", "set"], allowed: true, hold: false,
    attrs: [{ key: "brightness", label: "Brightness", type: "number", unit: null, min: 0, max: 254 }], state: st({ on: true, value_text: "47 %", attrs: { brightness: 120 } }) },
  { id: "read:p", name: "Power", room: "Koupelna", kind: "reading", icon: "bolt", cap: "view", actions: [], allowed: true, hold: false,
    attrs: [{ key: "power", label: "Power", type: "number", unit: "W", min: null, max: null }], state: st({ value: 87.4, value_text: "87.4 W" }) },
  { id: "read:t", name: "Teplota", room: "Obyvak", kind: "reading", icon: "thermo", cap: "view", actions: [], allowed: true, hold: false,
    attrs: [{ key: "temperature", label: "Temperature", type: "number", unit: "°C", min: null, max: null }], state: st({ value: 21.5, value_text: "21.5 °C" }) },
  { id: "scene:9", name: "L-TV", room: "Obyvak", kind: "scene", icon: "scene", cap: "scenes", actions: ["run", "toggle", "on", "off"], attrs: [], allowed: true, hold: false,
    state: st({ on: true, value_text: "on", attrs: { members: 3, as_set: 3, power_w: 87.4 } }) },
];
const ITEMS: Item[] = RAW.map((r) => parseItem(r));

function hubOf(power: unknown = {}): Hub {
  const map = new Map(ITEMS.map((i) => [i.id, i]));
  const gs = normalizeGlobal({ power });
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [], series: () => null,
    supports: () => true, deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined, allItems: () => [...map.values()], allRooms: () => [],
    command: async () => ({ ok: true, said: "", state: null }),
    countdownDefaults: () => ({ frame: true, text: true }),
    powerDefaults: () => ({ ...(gs.power ?? {}) }),
  } as unknown as Hub;
}

function surface(kind: ActionKind, settings: Record<string, unknown>, power: unknown = {}, controller: "Keypad" | "Encoder" = "Keypad"): MockSurface {
  const s = new MockSurface(controller, "XL-1");
  const v = new ActionView(kind, hubOf(power), s, settings);
  views.push(v);
  v.draw(true);
  v.dispose();
  return s;
}
const draw = (kind: ActionKind, settings: Record<string, unknown>, power: unknown = {}) => surface(kind, settings, power).svg;

const fontSize = (tag: string): number => Number(/font-size="([\d.]+)"/.exec(tag)?.[1] ?? NaN);

/**
 * Where the key draws the number `num`: the text (or tspan) that holds it, and what comes right after it -
 * a small unit's tspan, " W" in the same words, or nothing.
 */
interface At { size: number; tag: string; after: string; unitTag: string | null; unit: string | null }
function numberAt(svg: string, num: string): At[] {
  const out: At[] = [];
  const re = /<(text|tspan)\b([^>]*)>([^<]*)/g;
  for (let m = re.exec(svg); m; m = re.exec(svg)) {
    const t = m[3]!;
    if (!(t === num || t.startsWith(num + " ") || t.startsWith(num + " "))) continue;
    const rest = svg.slice(m.index + m[0].length);
    // the unit: a tspan in the same text, or (a Classic Scene key's watts) a text of its own right after it
    const u = /^<tspan\b([^>]*)>([^<]*)<\/tspan>/.exec(rest) ?? /^<\/text><text\b([^>]*)>([^<]*)<\/text>/.exec(rest);
    out.push({ size: fontSize(m[2]!), tag: m[2]!, after: t.slice(num.length), unitTag: u ? u[1]! : null, unit: u ? u[2]! : null });
  }
  return out;
}

/** Whether a unit's tspan is muted: grey, or its words' colour fainter. */
const GREYS = ["#8B94A3", "#5B6472", "#59636E", "#8C959F", "#BDBDBD"];
const fillOf = (tag: string) => /fill="([^"]+)"/.exec(tag)?.[1]?.toUpperCase() ?? "";
/**
 * Whether a unit is drawn muted beside its number: grey, or fainter, or (a look that lights the whole key in
 * its colour, or one of one colour - Mono, LCD) in that look's own ink for units, apart from the number's.
 */
const muted = (a: At) => GREYS.includes(fillOf(a.unitTag!)) || /fill-opacity="0?\.\d+"/.test(a.unitTag!) || fillOf(a.unitTag!) !== fillOf(a.tag);
/** The user's case, drawn by text(): grey on the dark key. */
const grey = (tag: string) => /fill="#8B94A3"/i.test(tag) || /fill-opacity="0?\.\d+"/.test(tag);

/** The watts cases: the action, its settings, the number and the unit the default style says them with. */
const WATTS: [string, ActionKind, Record<string, unknown>, string, string][] = [
  ["light 4.3 W", "control", { item: "light" }, "4.3", "W"],
  ["light 0 W (off)", "control", { item: "light0" }, "0", "W"],
  ["light 87.4 W", "control", { item: "light87" }, "87", "W"],
  ["socket 0 W (off)", "control", { item: "sock0" }, "0", "W"],
  ["socket 87.4 W", "control", { item: "sock87" }, "87", "W"],
  ["socket 1840 W", "control", { item: "kettle" }, "1.84", "kW"],
  ["monitor-only socket 262 W", "control", { item: "monitor" }, "262", "W"],
  ["light whose words say 4.3 W", "control", { item: "words" }, "4.3", "W"],
  ["Reading of power 87.4 W", "reading", { item: "read:p" }, "87", "W"],
  ["Scene showing its watts", "scene", { item: "scene:9", sceneShow: "power" }, "87", "W"],
];
/** The looks: Classic as most keys have it, Classic with the state hidden (the user's keys), and every other look. */
const LOOKS: [string, Record<string, unknown>][] = [["classic", {}], ["classic, state hidden", { showState: false }],
  ...THEMES.filter((t) => t.id !== "classic").map((t) => [t.id, { theme: t.id }] as [string, Record<string, unknown>])];

describe("1.3.6 fix: the watts' Unit style on every key that shows them, in every look", () => {
  it("the user's keys: a light at 4.3 W with its own \"W small, grey\" - Classic with the state hidden: a big 4.3, a small grey W", () => {
    const svg = draw("control", { item: "light", showState: false, powerUnit: "small" });
    const at = numberAt(svg, "4.3");
    assert.equal(at.length, 1, svg);
    assert.equal(at[0]!.after, "", "no \" W\" in the number's own words");
    assert.equal(at[0]!.unit, "W");
    assert.ok(fontSize(at[0]!.unitTag!) < at[0]!.size * 0.8, "the W smaller than the number: " + at[0]!.unitTag);
    assert.ok(grey(at[0]!.unitTag!), "the W grey: " + at[0]!.unitTag);
    assert.ok(!/4\.3 W/.test(svg), "never \"4.3 W\" all one size");
  });

  it("the user's sockets: 0 W with every key's default - \"0\" and a small W, in Classic with and without the state", () => {
    for (const s of [{}, { showState: false }]) {
      const svg = draw("control", { item: "sock0", ...s });
      const at = numberAt(svg, "0");
      assert.ok(at.length >= 1 && at.every((a) => a.after === "" && a.unit === "W" && fontSize(a.unitTag!) < a.size && grey(a.unitTag!)), JSON.stringify(s) + " " + JSON.stringify(at));
      assert.ok(!/>0 W</.test(svg), JSON.stringify(s));
    }
  });

  it("kinds x looks x the three Unit styles: small - the number then a smaller, muted unit; same - \"87 W\"; hidden - no unit", () => {
    const bad: string[] = [];
    let seen = 0;
    for (const [what, kind, s, num, unit] of WATTS) {
      for (const [look, ls] of LOOKS) {
        for (const style of ["small", "same", "hidden"] as const) {
          const svg = draw(kind, { ...s, ...ls, powerUnit: style });
          const at = numberAt(svg, num);
          const where = `${what} · ${look} · ${style}`;
          // a look that shows no such number at all (Huge says On / Off only) has nothing to check - but no unit astray either
          if (!at.length) {
            if (style === "small" && new RegExp(`>${num.replace(".", "\\.")} ${unit}<`).test(svg)) bad.push(where + ": the unit as big as the number");
            continue;
          }
          seen++;
          for (const a of at) {
            if (style === "small") {
              if (a.after !== "" || a.unit !== unit) bad.push(`${where}: after the number "${a.after}", then ${a.unit}`);
              else if (!(fontSize(a.unitTag!) < a.size) || !muted(a)) bad.push(`${where}: the unit not smaller and muted: ${a.unitTag}`);
            } else if (style === "same") {
              if (a.after !== " " + unit && !(a.after === "" && a.unit === " " + unit)) bad.push(`${where}: not "${num} ${unit}": "${a.after}" ${a.unit}`);
              if (a.unitTag && a.unit === unit) bad.push(`${where}: a small unit with "W same size"`);
            } else if (a.after.trim() !== "" || (a.unit !== null && a.unit.trim() === unit)) bad.push(`${where}: a unit with Hidden: "${a.after}" ${a.unit}`);
          }
        }
      }
    }
    assert.deepEqual(bad, []);
    assert.ok(seen > 600, "most looks show the watts: " + seen);
  });

  it("a key's own choice wins over every key's - and every key's is used when the key has none", () => {
    const own = numberAt(draw("control", { item: "light", showState: false, powerUnit: "small" }, { unit: "same" }), "4.3")[0]!;
    assert.equal(own.unit, "W", "its own small over every key's same size");
    const glob = numberAt(draw("control", { item: "light", showState: false }, { unit: "same" }), "4.3")[0]!;
    assert.equal(glob.after, " W", "every key's same size");
    const none = numberAt(draw("control", { item: "light", showState: false, powerDecimals: "one" }, { decimals: "none" }), "4.3")[0]!;
    assert.equal(none.unit, "W");
    assert.ok(/>4\.3</.test(draw("control", { item: "light", theme: "bigvalue", powerDecimals: "auto" }, { decimals: "none" })), "Auto: 4.3");
    assert.ok(/>4</.test(draw("control", { item: "light", theme: "bigvalue" }, { decimals: "none" })), "None: 4");
    assert.ok(/>1840</.test(draw("control", { item: "kettle", theme: "bigvalue", powerKw: "never" })), "kW: Always W - 1840");
    assert.ok(/>87\.4</.test(draw("control", { item: "light87", showState: false, powerDecimals: "one" })), "One: 87.4");
  });

  it("what is no watts keeps its words: 47 %, 21.5 °C, a socket without metering", () => {
    for (const [look, ls] of LOOKS) {
      const pct = draw("control", { item: "zb:1:state", ...ls });
      assert.ok(!/>47<tspan/.test(pct), look + ": 47 % is no watts");
      const t = draw("reading", { item: "read:t", ...ls });
      assert.ok(!/>W</.test(t) && !/>21\.5 W/.test(t), look);
      const plain = draw("control", { item: "plain", ...ls });
      assert.ok(!/>W<|\d W</.test(plain), look + ": no watts made up");
    }
    assert.match(draw("control", { item: "zb:1:state" }), />47 %</);
  });

  it("the number is never cut short, at every size of the value and of the detail line", () => {
    for (const z of [50, 75, 100, 150, 200]) {
      for (const [look, ls] of [["classic", {}], ["classic, state hidden", { showState: false }], ["bigvalue", { theme: "bigvalue" }], ["minimal", { theme: "minimal" }], ["tile", { theme: "tile" }], ["light", { theme: "light" }]] as [string, Record<string, unknown>][]) {
        for (const id of ["light", "kettle", "light87", "monitor"]) {
          const svg = draw("control", { item: id, ...ls, textValue: z, textDetail: z });
          assert.ok(!/\d…/.test(svg), `${id} ${look} at ${z} %: a number cut short`);
        }
      }
    }
  });

  it("the Stream Deck + strip says the watts as plain words (\"4.3 W\"), never a stray mark", () => {
    const s = surface("control", { item: "light" }, {}, "Encoder");
    const fb = JSON.stringify(s.feedbacks);
    assert.match(fb, /4\.3 W/);
    assert.ok(!/[-]/.test(fb), fb);
    for (const [, kind, set] of WATTS) for (const [, ls] of LOOKS.slice(0, 6)) assert.ok(!/[-]/.test(draw(kind, { ...set, ...ls })), "no private character drawn");
  });
});

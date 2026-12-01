/**
 * 1.3.6 (ZIGMon 5.63): a switch's way to off on its key, the watts said one way, a Scene key's state,
 * a long press for ZIGMon's timer, and the size rows of what a key really draws.
 *  - the countdown: the frame as a stroke whose length is what is left (top centre, swept clockwise),
 *    "held" a full frame with an hourglass, the time on a tab; each part on or off per key and for
 *    every key; on every look and every action that shows a switch; redrawn once a second only while
 *    one runs;
 *  - the watts: one formatter (decimals auto / none / one, the unit small / same / hidden, kW auto /
 *    never) used by the Control, Reading, Scene and House power keys; a key's own choice wins over
 *    every key's;
 *  - a Scene key: Run / done as before, On / off like a Control key, or nothing of its state;
 *  - Long press: on for N minutes (ZIGMon's timer), again: the timer off (the switch stays on);
 *  - the size rows: every text a key draws has one (a Scene key's watts among them), and they size it.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import { countdownOf, countdownText, FRAME_LENGTH, frameFraction, withCountdown } from "../src/core/countdown.js";
import { fmtPower } from "../src/core/extra.js";
import { formatWatts, powerStyleOf, wattsParts, wattsText, type PowerStyle } from "../src/core/power-format.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { normalizeAction, normalizeGlobal } from "../src/core/settings.js";
import { textRolesNow } from "../src/core/size-rows.js";
import { tagRoles } from "../src/core/svg.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, LONG_PRESS_MS, type ActionKind } from "../src/core/views.js";
import { MockSurface, sampleItems, type FakeItem } from "./fake-zigmon.js";
import { CORPUS_SETTINGS, corpus, drawCase } from "./sizes-corpus.js";

const views: ActionView[] = [];
after(() => {
  tagRoles(false);
  for (const v of views) v.dispose();
});

const NOW = () => Date.now() / 1000;

const PLUG: FakeItem = {
  id: "Plug-1", name: "Kettle", room: "Kitchen", kind: "socket", icon: "plug", cap: "switch", actions: ["toggle", "on", "off", "timer"],
  attrs: [], allowed: true, hold: false,
  state: { on: true, value: 1840, value_text: "1840 W", attrs: { power: 1840 }, online: true, battery: null, at: 1700000000 },
};
const SCENE: FakeItem = {
  id: "scene:9", name: "Evening", room: "Living", kind: "scene", icon: "scene", cap: "scenes", actions: ["run", "toggle", "on", "off"],
  attrs: [], allowed: true, hold: false, state: { on: true, value: null, value_text: "on", attrs: { members: 3, as_set: 3, power_w: 87.4 }, online: true, battery: null, at: 1700000000 },
};

function items(id?: string, attrs: Record<string, unknown> = {}, patch: Record<string, unknown> = {}): Item[] {
  return [...sampleItems(), PLUG, SCENE].map((r) => {
    const c = JSON.parse(JSON.stringify(r)) as FakeItem;
    if (c.id === id) c.state = { ...c.state, on: true, ...patch, attrs: { ...(c.state.attrs as object), ...attrs } };
    return parseItem(c);
  });
}

function hubOf(list: Item[], g: { countdown?: unknown; power?: unknown } = {}, sent: unknown[] = []): Hub {
  const map = new Map(list.map((i) => [i.id, i]));
  const gs = normalizeGlobal(g);
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [], series: () => null,
    supports: () => true, deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined, allItems: () => [...map.values()], allRooms: () => [],
    command: async (c: unknown) => {
      sent.push(c);
      return { ok: true, said: "", state: null };
    },
    countdownDefaults: () => ({ frame: gs.countdown?.frame !== false, text: gs.countdown?.text !== false }),
    powerDefaults: () => ({ ...(gs.power ?? {}) }),
  } as unknown as Hub;
}

function view(kind: ActionKind, list: Item[], settings: Record<string, unknown>, g: { countdown?: unknown; power?: unknown } = {}, sent: unknown[] = []): { v: ActionView; s: MockSurface } {
  const s = new MockSurface("Keypad", "XL-1");
  const v = new ActionView(kind, hubOf(list, g, sent), s, settings);
  views.push(v);
  v.draw(true);
  return { v, s };
}

function draw(kind: ActionKind, list: Item[], settings: Record<string, unknown>, g: { countdown?: unknown; power?: unknown } = {}): string {
  const { v, s } = view(kind, list, settings, g);
  v.dispose();
  return s.svg;
}

/** The countdown's drawn length (the dash), or null when no countdown stroke is drawn. */
function dash(svg: string): number | null {
  // (what is left of the frame, on the key's edge's length: the Outline look drains its own border)
  const m = svg.match(/<g class="countdown" data-left="([\d.]+)" data-len="([\d.]+)">/);
  return m ? (Number(m[1]) / Number(m[2])) * FRAME_LENGTH : null;
}

function tab(svg: string): string | null {
  const m = svg.match(/<g class="countdown"[^>]*>.*<text[^>]*>([^<]+)<\/text>/);
  return m ? m[1]! : null;
}

describe("1.3.6 the countdown: what the state says", () => {
  it("countdownOf: off_due ahead and the switch on; off_held; nothing else", () => {
    const now = 1000;
    assert.deepEqual(countdownOf({ on: true, attrs: { off_due: 1009, off_total: 15, off_by: "rule" } }, now), { due: 1009, total: 15, by: "rule" });
    assert.deepEqual(countdownOf({ on: true, attrs: { off_held: true, off_held_wait: 15 } }, now), { held: true, wait: 15 });
    assert.equal(countdownOf({ on: false, attrs: { off_due: 1009, off_total: 15 } }, now), null);
    assert.equal(countdownOf({ on: true, attrs: { off_due: 999, off_total: 15 } }, now), null);
    assert.equal(countdownOf({ on: true, attrs: { off_at: 1009 } }, now), null, "a timer's off_at alone is the Timer's, not a countdown");
    assert.equal(frameFraction({ due: 1009, total: 15, by: "" }, now), 9 / 15);
    assert.equal(frameFraction({ held: true, wait: 15 }, now), 1);
    assert.equal(countdownText({ due: 1012, total: 15, by: "" }, now), "0:12");
    assert.equal(countdownText({ due: now + 3723, total: 4000, by: "" }, now), "1:02:03");
  });

  it("withCountdown: the stroke's length is what is left; held is the whole frame with an hourglass; each part on its own", () => {
    const base = draw("control", items(), { item: "Lampa" });
    const now = 1000;
    const at = (f: number, show = { frame: true, text: true }) => withCountdown(base, { due: now + 15 * f, total: 15, by: "rule" }, { accent: "#3FB950", show, now });
    for (const f of [0.6, 0.1, 0.95]) {
      const d = dash(at(f));
      assert.ok(d !== null && Math.abs(d - f * FRAME_LENGTH) < 0.5, f + ": " + d);
    }
    assert.ok(dash(at(0.6))! > dash(at(0.1))!);
    assert.equal(tab(at(0.6)), "0:09");
    assert.equal(dash(at(0.6, { frame: false, text: true })), null);
    assert.equal(tab(at(0.6, { frame: false, text: true })), "0:09");
    assert.ok(dash(at(0.6, { frame: true, text: false })) !== null);
    assert.equal(tab(at(0.6, { frame: true, text: false })), null);
    assert.equal(at(0.6, { frame: false, text: false }), base, "both off: the key as it was");
    const held = withCountdown(base, { held: true, wait: 15 }, { accent: "#3FB950", show: { frame: true, text: false }, now });
    assert.equal(dash(held), FRAME_LENGTH);
    assert.ok(held.includes('d="M7 3h10M7 21h10"'), "the hourglass");
    assert.ok(base.startsWith(held.slice(0, 40)), "the key's own drawing is kept");
  });
});

describe("1.3.6 the countdown on the keys", () => {
  it("every look of a Control key draws it: the frame at about 60 % and 10 %, the time, held", () => {
    for (const t of THEMES) {
      const th = t.id === "classic" ? {} : { theme: t.id };
      const plain = draw("control", items("Lampa"), { item: "Lampa", ...th });
      assert.ok(!plain.includes('class="countdown"'), t.id + ": none without one");
      const d60 = dash(draw("control", items("Lampa", { off_due: NOW() + 9, off_total: 15, off_by: "rule" }), { item: "Lampa", ...th }));
      const d10 = dash(draw("control", items("Lampa", { off_due: NOW() + 1.5, off_total: 15, off_by: "rule" }), { item: "Lampa", ...th }));
      assert.ok(d60 !== null && Math.abs(d60 / FRAME_LENGTH - 0.6) < 0.08, t.id + " 60 %: " + d60);
      assert.ok(d10 !== null && Math.abs(d10 / FRAME_LENGTH - 0.1) < 0.08, t.id + " 10 %: " + d10);
      assert.match(tab(draw("control", items("Lampa", { off_due: NOW() + 9.5, off_total: 15 }), { item: "Lampa", ...th })) ?? "", /^0:(09|10)$/, t.id);
      const held = draw("control", items("Lampa", { off_held: true, off_held_wait: 15 }), { item: "Lampa", ...th });
      assert.equal(dash(held), FRAME_LENGTH, t.id + ": held");
      assert.equal(tab(held), "0:15", t.id + ": held, its wait");
    }
  });

  it("and every action that shows a switch: Reading (its watts), Scene (power and its own), Light", () => {
    const cases: [ActionKind, string, Record<string, unknown>][] = [
      ["reading", "Plug-1", {}], ["scene", "scene:9", { sceneShow: "power" }], ["scene", "scene:9", {}], ["scene", "scene:9", { sceneState: "control" }],
      ["dimmer", "zb:0xb2:light", {}], ["reading", "Plug-1", { theme: "gauge" }], ["control", "Lampa", { theme: "huge" }],
    ];
    for (const [kind, id, st] of cases) {
      const svg = draw(kind, items(id, { off_due: NOW() + 9, off_total: 15, off_by: "rule" }), { item: id, ...st });
      assert.ok(dash(svg) !== null && tab(svg) !== null, kind + " " + JSON.stringify(st));
    }
    // the Timer has a ring of its own
    assert.ok(!draw("timer", items("Lampa", { off_due: NOW() + 9, off_total: 15, off_at: NOW() + 9 }), { item: "Lampa" }).includes('class="countdown"'));
  });

  it("the key's own choices, every key's, and a key's own over every key's", () => {
    const list = items("Lampa", { off_due: NOW() + 9, off_total: 15 });
    assert.deepEqual(normalizeAction({ countdownFrame: false, countdownText: true, longMinutes: 25 }), { countdownFrame: false, countdownText: true, longMinutes: 25 });
    assert.deepEqual(normalizeAction({ countdownFrame: "no", longMinutes: 0 }), {});
    let svg = draw("control", list, { item: "Lampa", countdownFrame: false });
    assert.equal(dash(svg), null);
    assert.equal(tab(svg), "0:09");
    svg = draw("control", list, { item: "Lampa", countdownText: false });
    assert.ok(dash(svg) !== null && tab(svg) === null);
    svg = draw("control", list, { item: "Lampa" }, { countdown: { text: false } });
    assert.ok(dash(svg) !== null && tab(svg) === null, "every key: no time");
    svg = draw("control", list, { item: "Lampa", countdownText: true }, { countdown: { text: false } });
    assert.equal(tab(svg), "0:09", "the key's own wins");
    svg = draw("control", list, { item: "Lampa" }, { countdown: { frame: false, text: false } });
    assert.ok(!svg.includes('class="countdown"'));
    assert.deepEqual(normalizeGlobal({ countdown: { frame: false, text: "x" } }).countdown, { frame: false });
  });

  it("never in the way: one border on Outline, the tab clear of the icon at any size, Ticker's tab off its band", () => {
    const list = items("Lampa", { off_due: NOW() + 9, off_total: 15 });
    const own = /<rect x="8" y="8" width="128" height="128" rx="26" fill="none"/;
    assert.match(draw("control", items("Lampa"), { item: "Lampa", theme: "outline" }), own, "Outline draws its border");
    const ol = draw("control", list, { item: "Lampa", theme: "outline" });
    assert.ok(!own.test(ol), "the countdown is its border while it runs");
    assert.match(ol, /data-len="(4[0-9]{2}\.?\d*)"/, "on the look's own (shorter) border");
    assert.match(draw("control", list, { item: "Lampa", theme: "outline", countdownFrame: false }), own, "time only: its border stays");
    const tabBox = (svg: string) => {
      const m = svg.match(/<g class="countdown"[^>]*>.*?<rect x="([\d.]+)" y="([\d.]+)" width="([\d.]+)" height="([\d.]+)"/)!;
      return { x: Number(m[1]), y: Number(m[2]), w: Number(m[3]), h: Number(m[4]) };
    };
    for (const size of [undefined, 70, 130, 150, 200]) {
      const b = tabBox(draw("control", list, { item: "Lampa", ...(size ? { textBadge: size } : {}) }));
      // the Classic icon tile: x 14..60, from y 14
      assert.ok(b.y + b.h <= 14.01 || b.x >= 60.5, size + ": the tab " + JSON.stringify(b) + " touches the icon");
      assert.ok(b.x + b.w <= 144 - 12, size + ": inside the key");
    }
    const tk = tabBox(draw("control", list, { item: "Lampa", theme: "ticker" }));
    assert.ok(tk.y === 0 && tk.x > 72, "Ticker: the tab top right, not on its band: " + JSON.stringify(tk));
  });

  it("redrawn once a second only while a countdown runs", () => {
    const run = view("control", items("Lampa", { off_due: NOW() + 30, off_total: 60 }), { item: "Lampa" }).v;
    assert.equal(run.counting(), true);
    const held = view("control", items("Lampa", { off_held: true, off_held_wait: 15 }), { item: "Lampa" }).v;
    assert.equal(held.counting(), false);
    const none = view("reading", items("Plug-1"), { item: "Plug-1" }).v;
    assert.equal(none.counting(), false);
    const hidden = view("reading", items("Plug-1", { off_due: NOW() + 30, off_total: 60 }), { item: "Plug-1", countdownFrame: false, countdownText: false }).v;
    assert.equal(hidden.counting(), false);
  });
});

describe("1.3.6 Long press: on for N minutes", () => {
  it("a long press starts ZIGMon's timer, another calls it off; a short press is the key's own", async () => {
    const sent: Record<string, unknown>[] = [];
    const { v } = view("control", items("Plug-1"), { item: "Plug-1", longMinutes: 25 }, {}, sent);
    v.keyDown();
    await new Promise((r) => setTimeout(r, LONG_PRESS_MS + 80));
    v.keyUp();
    assert.equal(sent.length, 1, "one command: the long press's, no toggle");
    assert.equal((sent.at(-1) as Record<string, unknown>).action, "timer");
    assert.equal((sent.at(-1) as Record<string, unknown>).minutes, 25);
    // a timer running: a long press calls it off
    const sent2: Record<string, unknown>[] = [];
    const run = view("control", items("Plug-1", { off_at: NOW() + 600 }), { item: "Plug-1", longMinutes: 25 }, {}, sent2).v;
    run.keyDown();
    await new Promise((r) => setTimeout(r, LONG_PRESS_MS + 80));
    run.keyUp();
    assert.equal(sent2.length, 1);
    assert.equal(sent2[0]!.action, "timer");
    assert.equal(sent2[0]!.cancel, true);
    assert.equal(sent2[0]!.minutes, undefined);
    // a short press: the toggle, as always (sent when let go)
    const sent3: Record<string, unknown>[] = [];
    const short = view("control", items("Plug-1"), { item: "Plug-1", longMinutes: 25 }, {}, sent3).v;
    short.keyDown();
    assert.equal(sent3.length, 0);
    short.keyUp();
    await new Promise((r) => setTimeout(r, 20));
    assert.equal(sent3.length, 1);
    assert.equal(sent3[0]!.action, "toggle");
    // without the setting: on the way down, as before
    const sent4: Record<string, unknown>[] = [];
    const plain = view("control", items("Plug-1"), { item: "Plug-1" }, {}, sent4).v;
    plain.keyDown();
    await new Promise((r) => setTimeout(r, 20));
    assert.equal(sent4.length, 1);
    plain.keyUp();
  });
});

describe("1.3.6 the watts, one way on every key", () => {
  const S = (o: Partial<PowerStyle>) => powerStyleOf(o, null);
  it("the formatter's table", () => {
    const table: [number, Partial<PowerStyle>, string][] = [
      [0, {}, "0 W"], [0.04, {}, "0 W"], [4.2, {}, "4.2 W"], [9.96, {}, "10 W"], [10, {}, "10 W"], [87.4, {}, "87 W"], [261.7, {}, "262 W"],
      [999.6, {}, "1.00 kW"], [1000, {}, "1.00 kW"], [1234, {}, "1.23 kW"], [12345, {}, "12.3 kW"], [9999, {}, "10.0 kW"], [123456, {}, "123 kW"],
      [0, { decimals: "none" }, "0 W"], [0.04, { decimals: "none" }, "0 W"], [4.2, { decimals: "none" }, "4 W"], [9.96, { decimals: "none" }, "10 W"], [87.4, { decimals: "none" }, "87 W"],
      [261.7, { decimals: "none" }, "262 W"], [999.6, { decimals: "none" }, "1.00 kW"], [1234, { decimals: "none" }, "1.23 kW"], [12345, { decimals: "none" }, "12.3 kW"],
      [0, { decimals: "one" }, "0.0 W"], [0.04, { decimals: "one" }, "0.0 W"], [4.2, { decimals: "one" }, "4.2 W"], [9.96, { decimals: "one" }, "10.0 W"], [87.4, { decimals: "one" }, "87.4 W"],
      [261.7, { decimals: "one" }, "261.7 W"], [999.6, { decimals: "one" }, "999.6 W"], [1000, { decimals: "one" }, "1.0 kW"], [1234, { decimals: "one" }, "1.2 kW"], [12345, { decimals: "one" }, "12.3 kW"],
      [999.6, { kw: "never" }, "1000 W"], [1000, { kw: "never" }, "1000 W"], [1234, { kw: "never" }, "1234 W"], [12345, { kw: "never" }, "12345 W"], [4.2, { kw: "never" }, "4.2 W"],
      [4.2, { unit: "hidden" }, "4.2"], [1234, { unit: "hidden" }, "1.23"], [-3.25, {}, "-3.3 W"], [-0.01, {}, "0 W"],
    ];
    for (const [w, o, want] of table) assert.equal(wattsText(w, S(o)), want, w + " " + JSON.stringify(o));
    assert.deepEqual(formatWatts(null), { num: "—", unit: "" });
    assert.deepEqual(wattsParts(87.4, S({})), { value: "87", unit: "W" });
    assert.deepEqual(wattsParts(87.4, S({ unit: "same" })), { value: "87 W", unit: "" });
    assert.deepEqual(wattsParts(87.4, S({ unit: "hidden" })), { value: "87", unit: "" });
    assert.deepEqual(fmtPower(261.7), { num: "262", unit: "W" }, "House power by the same formatter");
    assert.deepEqual(fmtPower(0), { num: "0", unit: "W" });
  });

  /** The words a key draws (its text, tspans joined), for finding what it says of watts. */
  const words = (svg: string) => svg.replace(/<tspan[^>]*>/g, "\u0001").replace(/<[^>]+>/g, " ").replace(/\s+/g, " ");

  it("every key that says watts says them through it - Control, Reading, Scene, House power", () => {
    const four = items("Plug-1", {}, { value: 4.2, value_text: "4.2 W" });
    const ctl = draw("control", four, { item: "Plug-1" });
    assert.match(words(ctl), /4\.2\u0001W/, "Control: 4.2 and a small W");
    assert.match(ctl, /<tspan[^>]*fill="#8B94A3"[^>]*>W<\/tspan>/, "the W small and grey");
    assert.match(words(draw("control", four, { item: "Plug-1", powerUnit: "same" })), /4\.2 W/);
    assert.ok(!/4\.2\s*\u0001?\s*W/.test(words(draw("control", four, { item: "Plug-1", powerUnit: "hidden" }))), "hidden: no W");
    const rd = words(draw("reading", items(), { item: "Plug-1" }));
    assert.match(rd, /1\.84\s*\u0001?\s*kW/, "Reading: 1.84 kW: " + rd);
    assert.match(words(draw("reading", items(), { item: "Plug-1", powerKw: "never" })), /1840\s*\u0001?\s*W/);
    const sc = words(draw("scene", items(), { item: "scene:9", sceneShow: "power" }));
    assert.match(sc, /87 W/, "Scene: 87 W: " + sc);
    assert.match(words(draw("scene", items(), { item: "scene:9", sceneShow: "power", powerDecimals: "one" })), /87\.4 W/);
    for (const t of ["huge", "gauge", "bigvalue", "neon", "lcd"]) {
      assert.match(words(draw("reading", items(), { item: "Plug-1", theme: t })), /1\.84/, t);
      assert.match(words(draw("scene", items(), { item: "scene:9", sceneShow: "power", theme: t })), /\b87\b/, t);
    }
  });

  it("a key's own choice wins over every key's; every key's over the default", () => {
    const four = items("Plug-1", {}, { value: 4.2, value_text: "4.2 W" });
    assert.match(words(draw("control", four, { item: "Plug-1" }, { power: { decimals: "none" } })), /\b4\u0001W/);
    assert.match(words(draw("control", four, { item: "Plug-1", powerDecimals: "one" }, { power: { decimals: "none" } })), /4\.2\u0001W/);
    assert.deepEqual(normalizeAction({ powerDecimals: "one", powerUnit: "tiny", powerKw: "never" }), { powerDecimals: "one", powerKw: "never" });
    assert.deepEqual(normalizeGlobal({ power: { decimals: "none", unit: "x" } }).power, { decimals: "none" });
  });
});

describe("1.3.6 a Scene key's state", () => {
  it("Run / done as before; On / off like a Control key; nothing", () => {
    const on = items("scene:9");
    const run = draw("scene", on, { item: "scene:9" });
    const ctl = draw("scene", on, { item: "scene:9", sceneState: "control" });
    const hid = draw("scene", on, { item: "scene:9", sceneState: "hidden" });
    assert.ok(run.includes('d="M5 12.5l4.5 4.5L19 7"') || run.includes("check") || /<circle cx="98"/.test(run), "run: its tick");
    assert.match(ctl, />On</, "control: On");
    assert.ok(!/<circle cx="98"/.test(ctl), "control: no tick");
    assert.match(draw("scene", items("scene:9", {}, { on: false }), { item: "scene:9", sceneState: "control" }), />Off</);
    assert.ok(!/<circle cx="98"/.test(hid) && !/>On</.test(hid), "hidden: nothing of its state");
    const pw = draw("scene", on, { item: "scene:9", sceneState: "control", sceneShow: "power" });
    assert.match(pw, />87</);
    assert.ok(!/<circle cx="120"/.test(pw), "control with power: no tick at the top right");
    assert.equal(draw("scene", on, { item: "scene:9", showState: false }), hid, "an older key with Run / done off: hidden");
    assert.deepEqual(normalizeAction({ sceneState: "control" }), { sceneState: "control" });
    assert.deepEqual(normalizeAction({ sceneState: "lit" }), {});
  });
});

describe("1.3.6 the size rows: what a key really draws", () => {
  it("a Scene key showing its watts lists Value and Unit, and the value's size sizes the number", () => {
    const rows = textRolesNow("scene", { sceneShow: "power" }).map((r) => r[0]);
    assert.ok(rows.includes("value") && rows.includes("unit"), rows.join());
    assert.ok(textRolesNow("scene", { sceneState: "control" }).some((r) => r[0] === "value"));
    assert.ok(textRolesNow("control", {}).some((r) => r[0] === "badge"), "the countdown's time");
    assert.ok(!textRolesNow("control", { countdownText: false }).some((r) => r[0] === "badge"));
    const size = (svg: string) => Number(svg.match(/<text[^>]*font-size="([\d.]+)"[^>]*>87</)?.[1]);
    const a = size(draw("scene", items(), { item: "scene:9", sceneShow: "power" }));
    const b = size(draw("scene", items(), { item: "scene:9", sceneShow: "power", textValue: 70 }));
    assert.ok(a > 0 && b > 0 && b < a, a + " -> " + b);
  });

  it("every text any key draws has its row - every action, every look, the middles and the countdown", () => {
    tagRoles(true);
    const missing = new Set<string>();
    try {
      const check = (kind: ActionKind, settings: Record<string, unknown>, svg: string, where: string) => {
        const rows = new Set(textRolesNow(kind, settings).map((r) => r[0]));
        for (const m of svg.matchAll(/data-role="([^"]+)"/g)) for (const r of m[1]!.split(" ")) if (!rows.has(r as never)) missing.add(`${where}: ${r}`);
      };
      for (const c of corpus(undefined, [CORPUS_SETTINGS[0]!], ["as-is"])) check(c.kind, c.settings, drawCase(c, {}, undefined, true).svg, c.name);
      for (const t of THEMES) {
        const th = t.id === "classic" ? {} : { theme: t.id };
        for (const st of [{ sceneShow: "power" }, { sceneState: "control" }, { sceneState: "control", sceneShow: "power" }, { sceneState: "hidden" }]) {
          const s = { item: "scene:9", ...th, ...st };
          check("scene", s, draw("scene", items("scene:9", { off_due: NOW() + 9, off_total: 15 }), s), "scene " + t.id + " " + JSON.stringify(st));
        }
        const s = { item: "Lampa", ...th };
        check("control", s, draw("control", items("Lampa", { off_due: NOW() + 9, off_total: 15 }), s), "control " + t.id + " countdown");
      }
    } finally {
      tagRoles(false);
    }
    assert.deepEqual([...missing], []);
  });
});

describe("after ZIGMon 5.63: a motion sensor's own hold, as an estimate", () => {
  const SENSOR = (left: number, total = 60, wait = 0) => ({ off_due: NOW() + left, off_total: total, off_by: "sensor", off_est: true, off_held_wait: wait });

  it("countdownOf / countdownText: an estimate says so (≈), run out it is held; a held light with no wait has no time", () => {
    const now = 1000;
    const a = { off_due: 1042, off_total: 60, off_by: "sensor", off_est: true, off_held_wait: 0 };
    const cd = countdownOf({ on: true, attrs: a }, now)!;
    assert.deepEqual(cd, { due: 1042, total: 60, by: "sensor", est: true });
    assert.equal(countdownText(cd, now), "≈0:42");
    assert.equal(frameFraction(cd, now), 42 / 60);
    // the sensor late (somebody still there): held, for its rule's own wait
    assert.deepEqual(countdownOf({ on: true, attrs: a }, 1043), { held: true, wait: 0 });
    assert.deepEqual(countdownOf({ on: true, attrs: { ...a, off_held_wait: 15 } }, 1043), { held: true, wait: 15 });
    assert.equal(countdownText({ held: true, wait: 0 }, now), "", "no frozen 0:00");
    assert.equal(countdownText({ held: true, wait: 15 }, now), "0:15");
    // what a plugin 1.3.6 reads of it (off_due, off_total alone): a countdown all the same
    const { off_est: _e, off_held_wait: _w, ...old } = a;
    assert.deepEqual(countdownOf({ on: true, attrs: old }, now), { due: 1042, total: 60, by: "sensor" });
    // a total of nothing (any ZIGMon): what is left, so it drains
    assert.equal(frameFraction(countdownOf({ on: true, attrs: { off_due: 1010, off_total: 0 } }, now)!, now), 1);
    assert.equal(frameFraction(countdownOf({ on: true, attrs: { off_due: 1010, off_total: 0 } }, now)!, 1005), 0.5);
  });

  it("on the key: the same draining frame, the time as ≈0:42, at 80 % and 20 %, re-armed full again", () => {
    for (const t of THEMES) {
      const th = t.id === "classic" ? {} : { theme: t.id };
      const d80 = dash(draw("control", items("Lampa", SENSOR(48)), { item: "Lampa", ...th }));
      const d20 = dash(draw("control", items("Lampa", SENSOR(12)), { item: "Lampa", ...th }));
      assert.ok(d80 !== null && Math.abs(d80 / FRAME_LENGTH - 0.8) < 0.05, t.id + " 80 %: " + d80);
      assert.ok(d20 !== null && Math.abs(d20 / FRAME_LENGTH - 0.2) < 0.05, t.id + " 20 %: " + d20);
      assert.match(tab(draw("control", items("Lampa", SENSOR(42.5)), { item: "Lampa", ...th })) ?? "", /^≈0:4[23]$/, t.id);
      const rearmed = dash(draw("control", items("Lampa", SENSOR(60)), { item: "Lampa", ...th }));
      assert.ok(rearmed !== null && rearmed > FRAME_LENGTH * 0.98, t.id + " re-armed: " + rearmed);
    }
    // held with no wait of its own (an "occupancy = 0 -> off" rule, hold unknown): hourglass, no "0:00"
    const held0 = draw("control", items("Lampa", { off_held: true, off_held_wait: 0 }), { item: "Lampa" });
    assert.equal(dash(held0), FRAME_LENGTH);
    assert.equal(tab(held0), null, "no time on the tab");
    assert.ok(held0.includes('d="M7 3h10M7 21h10"'), "the hourglass");
    // the estimate run out: held, and the ticking stops
    const late = view("control", items("Lampa", SENSOR(-2)), { item: "Lampa" }).v;
    assert.equal(late.counting(), false);
    const cdl = late.countdownNow();
    assert.ok(cdl !== null && "held" in cdl, "held once run out");
    const run = view("control", items("Lampa", SENSOR(30)), { item: "Lampa" }).v;
    assert.equal(run.counting(), true);
  });
});

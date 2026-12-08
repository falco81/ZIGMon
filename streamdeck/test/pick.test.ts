/**
 * (1.4.2) Thermostat: "Pick, hold to set" - a press offers the next mode over the whole key, each press the one after,
 * a hold sets it, left alone the key goes back with nothing sent; the key may show its mode big, as a Reading does;
 * and the Mode / preset text grows past its old limit, the dial shrinking to make room. Every check fails on 1.4.1.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { renderPick, renderThermostat, thermoModeSize, thermoShrink } from "../src/core/render.js";
import { normalizeAction, PICK_HOLD_MS } from "../src/core/settings.js";
import { ONE } from "../src/core/svg.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "./fake-zigmon.js";
import { readFileSync } from "node:fs";

const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});

interface Sent { id: string; action: string; attr?: string; value?: unknown; held_ms?: number }
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

function room(mode: string, hold = false): Item {
  return parseItem({
    id: "heat:room:r2", name: "Heating in Loznice", room: "Loznice", kind: "thermostat", icon: "heat", cap: "climate", actions: ["set", "toggle", "on", "off"],
    allowed: true, hold,
    attrs: [{ key: "mode", label: "Mode", type: "enum", values: ["plan", "comfort", "eco", "night", "max", "off", "manual"] }],
    state: { on: true, value: null, value_text: mode, attrs: { mode, level: mode, temperature: 24.2, target: 5, why: mode, by_hand: false } },
  });
}

function stubHub(item: Item, sent: Sent[]): Hub {
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => (id === item.id ? item : undefined), state: (id: string) => (id === item.id ? item.state : undefined), history: () => [], series: () => null,
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    command: async (c: Sent) => {
      sent.push(c);
      return { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
}

function key(kind: ActionKind, item: Item, settings: Record<string, unknown>, sent: Sent[] = [], ctl: "Keypad" | "Encoder" = "Keypad") {
  const s = new MockSurface(ctl, "D");
  const v = new ActionView(kind, stubHub(item, sent), s, { item: item.id, ...settings });
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

const tap = (v: ActionView) => { v.keyDown(); v.keyUp(); };

describe("Pick, hold to set", () => {
  it("is kept as set: the press, 2-30 whole seconds, the mode look", () => {
    assert.equal(normalizeAction({ press: "pick" }).press, "pick");
    assert.equal(normalizeAction({ pickSeconds: 8 }).pickSeconds, 8);
    for (const bad of [1, 31, 2.5, "x", -3]) assert.equal(normalizeAction({ pickSeconds: bad }).pickSeconds, undefined, String(bad));
    assert.equal(normalizeAction({ thermoShow: "mode" }).thermoShow, "mode");
    assert.equal(normalizeAction({ thermoShow: "<x>" }).thermoShow, undefined);
  });

  it("a press offers the next mode over the key, more presses the ones after; nothing is sent until it is held", async () => {
    const sent: Sent[] = [];
    const { v, s } = key("thermostat", room("eco"), { press: "pick", cycleOnly: "comfort,eco,max" }, sent);
    const before = s.svg;
    tap(v);
    assert.match(s.svg, />Max</, "the mode after Eco among those ticked");
    assert.match(s.svg, /Hold to set/);
    assert.match(s.svg, />Loznice</, "the room");
    tap(v);
    assert.match(s.svg, />Comfort</, "round to the first");
    tap(v);
    assert.match(s.svg, />Eco</);
    tap(v);
    assert.match(s.svg, />Max</);
    await sleep(300);
    assert.equal(sent.length, 0, "presses only choose");
    // held: the bar fills, and the mode is set without letting go
    v.keyDown();
    await sleep(PICK_HOLD_MS / 2);
    assert.match(s.svg, /Keep holding/);
    assert.equal(sent.length, 0);
    await sleep(PICK_HOLD_MS / 2 + 250);
    assert.deepEqual(sent, [{ deck: "D", id: "heat:room:r2", action: "set", attr: "mode", value: "max" }]);
    v.keyUp();
    await sleep(100);
    assert.equal(sent.length, 1, "letting go sends nothing more");
    assert.match(s.svg, /Max/);
    assert.match(s.svg, />set</, "the key says it was set");
    await sleep(1500);
    assert.equal(s.svg, before, "then shows what it showed before");
  });

  it("left alone it goes back after its seconds, nothing sent", async () => {
    const sent: Sent[] = [];
    const { v, s } = key("thermostat", room("comfort"), { press: "pick", pickSeconds: 2 }, sent);
    const before = s.svg;
    tap(v);
    assert.match(s.svg, />Eco</, "every mode, in the item's order");
    await sleep(1200);
    assert.notEqual(s.svg, before, "still offered within its seconds");
    await sleep(1100);
    assert.equal(s.svg, before);
    assert.equal(sent.length, 0);
  });

  it("a short press after the offer starts the seconds again; a room asking for a hold gets its held_ms", async () => {
    const sent: Sent[] = [];
    const { v, s } = key("thermostat", room("plan", true), { press: "pick", pickSeconds: 2 }, sent);
    tap(v);
    await sleep(1500);
    tap(v);
    await sleep(1000);
    assert.match(s.svg, />Eco</, "a press again kept it on the key");
    v.keyDown();
    await sleep(1100);
    assert.equal(sent.length, 0, "a room that asks for a hold is held 1.5 s");
    await sleep(700);
    v.keyUp();
    assert.equal(sent.length, 1);
    assert.equal(sent[0]!.value, "eco");
    assert.ok((sent[0]!.held_ms ?? 0) >= 1500);
  });

  it("on a dial: a turn goes round, holding the push sets it", async () => {
    const sent: Sent[] = [];
    const { v, s } = key("thermostat", room("eco"), { press: "pick" }, sent, "Encoder");
    v.dialDown();
    v.dialUp();
    const word = () => JSON.stringify(s.feedbacks.at(-1));
    assert.match(word(), /Night/);
    v.rotate(1);
    assert.match(word(), /Max/);
    v.rotate(-2);
    assert.match(word(), /Eco/);
    assert.match(word(), /Hold to set/);
    v.dialDown();
    await sleep(PICK_HOLD_MS + 250);
    v.dialUp();
    assert.equal(sent.length, 1);
    assert.equal(sent[0]!.value, "eco");
  });
});

describe("The key shows the mode, big", () => {
  it("a key set to it draws the room's mode as a Reading does, in every look", () => {
    const dial = key("thermostat", room("max"), {}).s.svg;
    const big = key("thermostat", room("max"), { thermoShow: "mode" }).s.svg;
    assert.notEqual(big, dial);
    assert.match(big, />max</);
    assert.doesNotMatch(big, /24\.2/, "not the dial's temperature big");
    for (const t of THEMES) {
      const svg = key("thermostat", room("eco"), { thermoShow: "mode", theme: t.id }).s.svg;
      assert.match(svg, /eco/i, t.id);
    }
  });
});

describe("Mode / preset grows on", () => {
  it("past the line's old limit the mode is drawn bigger and the dial shrinks to make room; up to it nothing changes", () => {
    assert.equal(thermoModeSize(1), 0);
    assert.equal(thermoModeSize(1.5), 0);
    assert.ok(thermoModeSize(2) >= 29, "200 % reads from across the room");
    assert.ok(thermoShrink(thermoModeSize(2)) < 0.95 && thermoShrink(thermoModeSize(2)) >= 0.6);
    const m = { name: "Loznice", current: 24.2, target: 35, unit: "°C", mode: "Max", heating: true, cooling: false, min: 5, max: 35, online: true, hold: false, allowed: true, modeFirst: true };
    const info = { icon: true, name: false, room: true, state: true, detail: true, mode: true, graph: false, battery: true, scale: false, target: false };
    const plain = renderThermostat(m, { info, ts: ONE });
    const at150 = renderThermostat(m, { info, ts: { ...ONE, mode: 1.5 } });
    const at200 = renderThermostat(m, { info, ts: { ...ONE, mode: 2 } });
    assert.doesNotMatch(plain + at150, /scale\(0\.\d+\) translate\(-72 -4\)/);
    assert.match(at200, /translate\(72 4\) scale\(0\.\d+\) translate\(-72 -4\)/);
    const size = (svg: string) => Number(/font-size="([\d.]+)"[^>]*>Max</.exec(svg)?.[1] ?? 0);
    assert.ok(size(at200) >= 29, "the mode at 200 %: " + size(at200));
    assert.ok(size(at150) < 20);
  });

  it("the offered mode is drawn big, in its colour, with where it is in the round", () => {
    const svg = renderPick({ name: "Loznice", value: "comfort", word: "Comfort", index: 1, count: 3, left: 0.5, held: null });
    assert.match(svg, />Comfort</);
    assert.match(svg, /Hold to set/);
    assert.equal((svg.match(/height="6" rx="3"/g) ?? []).length, 3);
    assert.ok(Number(/font-size="([\d.]+)"[^>]*>Comfort</.exec(svg)?.[1]) >= 27);
  });

  it("the inspector offers it", () => {
    const pi = readFileSync(new URL("../../src/pi/pi.ts", import.meta.url), "utf8");
    assert.match(pi, /\["pick", "Pick, hold to set"/);
    assert.match(pi, /"The mode offered stays"/);
    assert.match(pi, /"The key shows"/);
  });
});

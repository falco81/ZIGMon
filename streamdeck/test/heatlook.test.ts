/**
 * (1.4.3) Heating looks: a Reading or Thermostat key of a heated room may be drawn in one of twenty looks - the
 * room's name readable at the top, the mode on now (plan's step: "eco"), how far its valves are open and its
 * temperature behind. Off by default; a dial's strip and other items keep theirs. Every check fails on 1.4.2.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import { readFileSync } from "node:fs";
import type { Hub } from "../src/core/hub.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { HEAT_LOOKS, HEAT_LOOK_MAX, heatLookOf, heatWords, renderHeatLook, type HeatModel } from "../src/core/heat-render.js";
import { normalizeAction } from "../src/core/settings.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "./fake-zigmon.js";

const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});

const HIST = Array.from({ length: 30 }, (_, i) => 20 + Math.sin(i / 4) * 0.6);

function room(mode: string, level: string, valve: number | null, online = true): Item {
  return parseItem({
    id: "heat:room:r2", name: "Heating in Loznice", room: "Loznice", kind: "thermostat", icon: "heat", cap: "climate", actions: ["set", "toggle", "on", "off"],
    allowed: true,
    attrs: [{ key: "mode", label: "Mode", type: "enum", values: ["plan", "comfort", "eco", "night", "max", "off", "manual"] }],
    state: { on: true, value: null, value_text: mode, online, attrs: { mode, level, temperature: 20.4, target: 21, why: level, by_hand: false, valve } },
  });
}

function stubHub(item: Item, asked: string[] = []): Hub {
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => (id === item.id ? item : undefined), state: (id: string) => (id === item.id ? item.state : undefined), history: () => [],
    series: (id: string) => {
      asked.push(id);
      return id === item.id ? HIST : null;
    },
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    command: async () => ({ ok: true, said: "", state: null }),
  } as unknown as Hub;
}

function key(kind: ActionKind, item: Item, settings: Record<string, unknown>, ctl: "Keypad" | "Encoder" = "Keypad", asked: string[] = []) {
  const s = new MockSurface(ctl, "D");
  const v = new ActionView(kind, stubHub(item, asked), s, { item: item.id, ...settings });
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

const MODEL: HeatModel = { name: "Loznice", mode: "eco", valve: 37, history: HIST, wanted: 21, online: true };

describe("Heating looks", () => {
  it("are twenty, kept as a number 1-20 and off by default", () => {
    assert.equal(HEAT_LOOKS.length, 20);
    assert.equal(HEAT_LOOK_MAX, 20);
    assert.equal(normalizeAction({}).heatLook, undefined);
    assert.equal(normalizeAction({ heatLook: 7 }).heatLook, 7);
    assert.equal(normalizeAction({ heatLook: "12" }).heatLook, 12);
    for (const bad of [0, 21, 2.5, -1, "x", null, true]) assert.equal(normalizeAction({ heatLook: bad }).heatLook, undefined, String(bad));
    assert.equal(heatLookOf(20), 20);
  });

  it("each says the room, the mode and the valve, and draws the temperature", () => {
    for (let k = 1; k <= 20; k++) {
      const svg = renderHeatLook(k, MODEL);
      const words = heatWords(svg).join(" | ");
      assert.match(svg, /^<svg [^>]*viewBox="0 0 144 144"/, `look ${k}`);
      assert.ok(words.includes("Loznice"), `look ${k} names the room: ${words}`);
      assert.ok(/\beco\b/i.test(words), `look ${k} says the mode: ${words}`);
      assert.ok(/\b37\b/.test(words), `look ${k} says the valve: ${words}`);
      assert.ok(/<path d="M[^"]* C/.test(svg) || /<rect x="[\d.]+" y="[\d.]+" width="[\d.]+" height="[\d.]+" rx="1.5"/.test(svg), `look ${k} draws the temperature`);
      // the mode's colour: eco is green
      assert.ok(svg.includes("#3FB950"), `look ${k} in eco's colour`);
      assert.ok(!/NaN|undefined|Infinity/.test(svg), `look ${k} has no NaN`);
    }
  });

  it("keeps drawing with nothing known: no valve, no history, offline, a long name", () => {
    for (let k = 1; k <= 20; k++) {
      const none = renderHeatLook(k, { ...MODEL, valve: null, history: [], wanted: null });
      assert.ok(heatWords(none).some((w) => w.includes("—")), `look ${k} says no valve`);
      assert.ok(!/NaN|undefined|Infinity/.test(none), `look ${k} no NaN without data`);
      const off = renderHeatLook(k, { ...MODEL, online: false });
      assert.ok(/offline/i.test(heatWords(off).join(" ")), `look ${k} says offline`);
      assert.ok(off.includes("#F85149"), `look ${k} offline in red`);
      const long = renderHeatLook(k, { ...MODEL, name: "A very long room name indeed", mode: "by hand", valve: 100 });
      assert.ok(heatWords(long).some((w) => w.endsWith("…")), `look ${k} cuts a long name`);
      assert.ok(!/NaN|undefined/.test(long));
    }
  });

  it("a Reading of a heated room draws the chosen look: plan's step, the valve, the temperature asked for", () => {
    const asked: string[] = [];
    const { v, s } = key("reading", room("plan", "eco", 42), { heatLook: 5 }, "Keypad", asked);
    const words = heatWords(s.svg).join(" | ");
    assert.ok(words.includes("Loznice") && /\beco\b/.test(words) && words.includes("42%"), words);
    assert.ok(!words.includes("Heating in"), "the room, not the item's long name");
    assert.deepEqual(v.series(), [{ id: "heat:room:r2", span: 86400 }]);
    assert.ok(asked.includes("heat:room:r2"), "its temperature asked for");
  });

  it("is off unless chosen, on a dial's strip, and for what is no heating", () => {
    const plain = key("reading", room("max", "max", 100), {});
    assert.ok(!heatWords(plain.s.svg).join(" ").includes("100 %"), "the usual Reading");
    const dial = key("reading", room("max", "max", 100), { heatLook: 3 }, "Encoder");
    assert.equal(dial.v.heatLook(), 0);
    const lamp = parseItem({ id: "zb:x:state", name: "Lamp", room: "Loznice", kind: "switch", icon: "bulb", cap: "light", actions: ["toggle"], allowed: true, attrs: [], state: { on: true, value: null, attrs: {} } });
    const l = key("reading", lamp, { heatLook: 3 });
    assert.equal(l.v.heatLook(), 0);
  });

  it("a Thermostat key and a radiator head too; by hand and offline", () => {
    const t = key("thermostat", room("eco", "eco", 10), { heatLook: 12 });
    assert.ok(/\beco\b/.test(heatWords(t.s.svg).join(" ")));
    const hand = room("comfort", "comfort", 50);
    hand.state.attrs.by_hand = true;
    assert.ok(heatWords(key("reading", hand, { heatLook: 1 }).s.svg).join(" ").includes("by hand"));
    assert.ok(/offline/i.test(heatWords(key("reading", room("eco", "eco", 5, false), { heatLook: 1 }).s.svg).join(" ")));
    const head = parseItem({
      id: "zb:trv:current_heating_setpoint", name: "Head", room: "Obyvak", kind: "thermostat", icon: "heat", cap: "climate", actions: ["set"], allowed: true,
      attrs: [{ key: "current_heating_setpoint", label: "Set point", type: "number", unit: "°C", min: 5, max: 30 }, { key: "preset", label: "Preset", type: "enum", values: ["eco", "comfort"] }],
      state: { on: true, value: 19.5, attrs: { current_heating_setpoint: 21, local_temperature: 19.5, preset: "comfort", position: 64 } },
    });
    const hw = heatWords(key("reading", head, { heatLook: 2 }).s.svg).join(" | ");
    assert.ok(hw.includes("Obyvak") && /comfort/i.test(hw) && hw.includes("64%"), hw);
  });

  it("the property inspector shows the twenty, each drawn with the room as it is", () => {
    const { v } = key("reading", room("plan", "night", 20), {});
    const set = v.previewSet();
    assert.equal(set?.heat?.length, 20);
    assert.ok(set!.heat!.every((h, i) => h.id === i + 1 && h.image.startsWith("data:image/svg+xml")));
    assert.equal(v.heatLook(), 0, "the preview leaves the key as it was");
    const lamp = parseItem({ id: "zb:x:state", name: "Lamp", room: "", kind: "switch", icon: "bulb", cap: "light", actions: ["toggle"], allowed: true, attrs: [], state: { on: true, value: null, attrs: {} } });
    assert.equal(key("reading", lamp, {}).v.previewSet()?.heat, undefined);
    const pi = readFileSync(new URL("../../src/pi/pi.ts", import.meta.url), "utf8");
    assert.ok(pi.includes('"Heating look"') && pi.includes("saveSettings({ heatLook: p.id })") && pi.includes('set("heat:" + t.id, t.image)'));
  });
});

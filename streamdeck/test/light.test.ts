/**
 * (1.3.3, ZIGMon 5.61) Lights beyond brightness, for every light alike: a Zigbee bulb with a colour
 * temperature and a colour (its hue), and a gateway's lamp of the Light remotes module whose state is
 * assumed. The Light key's new presses (brighter, dimmer, warmer, cooler, full, night, white, a set
 * brightness / white / colour), the dial turning the colour temperature or the colour, a push that
 * moves what the dial turns on, the strip's honest colour scale, the quiet "~" of an assumed state in
 * every look, the settings kept and cleaned. Every check here fails on 1.3.2.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import { dialLevel, dialTarget, dialWords, hexOfHue, hueOfHex, kelvinOf, lightAttrs, lightDials, lightPressCommand, nextDial } from "../src/core/light.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { normalizeAction } from "../src/core/settings.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface, until } from "./fake-zigmon.js";

const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});

interface Sent { id: string; action: string; attr?: string; value?: unknown; delta?: number }

function stubHub(items: Item[], sent: Sent[]): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [], series: () => null,
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    command: async (c: Sent) => {
      sent.push(c);
      return { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
}

function view(kind: ActionKind, item: Item, settings: Record<string, unknown>, sent: Sent[], controller: "Keypad" | "Encoder" = "Keypad") {
  const s = new MockSurface(controller, "D");
  const v = new ActionView(kind, stubHub([item], sent), s, { item: item.id, ...settings });
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

/** A Zigbee colour bulb as ZIGMon 5.61 lists it: brightness 0-254, colour temperature in mired, its hue. */
const zigbeeRaw = (): Record<string, unknown> => ({
  id: "zb:0xb7:state", name: "Ceiling", room: "Living", kind: "light", icon: "light", cap: "switch", actions: ["toggle", "on", "off", "set", "step"],
  allowed: true, hold: false,
  attrs: [{ key: "brightness", label: "Brightness", type: "number", min: 0, max: 254, step: 1 },
          { key: "color_temp", label: "Colour temperature", type: "number", min: 153, max: 500, step: 1 },
          { key: "hue", label: "Colour", type: "number", unit: "°", min: 0, max: 359, step: 1 }],
  state: { on: true, value: null, value_text: "50 %", attrs: { brightness: 127, color_temp: 300, hue: 30 } },
});
const zigbee = (): Item => parseItem(zigbeeRaw());
/** A lamp of a gateway's Light remotes module: brightness in %, mired, hue, #rrggbb, its modes; assumed. */
const lamp = (): Item => parseItem({
  id: "esp:a1b2c3d4e5f6:lightremote.living_1", name: "Sofa", room: "Living", kind: "light", icon: "light", cap: "switch",
  actions: ["toggle", "on", "off", "set", "step"], allowed: true, hold: false,
  attrs: [{ key: "brightness", label: "Brightness", type: "number", unit: "%", min: 0, max: 100, step: 1 },
          { key: "color_temp", label: "Colour temperature", type: "number", unit: "mired", min: 153, max: 370, step: 1 },
          { key: "hue", label: "Hue", type: "number", unit: "°", min: 0, max: 359, step: 1 },
          { key: "mode", label: "Mode", type: "enum", values: ["white", "color", "night"] },
          { key: "color", label: "Colour", type: "text" }],
  state: { on: true, value: null, value_text: "47 %", attrs: { brightness: 47, color_temp: 250, hue: 200, mode: "white", assumed: true } },
});
const plainWhite = (): Item => parseItem({
  id: "esp:a1b2c3d4e5f6:lightremote.bedroom_1", name: "Bedroom", room: null, kind: "light", icon: "light", cap: "switch",
  actions: ["toggle", "on", "off", "set", "step"], allowed: true, hold: false,
  attrs: [{ key: "brightness", label: "Brightness", type: "number", unit: "%", min: 0, max: 100, step: 1 }],
  state: { on: false, value: null, value_text: null, attrs: { brightness: 20, assumed: true } },
});

describe("Lights: colour temperature and colour (1.3.3)", () => {
  it("finds what a light has, the dials and their order", () => {
    const a = lightAttrs(lamp());
    assert.equal(a.bright?.key, "brightness");
    assert.equal(a.ct?.key, "color_temp");
    assert.equal(a.hue?.key, "hue");
    assert.equal(a.color?.key, "color");
    assert.deepEqual(a.mode?.values, ["white", "color", "night"]);
    assert.deepEqual(lightDials(zigbee()), ["brightness", "ct", "hue"]);
    assert.deepEqual(lightDials(plainWhite()), ["brightness"]);
    assert.equal(dialTarget(plainWhite(), "hue")?.dial, "brightness", "a dial asked for a colour a lamp has not: its brightness");
    assert.equal(nextDial(zigbee(), "brightness"), "ct");
    assert.equal(nextDial(zigbee(), "hue"), "brightness");
    assert.equal(nextDial(plainWhite(), "brightness"), "brightness");
  });

  it("converts colours and words honestly", () => {
    assert.equal(kelvinOf(370), 2703);
    assert.equal(hueOfHex("#ff0000"), 0);
    assert.equal(hueOfHex("#00ff00"), 120);
    assert.equal(hueOfHex("#0000FF"), 240);
    assert.equal(hueOfHex("nope"), null);
    assert.equal(hexOfHue(120), "#00ff00");
    assert.equal(hueOfHex(hexOfHue(275)), 275);
    const ct = lightAttrs(zigbee()).ct;
    assert.equal(dialWords("ct", 250, ct), "4000 K");
    assert.equal(dialLevel("ct", 153, ct), 1, "cold at the right");
    assert.equal(dialLevel("ct", 500, ct), 0, "warm at the left");
    assert.equal(dialWords("hue", 200, null), "200°");
  });

  it("each new press is the right command, for a Zigbee bulb and for a gateway's lamp", () => {
    const z = zigbee(), l = lamp();
    assert.deepEqual(lightPressCommand(z, z.state, "brighter", { step: 10 }), { id: z.id, action: "step", attr: "brightness", delta: 25 });
    assert.deepEqual(lightPressCommand(l, l.state, "dimmer", { step: 10 }), { id: l.id, action: "step", attr: "brightness", delta: -10 });
    assert.deepEqual(lightPressCommand(z, z.state, "warmer", {}), { id: z.id, action: "step", attr: "color_temp", delta: 35 });
    assert.deepEqual(lightPressCommand(l, l.state, "cooler", {}), { id: l.id, action: "step", attr: "color_temp", delta: -22 });
    assert.deepEqual(lightPressCommand(z, z.state, "full", {}), { id: z.id, action: "set", attr: "brightness", value: 254 });
    assert.deepEqual(lightPressCommand(z, z.state, "setbright", { bright: 50 }), { id: z.id, action: "set", attr: "brightness", value: 127 });
    assert.deepEqual(lightPressCommand(z, z.state, "setct", { kelvin: 2700 }), { id: z.id, action: "set", attr: "color_temp", value: 370 });
    assert.deepEqual(lightPressCommand(l, l.state, "setct", { kelvin: 2000 }), { id: l.id, action: "set", attr: "color_temp", value: 370 }, "within its range");
    assert.deepEqual(lightPressCommand(z, z.state, "setcolor", { color: "#00FF00" }), { id: z.id, action: "set", attr: "hue", value: 120 }, "a Zigbee bulb: as its hue");
    assert.deepEqual(lightPressCommand(l, l.state, "setcolor", { color: "#00FF00" }), { id: l.id, action: "set", attr: "color", value: "#00ff00" }, "a lamp: #rrggbb");
    assert.deepEqual(lightPressCommand(l, l.state, "night", {}), { id: l.id, action: "set", attr: "mode", value: "night" });
    const w = plainWhite();
    assert.equal(lightPressCommand(w, w.state, "setcolor", { color: "#00FF00" }), null, "no colour on a white lamp");
    assert.equal(lightPressCommand(w, w.state, "warmer", {}), null);
    assert.equal(lightPressCommand(z, z.state, "night", {}), null, "no night mode on that bulb");
  });

  it("keeps and cleans the Light's settings", () => {
    const s = normalizeAction({ press: "warmer", lightDial: "ct", lightPush: "cycle", lightBright: 40, lightKelvin: 2700, lightColor: "#a000ff" });
    assert.equal(s.press, "warmer");
    assert.equal(s.lightDial, "ct");
    assert.equal(s.lightPush, "cycle");
    assert.equal(s.lightBright, 40);
    assert.equal(s.lightKelvin, 2700);
    assert.equal(s.lightColor, "#A000FF");
    const bad = normalizeAction({ press: "disco", lightDial: "volume", lightPush: "explode", lightBright: 500, lightKelvin: 99999, lightColor: "red" });
    for (const k of ["press", "lightDial", "lightPush", "lightBright", "lightKelvin", "lightColor"]) assert.equal(bad[k], undefined, k);
  });

  it("a key press sends it, through the Light action", async () => {
    const sent: Sent[] = [];
    for (const [press, extra] of [["warmer", {}], ["setcolor", { lightColor: "#0000FF" }], ["night", {}], ["full", {}]] as [string, Record<string, unknown>][]) {
      const k = view("dimmer", lamp(), { press, ...extra }, sent);
      k.v.keyDown();
      k.v.keyUp();
    }
    await until(() => sent.length >= 4, 3000, "four commands");
    assert.deepEqual(sent.map((c) => [c.action, c.attr, c.value ?? c.delta]),
      [["step", "color_temp", 22], ["set", "color", "#0000ff"], ["set", "mode", "night"], ["set", "brightness", 100]]);
  });

  it("the dial turns the colour temperature (right: cooler) and the colour; a push moves what it turns on", async () => {
    const sent: Sent[] = [];
    const ct = view("dimmer", zigbee(), { lightDial: "ct" }, sent, "Encoder");
    ct.v.rotate(2);
    await until(() => sent.length >= 1, 3000, "the turn sent");
    assert.equal(sent[0]!.attr, "color_temp");
    assert.ok((sent[0]!.delta ?? 0) < 0, "right is cooler: fewer mired");
    const fb = JSON.stringify(ct.s.feedbacks.at(-1));
    assert.match(fb, /K/, "the strip shows kelvin");
    const art = String((ct.s.feedbacks.at(-1) as { art?: string }).art ?? "");
    assert.match(Buffer.from(art.split(",")[1] ?? "", "base64").toString("utf8"), /id="spec"/, "the strip draws the colour scale");
    const cyc = view("dimmer", zigbee(), { lightPush: "cycle" }, sent, "Encoder");
    cyc.v.dialDown();
    cyc.v.dialUp();
    cyc.v.dialDown();
    cyc.v.dialUp();
    const n = sent.length;
    cyc.v.rotate(3);
    await until(() => sent.length > n, 3000, "the hue turn sent");
    assert.equal(sent.at(-1)!.attr, "hue", "two pushes: the dial turns the colour");
    assert.match(JSON.stringify(cyc.s.triggers.at(-1)), /Colour/);
    // a touch of the strip switches it, whatever the push does
    const t = view("dimmer", zigbee(), { lightPush: "night" }, sent, "Encoder");
    const m = sent.length;
    t.v.touch(false);
    await until(() => sent.length > m, 3000, "the touch sent");
    assert.equal(sent.at(-1)!.action, "toggle");
  });

  it("an assumed state shows quietly where the look shows the level; a reported one never", () => {
    let said = 0;
    for (const th of [{ id: "classic" }, ...THEMES]) {
      const a = view("dimmer", lamp(), th.id === "classic" ? {} : { theme: th.id }, []).s.svg;
      const r = view("dimmer", parseItem({ ...zigbeeRaw(), state: { on: true, attrs: { brightness: 127 } } }), th.id === "classic" ? {} : { theme: th.id }, []).s.svg;
      assert.ok(!r.includes("~"), th.id + ": a reported light says ~");
      if (a.includes("~47")) said++;
      if (th.id === "classic") assert.ok(a.includes("~47"), "Classic: an assumed level without its ~");
    }
    assert.ok(said > THEMES.length / 2, "most looks say it is assumed: " + said);
  });
});

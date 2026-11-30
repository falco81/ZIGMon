/**
 * (1.3.5) A key's icon apart from its look - "Automatic" (the kind's own, as before) or one of the
 * plugin's glyphs, drawn by every look, Classic and the dial's strip - and a Scene key that shows
 * the watts its devices draw. Every check here fails on 1.3.4.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import { cleanGlyph, GLYPH_GROUPS, GLYPHS, glyphsDrawn, keyGlyph, resolveGlyph, searchGlyphs, withGlyph } from "../src/core/glyphs.js";
import type { Hub } from "../src/core/hub.js";
import { ICONS } from "../src/core/icons.js";
import { glyphMessage, handlePi } from "../src/core/piapi.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { renderScene } from "../src/core/render.js";
import { normalizeAction } from "../src/core/settings.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface, sampleItems } from "./fake-zigmon.js";

const cleanups: (() => unknown)[] = [];
after(() => {
  for (const c of cleanups.reverse()) c();
});

function stubHub(items: Item[]): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [], series: () => null,
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined, command: async () => ({ ok: true, said: "", state: null }),
  } as unknown as Hub;
}

const st = (o: Record<string, unknown>) => ({ on: null, value: null, value_text: "", attrs: {}, online: true, battery: null, at: 1700000000, ...o });
const sample = (id: string) => sampleItems().find((i) => i.id === id)!;
const ITEMS: Record<string, Item> = {
  plug: parseItem({ ...sample("Lampa"), name: "W-Lampicka", state: st({ on: true, value: 4.3, value_text: "4.3 W", attrs: { power: 4.3 } }) }),
  light: parseItem(sample("zb:0xa1:state_l1")),
  scene: parseItem({
    id: "scene:tv", name: "Loznice-TV", room: "Ložnice", kind: "scene", icon: "scene", cap: "scenes", actions: ["run", "toggle", "on", "off"], attrs: [], allowed: true, hold: false,
    state: st({ on: true, value_text: "on", attrs: { members: 2, as_set: 2, power_w: 4.27 } }),
  }),
  group: parseItem({ id: "act:2", name: "All lights", room: null, kind: "group", icon: "layers", cap: "scenes", actions: ["toggle", "on", "off"], attrs: [], allowed: true, hold: false, state: st({}) }),
  lock: parseItem({
    id: "esp:a1b2c3d4e5f6:yeelock.front", name: "Front drawer", room: null, kind: "lock", icon: "lock", cap: "locks", actions: ["open", "unlock", "lock", "refresh"], attrs: [],
    allowed: true, hold: false, state: st({ on: false, value_text: "locked" }),
  }),
  dimmer: parseItem(sample("zb:0xb2:light")),
  thermostat: parseItem(sample("zb:0xc3:trv")),
  blinds: parseItem(sample("zb:0xd4:cover")),
  status: parseItem(sample("status:health")),
};
const HUB = stubHub(Object.values(ITEMS));

/** [action, item, the glyph Automatic draws (any of these)] - every kind of key. */
const KEYS: [ActionKind, keyof typeof ITEMS, string[]][] = [
  ["control", "plug", ["plug"]],
  ["control", "light", ["bulb", "bulbOn"]],
  ["control", "lock", ["lock", "unlock"]],
  ["scene", "scene", ["scene"]],
  ["scene", "group", ["layers"]],
  ["dimmer", "dimmer", ["bulb", "bulbOn"]],
  ["thermostat", "thermostat", ["thermo", "thermostat", "flame"]],
  ["blinds", "blinds", ["blinds", "blindsUp", "blindsDown", "up", "down"]],
  ["status", "status", ["heart"]],
  ["timer", "plug", ["stopwatch"]],
];

function view(kind: ActionKind, item: string, settings: Record<string, unknown> = {}, controller: "Keypad" | "Encoder" = "Keypad"): { v: ActionView; s: MockSurface } {
  const s = new MockSurface(controller, "D");
  const v = new ActionView(kind, HUB, s, { item: ITEMS[item]!.id, ...settings });
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

const svgOf = (uri: string) => Buffer.from(uri.split(",")[1] ?? "", "base64").toString("utf8");
const has = (svg: string, glyph: string) => svg.includes(ICONS[glyph]!);

describe("(1.3.5) the icon: the setting", () => {
  it("is kept only as one of the glyphs; none, an old key's, is Automatic", () => {
    assert.equal(normalizeAction({}).glyph, undefined, "a 1.3.4 key has none: Automatic");
    assert.equal(normalizeAction({ theme: "huge", accent: "teal", debounce: true }).glyph, undefined);
    assert.equal(normalizeAction({ glyph: "bulb" }).glyph, "bulb");
    assert.equal(normalizeAction({ glyph: "tableLamp" }).glyph, "tableLamp");
    for (const bad of ["auto", "", "nonsense", "bulbOn", "<svg>", 3, null, ["plug"]]) assert.equal(normalizeAction({ glyph: bad }).glyph, undefined, String(bad));
    assert.equal(cleanGlyph("plug"), "plug");
  });

  it("every glyph offered is one the plugin draws, in a group, found by its words", () => {
    assert.ok(glyphsDrawn());
    assert.ok(GLYPHS.length >= 60);
    assert.equal(new Set(GLYPHS.map((g) => g.id)).size, GLYPHS.length, "no glyph twice");
    for (const g of GLYPHS) assert.ok(GLYPH_GROUPS.some((x) => x.id === g.group), g.id);
    for (const want of ["bulb", "plug", "scene", "lock", "fan", "thermo", "tv", "power", "message", "powerstrip", "tableLamp", "ceiling", "ledstrip", "blinds", "door", "garage", "alarm", "star", "home", "moon", "sun"]) {
      assert.ok(GLYPHS.some((g) => g.id === want), want);
    }
    assert.deepEqual(searchGlyphs("lamp").map((g) => g.id).slice(0, 2), ["bulb", "tableLamp"]);
    assert.ok(searchGlyphs("socket strip").some((g) => g.id === "powerstrip"));
    assert.ok(searchGlyphs("Climate").every((g) => g.group === "climate"));
    assert.equal(searchGlyphs("").length, GLYPHS.length);
    assert.equal(searchGlyphs("zzzz").length, 0);
  });

  it("the resolver: Automatic is the kind's glyph; a choice wins, lit variants where it has them", () => {
    assert.equal(resolveGlyph(undefined, "scene"), "scene");
    assert.equal(resolveGlyph("auto", "bulbOn", true), "bulbOn");
    assert.equal(resolveGlyph("plug", "scene", true), "plug", "no variant: the same lit or not");
    assert.equal(resolveGlyph("bulb", "scene", true), "bulbOn");
    assert.equal(resolveGlyph("bulb", "scene", false), "bulb");
    assert.equal(resolveGlyph("window", "plug", true), "windowOpen");
    assert.equal(withGlyph("tv", () => keyGlyph("plug", true)), "tv");
    assert.equal(withGlyph(undefined, () => keyGlyph("plug", true)), "plug");
    assert.equal(keyGlyph("plug"), "plug", "outside a key's drawing: as before");
  });
});

describe("(1.3.5) the icon: every look, every kind of key", () => {
  it("Automatic draws exactly what 1.3.4 drew", () => {
    for (const [kind, item] of KEYS) {
      const a = view(kind, item).s.svg, b = view(kind, item, { glyph: "nonsense" }).s.svg;
      assert.equal(a, b, kind + "/" + item);
    }
  });

  it("a chosen icon is drawn by every look in place of the kind's own", () => {
    for (const [kind, item, autos] of KEYS) {
      let drawn = 0;
      for (const t of THEMES) {
        const theme = t.id === "classic" ? {} : { theme: t.id };
        const auto = svgOf(view(kind, item, theme).v.previewImage());
        if (!autos.some((g) => has(auto, g))) continue;      // a look that draws no icon for it
        drawn++;
        const tv = svgOf(view(kind, item, { ...theme, glyph: "tv" }).v.previewImage());
        assert.ok(has(tv, "tv"), `${kind}/${item} in ${t.id}: the TV icon`);
        assert.ok(!has(tv, autos[0]!), `${kind}/${item} in ${t.id}: not the ${autos[0]} any more`);
      }
      assert.ok(drawn >= THEMES.length / 2, `${kind}/${item}: drawn with an icon in ${drawn} looks`);
    }
  });

  it("lit and unlit: a glyph with a lit variant uses it, the scene's tick after a run stays", () => {
    const lit = view("control", "plug", { glyph: "bulb" }).s.svg;
    assert.ok(has(lit, "bulbOn") && !has(lit, "plug"), "the plug is on: the glowing bulb");
    const unlit = view("control", "light", { glyph: "bulb" }).s.svg;
    assert.ok(has(unlit, "bulb") && !has(unlit, "bulbOn"));
    const { v } = view("scene", "scene", { glyph: "tableLamp", theme: "huge" });
    const p = v.glyphPreview(null)!;
    assert.ok(has(svgOf(p.off), "scene"), "the preview of Automatic");
    assert.ok(has(svgOf(v.glyphPreview("fan")!.off), "fan"), "the preview of another");
    assert.ok(has(svgOf(v.previewImage()), "tableLampOn"), "the key itself: its own choice again");
  });

  it("the dial's strip draws it too, in Classic and in a look", () => {
    for (const theme of [{}, { theme: "neon" }]) {
      const { s } = view("control", "plug", { glyph: "tv", ...theme }, "Encoder");
      const fb = s.feedbacks[s.feedbacks.length - 1]!;
      assert.ok(has(svgOf(String(fb.icon)), "tv"), JSON.stringify(theme));
    }
  });

  it("the inspector asks for the key drawn with an icon: only ours, else Automatic", async () => {
    const { v } = view("scene", "scene");
    const draw = (g: string | null) => v.glyphPreview(g);
    const [m] = glyphMessage("plug", draw);
    assert.equal(m!.t, "glyph");
    assert.equal(m!.glyph, "plug");
    assert.ok(has(svgOf(String(m!.on)), "plug"));
    assert.equal(glyphMessage("<script>", draw)[0]!.glyph, "auto");
    assert.deepEqual(glyphMessage("plug", () => null), []);
    const r = await handlePi(HUB, "scene", { t: "glyph", glyph: "fan" }, undefined, draw);
    assert.equal(r[0]!.glyph, "fan");
  });
});

describe("(1.3.5) a Scene key showing what its devices draw", () => {
  it("is a setting of its own, off unless chosen", () => {
    assert.equal(normalizeAction({}).sceneShow, undefined);
    assert.equal(normalizeAction({ sceneShow: "power" }).sceneShow, "power");
    assert.equal(normalizeAction({ sceneShow: "watts" }).sceneShow, undefined);
  });

  it("Classic: the watts big in the middle, rounded as the power keys; the name under them", () => {
    const plain = view("scene", "scene").s.svg;
    assert.ok(!plain.includes(">4.3<") && has(plain, "scene"), "by default as before");
    const svg = view("scene", "scene", { sceneShow: "power" }).s.svg;
    assert.ok(svg.includes(">4.3<") && svg.includes(">W<"), "4.3 W");
    assert.ok(svg.includes("Loznice-TV"), "its name");
    const both = view("scene", "scene", { sceneShow: "power", glyph: "tv" }).s.svg;
    assert.ok(has(both, "tv") && both.includes(">4.3<"), "with its own icon too");
    assert.ok(renderScene({ name: "x", room: null, kind: "scene", icon: "scene", flash: "ok", hold: false, allowed: true, power: { num: "4.3", unit: "W" } }).includes(ICONS.check!), "a run's tick still shows");
  });

  it("every look shows the watts; \"—\" when none of its devices says (or an older ZIGMon)", () => {
    for (const t of THEMES) {
      const svg = view("scene", "scene", { sceneShow: "power", ...(t.id === "classic" ? {} : { theme: t.id }) }).s.svg;
      assert.ok(svg.includes("4.3"), t.id);
    }
    const quiet = parseItem({ ...ITEMS.scene, state: st({ on: true, attrs: { members: 2, as_set: 2, power_w: null } }) } as unknown as Record<string, unknown>);
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("scene", stubHub([quiet]), s, { item: quiet.id, sceneShow: "power" });
    v.draw(true);
    cleanups.push(() => v.dispose());
    assert.ok(s.svg.includes(">—<"), "nothing reports power");
  });

  it("the dial's strip says the watts, the name beside them", () => {
    const { s } = view("scene", "scene", { sceneShow: "power" }, "Encoder");
    const fb = s.feedbacks[s.feedbacks.length - 1]! as Record<string, { value: string }>;
    assert.equal(fb.value!.value, "4.3 W");
    assert.equal(fb.name!.value, "Loznice-TV");
  });

  it("the watts follow the state as it comes (no extra polling of its own)", () => {
    const it0 = ITEMS.scene!;
    const st1 = { ...it0.state, attrs: { ...it0.state.attrs } };
    const hub = { ...stubHub([it0]), state: () => st1 } as unknown as Hub;
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("scene", hub, s, { item: it0.id, sceneShow: "power" });
    v.draw(true);
    cleanups.push(() => v.dispose());
    assert.ok(s.svg.includes(">4.3<"));
    st1.attrs.power_w = 1234;
    v.draw();
    assert.ok(s.svg.includes(">1.23<") && s.svg.includes(">kW<"), "1.23 kW");
  });
});

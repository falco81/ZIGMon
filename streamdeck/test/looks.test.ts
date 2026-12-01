/**
 * 1.1: the looks, the information shown, the accent, the label, long names, hold to confirm per
 * key, a heated room's key, and the graphs from ZIGMon's own history.
 */
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { after, describe, it } from "node:test";
import { fileURLToPath } from "node:url";
import type { Hub } from "../src/core/hub.js";
import { Hub as RealHub } from "../src/core/hub.js";
import { NodeTransport } from "../src/core/http.js";
import { LAYOUTS } from "../src/core/layouts.js";
import { ACCENTS, ALLOWED_COLOURS, P } from "../src/core/palette.js";
import { parseItem, parseStateAnswer, type Item } from "../src/core/protocol.js";
import { FakeProtector } from "../src/core/secrets.js";
import { cleanLabel, LABEL_MOST, normalizeAction, THEME_IDS } from "../src/core/settings.js";
import { nameLines, smartWrap, textWidth } from "../src/core/svg.js";
import { ALL_INFO, renderLook, THEMES } from "../src/core/themes.js";
import { ActionView, clockOf, type ActionKind } from "../src/core/views.js";
import { FakeZigmon, MemoryStore, MockSurface, sampleItems, until } from "./fake-zigmon.js";
import { goldenCases } from "./golden.js";
import { wellFormed } from "./xml.js";
import { ICONS } from "../src/core/icons.js";

const here = dirname(fileURLToPath(import.meta.url));
const EVIL = '<script>alert(1)</script> & "q" \'s\' ‮]]>';
const KINDS: [ActionKind, string][] = [
  ["control", "Lampa"], ["control", "Garage"], ["reading", "read:0xe5:temperature"], ["thermostat", "zb:0xc3:trv"], ["dimmer", "zb:0xb2:light"],
  ["blinds", "zb:0xd4:cover"], ["scene", "scene:3"], ["status", "status:alerts"], ["status", "status:gateway"],
];
const INFO_KEYS = ["showIcon", "showName", "showRoom", "showState", "showDetail", "showMode", "showGraph", "showBattery"];

const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});

interface Sent { id: string; action: string; attr?: string; value?: unknown; delta?: number; held_ms?: number }

function stubHub(items: Item[], sent: Sent[] = [], series?: (id: string, span: number) => number[] | null): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [1, 3, 2, 5, 4],
    series: series ?? (() => null),
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    command: async (c: Sent) => {
      sent.push(c);
      return { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
}

function variant(id: string, v: string): Item {
  const r = JSON.parse(JSON.stringify(sampleItems().find((i) => i.id === id)!)) as Record<string, unknown> & { state: Record<string, unknown> };
  if (v === "on") r.state.on = true;
  if (v === "off") {
    r.state.on = false;
    const a = r.state.attrs as Record<string, unknown>;
    if (a.running_state) a.running_state = "idle";
  }
  if (v === "offline") r.state.online = false;
  if (v === "locked") r.allowed = false;
  if (v === "hold") r.hold = true;
  if (v === "evil") {
    r.name = EVIL;
    r.room = EVIL;
    r.state.value_text = EVIL;
  }
  return parseItem(r);
}

const svgOf = (uri: string) => Buffer.from(uri.split(",")[1] ?? "", "base64").toString("utf8");

/** Every colour in a drawing is one of ours; no other way of naming a colour is used. */
function ownColours(svg: string, where: string): void {
  for (const m of svg.matchAll(/(?:fill|stroke|stop-color|color)="([^"]*)"/g)) {
    const c = m[1]!;
    if (c === "none" || /^url\(#[A-Za-z0-9_-]+\)$/.test(c)) continue;
    assert.ok(ALLOWED_COLOURS.has(c.toUpperCase()), where + ": a colour not from our table: " + c);
  }
}

function key(kind: ActionKind, item: Item, settings: Record<string, unknown>, sent: Sent[] = [], series?: (id: string, span: number) => number[] | null): { v: ActionView; s: MockSurface } {
  const s = new MockSurface("Keypad", "D");
  const v = new ActionView(kind, stubHub([item], sent, series), s, { item: item.id, ...settings });
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

describe("looks", () => {
  it("there are at least ten besides Classic, each drawn differently", () => {
    assert.ok(THEMES.length >= 11 && THEMES[0]!.id === "classic");
    const it = variant("Lampa", "on");
    const seen = new Set<string>();
    for (const t of THEMES) seen.add(key("control", it, { theme: t.id }).s.svg);
    assert.equal(seen.size, THEMES.length, "every look draws its own key");
  });

  it("every look x every action x every state x every choice of information: valid SVG, our colours, escaped text", () => {
    const infos: Record<string, unknown>[] = [{}, Object.fromEntries(INFO_KEYS.map((k) => [k, k === "showIcon"]))];
    for (const k of INFO_KEYS) infos.push({ [k]: false });
    infos.push({ showGraph: true, showScale: true, showTarget: true, span: 3600 }, { nameFit: "wrap" }, { nameFit: "fit", label: "Light-Loznice-Main" }, { accent: "pink" });
    let n = 0;
    for (const t of THEMES) {
      for (const [kind, id] of KINDS) {
        for (const st of ["on", "off", "offline", "locked", "hold", "evil"]) {
          const item = variant(id, st);
          for (const info of infos) {
            const { s } = key(kind, item, { theme: t.id, label: st === "evil" ? EVIL : undefined, ...info });
            const where = `${t.id}/${kind}/${id}/${st}/${JSON.stringify(info)}`;
            wellFormed(s.svg);
            assert.match(s.svg, /width="144" height="144"/, where);
            assert.ok(!s.svg.includes("<script") && !s.svg.includes("‮"), where + ": server text unescaped");
            ownColours(s.svg, where);
            if (st === "offline" && kind !== "scene" && kind !== "status" && (info as { showState?: boolean }).showState !== false && !("showIcon" in info && Object.keys(info).length > 1)) {
              assert.match(s.svg, /Offline|OFFLINE/, where + ": offline is said");
            }
            if (st === "locked" && kind !== "status" && !(t.id === "classic" && kind === "reading")) assert.ok(s.svg.includes(LOCK), where + ": the lock badge");
            n++;
          }
        }
      }
    }
    assert.ok(n > 6000, "drawn " + n);
  });

  it("the hand shows whenever a hold applies - ZIGMon's or this key's own - in every look", () => {
    for (const t of THEMES) {
      for (const [kind, id] of KINDS) {
        if (kind === "reading" || kind === "status") continue;
        assert.ok(key(kind, variant(id, "hold"), { theme: t.id }).s.svg.includes(HAND), t.id + "/" + kind + ": ZIGMon's hold");
        assert.ok(key(kind, variant(id, "on"), { theme: t.id, hold: true }).s.svg.includes(HAND), t.id + "/" + kind + ": the key's own hold");
        if (id !== "Garage") assert.ok(!key(kind, variant(id, "on"), { theme: t.id }).s.svg.includes(HAND), t.id + "/" + kind + ": no hold, no hand");
      }
    }
  });

  it("on and off look different in every look", () => {
    for (const t of THEMES) {
      for (const [kind, id] of [["control", "Lampa"], ["dimmer", "zb:0xb2:light"], ["thermostat", "zb:0xc3:trv"], ["blinds", "zb:0xd4:cover"]] as const) {
        const it = variant(id, "on");
        const { v } = key(kind, it, { theme: t.id });
        const p = v.previewSet()!;
        assert.notEqual(p.on, p.off, t.id + "/" + kind);
        wellFormed(svgOf(p.on));
        wellFormed(svgOf(p.off));
        assert.equal(p.themes.length, THEMES.length);
      }
    }
  });

  it("Classic draws exactly what 1.0 drew for the settings 1.0 knew", () => {
    const want = JSON.parse(readFileSync(join(here, "..", "..", "test", "classic-golden.json"), "utf8")) as Record<string, string>;
    const got = goldenCases();
    assert.equal(got.length, Object.keys(want).length);
    let compared = 0;
    for (const c of got) {
      // a label was the Reading's alone in 1.0 (its inspector had no such field elsewhere)
      // (1.3.6 fix: control/Lampa - a socket whose words say "42 W" - draws its watts with the small grey W of
      // every key since; its twelve hashes were taken anew, nothing else changed)
      if (c.name.endsWith("/2") && !c.name.startsWith("reading/")) continue;
      assert.equal(c.hash, want[c.name], c.name);
      compared++;
    }
    assert.ok(compared > 450);
  });

  it("a hidden piece is not drawn, and an icon-only key shows the icon and nothing else", () => {
    const it = variant("Lampa", "on");
    for (const t of THEMES) {
      const named = key("control", it, { theme: t.id, label: "Distinct label" }).s.svg;
      assert.match(named, /Distinct label|Distinct|label/, t.id);
      const none = key("control", it, { theme: t.id, label: "Distinct label", showName: false }).s.svg;
      assert.ok(!none.includes("Distinct"), t.id + ": the name hidden");
      const iconOnly = key("control", it, { theme: t.id, label: "Distinct label", ...Object.fromEntries(INFO_KEYS.map((k) => [k, k === "showIcon"])) }).s.svg;
      assert.ok(!/Distinct|Obývák|42( |<tspan[^>]*>)W|>On</.test(iconOnly), t.id + ": icon only: " + iconOnly.slice(0, 200));
      assert.ok(iconOnly.includes("<g transform"), t.id + ": the icon is there");
    }
    const noRoom = key("control", it, { showRoom: false, showDetail: false }).s.svg;
    assert.ok(!noRoom.includes("Obývák") && !/42( |<tspan[^>]*>)W/.test(noRoom));
  });

  it("the accent is one of ours, by name", () => {
    for (const [name, a] of Object.entries(ACCENTS)) {
      assert.ok(key("control", variant("Lampa", "on"), { theme: "fill", accent: name }).s.svg.includes(a.colour), name);
      assert.ok(key("control", variant("Lampa", "on"), { accent: name }).s.svg.includes(a.colour), "classic " + name);
    }
    // (1.3) a colour of the user's own is "#RRGGBB" exactly; anything else is dropped
    assert.ok(!key("control", variant("Lampa", "on"), { accent: "#12345G" }).s.svg.includes("#12345"));
    assert.ok(!key("control", variant("Lampa", "on"), { accent: "123456" }).s.svg.includes("123456"));
  });

  it("long names: shrunk or wrapped, not cut", () => {
    assert.deepEqual(smartWrap("Light-Loznice-Main", 16, 118, 650), ["Light-Loznice-", "Main"]);
    const f = nameLines("Light-Loznice-Main", "fit", 16, 118, 650, 2);
    assert.ok(f.lines.join("") === "Light-Loznice-Main", JSON.stringify(f));
    assert.deepEqual(nameLines("Light-Loznice-Main", "wrap", 16, 118, 650, 2).lines, ["Light-Loznice-", "Main"]);
    assert.ok(nameLines("Light-Loznice-Main", "cut", 16, 60, 650).lines[0]!.endsWith("…"));
    const it = parseItem({ ...sampleItems()[0]!, name: "Light-Loznice-Main", room: null });
    assert.match(key("control", it, { nameFit: "wrap" }).s.svg, />Light-Loznice-<\/text>.*>Main<\/text>/s);
    for (const t of THEMES.filter((x) => x.id !== "classic" && x.id !== "label")) {
      const svg = key("control", it, { theme: t.id }).s.svg;
      assert.ok(!/Light-Loznic…|Light-Lozn…/.test(svg), t.id + " cut the name");
    }
  });
});

const LOCK = ICONS.lock!;
const HAND = ICONS.hand!;

/** (1.2) The ten clear looks: one thing big, at most one small line. */
const CLEAR = ["huge", "pill", "orb", "tile", "gauge", "bars", "wave", "aurora", "outline", "mono"];
/** (1.3) Eighteen that lead with the name, the status with it. */
const NAMEFIRST = ["namebar", "caption", "led", "tworows", "plate", "ticker", "card", "halves", "stacked", "corner", "lined", "terminal", "marquee", "widget", "sign", "note", "pass", "glow"];
/** (1.3) Twenty more, as clear, each with its own shape. */
const MORE = ["diagonal", "hex", "stripe", "switch", "lcd", "dial", "ticket", "bubble", "frame", "shadow", "line", "tube", "stamp", "pastel", "carbon", "grid", "tab", "rise", "spot", "button"];
const ALL_KINDS: [ActionKind, string][] = [
  ["control", "Lampa"], ["control", "zb:0xa1:state_l1"], ["dimmer", "zb:0xb2:light"], ["reading", "read:0xe5:temperature"], ["thermostat", "zb:0xc3:trv"],
  ["blinds", "zb:0xd4:cover"], ["scene", "scene:3"], ["status", "status:alerts"], ["status", "status:gateway"],
];
/** The words of a drawing, unescaped, one per text element. */
const texts = (svg: string) => [...svg.matchAll(/<text\b[^>]*>(.*?)<\/text>/gs)].map((m) => m[1]!.replace(/<[^>]+>/g, ""));
/** Each piece of text once (a look may lay a soft shadow of the same words under them), with its size. */
const sizes = (svg: string) => {
  const seen = new Map<string, { size: number; words: string }>();
  for (const m of svg.matchAll(/<text\b[^>]*font-size="([\d.]+)"[^>]*>(.*?)<\/text>/gs)) {
    const words = m[2]!.replace(/<[^>]+>.*$/s, "");
    seen.set(words + "@" + m[1], { size: Number(m[1]), words });
  }
  return [...seen.values()];
};

describe("the clear looks (1.2)", () => {
  it("there are 60 looks: the twelve, ten clear ones, twenty more and eighteen name-first ones, each known to the settings, with a short name and a hint", () => {
    assert.equal(THEMES.length, 60);
    assert.deepEqual(THEMES.slice(12, 22).map((t) => t.id), CLEAR);
    assert.deepEqual(THEMES.slice(22, 42).map((t) => t.id), MORE);
    assert.deepEqual(THEMES.slice(42).map((t) => t.id), NAMEFIRST);
    assert.deepEqual([...THEME_IDS], THEMES.map((t) => t.id), "the settings keep exactly the looks there are");
    assert.equal(new Set(THEMES.map((t) => t.name)).size, 60, "names differ");
    for (const t of THEMES.slice(12)) {
      assert.ok(t.name.length <= 8, t.id + ": a name short enough for the inspector's grid");
      assert.ok(t.hint.length > 5, t.id + ": a hint");
      assert.deepEqual(normalizeAction({ theme: t.id }), { theme: t.id }, t.id + " is kept");
    }
  });

  it("every clear look x every action x on / off / offline / locked / hold: valid SVG, our colours, the badges", () => {
    for (const t of CLEAR) {
      for (const [kind, id] of ALL_KINDS) {
        for (const st of ["on", "off", "offline", "locked", "hold"]) {
          const svg = key(kind, variant(id, st), { theme: t }).s.svg;
          const where = `${t}/${kind}/${st}`;
          wellFormed(svg);
          ownColours(svg, where);
          assert.match(svg, /^<svg[^>]*width="144" height="144"/, where);
          if (st === "offline" && kind !== "scene" && kind !== "status") assert.match(svg, />(Offline|OFFLINE)</, where + ": offline is said");
          if (st === "locked" && kind !== "status") assert.ok(svg.includes(LOCK), where + ": the lock");
          if (st === "hold" && kind !== "reading" && kind !== "status") assert.ok(svg.includes(HAND), where + ": the hand");
        }
        // with every choice off but one, and the accent - still drawn
        for (const only of INFO_KEYS) {
          wellFormed(key(kind, variant(id, "on"), { theme: t, accent: "yellow", ...Object.fromEntries(INFO_KEYS.map((k) => [k, k === only])) }).s.svg);
        }
      }
    }
  });

  it("the state is the biggest thing on the key, and little else is written", () => {
    for (const t of CLEAR) {
      for (const [kind, id] of ALL_KINDS) {
        const svg = key(kind, variant(id, "on"), { theme: t }).s.svg;
        const all = sizes(svg);
        const top = all.reduce((a, b) => (b.size > a.size ? b : a));
        assert.ok(top.size >= 28, `${t}/${kind}: the state big (${top.size})`);
        assert.ok(all.filter((x) => x !== top).every((x) => x.size <= top.size * 0.62), `${t}/${kind}: one big thing`);
        // the state, the name - and only a thermostat's or a moving blind's tag besides
        assert.ok(all.length <= (kind === "thermostat" || kind === "blinds" ? 3 : 2), `${t}/${kind}: ${texts(svg).join(" | ")}`);
      }
      const lamp = key("control", variant("Lampa", "on"), { theme: t }).s.svg;
      assert.ok(texts(lamp).some((x) => x.toLowerCase() === "on") && texts(lamp).includes("Lampa obývák"), t + ": the state and the name");
      assert.ok(!/42( |<tspan[^>]*>)W/.test(lamp) && !lamp.includes("Obývák<"), t + ": no power, no room - only the essentials");
    }
  });

  it("each piece switched off disappears; with no name the room takes its line", () => {
    for (const t of CLEAR) {
      const it = variant("Lampa", "on");
      assert.ok(!key("control", it, { theme: t, showName: false, showRoom: false }).s.svg.includes("Lampa"), t + ": name off");
      assert.ok(texts(key("control", it, { theme: t, showName: false }).s.svg).includes("Obývák"), t + ": the room instead");
      assert.ok(!texts(key("control", it, { theme: t, showState: false, showDetail: false }).s.svg).some((x) => x.toLowerCase() === "on"), t + ": state off");
      assert.ok(!key("control", it, { theme: t, showIcon: false }).s.svg.includes("<g transform"), t + ": icon off");
      const th = roomItem({});
      const thermo = key("thermostat", th, { theme: t }).s.svg;
      assert.ok(/35\.0/.test(thermo) && /Max/.test(thermo), t + ": the target and the mode");
      assert.ok(!/35\.0/.test(key("thermostat", th, { theme: t, showDetail: false }).s.svg), t + ": the target off");
      assert.ok(!/Max/.test(key("thermostat", th, { theme: t, showMode: false }).s.svg), t + ": the mode off");
      // (1.3) a reading with a true level (a percentage): a temperature has none, so a look without a sparkline draws nothing for it
      const r = key("reading", variant("read:0xe5:humidity", "on"), { theme: t }, [], () => [70, 74, 79, 77, 80, 81]).s.svg;
      const noGraph = key("reading", variant("read:0xe5:humidity", "on"), { theme: t, showGraph: false }, [], () => [70, 74, 79, 77, 80, 81]).s.svg;
      assert.notEqual(r, noGraph, t + ": the graph switched off is not drawn");
      const dim = key("dimmer", variant("zb:0xb2:light", "on"), { theme: t }).s.svg;
      assert.notEqual(dim, key("dimmer", variant("zb:0xb2:light", "on"), { theme: t, showGraph: false }).s.svg, t + ": the level is drawn, and goes with the graph");
      const low = parseItem({ ...sampleItems()[0]!, state: { ...sampleItems()[0]!.state, battery: 8 } });
      assert.ok(key("control", low, { theme: t }).s.svg.includes(ICONS.battery!), t + ": a low battery");
      assert.ok(!key("control", low, { theme: t, showBattery: false }).s.svg.includes(ICONS.battery!), t + ": battery off");
    }
  });

  it("on and off differ, and every accent is used", () => {
    for (const t of CLEAR) {
      for (const [kind, id] of ALL_KINDS) {
        if (kind === "reading" || kind === "status") continue;
        const p = key(kind, variant(id, "on"), { theme: t }).v.previewSet()!;
        assert.notEqual(p.on, p.off, t + "/" + kind);
      }
      for (const [name, a] of Object.entries(ACCENTS)) {
        assert.ok(key("control", variant("Lampa", "on"), { theme: t, accent: name }).s.svg.includes(a.colour), t + ": the accent " + name);
      }
    }
  });

  it("user text is escaped: a name like <b>&\"x\"", () => {
    for (const t of CLEAR) {
      for (const [kind, id] of ALL_KINDS) {
        const svg = key(kind, variant(id, "on"), { theme: t, label: '<b>&"x"' }).s.svg;
        wellFormed(svg);
        assert.ok(!svg.includes("<b>") && !svg.includes('&"x"'), t + "/" + kind);
        if (kind !== "status") assert.ok(svg.includes("&lt;b&gt;&amp;&quot;x&quot;"), t + "/" + kind + ": the label, escaped");
        const evil = key(kind, variant(id, "evil"), { theme: t }).s.svg;
        wellFormed(evil);
        assert.ok(!evil.includes("<script"), t + "/" + kind);
      }
    }
  });

  it("each has its own paper on a dial's strip", () => {
    for (const t of CLEAR) {
      const s = new MockSurface("Encoder", "D");
      const v = new ActionView("dimmer", stubHub([variant("zb:0xb2:light", "on")]), s, { item: "zb:0xb2:light", theme: t });
      v.draw(true);
      const bg = svgOf(String(s.feedbacks.at(-1)!.bg));
      assert.match(bg, /width="200" height="100"/, t + ": the strip's paper");
      v.dispose();
    }
  });
});


describe("the twenty more looks (1.3)", () => {
  it("every one of the twenty x every action x on / off / offline / locked / hold: valid SVG, our colours, the badges", () => {
    for (const t of MORE) {
      for (const [kind, id] of ALL_KINDS) {
        for (const st of ["on", "off", "offline", "locked", "hold"]) {
          const svg = key(kind, variant(id, st), { theme: t }).s.svg;
          const where = `${t}/${kind}/${st}`;
          wellFormed(svg);
          ownColours(svg, where);
          assert.match(svg, /^<svg[^>]*width="144" height="144"/, where);
          if (st === "offline" && kind !== "scene" && kind !== "status") assert.match(svg, />(Offline|OFFLINE)</, where + ": offline is said");
          if (st === "locked" && kind !== "status") assert.ok(svg.includes(LOCK), where + ": the lock");
          if (st === "hold" && kind !== "reading" && kind !== "status") assert.ok(svg.includes(HAND), where + ": the hand");
        }
        // with every choice off but one, and the accent - still drawn
        for (const only of INFO_KEYS) {
          wellFormed(key(kind, variant(id, "on"), { theme: t, accent: "yellow", ...Object.fromEntries(INFO_KEYS.map((k) => [k, k === only])) }).s.svg);
        }
      }
    }
  });

  it("the state is the biggest thing on the key, and little else is written", () => {
    for (const t of MORE) {
      for (const [kind, id] of ALL_KINDS) {
        const svg = key(kind, variant(id, "on"), { theme: t }).s.svg;
        const all = sizes(svg);
        const top = all.reduce((a, b) => (b.size > a.size ? b : a));
        assert.ok(top.size >= 28, `${t}/${kind}: the state big (${top.size})`);
        assert.ok(all.filter((x) => x !== top).every((x) => x.size <= top.size * 0.62), `${t}/${kind}: one big thing`);
        // the state, the name - and only a thermostat's or a moving blind's tag besides
        assert.ok(all.length <= (kind === "thermostat" || kind === "blinds" ? 3 : 2), `${t}/${kind}: ${texts(svg).join(" | ")}`);
      }
      const lamp = key("control", variant("Lampa", "on"), { theme: t }).s.svg;
      assert.ok(texts(lamp).some((x) => x.toLowerCase() === "on") && texts(lamp).includes("Lampa obývák"), t + ": the state and the name");
      assert.ok(!/42( |<tspan[^>]*>)W/.test(lamp) && !lamp.includes("Obývák<"), t + ": no power, no room - only the essentials");
    }
  });

  it("each piece switched off disappears; with no name the room takes its line", () => {
    for (const t of MORE) {
      const it = variant("Lampa", "on");
      assert.ok(!key("control", it, { theme: t, showName: false, showRoom: false }).s.svg.includes("Lampa"), t + ": name off");
      assert.ok(texts(key("control", it, { theme: t, showName: false }).s.svg).includes("Obývák"), t + ": the room instead");
      assert.ok(!texts(key("control", it, { theme: t, showState: false, showDetail: false }).s.svg).some((x) => x.toLowerCase() === "on"), t + ": state off");
      assert.ok(!key("control", it, { theme: t, showIcon: false }).s.svg.includes("<g transform"), t + ": icon off");
      const th = roomItem({});
      const thermo = key("thermostat", th, { theme: t }).s.svg;
      assert.ok(/35\.0/.test(thermo) && /Max/.test(thermo), t + ": the target and the mode");
      assert.ok(!/35\.0/.test(key("thermostat", th, { theme: t, showDetail: false }).s.svg), t + ": the target off");
      assert.ok(!/Max/.test(key("thermostat", th, { theme: t, showMode: false }).s.svg), t + ": the mode off");
      // (1.3) a reading with a true level (a percentage): a temperature has none, so a look without a sparkline draws nothing for it
      const r = key("reading", variant("read:0xe5:humidity", "on"), { theme: t }, [], () => [70, 74, 79, 77, 80, 81]).s.svg;
      const noGraph = key("reading", variant("read:0xe5:humidity", "on"), { theme: t, showGraph: false }, [], () => [70, 74, 79, 77, 80, 81]).s.svg;
      assert.notEqual(r, noGraph, t + ": the graph switched off is not drawn");
      const dim = key("dimmer", variant("zb:0xb2:light", "on"), { theme: t }).s.svg;
      assert.notEqual(dim, key("dimmer", variant("zb:0xb2:light", "on"), { theme: t, showGraph: false }).s.svg, t + ": the level is drawn, and goes with the graph");
      const low = parseItem({ ...sampleItems()[0]!, state: { ...sampleItems()[0]!.state, battery: 8 } });
      assert.ok(key("control", low, { theme: t }).s.svg.includes(ICONS.battery!), t + ": a low battery");
      assert.ok(!key("control", low, { theme: t, showBattery: false }).s.svg.includes(ICONS.battery!), t + ": battery off");
    }
  });

  it("on and off differ, and every accent is used", () => {
    for (const t of MORE) {
      for (const [kind, id] of ALL_KINDS) {
        if (kind === "reading" || kind === "status") continue;
        const p = key(kind, variant(id, "on"), { theme: t }).v.previewSet()!;
        assert.notEqual(p.on, p.off, t + "/" + kind);
      }
      for (const [name, a] of Object.entries(ACCENTS)) {
        assert.ok(key("control", variant("Lampa", "on"), { theme: t, accent: name }).s.svg.includes(a.colour), t + ": the accent " + name);
      }
    }
  });

  it("user text is escaped: a name like <b>&\"x\"", () => {
    for (const t of MORE) {
      for (const [kind, id] of ALL_KINDS) {
        const svg = key(kind, variant(id, "on"), { theme: t, label: '<b>&"x"' }).s.svg;
        wellFormed(svg);
        assert.ok(!svg.includes("<b>") && !svg.includes('&"x"'), t + "/" + kind);
        if (kind !== "status") assert.ok(svg.includes("&lt;b&gt;&amp;&quot;x&quot;"), t + "/" + kind + ": the label, escaped");
        const evil = key(kind, variant(id, "evil"), { theme: t }).s.svg;
        wellFormed(evil);
        assert.ok(!evil.includes("<script"), t + "/" + kind);
      }
    }
  });

  it("each has its own paper on a dial's strip", () => {
    for (const t of MORE) {
      const s = new MockSurface("Encoder", "D");
      const v = new ActionView("dimmer", stubHub([variant("zb:0xb2:light", "on")]), s, { item: "zb:0xb2:light", theme: t });
      v.draw(true);
      const bg = svgOf(String(s.feedbacks.at(-1)!.bg));
      assert.match(bg, /width="200" height="100"/, t + ": the strip's paper");
      v.dispose();
    }
  });

  it("an off key takes the off colour the user chose, and an on key keeps its accent", () => {
    const off = P.pink;
    for (const t of MORE) {
      for (const [kind, id] of [["control", "Lampa"], ["dimmer", "zb:0xb2:light"], ["thermostat", "zb:0xc3:trv"]] as const) {
        const onFace = key(kind, variant(id, "on"), { theme: t }).v.face();
        // the sample radiator heats whatever its state says: an idle one, by hand
        const offFace = kind === "thermostat" ? { ...onFace, active: false, icon: "thermostat" } : key(kind, variant(id, "off"), { theme: t }).v.face();
        assert.ok(!offFace.active && onFace.active, t + "/" + kind);
        const o = { info: ALL_INFO, fit: "fit" as const };
        const plain = renderLook(t, offFace, o);
        const tinted = renderLook(t, { ...offFace, offAccent: off }, o);
        assert.ok(!plain.includes(off), t + "/" + kind + ": not pink of itself");
        assert.ok(tinted.includes(off), t + "/" + kind + ": off, in the chosen colour");
        wellFormed(tinted);
        ownColours(tinted, t + "/" + kind);
        const on = renderLook(t, onFace, o);
        assert.equal(renderLook(t, { ...onFace, offAccent: off }, o), on, t + "/" + kind + ": on, the accent stays");
        assert.ok(on.includes(onFace.accent), t + "/" + kind + ": the on accent");
        // offline is not off: it stays red
        const gone = { ...offFace, online: false };
        assert.equal(renderLook(t, { ...gone, offAccent: off }, o), renderLook(t, gone, o), t + "/" + kind + ": offline keeps its red");
      }
    }
  });

  it("look different from each other and from the 22 before them", () => {
    for (const [kind, id] of [["control", "Lampa"], ["thermostat", "zb:0xc3:trv"], ["reading", "read:0xe5:temperature"]] as const) {
      for (const st of ["on", "off"]) {
        const seen = new Set(THEMES.map((t) => key(kind, variant(id, st), { theme: t.id }).s.svg));
        assert.equal(seen.size, THEMES.length, kind + "/" + st);
      }
    }
  });
});


describe("settings 1.1", () => {
  it("keeps only known looks, accents by name, a clean short label, booleans and the spans", () => {
    const s = normalizeAction({
      theme: "neon", accent: "teal", nameFit: "wrap", label: "  Lamp\u0000 ‮ in   hall ", showName: false, showGraph: "false", span: 21600, hold: true, showScale: 1,
    });
    assert.deepEqual(s, { theme: "neon", accent: "teal", nameFit: "wrap", label: "Lamp in hall", showName: false, span: 21600, hold: true });
    assert.deepEqual(normalizeAction({ theme: "classic" }), {}, "classic is the default, not stored");
    assert.deepEqual(normalizeAction({ theme: "matrix", accent: "#FF00000", nameFit: "tiny", span: 1234, hold: "yes" }), {});
    assert.deepEqual(normalizeAction({ accent: "url(#x)" }), {});
    assert.equal(normalizeAction({ label: "x".repeat(200) }).label, "x".repeat(LABEL_MOST));
    assert.equal(normalizeAction({ label: "\u0007‏ " }).label, undefined);
    assert.equal(cleanLabel("😀".repeat(50)).length, LABEL_MOST * 2, "40 characters, not 40 UTF-16 units");
    assert.equal(normalizeAction({ press: "set:comfort" }).press, "set:comfort");
    assert.equal(normalizeAction({ press: "set:explode" }).press, undefined);
    assert.equal(normalizeAction({ press: "details" }).press, "details");
  });

  it("a label is escaped wherever it is drawn", () => {
    for (const t of THEMES) {
      for (const [kind, id] of KINDS) {
        const svg = key(kind, variant(id, "on"), { theme: t.id, label: '<b onload="x">&amp;' }).s.svg;
        wellFormed(svg);
        assert.ok(!svg.includes("<b ") && !svg.includes('onload="x"'), t.id + "/" + kind);
      }
    }
  });
});

describe("hold to confirm on this key", () => {
  const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

  it("a short press does nothing and says so; a 1.5 s hold acts, with the time held", async () => {
    const sent: Sent[] = [];
    const { v, s } = key("control", variant("Lampa", "on"), { hold: true }, sent);
    v.keyDown();
    await sleep(200);
    v.keyUp();
    await sleep(50);
    assert.deepEqual(sent, [], "nothing sent on a short press");
    assert.match(s.svg, /Hold to confirm/);
    v.keyDown();
    await sleep(700);
    assert.match(s.svg, /Keep holding/, "the ring fills");
    await sleep(1000);
    v.keyUp();
    await sleep(50);
    const got = sent as Sent[];
    assert.equal(got.length, 1);
    assert.equal(got[0]!.action, "toggle");
    assert.ok((got[0]!.held_ms ?? 0) >= 1500);
  });

  it("without the switch a press acts at once; ZIGMon's hold cannot be switched off here", async () => {
    const sent: Sent[] = [];
    const a = key("control", variant("Lampa", "on"), {}, sent);
    a.v.keyDown();
    a.v.keyUp();
    await sleep(30);
    assert.equal(sent.length, 1);
    const b = key("control", variant("Lampa", "hold"), { hold: false }, sent);
    assert.ok(b.v.needsHold(variant("Lampa", "hold")));
    b.v.keyDown();
    await sleep(150);
    b.v.keyUp();
    await sleep(30);
    assert.equal(sent.length, 1, "a short press on an item ZIGMon holds does nothing");
  });

  it("a dial's push and touch hold too; a reading has no hold", async () => {
    const sent: Sent[] = [];
    const s = new MockSurface("Encoder", "D");
    const v = new ActionView("dimmer", stubHub([variant("zb:0xb2:light", "on")], sent), s, { item: "zb:0xb2:light", hold: true });
    cleanups.push(() => v.dispose());
    v.touch(false);
    v.dialDown();
    await sleep(100);
    v.dialUp();
    await sleep(30);
    assert.deepEqual(sent, []);
    assert.equal(new ActionView("reading", stubHub([variant("read:0xe5:temperature", "on")]), new MockSurface("Keypad", "D"), { item: "read:0xe5:temperature", hold: true })
      .needsHold(variant("read:0xe5:temperature", "on")), false);
  });
});

/** A heated room's key, as a ZIGMon newer than 5.59.0 describes it. */
function roomItem(attrs: Record<string, unknown>): Item {
  return parseItem({
    id: "heat:room:r2", name: "Heating in Loznice", room: "Loznice", kind: "thermostat", icon: "heat", cap: "climate", actions: ["set", "toggle", "on", "off"],
    allowed: true, hold: false,
    attrs: [
      { key: "mode", label: "Mode", type: "enum", values: ["plan", "comfort", "eco", "night", "max", "off", "manual"] },
      { key: "target", label: "Wanted temperature", type: "number", unit: "°C", min: 5, max: 30, step: 0.5, via: "heat:temp:r2" },
    ],
    state: {
      on: true, value: null, value_text: "max",
      attrs: { mode: "max", level: "max", calling: true, temperature: 24.6, target: 35, why: "max", by_hand: false, hold_until: null, thermometer: "Temp-Loznice", ...attrs },
    },
  });
}

describe("a heated room", () => {
  it("shows its target and its mode in the dashboard's words (1.0 drew → —)", () => {
    for (const t of THEMES) {
      const svg = key("thermostat", roomItem({}), { theme: t.id }).s.svg;
      assert.match(svg, /35\.0/, t.id + ": the target");
      assert.match(svg, /Max/, t.id + ": the mode");
      assert.ok(!svg.includes("→ —"), t.id);
    }
    const until = Math.floor(Date.now() / 1000) + 3600;
    const svg = key("thermostat", roomItem({ by_hand: true, hold_until: until, why: "by hand", target: 22.5 }), {}).s.svg;
    assert.ok(svg.includes("By hand until " + clockOf(until)), svg);
  });

  it("a press sets one mode, or goes round all of them, Plan and By hand included; the dial sets it by hand", async () => {
    const sent: Sent[] = [];
    key("thermostat", roomItem({}), { press: "set:comfort" }, sent).v.keyDown();
    const cyc = key("thermostat", roomItem({ mode: "off" }), { press: "mode" }, sent);
    cyc.v.keyDown();
    const dial = new ActionView("thermostat", stubHub([roomItem({ target: 22 })], sent), new MockSurface("Encoder", "D"), { item: "heat:room:r2" });
    cleanups.push(() => dial.dispose());
    dial.rotate(-2);
    // (1.2) going round is sent once the presses stop, so it comes last
    await until(() => sent.length >= 3, 3000, "three commands");
    assert.deepEqual(sent[0], { deck: "D", id: "heat:room:r2", action: "set", attr: "mode", value: "comfort" });
    assert.deepEqual(sent[2], { deck: "D", id: "heat:room:r2", action: "set", attr: "mode", value: "manual" }, "after Off comes By hand");
    assert.equal(sent[1]!.attr, "target");
    assert.equal(sent[1]!.delta, -1);
  });

  it("a press can show the details for a moment instead", async () => {
    const sent: Sent[] = [];
    const k = key("thermostat", roomItem({}), { press: "details" }, sent);
    k.v.keyDown();
    k.v.keyUp();
    for (const w of ["Max", "35.0 °C", "24.6 °C", "Temp-Loznice", "THERMOMETER"]) assert.ok(k.s.svg.includes(w), w);
    assert.deepEqual(sent, []);
    const d = new MockSurface("Encoder", "D");
    const dv = new ActionView("thermostat", stubHub([roomItem({})]), d, { item: "heat:room:r2", press: "details" });
    cleanups.push(() => dv.dispose());
    dv.dialDown();
    assert.equal((d.feedbacks.at(-1)!.value as { value: string }).value, "Max");
  });
});

describe("graphs from ZIGMon's history", () => {
  it("the state answer carries the series, cleaned", () => {
    const a = parseStateAnswer({
      ok: true, boot: 1, seq: 2, items: {},
      history: { "read:x:t": { span: 86400, points: [[1, 2], [3, "x"], [2, 5], [4, Infinity], [5, 6], [0, 9]] }, "bad id\n": { span: 1, points: [] }, n: { span: -1, points: [] } },
    });
    assert.deepEqual(a.history.get("read:x:t"), { span: 86400, points: [[1, 2], [2, 5], [5, 6]] }, "numbers only, oldest first");
    assert.equal(a.history.size, 1);
  });

  it("a reading draws ZIGMon's series at once, on the key and on the strip, and asks again for another span", async () => {
    const fake = new FakeZigmon();
    fake.autoApprove = true;
    await fake.start(20325);
    cleanups.push(() => fake.stop());
    const hub = new RealHub({
      store: new MemoryStore(), protector: new FakeProtector(), transport: (a) => new NodeTransport(a), decks: () => [{ id: "XL-1", type: 2, name: "XL", cols: 8, rows: 4 }],
      computer: () => "PC", minBackoffMs: 50, maxBackoffMs: 200,
    });
    cleanups.push(() => hub.stop());
    await hub.start();
    const s = new MockSurface("Keypad", "XL-1");
    const v = new ActionView("reading", hub, s, { item: "read:0xe5:temperature" });
    hub.watch(v);
    const d = new MockSurface("Encoder", "XL-1");
    const dv = new ActionView("thermostat", hub, d, { item: "zb:0xc3:trv", showGraph: true, theme: "glass" });
    hub.watch(dv);
    cleanups.push(() => { v.dispose(); dv.dispose(); });
    await hub.connect("http://localhost:" + fake.port);
    await until(() => (hub.series("read:0xe5:temperature", 86400)?.length ?? 0) >= 40, 5000, "the series");
    const ask = fake.historyAsks.find((a) => a.ids.includes("read:0xe5:temperature"))!;
    assert.equal(ask.span, 86400);
    assert.equal(ask.points, 48);
    await until(() => (s.svg.match(/ L /g)?.length ?? 0) >= 40, 3000, "a line of 48 points on the key");
    await until(() => {
      const art = d.feedbacks.at(-1)?.art;
      return typeof art === "string" && (svgOf(art).match(/ L /g)?.length ?? 0) >= 40;
    }, 3000, "the graph on the strip");
    // another span: asked again
    v.setSettings({ item: "read:0xe5:temperature", span: 3600 });
    await until(() => fake.historyAsks.some((a) => a.span === 3600), 3000, "asked for an hour");
    await until(() => (hub.series("read:0xe5:temperature", 3600)?.length ?? 0) >= 40, 3000, "the hour's series");
  });

  it("an older ZIGMon sends none: the key keeps its own few values", async () => {
    const fake = new FakeZigmon();
    fake.autoApprove = true;
    fake.withHistory = false;
    await fake.start(20326);
    cleanups.push(() => fake.stop());
    const hub = new RealHub({
      store: new MemoryStore(), protector: new FakeProtector(), transport: (a) => new NodeTransport(a), decks: () => [{ id: "XL-1", type: 2, name: "XL", cols: 8, rows: 4 }],
      computer: () => "PC", minBackoffMs: 50, maxBackoffMs: 200,
    });
    cleanups.push(() => hub.stop());
    await hub.start();
    const v = new ActionView("reading", hub, new MockSurface("Keypad", "XL-1"), { item: "read:0xe5:temperature" });
    hub.watch(v);
    cleanups.push(() => v.dispose());
    await hub.connect("http://localhost:" + fake.port);
    await until(() => hub.currentPhase === "online", 5000, "online");
    await until(() => fake.seen.some((x) => x.do === "state" && x.method === "POST"), 3000, "asked");
    assert.equal(hub.series("read:0xe5:temperature", 86400), null);
  });
});

describe("the touch strip in every look", () => {
  it("only the layout's keys, our colours, valid pictures - and Classic puts the colours back", () => {
    for (const t of THEMES) {
      for (const [kind, id] of KINDS) {
        for (const st of ["on", "off", "offline", "locked"]) {
          const s = new MockSurface("Encoder", "D");
          const v = new ActionView(kind, stubHub([variant(id, st)]), s, { item: id, theme: t.id, accent: "teal", showName: st !== "off" });
          v.draw(true);
          const fb = s.feedbacks.at(-1)!;
          const layout = LAYOUTS[kind === "scene" || kind === "status" ? "control" : kind]!;
          const keys = new Set(layout.items.map((x) => x.key));
          for (const [name, val] of Object.entries(fb)) {
            assert.ok(keys.has(name), t.id + "/" + kind + ": " + name);
            const o = typeof val === "object" && val !== null ? (val as { value?: unknown; color?: string }) : { value: val };
            if (o.color) assert.ok(ALLOWED_COLOURS.has(o.color.toUpperCase()), t.id + "/" + kind + ": colour " + o.color);
            if (typeof o.value === "string" && o.value.startsWith("data:image/svg+xml")) {
              const svg = svgOf(o.value);
              wellFormed(svg);
              ownColours(svg, t.id + "/" + kind + "/" + name);
            }
          }
          if (t.id !== "classic") {
            v.setSettings({ item: id });
            const back = s.feedbacks.at(-1)!;
            assert.equal(typeof back.bg, "string", t.id + "/" + kind + ": the paper taken away");
          }
          v.dispose();
        }
      }
    }
  });
});

/**
 * No text runs off the key: every <text> outside a transformed group, measured as svg.ts measures it
 * (its tspan unit included), lies within the 144 px key, give or take `tol`; and no baseline is
 * above the key's top or below its foot.
 */
function withinKey(svg: string, where: string, tol = 3): void {
  const flat = svg.replace(/<g [^>]*transform="[^"]*"[^>]*>(?:(?!<\/g>).)*?<text[\s\S]*?<\/g>/g, "");
  for (const m of flat.matchAll(/<text ([^>]*)>(.*?)<\/text>/gs)) {
    const a = m[1]!;
    const num = (k: string) => Number(new RegExp(`(?:^| )${k}="([\\d.-]+)"`).exec(a)?.[1] ?? NaN);
    const x = num("x"), y = num("y"), size = num("font-size"), weight = num("font-weight") || 600;
    if (!Number.isFinite(x) || !Number.isFinite(size)) continue;
    const anchor = /text-anchor="(\w+)"/.exec(a)?.[1] ?? "start";
    const body = m[2]!;
    const main = body.replace(/<tspan[\s\S]*$/, "").replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"').replace(/&#39;/g, "'");
    let w = textWidth(main, size, weight);
    for (const t of body.matchAll(/<tspan[^>]*font-size="([\d.]+)"[^>]*>(.*?)<\/tspan>/g)) w += textWidth(t[2]!, Number(t[1]), 600) + 4;
    const left = anchor === "middle" ? x - w / 2 : anchor === "end" ? x - w : x;
    assert.ok(left >= -tol && left + w <= 144 + tol, `${where}: "${main}" runs off the key (${Math.round(left)}..${Math.round(left + w)})`);
    assert.ok(y - size * 0.72 >= -tol && y + size * 0.2 <= 144 + tol, `${where}: "${main}" runs off the top or the foot (${Math.round(y)})`);
  }
}

/** The texts at least `min` px, joined without spaces. */
const bigText = (svg: string, min: number) => sizes(svg).filter((x) => x.size >= min).map((x) => x.words).join("").replace(/\s+/g, "");
/** The texts of a drawing with their sizes, tspans kept as text. */
const sized = (svg: string) => [...svg.matchAll(/<text\b[^>]*font-size="([\d.]+)"[^>]*>(.*?)<\/text>/gs)].map((m) => ({ size: Number(m[1]), words: m[2]!.replace(/<[^>]+>/g, "") }));

describe("the eighteen name-first looks (1.3)", () => {
  it("every one x every action x on / off / offline / locked / hold: valid SVG, our colours, the badges, nothing off the key", () => {
    for (const t of NAMEFIRST) {
      for (const [kind, id] of ALL_KINDS) {
        for (const st of ["on", "off", "offline", "locked", "hold"]) {
          const svg = key(kind, variant(id, st), { theme: t }).s.svg;
          const where = `${t}/${kind}/${st}`;
          wellFormed(svg);
          ownColours(svg, where);
          withinKey(svg, where);
          assert.match(svg, /^<svg[^>]*width="144" height="144"/, where);
          if (st === "offline" && kind !== "scene" && kind !== "status") assert.match(svg, />(Offline|OFFLINE)</, where + ": offline is said");
          if (st === "locked" && kind !== "status") assert.ok(svg.includes(LOCK), where + ": the lock");
          if (st === "hold" && kind !== "reading" && kind !== "status") assert.ok(svg.includes(HAND), where + ": the hand");
        }
        for (const only of INFO_KEYS) {
          const svg = key(kind, variant(id, "on"), { theme: t, accent: "yellow", ...Object.fromEntries(INFO_KEYS.map((k) => [k, k === only])) }).s.svg;
          wellFormed(svg);
          withinKey(svg, `${t}/${kind}/only ${only}`);
        }
      }
    }
  });

  it("the name is the big readable text, and the status is there with it", () => {
    const want: [ActionKind, string, RegExp[]][] = [
      ["control", "Lampa", [/^On$/, /^42 ?W$/]],
      ["dimmer", "zb:0xb2:light", [/^On$/, /^70 ?%$/]],
      ["thermostat", "zb:0xc3:trv", [/^20\.4°C$/]],
      ["reading", "read:0xe5:temperature", [/^7\.3°C$/]],
      ["blinds", "zb:0xd4:cover", [/^60 ?%$/]],
    ];
    for (const t of NAMEFIRST) {
      for (const [kind, id, states] of want) {
        for (const st of ["on", "off"]) {
          const item = variant(id, st);
          const svg = key(kind, item, { theme: t }).s.svg;
          const where = `${t}/${kind}/${st}`;
          // the whole name, in letters of 15 px or more
          assert.ok(bigText(svg, 15).includes(item.name.replace(/\s+/g, "")), `${where}: the name big: ${JSON.stringify(sized(svg))}`);
          const all = sized(svg);
          const name = all.filter((x) => item.name.includes(x.words.trim()) && x.words.trim().length > 2);
          assert.ok(name.length && name.every((x) => x.size >= 15), `${where}: the name >= 15 px`);
          if (st === "on") {
            for (const re of states) assert.ok(all.some((x) => re.test(x.words.trim())), `${where}: ${re} in ${all.map((x) => x.words).join(" | ")}`);
            assert.ok(all.some((x) => states[0]!.test(x.words.trim()) && x.size >= 15), `${where}: the status >= 15 px`);
          }
        }
      }
      // off says Off, as big
      const off = sized(key("control", variant("Lampa", "off"), { theme: t }).s.svg);
      assert.ok(off.some((x) => x.words === "Off" && x.size >= 15), t + ": Off");
      // a timer's countdown, a count
      const heat = sized(key("thermostat", roomItem({}), { theme: t }).s.svg).map((x) => x.words).join(" | ");
      assert.match(heat, /Heating in/, t);
    }
  });

  it("long names with diacritics: shown whole (two lines, smaller), never off the key, in every fit", () => {
    for (const t of NAMEFIRST) {
      for (const label of ["Světlo Ložnice strop", "Heating in Kuchyne", "Light-Loznice-Main", "Žluťoučký kůň úpěl ďábelské ódy"]) {
        for (const [kind, id] of ALL_KINDS) {
          for (const nameFit of [undefined, "fit", "wrap", "cut"]) {
            for (const st of ["on", "offline", "locked"]) {
              const svg = key(kind, variant(id, st), { theme: t, label, nameFit }).s.svg;
              const where = `${t}/${kind}/${st}/${label}/${nameFit}`;
              wellFormed(svg);
              withinKey(svg, where);
              if (nameFit !== "cut" && label.length <= 20 && kind !== "status") {
                assert.ok(bigText(svg, 15).includes(label.replace(/\s+/g, "")), `${where}: the whole name: ${JSON.stringify(sized(svg))}`);
              }
            }
          }
        }
      }
    }
  });

  it("each piece switched off disappears; with no name the room takes its place", () => {
    for (const t of NAMEFIRST) {
      const it = variant("Lampa", "on");
      assert.ok(!key("control", it, { theme: t, showName: false, showRoom: false }).s.svg.includes("Lampa"), t + ": name off");
      assert.ok(texts(key("control", it, { theme: t, showName: false }).s.svg).includes("Obývák"), t + ": the room instead");
      assert.ok(!texts(key("control", it, { theme: t, showState: false, showDetail: false }).s.svg).some((x) => x.toLowerCase() === "on"), t + ": state off");
      assert.ok(!key("control", it, { theme: t, showDetail: false }).s.svg.replace(/<tspan[^>]*>/g, " ").includes("42 W"), t + ": detail off");
      assert.ok(!key("control", it, { theme: t, showIcon: false }).s.svg.includes("<g transform"), t + ": icon off");
      const th = roomItem({});
      const thermo = key("thermostat", th, { theme: t }).s.svg;
      assert.ok(/35\.0/.test(thermo) && /Max/.test(thermo), t + ": the target and the mode");
      assert.ok(!/35\.0/.test(key("thermostat", th, { theme: t, showDetail: false }).s.svg), t + ": the target off");
      assert.ok(!/Max/.test(key("thermostat", th, { theme: t, showMode: false }).s.svg), t + ": the mode off");
      const dim = key("dimmer", variant("zb:0xb2:light", "on"), { theme: t }).s.svg;
      assert.notEqual(dim, key("dimmer", variant("zb:0xb2:light", "on"), { theme: t, showGraph: false }).s.svg, t + ": the level is drawn, and goes with the graph");
      const low = parseItem({ ...sampleItems()[0]!, state: { ...sampleItems()[0]!.state, battery: 8 } });
      assert.ok(key("control", low, { theme: t }).s.svg.includes(ICONS.battery!), t + ": a low battery");
      assert.ok(!key("control", low, { theme: t, showBattery: false }).s.svg.includes(ICONS.battery!), t + ": battery off");
    }
  });

  it("on and off differ, every accent is used, and an off key takes the off colour the user chose", () => {
    const off = P.pink;
    for (const t of NAMEFIRST) {
      for (const [kind, id] of ALL_KINDS) {
        if (kind === "reading" || kind === "status") continue;
        const p = key(kind, variant(id, "on"), { theme: t }).v.previewSet()!;
        assert.notEqual(p.on, p.off, t + "/" + kind);
      }
      for (const [name, a] of Object.entries(ACCENTS)) {
        assert.ok(key("control", variant("Lampa", "on"), { theme: t, accent: name }).s.svg.includes(a.colour), t + ": the accent " + name);
      }
      for (const [kind, id] of [["control", "Lampa"], ["dimmer", "zb:0xb2:light"], ["thermostat", "zb:0xc3:trv"]] as const) {
        const onFace = key(kind, variant(id, "on"), { theme: t }).v.face();
        const offFace = kind === "thermostat" ? { ...onFace, active: false, icon: "thermostat" } : key(kind, variant(id, "off"), { theme: t }).v.face();
        const o = { info: ALL_INFO, fit: "fit" as const };
        assert.ok(!renderLook(t, offFace, o).includes(off), t + "/" + kind + ": not pink of itself");
        const tinted = renderLook(t, { ...offFace, offAccent: off }, o);
        assert.ok(tinted.includes(off), t + "/" + kind + ": off, in the chosen colour");
        ownColours(tinted, t + "/" + kind);
        assert.equal(renderLook(t, { ...onFace, offAccent: off }, o), renderLook(t, onFace, o), t + "/" + kind + ": on, the accent stays");
        const gone = { ...offFace, online: false };
        assert.equal(renderLook(t, { ...gone, offAccent: off }, o), renderLook(t, gone, o), t + "/" + kind + ": offline keeps its red");
      }
    }
  });

  it("user text is escaped, and each has its own paper on a dial's strip", () => {
    for (const t of NAMEFIRST) {
      for (const [kind, id] of ALL_KINDS) {
        const svg = key(kind, variant(id, "on"), { theme: t, label: '<b>&"x"' }).s.svg;
        wellFormed(svg);
        assert.ok(!svg.includes("<b>") && !svg.includes('&"x"'), t + "/" + kind);
        if (kind !== "status") assert.ok(svg.includes("&lt;b&gt;&amp;&quot;x&quot;"), t + "/" + kind + ": the label, escaped");
        const evil = key(kind, variant(id, "evil"), { theme: t }).s.svg;
        wellFormed(evil);
        assert.ok(!evil.includes("<script"), t + "/" + kind);
      }
      const s = new MockSurface("Encoder", "D");
      const v = new ActionView("dimmer", stubHub([variant("zb:0xb2:light", "on")]), s, { item: "zb:0xb2:light", theme: t });
      v.draw(true);
      const bg = svgOf(String(s.feedbacks.at(-1)!.bg));
      assert.match(bg, /width="200" height="100"/, t + ": the strip's paper");
      wellFormed(bg);
      ownColours(bg, t + ": strip");
      v.dispose();
    }
  });
});


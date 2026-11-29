/**
 * 1.3.2: the Samsung TV actions - TV Power, TV Key, TV App and TV Remote. The TV block and the
 * new capability and actions parsed strictly; the settings cleaned; which items fit; what every
 * press, hold, turn, push and touch sends (the hold-repeat of the volume and the arrows, the hold
 * to confirm); an older ZIGMon; the keys' list; and every look, colour and size drawn safely.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Command } from "../src/core/client.js";
import { HOLD_MS } from "../src/core/hold.js";
import type { CommandResult, Hub } from "../src/core/hub.js";
import { needs } from "../src/core/kinds.js";
import { ALLOWED_COLOURS } from "../src/core/palette.js";
import { catalogMessage } from "../src/core/piapi.js";
import { CAPS, parseCaps, parseCatalog, parseItem, type Item } from "../src/core/protocol.js";
import { ACTION_KINDS, normalizeAction } from "../src/core/settings.js";
import { THEMES } from "../src/core/themes.js";
import { isTvKind, PAD_PLACES, parseTv, searchKeys, TV_KEYS, TV_KINDS, tvKeyOf } from "../src/core/tv.js";
import { ActionView, fits, TV_REPEAT_DELAY_MS, TV_REPEAT_MS, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "./fake-zigmon.js";
import { wellFormed } from "./xml.js";

const EVIL = '<script>alert(1)</script> & "q" \'s\' ‮]]>';
const cleanups: (() => unknown)[] = [];
after(() => {
  for (const c of cleanups.reverse()) c();
});
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

function tvRaw(over: Record<string, unknown> = {}, state: Record<string, unknown> = {}): Record<string, unknown> {
  return {
    id: "tv:a4307a5e91c2", name: "Living room TV", room: "Living room", kind: "tv", icon: "tv", cap: "tv",
    actions: ["toggle", "on", "off", "power", "key", "app", "volume", "channel"], attrs: [], allowed: true, hold: false,
    state: {
      on: true, value: null, value_text: "Netflix", online: true, battery: null, at: 1,
      attrs: { power: "on", app: "Netflix", app_id: "3201907018807", paired: true, cert_bad: false, can_wake: true, model: "QE55Q80T" }, ...state,
    },
    tv: { apps: [{ id: "3201907018807", name: "Netflix", fav: true }, { id: "111299001912", name: "YouTube", fav: false }] },
    ...over,
  };
}
const lamp = parseItem({ id: "Lampa", name: "Lampa", kind: "socket", icon: "plug", cap: "switch", actions: ["toggle", "on", "off"], attrs: [], allowed: true, hold: false, state: { on: true, online: true } });

interface Sent extends Omit<Command, "deck"> { deck?: string }

function stubHub(items: Item[], o: { features?: string[]; sent?: Sent[]; answer?: (c: Sent) => CommandResult } = {}): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  const features = o.features ?? ["extended", "timer", "summaries-5.59.4", "calc", "tv"];
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [], series: () => null,
    supports: (f: string) => features.includes(f), deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    allItems: () => [...map.values()], allRooms: () => [],
    command: async (c: Sent) => {
      o.sent?.push(c);
      return o.answer ? o.answer(c) : { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
}

function view(kind: ActionKind, items: Item[], settings: Record<string, unknown>, o: Parameters<typeof stubHub>[1] = {}, ctl: "Keypad" | "Encoder" = "Keypad") {
  const s = new MockSurface(ctl, "D");
  const v = new ActionView(kind, stubHub(items, o), s, settings);
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}
const svgOf = (uri: string) => Buffer.from(uri.split(",")[1] ?? "", "base64").toString("utf8");

describe("the protocol: the TV, strictly", () => {
  it("knows the capability tv, the kind tv and its actions", () => {
    assert.ok((CAPS as readonly string[]).includes("tv"));
    assert.deepEqual(parseCaps({ tv: { on: true, all: false, targets: ["tv:a4307a5e91c2", 5], hold: true } }).tv, { on: true, all: false, targets: ["tv:a4307a5e91c2"], hold: true });
    const it = parseItem(tvRaw());
    assert.equal(it.kind, "tv");
    assert.equal(it.cap, "tv");
    assert.deepEqual(it.actions, ["toggle", "on", "off", "power", "key", "app", "volume", "channel"]);
    assert.deepEqual(it.tv, { apps: [{ id: "3201907018807", name: "Netflix", fav: true }, { id: "111299001912", name: "YouTube", fav: false }] });
  });
  it("drops what is not an app, cleans the names, and keeps no TV block off a TV", () => {
    const t = parseTv({ apps: [{ id: "../etc", name: "x" }, { id: "ok.app", name: EVIL, fav: "yes" }, { id: "ok.app", name: "again" }, "nope", { id: "a".repeat(65) }, null] });
    assert.equal(t!.apps.length, 1);
    assert.equal(t!.apps[0]!.fav, false);
    assert.ok(!/[‮]/.test(t!.apps[0]!.name) && t!.apps[0]!.name.length <= 40);
    assert.deepEqual(parseTv({ apps: Array.from({ length: 300 }, (_, i) => ({ id: "app" + i, name: "A" + i })) })!.apps.length, 200);
    assert.equal(parseTv("x"), undefined);
    assert.equal(parseItem(tvRaw({ kind: "socket" })).tv, undefined);
    assert.deepEqual(parseItem(tvRaw({ tv: 7 })).tv, { apps: [] });
    // one broken item does not hide the rest
    const cat = parseCatalog({ ok: true, boot: "b", seq: 1, rooms: [], items: [tvRaw(), { id: 5 }, tvRaw({ id: "tv:000000000001", tv: { apps: [{ id: EVIL }] } })] });
    assert.equal(cat.items.length, 2);
    assert.deepEqual(cat.items[1]!.tv, { apps: [] });
  });
});

describe("the settings of the TV actions", () => {
  it("keep only what each one may be", () => {
    const s = normalizeAction({ tvKey: "KEY_VOLUP", tvApp: "3201907018807", tvAppName: "Net‮flix", tvPad: "left", tvPush: "ok", tvPower: "off", tvRepeat: false });
    assert.deepEqual([s.tvKey, s.tvApp, s.tvPad, s.tvPush, s.tvPower, s.tvRepeat], ["KEY_VOLUP", "3201907018807", "left", "ok", "off", false]);
    assert.ok(!String(s.tvAppName).includes("‮"));
    const bad = normalizeAction({ tvKey: "VOLUP", tvApp: "a/b", tvAppName: "x", tvPad: "middle", tvPush: "boom", tvPower: "maybe", tvRepeat: "yes" });
    for (const k of ["tvKey", "tvApp", "tvAppName", "tvPad", "tvPush", "tvPower", "tvRepeat"]) assert.equal(bad[k], undefined, k);
    for (const k of TV_KINDS) assert.ok((ACTION_KINDS as readonly string[]).includes(k));
  });
  it("the keys' list: named, searchable, the ones that repeat", () => {
    assert.ok(TV_KEYS.length >= 50 && TV_KEYS.every((k) => /^KEY_[A-Z0-9_]+$/.test(k.code) && k.name && k.short));
    assert.equal(new Set(TV_KEYS.map((k) => k.code)).size, TV_KEYS.length);
    assert.deepEqual(searchKeys("volume").map((k) => k.code), ["KEY_VOLUP", "KEY_VOLDOWN"]);
    assert.ok(searchKeys("hdmi").length === 5 && searchKeys("").length === TV_KEYS.length && searchKeys("zzz").length === 0);
    assert.ok(tvKeyOf("KEY_VOLUP").repeat && tvKeyOf("KEY_LEFT").repeat && !tvKeyOf("KEY_HOME").repeat && !tvKeyOf("KEY_POWER").repeat);
    assert.equal(tvKeyOf("KEY_SOMETHING_NEW").name, "Something new");
    assert.deepEqual(needs("tvkey"), ["extended", "tv"]);
  });
});

describe("which items fit", () => {
  it("the TV actions take a TV, and nothing else", () => {
    const tv = parseItem(tvRaw());
    for (const k of TV_KINDS) {
      assert.ok(fits(k, tv), k);
      assert.ok(!fits(k, lamp), k);
    }
    // a Control key of 1.3.1 still switches it (toggle)
    assert.ok(fits("control", tv));
    const msg = catalogMessage(stubHub([tv, lamp]), "tvapp");
    const items = msg.items as { id: string; tv?: unknown }[];
    assert.deepEqual(items.map((i) => i.id), ["tv:a4307a5e91c2"]);
    assert.deepEqual(items[0]!.tv, { apps: tv.tv!.apps });
  });
});

describe("what a press, a hold, a turn, a push and a touch send", () => {
  const tv = () => [parseItem(tvRaw()), lamp];
  it("TV Power: the power, as chosen", async () => {
    for (const [press, want] of [[undefined, "toggle"], ["on", "on"], ["off", "off"]] as const) {
      const sent: Sent[] = [];
      const { v } = view("tvpower", tv(), { item: "tv:a4307a5e91c2", ...(press ? { tvPower: press } : {}) }, { sent });
      v.keyDown();
      v.keyUp();
      await wait(5);
      assert.deepEqual(sent.map((c) => [c.id, c.action, c.value]), [["tv:a4307a5e91c2", "power", want]]);
    }
  });
  it("TV Key: the key; the volume repeats while held, Home does not, and the switch turns it off", async () => {
    let sent: Sent[] = [];
    let { v } = view("tvkey", tv(), { item: "tv:a4307a5e91c2", tvKey: "KEY_VOLUP" }, { sent });
    v.keyDown();
    await wait(TV_REPEAT_DELAY_MS + TV_REPEAT_MS * 2 + 80);
    v.keyUp();
    const n = sent.length;
    assert.ok(n >= 3, "repeated " + n);
    assert.ok(sent.every((c) => c.action === "key" && c.value === "KEY_VOLUP"));
    await wait(TV_REPEAT_MS * 2);
    assert.equal(sent.length, n, "it stops when let go");
    sent = [];
    ({ v } = view("tvkey", tv(), { item: "tv:a4307a5e91c2", tvKey: "KEY_HOME" }, { sent }));
    v.keyDown();
    await wait(TV_REPEAT_DELAY_MS + TV_REPEAT_MS * 2);
    v.keyUp();
    assert.deepEqual(sent.map((c) => c.value), ["KEY_HOME"]);
    sent = [];
    ({ v } = view("tvkey", tv(), { item: "tv:a4307a5e91c2", tvKey: "KEY_LEFT", tvRepeat: false }, { sent }));
    v.keyDown();
    await wait(TV_REPEAT_DELAY_MS + TV_REPEAT_MS * 2);
    v.keyUp();
    assert.equal(sent.length, 1);
  });
  it("a refusal stops the repeat", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("tvkey", tv(), { item: "tv:a4307a5e91c2", tvKey: "KEY_VOLDOWN" }, { sent, answer: () => ({ ok: false, why: "invalid", message: "the TV is off" }) });
    v.keyDown();
    await wait(TV_REPEAT_DELAY_MS + TV_REPEAT_MS * 3);
    v.keyUp();
    assert.ok(sent.length <= 2, "sent " + sent.length);
    assert.ok(s.alerts >= 1);
  });
  it("held to confirm: nothing until the hold, then one press with held_ms, and no repeat", async () => {
    const sent: Sent[] = [];
    const held = parseItem(tvRaw({ hold: true }));
    const { v } = view("tvkey", [held], { item: "tv:a4307a5e91c2", tvKey: "KEY_VOLUP" }, { sent });
    v.keyDown();
    await wait(400);
    assert.equal(sent.length, 0);
    await wait(HOLD_MS);
    v.keyUp();
    await wait(TV_REPEAT_MS * 3);
    assert.equal(sent.length, 1);
    assert.ok((sent[0]!.held_ms ?? 0) >= HOLD_MS);
  });
  it("TV App: the app", async () => {
    const sent: Sent[] = [];
    const { v } = view("tvapp", tv(), { item: "tv:a4307a5e91c2", tvApp: "111299001912", tvAppName: "YouTube" }, { sent });
    v.keyDown();
    v.keyUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["app", "111299001912"]]);
  });
  it("TV Remote on keys: each place of the pad its key, Power the power", async () => {
    for (const place of PAD_PLACES) {
      const sent: Sent[] = [];
      const { v } = view("tvremote", tv(), { item: "tv:a4307a5e91c2", tvPad: place, tvRepeat: false }, { sent });
      v.keyDown();
      v.keyUp();
      await wait(5);
      if (place === "power") assert.deepEqual([sent[0]!.action, sent[0]!.value], ["power", "toggle"]);
      else assert.equal(sent[0]!.action, "key", place);
    }
  });
  it("TV Remote on a dial: turn for the volume, push to mute or OK, touch for power", async () => {
    let sent: Sent[] = [];
    let { v } = view("tvremote", tv(), { item: "tv:a4307a5e91c2" }, { sent }, "Encoder");
    v.rotate(3);
    await wait(30);
    v.rotate(-1);
    await wait(30);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["volume", "up"], ["volume", "up"], ["volume", "up"], ["volume", "down"]]);
    sent.length = 0;
    v.dialDown();
    v.dialUp();
    v.touch(false);
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["key", "KEY_MUTE"], ["power", "toggle"]]);
    sent = [];
    ({ v } = view("tvremote", tv(), { item: "tv:a4307a5e91c2", tvPush: "ok" }, { sent }, "Encoder"));
    v.dialDown();
    v.dialUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => c.value), ["KEY_ENTER"]);
    // not allowed: nothing sent, said why
    sent = [];
    const locked = parseItem(tvRaw({ allowed: false }));
    const r = view("tvremote", [locked], { item: "tv:a4307a5e91c2" }, { sent }, "Encoder");
    r.v.rotate(2);
    r.v.touch(false);
    await wait(10);
    assert.equal(sent.length, 0);
  });
  it("the triggers a dial says", () => {
    const { s } = view("tvremote", tv(), { item: "tv:a4307a5e91c2" }, {}, "Encoder");
    assert.deepEqual(s.triggers[0], { push: "Mute", rotate: "Volume", touch: "Power" });
  });
});

describe("what the keys say", () => {
  it("an older ZIGMon: Needs ZIGMon with TVs; nothing picked: Pick a key / an app", () => {
    const { s } = view("tvkey", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2", tvKey: "KEY_HOME" }, { features: ["extended", "timer"] });
    assert.match(s.svg, /Needs ZIGMon/);
    assert.match(s.svg, /with TVs/);                     // (1.3.3: a Samsung, an Apple TV or an LG)
    assert.match(view("tvkey", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2" }).s.svg, /Pick a key/);
    assert.match(view("tvapp", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2" }).s.svg, /Pick an app/);
  });
  it("the power, the key, the app, the app in front", () => {
    assert.match(view("tvpower", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2" }).s.svg, />On</);
    const off = parseItem(tvRaw({}, { on: false, value_text: "Standby", attrs: { power: "standby", app: "", paired: true, can_wake: true } }));
    assert.match(view("tvpower", [off], { item: "tv:a4307a5e91c2" }).s.svg, />Standby</);
    assert.match(view("tvkey", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2", tvKey: "KEY_VOLUP" }).s.svg, /Vol \+/);
    const app = view("tvapp", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2", tvApp: "3201907018807" });
    assert.match(app.s.svg, /Netflix/);
    assert.match(app.s.svg, /on screen/);
    const certBad = parseItem(tvRaw({}, { attrs: { power: "on", cert_bad: true, paired: true } }));
    assert.match(view("tvpower", [certBad], { item: "tv:a4307a5e91c2" }).s.svg, /Offline/);
    const facts = view("tvremote", [parseItem(tvRaw())], { item: "tv:a4307a5e91c2" }, {}, "Encoder").v.facts()!;
    assert.ok(facts.some(([k, v]) => k === "Dial" && /volume/.test(v)));
  });
  it("every look, lit and unlit, an evil name: well-formed, escaped, our colours only; and the strip", () => {
    const variants: [string, Item][] = [
      ["on", parseItem(tvRaw())],
      ["off", parseItem(tvRaw({}, { on: false, attrs: { power: "off", paired: true, can_wake: false } }))],
      ["offline", parseItem(tvRaw({}, { online: false }))],
      ["evil", parseItem(tvRaw({ name: EVIL, room: EVIL }, { value_text: EVIL, attrs: { power: "on", app: EVIL, app_id: "x" } }))],
      ["locked", parseItem(tvRaw({ allowed: false, hold: true }))],
    ];
    const settingsOf: [ActionKind, Record<string, unknown>][] = [
      ["tvpower", {}], ["tvkey", { tvKey: "KEY_VOLUP" }], ["tvkey", { tvKey: "KEY_RED" }], ["tvkey", { tvKey: "KEY_5", label: EVIL }],
      ["tvapp", { tvApp: "3201907018807", tvAppName: EVIL }], ["tvremote", { tvPad: "up" }], ["tvremote", { tvPad: "ok" }], ["tvremote", { tvPad: "volup" }],
    ];
    let n = 0;
    for (const [kind, set] of settingsOf) {
      for (const [, it] of variants) {
        for (const t of THEMES) {
          for (const sz of [{}, { textValue: 150, sizeIcon: 140, sizeBadges: 130 }]) {
            const { s } = view(kind, [it], { item: it.id, theme: t.id, accent: "#12AB34", accentOff: "pink", ...set, ...sz });
            const svg = s.svg;
            wellFormed(svg);
            assert.ok(!svg.includes("<script>") && !svg.includes("‮"), kind + "/" + t.id);
            for (const m of svg.matchAll(/(?:fill|stroke|stop-color)="([^"]*)"/g)) {
              const c = m[1]!;
              if (c === "none" || /^url\(#/.test(c)) continue;
              assert.ok(ALLOWED_COLOURS.has(c.toUpperCase()) || c.toUpperCase() === "#12AB34", kind + "/" + t.id + ": " + c);
            }
            n++;
          }
        }
      }
      for (const [, it] of variants) {
        const { s } = view(kind, [it], { item: it.id, ...set }, {}, "Encoder");
        const fb = s.feedbacks[s.feedbacks.length - 1]!;
        for (const v of Object.values(fb)) if (typeof v === "string" && v.startsWith("data:image/svg+xml")) wellFormed(svgOf(v));
        assert.ok(typeof fb.value === "object" && fb.value !== null, "the strip has its value");
      }
    }
    assert.ok(n > 3000, "drew " + n);
    assert.ok(TV_KINDS.every(isTvKind));
  });
});

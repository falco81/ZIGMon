/**
 * 1.3.3: the TV actions for an Apple TV and an LG beside a Samsung. The TV block's brand and keys
 * parsed strictly; the keys' list, the pad's places and the dial's pushes are the TV's own (an
 * Apple TV: Select for OK, Menu for Back, no mute, no numbers, Play / Pause); what a press, a turn
 * and a push send; what the keys say (Asleep); an older ZIGMon (no brand, no keys) still a Samsung;
 * and every look, colour and size drawn safely for an Apple TV and an LG.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Command } from "../src/core/client.js";
import type { CommandResult, Hub } from "../src/core/hub.js";
import { ALLOWED_COLOURS } from "../src/core/palette.js";
import { catalogMessage } from "../src/core/piapi.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { normalizeAction } from "../src/core/settings.js";
import { THEMES } from "../src/core/themes.js";
import { dialPushesFor, dialPushKey, keysFor, padPlacesFor, parseTv, powerWord, searchKeys, TV_KEYS, tvKeyFor } from "../src/core/tv.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "./fake-zigmon.js";
import { wellFormed } from "./xml.js";

const EVIL = '<script>alert(1)</script> & "q" ‮]]>';
const cleanups: (() => unknown)[] = [];
after(() => {
  for (const c of cleanups.reverse()) c();
});
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));

// what ZIGMon 5.61 says of an Apple TV's keys (zigmon.py ATV_KEYS), and of an LG's (LG_KEYS)
const ATV_KEYS = ["KEY_POWER", "KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_ENTER", "KEY_MENU", "KEY_RETURN", "KEY_HOME", "KEY_APP_SWITCHER",
  "KEY_TV", "KEY_SCREENSAVER", "KEY_GUIDE", "KEY_CHUP", "KEY_CHDOWN", "KEY_PAGEUP", "KEY_PAGEDOWN", "KEY_PLAYPAUSE", "KEY_PLAY", "KEY_PAUSE",
  "KEY_SKIP_BACK", "KEY_SKIP_FWD", "KEY_REWIND", "KEY_FF", "KEY_PREV", "KEY_NEXT", "KEY_VOLUP", "KEY_VOLDOWN"];
const LG_KEYS = ["KEY_POWER", "KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_ENTER", "KEY_RETURN", "KEY_EXIT", "KEY_HOME", "KEY_MENU", "KEY_SOURCE",
  "KEY_INFO", "KEY_RECENT", "KEY_VOLUP", "KEY_VOLDOWN", "KEY_MUTE", "KEY_CHUP", "KEY_CHDOWN", "KEY_CH_LIST", "KEY_GUIDE", "KEY_TV", "KEY_PLAY", "KEY_PAUSE",
  "KEY_PLAYPAUSE", "KEY_STOP", "KEY_REWIND", "KEY_FF", "KEY_REC", "KEY_SUB_TITLE", "KEY_AD", "KEY_RED", "KEY_GREEN", "KEY_YELLOW", "KEY_CYAN",
  "KEY_PICTURE_SIZE", ...[0, 1, 2, 3, 4, 5, 6, 7, 8, 9].map((i) => "KEY_" + i)];

function atvRaw(over: Record<string, unknown> = {}, state: Record<string, unknown> = {}): Record<string, unknown> {
  return {
    id: "tv:f0b3ec123456", name: "Living Room", room: "Living room", kind: "tv", icon: "tv", cap: "tv",
    actions: ["toggle", "on", "off", "power", "key", "app", "volume", "channel"], attrs: [], allowed: true, hold: false,
    state: {
      on: true, value: null, value_text: "Netflix", online: true, battery: null, at: 1,
      attrs: { power: "on", app: "Netflix", app_id: "com.netflix.Netflix", paired: true, cert_bad: false, can_wake: true, model: "Apple TV 4K (3rd gen)", brand: "apple" },
      ...state,
    },
    tv: { apps: [{ id: "com.netflix.Netflix", name: "Netflix", fav: true }, { id: "com.apple.TVMusic", name: "Music", fav: false }], brand: "apple", keys: ATV_KEYS },
    ...over,
  };
}
const lgRaw = () => ({ ...atvRaw({ id: "tv:11d3cd1a3172", name: "Bedroom LG", tv: { apps: [{ id: "netflix", name: "Netflix", fav: true }], brand: "lg", keys: LG_KEYS } }) });

interface Sent extends Omit<Command, "deck"> { deck?: string }

function stubHub(items: Item[], o: { sent?: Sent[]; answer?: (c: Sent) => CommandResult } = {}): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  const features = ["extended", "timer", "summaries-5.59.4", "calc", "tv"];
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

describe("the TV block: its brand and its keys, strictly", () => {
  it("an Apple TV's brand and keys kept; a brand nobody knows and a key that is not one left out", () => {
    const it = parseItem(atvRaw());
    assert.equal(it.tv!.brand, "apple");
    assert.deepEqual(it.tv!.keys, ATV_KEYS);
    const t = parseTv({ apps: [], brand: "sony", keys: ["KEY_UP", "up", 5, "KEY_UP", EVIL, "KEY_" + "A".repeat(40), "KEY_NEXT"] })!;
    assert.equal(t.brand, undefined);
    assert.deepEqual(t.keys, ["KEY_UP", "KEY_NEXT"]);
    assert.equal(parseTv({ apps: [], keys: Array.from({ length: 400 }, (_, i) => "KEY_X" + i) })!.keys!.length, 200);
    // an older ZIGMon: no brand, no keys - a Samsung, as before
    const old = parseTv({ apps: [] })!;
    assert.deepEqual(Object.keys(old), ["apps"]);
  });
  it("the inspector is given the brand and the keys with the apps", () => {
    const it = parseItem(atvRaw());
    const msg = catalogMessage(stubHub([it]), "tvkey");
    const got = (msg.items as { tv?: { brand?: string; keys?: string[] } }[])[0]!.tv!;
    assert.equal(got.brand, "apple");
    assert.deepEqual(got.keys, ATV_KEYS);
  });
});

describe("the keys a TV has", () => {
  const atv = parseTv(atvRaw().tv)!;
  const lg = parseTv(lgRaw().tv)!;
  it("an Apple TV: its keys only, in the list's order, as it calls them", () => {
    const keys = keysFor(atv);
    const codes = keys.map((k) => k.code);
    assert.ok(!codes.includes("KEY_MUTE") && !codes.includes("KEY_5") && !codes.includes("KEY_RED") && !codes.includes("KEY_SOURCE"));
    assert.ok(codes.includes("KEY_PLAYPAUSE") && codes.includes("KEY_APP_SWITCHER") && codes.includes("KEY_SKIP_FWD"));
    assert.equal(keys.find((k) => k.code === "KEY_ENTER")!.name, "Select");
    assert.equal(keys.find((k) => k.code === "KEY_MENU")!.name, "Menu (Back)");
    assert.equal(tvKeyFor("KEY_HOME", atv).name, "Home (TV)");
    assert.deepEqual(codes, TV_KEYS.map((k) => k.code).filter((c) => ATV_KEYS.includes(c)), "the list's order");
    assert.deepEqual(searchKeys("select", atv).map((k) => k.code), ["KEY_ENTER"]);
    assert.deepEqual(searchKeys("mute", atv), []);
    assert.ok(searchKeys("skip", atv).length === 2);
  });
  it("an LG: numbers, colours, Inputs for Source; a Samsung of an older ZIGMon: the Samsung list of 1.3.2", () => {
    const codes = keysFor(lg).map((k) => k.code);
    assert.ok(codes.includes("KEY_5") && codes.includes("KEY_RED") && codes.includes("KEY_MUTE") && !codes.includes("KEY_APP_SWITCHER"));
    assert.equal(tvKeyFor("KEY_SOURCE", lg).name, "Inputs");
    const old = keysFor({ apps: [] }).map((k) => k.code);
    assert.ok(old.includes("KEY_HDMI1") && old.includes("KEY_0") && !old.includes("KEY_PLAYPAUSE") && !old.includes("KEY_APP_SWITCHER"));
    assert.equal(old.length, 50);
  });
  it("the pad's places and the dial's pushes: those whose key it has", () => {
    assert.deepEqual(padPlacesFor(atv), ["up", "left", "ok", "right", "down", "back", "home", "volup", "voldown", "chup", "chdown", "power"]);
    assert.ok(padPlacesFor(lg).includes("mute") && padPlacesFor(lg).includes("source"));
    assert.deepEqual(dialPushesFor(atv), ["ok", "home", "play", "playpause"]);
    assert.deepEqual(dialPushesFor({ apps: [] }), ["mute", "ok", "home", "play", "playpause"]);
    assert.equal(dialPushKey(undefined, atv), "KEY_PLAYPAUSE");
    assert.equal(dialPushKey("mute", atv), "KEY_PLAYPAUSE");
    assert.equal(dialPushKey("ok", atv), "KEY_ENTER");
    assert.equal(dialPushKey(undefined, lg), "KEY_MUTE");
    assert.equal(dialPushKey("playpause", { apps: [] }), "KEY_PLAYPAUSE");
    assert.equal(normalizeAction({ tvPush: "playpause" }).tvPush, "playpause");
  });
  it("the power as an Apple TV says it", () => {
    assert.deepEqual(["on", "standby", "off", "x"].map((p) => powerWord(p, "apple")), ["On", "Asleep", "Away", "—"]);
    assert.deepEqual(["on", "standby", "off"].map((p) => powerWord(p)), ["On", "Standby", "Off"]);
  });
});

describe("what an Apple TV's keys send", () => {
  const items = () => [parseItem(atvRaw())];
  it("TV Remote on a dial: the push is Play / Pause (it has no mute), or Select; the turn the volume", async () => {
    let sent: Sent[] = [];
    let { v, s } = view("tvremote", items(), { item: "tv:f0b3ec123456" }, { sent }, "Encoder");
    assert.deepEqual(s.triggers[0], { push: "Play/Pause", rotate: "Volume", touch: "Wake / sleep" });
    v.dialDown();
    v.dialUp();
    v.rotate(2);
    await wait(40);
    v.touch(false);
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["key", "KEY_PLAYPAUSE"], ["volume", "up"], ["volume", "up"], ["power", "toggle"]]);
    sent = [];
    ({ v, s } = view("tvremote", items(), { item: "tv:f0b3ec123456", tvPush: "ok" }, { sent }, "Encoder"));
    assert.equal((s.triggers[0] as { push?: string }).push, "Select");
    v.dialDown();
    v.dialUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => c.value), ["KEY_ENTER"]);
  });
  it("TV Remote on keys: OK is Select, Back is Menu - the codes ZIGMon maps", async () => {
    for (const [place, want] of [["ok", "KEY_ENTER"], ["back", "KEY_RETURN"], ["home", "KEY_HOME"], ["up", "KEY_UP"]] as const) {
      const sent: Sent[] = [];
      const { v } = view("tvremote", items(), { item: "tv:f0b3ec123456", tvPad: place, tvRepeat: false }, { sent });
      v.keyDown();
      v.keyUp();
      await wait(5);
      assert.deepEqual([sent[0]!.action, sent[0]!.value], ["key", want], place);
    }
  });
  it("TV Key: an Apple TV's own key, named its way; TV App: a bundle id", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("tvkey", items(), { item: "tv:f0b3ec123456", tvKey: "KEY_APP_SWITCHER" }, { sent });
    assert.match(s.svg, /Apps/);
    v.keyDown();
    v.keyUp();
    const a = view("tvapp", items(), { item: "tv:f0b3ec123456", tvApp: "com.apple.TVMusic", tvAppName: "Music" }, { sent });
    a.v.keyDown();
    a.v.keyUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["key", "KEY_APP_SWITCHER"], ["app", "com.apple.TVMusic"]]);
    assert.match(view("tvkey", items(), { item: "tv:f0b3ec123456", tvKey: "KEY_ENTER" }).s.svg, /Select/);
  });
  it("TV Power: Asleep, and a press wakes it", async () => {
    const asleep = parseItem(atvRaw({}, { on: false, value_text: "Standby", attrs: { power: "standby", app: "", paired: true, can_wake: true, brand: "apple" } }));
    const sent: Sent[] = [];
    const { v, s } = view("tvpower", [asleep], { item: "tv:f0b3ec123456" }, { sent });
    assert.match(s.svg, />Asleep</);
    assert.match(s.svg, /press: wake/);
    v.keyDown();
    v.keyUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["power", "toggle"]]);
  });
});

describe("every look, colour and size for an Apple TV and an LG", () => {
  it("well-formed, escaped, our colours only; and the strip", () => {
    const variants: Item[] = [
      parseItem(atvRaw()),
      parseItem(atvRaw({}, { on: false, attrs: { power: "standby", paired: true, can_wake: true, brand: "apple" } })),
      parseItem(atvRaw({}, { on: false, online: false, attrs: { power: "off", paired: true, can_wake: false, brand: "apple" } })),
      parseItem(atvRaw({ name: EVIL }, { value_text: EVIL, attrs: { power: "on", app: EVIL, app_id: "x", brand: "apple" } })),
      parseItem(lgRaw()),
    ];
    const settingsOf: [ActionKind, Record<string, unknown>][] = [
      ["tvpower", {}], ["tvkey", { tvKey: "KEY_PLAYPAUSE" }], ["tvkey", { tvKey: "KEY_SKIP_BACK", label: EVIL }], ["tvapp", { tvApp: "com.netflix.Netflix", tvAppName: EVIL }],
      ["tvremote", { tvPad: "ok" }], ["tvremote", { tvPad: "back" }], ["tvremote", { tvPad: "volup" }],
    ];
    let n = 0;
    for (const [kind, set] of settingsOf) {
      for (const it of variants) {
        for (const t of THEMES) {
          for (const sz of [{}, { textValue: 150, sizeIcon: 140, sizeBadges: 130 }]) {
            const { s } = view(kind, [it], { item: it.id, theme: t.id, accent: "#12AB34", ...set, ...sz });
            wellFormed(s.svg);
            assert.ok(!s.svg.includes("<script>") && !s.svg.includes("‮"), kind + "/" + t.id);
            for (const m of s.svg.matchAll(/(?:fill|stroke|stop-color)="([^"]*)"/g)) {
              const c = m[1]!;
              if (c === "none" || /^url\(#/.test(c)) continue;
              assert.ok(ALLOWED_COLOURS.has(c.toUpperCase()) || c.toUpperCase() === "#12AB34", kind + "/" + t.id + ": " + c);
            }
            n++;
          }
        }
        const { s } = view(kind, [it], { item: it.id, ...set }, {}, "Encoder");
        const fb = s.feedbacks[s.feedbacks.length - 1]!;
        for (const v of Object.values(fb)) if (typeof v === "string" && v.startsWith("data:image/svg+xml")) wellFormed(svgOf(v));
      }
    }
    assert.ok(n > 2000, "drew " + n);
  });
});

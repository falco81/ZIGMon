/**
 * (ZIGMon 5.63, esp32/PROTOCOL.md 19) A gateway's Bluetooth remote on the Stream Deck - with the plugin as it is: ZIGMon
 * hands a host that is not a TV's (a PC, a streamer) as a TV item, id "remote:<gateway>:<host>", its keys the ones the
 * Bluetooth HID key set has, and a TV linked to a host as the TV it is, with those keys added. The TV Key, TV Remote (keys
 * and dial) and TV Power actions work for both: the codes a press sends, hold-to-repeat for the volume and the arrows, the
 * power key as a toggle, every look drawn safely. With BLE_SHOTS=<dir> the keys' SVGs go there (the report's pictures).
 */
import assert from "node:assert/strict";
import { mkdirSync, writeFileSync } from "node:fs";
import { after, describe, it } from "node:test";
import type { Command } from "../src/core/client.js";
import type { CommandResult, Hub } from "../src/core/hub.js";
import { ALLOWED_COLOURS } from "../src/core/palette.js";
import { catalogMessage } from "../src/core/piapi.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { keysFor, padPlacesFor } from "../src/core/tv.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { MockSurface } from "./fake-zigmon.js";
import { wellFormed } from "./xml.js";

const cleanups: (() => unknown)[] = [];
after(() => {
  for (const c of cleanups.reverse()) c();
});
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));
const SHOTS = process.env.BLE_SHOTS ?? "";
if (SHOTS) mkdirSync(SHOTS, { recursive: true });

// what zigmon.py's _deck_remote_items says of a host (TV_BLE_KEYS: the KEY_ codes the HID key set has)
const BLE_KEYS = ["KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_ENTER", "KEY_RETURN", "KEY_EXIT", "KEY_HOME", "KEY_MENU", "KEY_INFO",
  "KEY_GUIDE", "KEY_TOOLS", "KEY_PAGEUP", "KEY_PAGEDOWN", "KEY_VOLUP", "KEY_VOLDOWN", "KEY_MUTE", "KEY_CHUP", "KEY_CHDOWN", "KEY_POWER",
  "KEY_PLAY", "KEY_PAUSE", "KEY_PLAYPAUSE", "KEY_STOP", "KEY_FF", "KEY_REWIND", "KEY_REC", "KEY_NEXT", "KEY_PREV",
  ...[0, 1, 2, 3, 4, 5, 6, 7, 8, 9].map((i) => "KEY_" + i)];
const ID = "remote:c0ffee654321:c3d901";

function remoteRaw(connected = true): Record<string, unknown> {
  return {
    id: ID, name: "Office PC", room: "Office", kind: "tv", icon: "tv", cap: "tv",
    actions: ["toggle", "on", "off", "power", "key", "volume", "channel"], attrs: [], allowed: true, hold: false,
    state: {
      on: null, value: null, value_text: connected ? "Connected" : "Waiting", online: connected, battery: null, at: null,
      attrs: { power: "unknown", app: "", app_id: "", paired: true, cert_bad: false, can_wake: connected, model: "Bluetooth remote on Hall",
               brand: "remote", bluetooth: true, connected },
    },
    tv: { apps: [], brand: "remote", keys: BLE_KEYS },
  };
}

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

describe("a Bluetooth remote's item, as ZIGMon hands it", () => {
  it("is a TV item: its id kept, a brand the plugin does not know left out (drawn as a Samsung's), its keys kept", () => {
    const it = parseItem(remoteRaw());
    assert.equal(it.id, ID);
    assert.equal(it.kind, "tv");
    assert.equal(it.tv!.brand, undefined);
    assert.deepEqual(it.tv!.keys, BLE_KEYS);
    assert.deepEqual(it.tv!.apps, []);
    const msg = catalogMessage(stubHub([it]), "tvkey");
    assert.deepEqual((msg.items as { id: string; tv?: { keys?: string[] } }[])[0]!.tv!.keys, BLE_KEYS);
  });
  it("its keys: the HID key set's, no source, no colours, no inputs; the pad has every place but Source", () => {
    const tv = parseItem(remoteRaw()).tv!;
    const codes = keysFor(tv).map((k) => k.code);
    assert.ok(codes.includes("KEY_VOLUP") && codes.includes("KEY_ENTER") && codes.includes("KEY_PLAYPAUSE") && codes.includes("KEY_5"));
    assert.ok(!codes.includes("KEY_SOURCE") && !codes.includes("KEY_RED") && !codes.includes("KEY_HDMI1"));
    assert.deepEqual(padPlacesFor(tv), ["up", "left", "ok", "right", "down", "back", "home", "volup", "voldown", "mute", "chup", "chdown", "power"]);
  });
});

describe("what its keys send", () => {
  const items = () => [parseItem(remoteRaw())];
  it("TV Key: the code, once per press", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("tvkey", items(), { item: ID, tvKey: "KEY_PLAYPAUSE" }, { sent });
    v.keyDown();
    v.keyUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.id, c.action, c.value]), [[ID, "key", "KEY_PLAYPAUSE"]]);
    if (SHOTS) writeFileSync(SHOTS + "/deck-tvkey-playpause.svg", s.svg);
  });
  it("TV Remote on keys: held, the volume and the arrows repeat as for a network TV", async () => {
    for (const [place, want] of [["volup", "KEY_VOLUP"], ["up", "KEY_UP"]] as const) {
      const sent: Sent[] = [];
      const { v, s } = view("tvremote", items(), { item: ID, tvPad: place }, { sent });
      v.keyDown();
      await wait(1300);
      v.keyUp();
      await wait(5);
      assert.ok(sent.length >= 3, place + ": " + sent.length + " sent while held");
      assert.ok(sent.every((c) => c.value === want || (c.action === "volume" && c.value === "up")), JSON.stringify(sent.map((c) => [c.action, c.value])));
      if (SHOTS) writeFileSync(SHOTS + "/deck-tvremote-" + place + ".svg", s.svg);
    }
  });
  it("TV Remote on a dial: the turn is the volume, the push mute", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("tvremote", items(), { item: ID }, { sent }, "Encoder");
    v.rotate(-2);
    v.dialDown();
    v.dialUp();
    await wait(40);
    const got = sent.map((c) => [c.action, c.value]);
    assert.deepEqual(got.filter((x) => x[0] === "volume"), [["volume", "down"], ["volume", "down"]]);
    assert.ok(got.some((x) => x[0] === "key" && x[1] === "KEY_MUTE"), JSON.stringify(got));
    if (SHOTS && s.svg) writeFileSync(SHOTS + "/deck-tvremote-dial.svg", s.svg);
  });
  it("TV Power: the power key as a toggle; a host that is not connected drawn as such", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("tvpower", items(), { item: ID }, { sent });
    v.keyDown();
    v.keyUp();
    await wait(5);
    assert.deepEqual(sent.map((c) => [c.action, c.value]), [["power", "toggle"]]);
    if (SHOTS) writeFileSync(SHOTS + "/deck-tvpower.svg", s.svg);
    const away = view("tvkey", [parseItem(remoteRaw(false))], { item: ID, tvKey: "KEY_HOME" }, { sent: [] });
    wellFormed(away.s.svg);
    if (SHOTS) writeFileSync(SHOTS + "/deck-tvkey-waiting.svg", away.s.svg);
  });
});

describe("every look, colour and size for a Bluetooth remote", () => {
  it("well-formed, our colours only; and the strip", () => {
    const variants: Item[] = [parseItem(remoteRaw()), parseItem(remoteRaw(false))];
    const settingsOf: [ActionKind, Record<string, unknown>][] = [
      ["tvpower", {}], ["tvkey", { tvKey: "KEY_VOLUP" }], ["tvkey", { tvKey: "KEY_PLAYPAUSE" }], ["tvremote", { tvPad: "ok" }],
      ["tvremote", { tvPad: "volup" }], ["tvremote", { tvPad: "back" }],
    ];
    let n = 0;
    for (const [kind, set] of settingsOf) {
      for (const it of variants) {
        for (const t of THEMES) {
          for (const sz of [{}, { textValue: 150, sizeIcon: 140, sizeBadges: 130 }]) {
            const { s } = view(kind, [it], { item: it.id, theme: t.id, accent: "#12AB34", ...set, ...sz });
            wellFormed(s.svg);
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
        for (const v of Object.values(fb)) if (typeof v === "string" && v.startsWith("data:image/svg+xml")) wellFormed(Buffer.from(v.split(",")[1] ?? "", "base64").toString("utf8"));
      }
    }
    assert.ok(n > 100, "drew " + n);
  });
});

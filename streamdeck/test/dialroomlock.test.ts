/**
 * (1.3.6) The Light dial over a light, a room or a scene (its turns coalesced: the value reached is sent,
 * a few times a second at most), the Room page keys (the slots filled from a room's page in the order
 * they sit, paged, room to room), and a lock's key (its state and battery; unlock pressed twice within
 * the window). Every check here fails on 1.3.5: none of it was there.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import {
  Coalescer, DIAL_GAP_MS, dialFits, levelCommand, levelOf, LightDialView, normalizeDial, toggleCommand, turned,
} from "../src/core/lightdial.js";
import { DoublePress, lockFace, UNLOCK_WINDOW_MS } from "../src/core/lockkey.js";
import { CAPS, parseItem, type Item, type ItemState } from "../src/core/protocol.js";
import { normalizeRoomPage, pageFill, pagerFor, roomDevices, RoomPageView, slotOrder } from "../src/core/roompage.js";
import { ActionView } from "../src/core/views.js";
import { MockSurface, until } from "./fake-zigmon.js";

const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

interface Sent { deck?: string; id: string; action: string; attr?: string; value?: unknown; held_ms?: number }

function stubHub(items: Item[], sent: Sent[], o: { features?: string[]; rooms?: { id: string; name: string }[]; answer?: (c: Sent) => unknown } = {}) {
  const map = new Map(items.map((i) => [i.id, i]));
  const states = new Map<string, ItemState>(items.map((i) => [i.id, i.state]));
  let resubs = 0;
  const hub = {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string | undefined) => (id ? map.get(id) : undefined), state: (id: string | undefined) => (id ? states.get(id) : undefined),
    allItems: () => [...map.values()], allRooms: () => o.rooms ?? [],
    history: () => [], series: () => null, deckIsApproved: () => true, resubscribe: () => void resubs++, retryNow: () => undefined,
    supports: (f: string) => (o.features ?? []).includes(f),
    command: async (c: Sent) => {
      sent.push(c);
      return o.answer ? o.answer(c) : { ok: true, said: "", state: null };
    },
  } as unknown as Hub;
  return { hub, states, resubs: () => resubs };
}

class DialSurface {
  feedbacks: Record<string, unknown>[] = [];
  alerts = 0;
  constructor(readonly deckId = "PLUS") {}
  setFeedback(f: Record<string, unknown>): void {
    this.feedbacks.push(f);
  }
  showAlert(): void {
    this.alerts++;
  }
  get last(): Record<string, { value?: string }> {
    return this.feedbacks[this.feedbacks.length - 1] as Record<string, { value?: string }>;
  }
}

const bulb = (on = true, bri = 127): Item => parseItem({
  id: "zb:0xfake01:state", name: "Fake ceiling", room: "Fake lounge", kind: "light", icon: "light", cap: "switch",
  actions: ["toggle", "on", "off", "set", "step"], allowed: true, hold: false,
  attrs: [{ key: "brightness", label: "Brightness", type: "number", min: 0, max: 254, step: 1 },
          { key: "color_temp", label: "Colour temperature", type: "number", min: 153, max: 500, step: 1 }],
  state: { on, value: null, value_text: "", attrs: { brightness: bri, color_temp: 250 } },
});
const plainLight = (): Item => parseItem({
  id: "Fake-relay-light", name: "Fake porch", room: "Fake hall", kind: "light", icon: "light", cap: "switch", actions: ["toggle", "on", "off"],
  allowed: true, hold: false, attrs: [], state: { on: false, value: null, value_text: "", attrs: {} },
});
const room = (page?: string[]): Item => parseItem({
  id: "room:r1", name: "Fake lounge", room: "Fake lounge", kind: "room", icon: "room", cap: "view", actions: ["dim", "lights"], allowed: true, hold: false,
  attrs: [], members: ["zb:0xfake01:state", "Fake-socket", "read:0xfake02:temperature"], ...(page ? { page } : {}),
  state: { on: true, value: 21.5, value_text: "21.5 °C", attrs: { dim_n: 3, dim_on: 1, dim_pct: 50, dim_k: 4000, lights_on: 1, lights: 3, members_n: 3 } },
});
const scene = (): Item => parseItem({
  id: "scene:s1", name: "Fake evening", room: null, kind: "scene", icon: "scene", cap: "scenes", actions: ["run", "toggle", "on", "off", "dim", "lights"],
  allowed: true, hold: false, attrs: [], state: { on: true, value: null, value_text: "on", attrs: { power_w: 125.4, dim_n: 2, dim_on: 2, dim_pct: 80, dim_k: null } },
});

function dial(hub: Hub, settings: Record<string, unknown>, opts = { settleMs: 30, gapMs: 120, maxWaitMs: 100 }) {
  const s = new DialSurface();
  const v = new LightDialView(hub, s, settings, opts);
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

describe("(1.3.6) the Light dial: turns coalesced", () => {
  it("a quick spin is one command with the value reached; a long one at most a few a second", async () => {
    const got: number[] = [];
    const c = new Coalescer<number>(async (v) => void got.push(v), 40, 120, 100);
    for (let i = 1; i <= 5; i++) c.push(i);
    await sleep(80);
    assert.deepEqual(got, [5], "five ticks in a burst: the last value, once");
    got.length = 0;
    const t0 = Date.now();
    for (let i = 1; i <= 40; i++) {
      c.push(i);
      await sleep(25);
    }
    await sleep(300);
    const secs = (Date.now() - t0) / 1000;
    assert.equal(got[got.length - 1], 40, "the final value is what it ends on");
    assert.ok(got.length >= 2, "a long turn moves the light while it turns: " + got.length);
    assert.ok(got.length <= Math.ceil(secs * (1000 / 120)) + 1, "never more than one per gap: " + got.length + " in " + secs.toFixed(1) + " s");
    assert.ok(DIAL_GAP_MS >= 250, "at most about three a second for real");
  });

  it("one at a time: a value pushed while one is on its way waits for its answer", async () => {
    let release: () => void = () => undefined;
    const got: number[] = [];
    const c = new Coalescer<number>((v) => new Promise<void>((r) => { got.push(v); release = r; }), 5, 5, 5);
    c.push(1);
    await sleep(30);
    c.push(2);
    c.push(3);
    await sleep(60);
    assert.deepEqual(got, [1], "nothing more while the first is unanswered");
    release();
    await until(() => got.length === 2, 1000, "the next");
    assert.deepEqual(got, [1, 3]);
  });
});

describe("(1.3.6) the Light dial on a light, a room, a scene", () => {
  it("fits lights, rooms and scenes; keeps its settings clean", () => {
    assert.ok(dialFits(bulb()) && dialFits(room()) && dialFits(scene()) && dialFits(plainLight()));
    assert.deepEqual(normalizeDial({ item: "x", step: 40, dialMode: "hue", label: " Lamp\u0007 " }), { item: "x", label: "Lamp" });
    assert.deepEqual(normalizeDial({ step: "10", dialMode: "ct" }), { step: 10, dialMode: "ct" });
  });

  it("turning: the strip moves at every tick, ZIGMon hears the final brightness once", async () => {
    const sent: Sent[] = [];
    const { hub } = stubHub([bulb()], sent);
    const { v, s } = dial(hub, { item: "zb:0xfake01:state", step: 5 });
    assert.equal(s.last.value!.value, "50%");
    for (let i = 0; i < 6; i++) {
      v.rotate(1);
      assert.equal(s.last.value!.value, 50 + 5 * (i + 1) + "%", "at once, before any answer");
    }
    assert.equal(sent.length, 0, "nothing sent while it turns fast");
    await until(() => sent.length === 1, 1000, "the command");
    await sleep(150);
    assert.equal(sent.length, 1);
    assert.deepEqual({ ...sent[0], deck: undefined }, { deck: undefined, id: "zb:0xfake01:state", action: "set", attr: "brightness", value: 203 }, "80 % of 0-254, the value itself");
    assert.equal(v.commandsSent, 1);
  });

  it("push and turn: the colour temperature, and that push does not switch it", async () => {
    const sent: Sent[] = [];
    const { hub } = stubHub([bulb()], sent);
    const { v, s } = dial(hub, { item: "zb:0xfake01:state" });
    v.dialDown();
    v.rotate(-3, true);
    assert.equal(s.last.value!.value, "3700 K", "4000 K, three clicks warmer");
    v.dialUp();
    await until(() => sent.length === 1, 1000, "the colour temperature");
    await sleep(100);
    assert.equal(sent.length, 1, "no toggle after a push that turned");
    assert.equal(sent[0]!.attr, "color_temp");
    assert.equal(sent[0]!.value, 270, "3700 K as mired");
  });

  it("set to colour temperature, a plain turn turns it and push + turn the brightness", () => {
    assert.equal(turned("ct", 4000, 2, 5, [2000, 6500]), 4200);
    assert.equal(turned("brightness", 98, 3, 5, [2000, 6500]), 100);
    assert.equal(turned("brightness", 3, -2, 5, [2000, 6500]), 0);
  });

  it("push and touch switch it", async () => {
    const sent: Sent[] = [];
    const { hub } = stubHub([bulb()], sent);
    const { v } = dial(hub, { item: "zb:0xfake01:state" });
    v.dialDown();
    v.dialUp();
    v.touch();
    await until(() => sent.length === 2, 1000, "two toggles");
    assert.deepEqual(sent.map((x) => x.action), ["toggle", "toggle"]);
  });

  it("a room: its lights by percent and kelvin, its lights on, a push switches them all", async () => {
    const sent: Sent[] = [];
    const r = room();
    const { hub } = stubHub([r], sent);
    const { v, s } = dial(hub, { item: r.id, step: 10 });
    assert.equal(s.last.value!.value, "50%");
    assert.equal(s.last.sub!.value, "1/3 on");
    v.rotate(2);
    await until(() => sent.length === 1, 1000, "the room's brightness");
    assert.deepEqual([sent[0]!.action, sent[0]!.attr, sent[0]!.value], ["dim", "brightness", 70]);
    assert.deepEqual(levelCommand(r, "ct", 2700), { id: r.id, action: "dim", attr: "color_temp", value: 2700 });
    assert.deepEqual(toggleCommand(r, r.state), { id: r.id, action: "lights", value: "toggle" });
  });

  it("a scene: the power of its devices beside its brightness", () => {
    const sc = scene();
    const { hub } = stubHub([sc], []);
    const { s } = dial(hub, { item: sc.id });
    assert.equal(s.last.name!.value, "Fake evening");
    assert.equal(s.last.value!.value, "80%");
    assert.equal(s.last.sub!.value, "125 W");
    assert.deepEqual(toggleCommand(sc, sc.state), { id: sc.id, action: "toggle" });
  });

  it("not dimmable: says so, sends nothing on a turn, a push still switches it", async () => {
    const sent: Sent[] = [];
    const it0 = plainLight();
    const { hub } = stubHub([it0], sent);
    const { v, s } = dial(hub, { item: it0.id });
    assert.equal(levelOf(it0, it0.state).dimmable, false);
    assert.ok(String(s.last.art).startsWith("data:image/svg+xml"));
    assert.ok(Buffer.from(String(s.last.art).split(",")[1]!, "base64").toString().includes("Not dimmable"));
    v.rotate(3);
    await sleep(150);
    assert.equal(sent.length, 0);
    v.touch();
    await until(() => sent.length === 1, 1000, "the switch");
    assert.equal(sent[0]!.action, "toggle");
  });

  it("refused: the strip says why and the turned value is dropped", async () => {
    const { hub } = stubHub([bulb()], [], { answer: () => ({ ok: false, why: "denied", message: "no" }) });
    const { v, s } = dial(hub, { item: "zb:0xfake01:state" });
    v.rotate(1);
    await until(() => s.last.value!.value === "Not allowed", 1000, "the refusal");
    assert.equal(s.alerts, 1);
  });
});

describe("(1.3.6) room pages", () => {
  const items = (): Item[] => [
    bulb(),
    parseItem({ id: "Fake-socket", name: "Fake socket", room: "Fake lounge", kind: "socket", icon: "plug", cap: "switch", actions: ["toggle", "on", "off"], allowed: true, hold: false, attrs: [], state: { on: true, value: 12, value_text: "12 W", attrs: { power: 12 } } }),
    parseItem({ id: "read:0xfake02:temperature", name: "Fake sensor · Temperature", room: "Fake lounge", kind: "reading", icon: "thermometer", cap: "view", actions: [], allowed: true, hold: false, attrs: [{ key: "temperature", type: "number", unit: "°C" }], state: { on: null, value: 21.5, value_text: "21.5 °C", attrs: {} } }),
    parseItem({ id: "zb:0xfake03:state", name: "Fake desk lamp", room: "Fake study", kind: "light", icon: "light", cap: "switch", actions: ["toggle", "on", "off"], allowed: true, hold: false, attrs: [], state: { on: false, value: null, value_text: "", attrs: {} } }),
    room(["zb:0xfake01:state", "Fake-socket", "read:0xfake02:temperature"]),
    parseItem({ id: "room:r2", name: "Fake study", room: "Fake study", kind: "room", icon: "room", cap: "view", actions: [], allowed: true, hold: false, attrs: [], page: ["zb:0xfake03:state"], state: { on: false, value: null, value_text: "", attrs: {} } }),
  ];
  const ROOMS = [{ id: "r1", name: "Fake lounge" }, { id: "r2", name: "Fake study" }, { id: "r9", name: "Fake attic (hidden)" }];

  it("the room's page, or its members of the kinds a slot shows; a page in the catalogue is read strictly", () => {
    const { hub } = stubHub(items(), []);
    assert.deepEqual(roomDevices(room(["zb:0xfake01:state", "Fake-socket", "zb:0xfake01:state", "unknown"]), hub), ["zb:0xfake01:state", "Fake-socket"]);
    assert.deepEqual(roomDevices(room(), hub), ["zb:0xfake01:state", "Fake-socket", "read:0xfake02:temperature"], "an older ZIGMon: its members");
    assert.equal(parseItem({ id: "scene:x", kind: "scene", page: ["a"] }).page, undefined, "only a room has a page");
    assert.ok((CAPS as readonly string[]).includes("unlock"));
    assert.deepEqual(parseItem({ id: "scene:x", kind: "scene", actions: ["run", "dim", "lights", "nope"] }).actions, ["run", "dim", "lights"]);
  });

  it("slots in the order they sit on the deck, paged", () => {
    const keys = [{ k: "c", coords: { column: 0, row: 1 } }, { k: "b", coords: { column: 3, row: 0 } }, { k: "x" }, { k: "a", coords: { column: 1, row: 0 } }];
    assert.deepEqual(slotOrder(keys).map((s) => s.k), ["a", "b", "c", "x"]);
    const ids = ["1", "2", "3", "4", "5", "6", "7"];
    assert.deepEqual(pageFill(ids, 3, 0), { ids: ["1", "2", "3"], page: 0, pages: 3 });
    assert.deepEqual(pageFill(ids, 3, 2), { ids: ["7", null, null], page: 2, pages: 3 });
    assert.deepEqual(pageFill(ids, 3, 3).page, 0, "round to the first");
    assert.deepEqual(pageFill([], 4, 0), { ids: [null, null, null, null], page: 0, pages: 1 });
    assert.deepEqual(normalizeRoomPage({ role: "nextRoom", room: "r2" }), { role: "nextRoom", room: "r2" });
    assert.deepEqual(normalizeRoomPage({ role: "explode" }), {});
  });

  it("a page of keys: the slots fill with the room's devices, the title says the room, room to room and page to page", async () => {
    const sent: Sent[] = [];
    const { hub, resubs } = stubHub(items(), sent, { rooms: ROOMS });
    const deck = "XL-" + Math.random();
    const pager = pagerFor(hub, deck);
    const make = (settings: Record<string, unknown>, column: number, row: number) => {
      const s = new MockSurface("Keypad", deck);
      const v = new RoomPageView(pager, s, settings, { column, row });
      cleanups.push(() => v.dispose());
      return { v, s };
    };
    const title = make({ role: "title" }, 0, 0);
    const next = make({ role: "nextRoom" }, 2, 0);
    const slots = [make({}, 1, 1), make({}, 0, 1)];      // placed out of order: filled by position
    for (const k of [title, next, ...slots]) k.v.place();
    assert.equal(pager.room()?.name, "Fake lounge");
    assert.equal(pager.rooms().length, 2, "a room this deck does not see is not on the page");
    assert.ok(title.s.svg.includes("Fake lounge") && title.s.svg.includes("1/2") && title.s.svg.includes("21.5°"), "the title");
    assert.ok(title.s.svg.includes("1/3 on"));
    assert.ok(next.s.svg.includes("Next room") && next.s.svg.includes("Fake study"));
    assert.deepEqual(slots.map((x) => x.v.ids()), [["Fake-socket"], ["zb:0xfake01:state"]], "row by row, left to right");
    assert.ok(slots[1]!.s.svg.includes("Fake ceiling"), "a slot is drawn as the light's own key");
    // a slot acts as that device's key: a press switches it
    slots[1]!.v.keyDown();
    slots[1]!.v.keyUp();
    await until(() => sent.length === 1, 1000, "the slot's press");
    assert.deepEqual([sent[0]!.id, sent[0]!.action], ["zb:0xfake01:state", "toggle"]);
    // more devices than slots: the title says the pages, a press on it goes to the next
    assert.ok(title.s.svg.includes('width="8" height="4"'), "the page dots");
    title.v.keyDown();
    assert.deepEqual(slots.map((x) => x.v.ids()), [[], ["read:0xfake02:temperature"]], "page 2: the reading, then an empty slot");
    assert.ok(slots[0]!.s.svg.includes('stroke-dasharray="6 6"'), "the empty slot");
    const before = resubs();
    next.v.keyDown();
    assert.equal(pager.room()?.name, "Fake study");
    assert.equal(pager.page, 0, "a new room starts on its first page");
    assert.deepEqual(slots.map((x) => x.v.ids()), [[], ["zb:0xfake03:state"]]);
    assert.ok(title.s.svg.includes("Fake study") && title.s.svg.includes("2/2"));
    assert.equal(resubs() - before, 1, "the hub is asked once for the whole page, not once a key");
    assert.equal(sent.length, 1, "going room to room sends nothing to ZIGMon");
  });
});

describe("(1.3.6) a lock's key", () => {
  const lock = (st: Record<string, unknown>, act?: Record<string, unknown>): Item => parseItem({
    id: "esp:fa4efa4efa4e:yeelock.fake", name: "Fake drawer", room: null, kind: "lock", icon: "lock", cap: "locks",
    actions: ["open", "unlock", "lock", "refresh"], attrs: [], allowed: true, hold: false, ...(act ? { act } : {}),
    state: { on: false, value: null, value_text: "locked", online: true, battery: 64, attrs: { lock_state: "locked", battery: 64 }, ...st },
  });

  it("says locked, unlocked, jammed or unknown, and its battery", () => {
    assert.deepEqual(lockFace(lock({}).state), { state: "locked", word: "Locked", battery: "64%", low: false });
    assert.equal(lockFace(lock({ on: null, attrs: { lock_state: "jammed" } }).state).word, "Jammed");
    assert.equal(lockFace(lock({ on: null, battery: 12, attrs: {} }).state).low, true);
    assert.equal(lockFace(lock({ on: null, battery: null, attrs: {} }).state).word, "Unknown");
    assert.equal(lockFace(lock({ on: true, attrs: {} }).state).word, "Unlocked", "an older ZIGMon: by its on");
    const { hub } = stubHub([lock({})], []);
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("control", hub, s, { item: "esp:fa4efa4efa4e:yeelock.fake" });
    cleanups.push(() => v.dispose());
    v.draw(true);
    assert.ok(s.svg.includes("Locked") && s.svg.includes("64%"), "the key says both");
    const j = stubHub([lock({ on: null, attrs: { lock_state: "jammed" } })], []).hub;
    const vj = new ActionView("control", j, new MockSurface("Keypad", "D"), { item: "esp:fa4efa4efa4e:yeelock.fake", theme: "huge" });
    cleanups.push(() => vj.dispose());
    assert.equal(vj.face().state, "Jammed");
    assert.equal(vj.face().accent, "#F85149", "a jam in red");
  });

  it("two presses within the window", () => {
    let t = 0;
    const d = new DoublePress(() => undefined, UNLOCK_WINDOW_MS, () => t);
    assert.equal(d.press(), "arm");
    t += 1400;
    assert.equal(d.press(), "confirm");
    assert.equal(d.press(), "arm", "the next unlock asks for two again");
    t += 1600;
    assert.equal(d.press(), "arm", "too late: armed again");
    d.reset();
    assert.ok(UNLOCK_WINDOW_MS >= 1000 && UNLOCK_WINDOW_MS <= 2000);
  });

  it("unlock: the first press says Press again (ZIGMon arms it), the second unlocks; lock is one press", async () => {
    const sent: Sent[] = [];
    const { hub } = stubHub([lock({})], sent, {
      features: ["unlock-twice"],
      answer: (c) => (sent.filter((x) => x.action === c.action).length % 2 === 1 && c.action === "unlock" ? { ok: false, why: "again", message: "Press again to unlock" } : { ok: true, said: "", state: null }),
    });
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("control", hub, s, { item: "esp:fa4efa4efa4e:yeelock.fake", press: "unlock" });
    cleanups.push(() => v.dispose());
    v.draw(true);
    v.keyDown();
    v.keyUp();
    assert.ok(s.svg.includes("Press again") && s.svg.includes("to unlock"), "the prompt");
    await until(() => sent.length === 1, 1000, "the arming press");
    await sleep(20);
    assert.equal(s.alerts, 0, "arming is not an error");
    assert.ok(s.svg.includes("Press again"), "still asking");
    v.keyDown();
    v.keyUp();
    await until(() => sent.length === 2, 1000, "the unlock");
    assert.deepEqual(sent.map((x) => x.action), ["unlock", "unlock"]);
    assert.ok(v.isBusy() && s.svg.includes("Unlocking…"));
  });

  it("(1.3.9) one press unlocks where ZIGMon says so for this deck (an administrator's choice)", async () => {
    const sent: Sent[] = [];
    const grant = { cap: "unlock", allowed: true, hold: false, once: true };
    const { hub } = stubHub([lock({}, { unlock: grant, open: grant })], sent, { features: ["unlock-twice"] });
    assert.equal(lock({}, { unlock: grant }).act?.unlock?.once, true, "read from ZIGMon's grant");
    assert.equal(lock({}, { unlock: { ...grant, once: "yes" } }).act?.unlock?.once, undefined, "only a real true");
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("control", hub, s, { item: "esp:fa4efa4efa4e:yeelock.fake", press: "unlock" });
    cleanups.push(() => v.dispose());
    v.draw(true);
    v.keyDown();
    v.keyUp();
    await until(() => sent.length === 1, 1000, "the unlock, at once");
    assert.ok(!s.svg.includes("Press again"), "no prompt");
    assert.deepEqual(sent.map((x) => x.action), ["unlock"]);
  });

  it("an unlock whose own grant asks for the hold is held, though the lock's does not ask", async () => {
    const sent: Sent[] = [];
    const grant = { cap: "unlock", allowed: true, hold: true, once: true };
    const { hub } = stubHub([lock({}, { unlock: grant, open: grant })], sent, { features: ["unlock-twice"] });
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("control", hub, s, { item: "esp:fa4efa4efa4e:yeelock.fake", press: "unlock" });
    cleanups.push(() => v.dispose());
    v.draw(true);
    v.keyDown();
    v.keyUp();
    await sleep(30);
    assert.equal(sent.length, 0, "a tap sends nothing: ZIGMon would only answer Hold to confirm");
    assert.ok(s.svg.includes("Hold to confirm"));
    v.keyDown();
    await until(() => sent.length === 1, 3000, "the held unlock");
    v.keyUp();
    assert.equal(sent[0]!.action, "unlock");
    assert.ok((sent[0]!.held_ms ?? 0) >= 1500, "sent with the time held");
  });

  it("the window closes: the prompt goes, and the next press asks again", async () => {
    const sent: Sent[] = [];
    const { hub } = stubHub([lock({})], sent);
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("control", hub, s, { item: "esp:fa4efa4efa4e:yeelock.fake", press: "open" });
    cleanups.push(() => v.dispose());
    v.draw(true);
    v.keyDown();
    v.keyUp();
    assert.ok(s.svg.includes("Press again"));
    await sleep(UNLOCK_WINDOW_MS + 150);
    assert.ok(!s.svg.includes("Press again") && s.svg.includes("Locked"), "back to the lock");
    v.keyDown();
    v.keyUp();
    assert.ok(s.svg.includes("Press again"));
    assert.equal(sent.length, 0, "an older ZIGMon hears nothing until the second press");
  });

  it("unlock not granted: says so, sends nothing; lock still works at one press", async () => {
    const sent: Sent[] = [];
    const it0 = lock({}, { unlock: { cap: "unlock", allowed: false, hold: false }, open: { cap: "unlock", allowed: false, hold: false } });
    assert.equal(it0.act?.unlock?.cap, "unlock");
    const { hub } = stubHub([it0], sent, { features: ["unlock-twice"] });
    const s = new MockSurface("Keypad", "D");
    const v = new ActionView("control", hub, s, { item: it0.id, press: "unlock" });
    cleanups.push(() => v.dispose());
    v.draw(true);
    v.keyDown();
    v.keyUp();
    assert.ok(s.svg.includes("Unlock not") && s.svg.includes("allowed") && s.svg.includes("grant it in ZIGMon"));
    await sleep(50);
    assert.equal(sent.length, 0);
    v.setSettings({ item: it0.id, press: "lock" });
    v.keyDown();
    v.keyUp();
    await until(() => sent.length === 1, 1000, "the lock");
    assert.equal(sent[0]!.action, "lock");
  });
});

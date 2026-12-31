/**
 * (1.3.4) A lock's key drawn as working while its command is on its way, and "Ignore repeated
 * presses" on every key that sends something. Every check here fails on 1.3.3.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import { parseItem, type Item, type ItemState } from "../src/core/protocol.js";
import { BUSY_COLOUR, renderControl, type ControlModel } from "../src/core/render.js";
import { DEBOUNCE_DEFAULT, debounceOf, normalizeAction } from "../src/core/settings.js";
import { ActionView, BUSY_TIMEOUT_MS, busyTarget, type ActionKind } from "../src/core/views.js";
import { MockSurface, sampleItems, until } from "./fake-zigmon.js";

const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

interface Sent { id: string; action: string }
type Answer = { ok: true; said: string; state: ItemState | null } | { ok: false; why: string; message: string };

/** A hub whose states the test sets, answering each command as told. */
function stubHub(items: Item[], sent: Sent[], answer: () => Answer = () => ({ ok: true, said: "", state: null })) {
  const map = new Map(items.map((i) => [i.id, i]));
  const states = new Map(items.map((i) => [i.id, i.state]));
  const hub = {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => states.get(id), history: () => [], series: () => null,
    deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    command: async (c: Sent) => {
      sent.push(c);
      return answer();
    },
  } as unknown as Hub;
  return { hub, states };
}

function lockItem(on: boolean, hold = false): Item {
  return parseItem({
    id: "esp:a1b2c3d4e5f6:yeelock.front", name: "Front drawer", room: null, kind: "lock", icon: "lock", cap: "locks",
    actions: ["open", "unlock", "lock", "refresh"], attrs: [], allowed: true, hold,
    state: { on, value: null, value_text: on ? "unlocked" : "locked", attrs: {}, online: true },
  });
}

function view(kind: ActionKind, hub: Hub, settings: Record<string, unknown>): { v: ActionView; s: MockSurface } {
  const s = new MockSurface("Keypad", "D");
  const v = new ActionView(kind, hub, s, settings);
  v.draw(true);
  cleanups.push(() => v.dispose());
  return { v, s };
}

/** (1.3.6) Unlock is pressed twice: the first press only asks for the second. */
function first(v: ActionView, s: MockSurface): void {
  v.keyDown();
  v.keyUp();
  assert.ok(s.svg.includes("Press again"), "the first press asks for the second");
}

const MODEL: ControlModel = { name: "Front drawer", room: null, showRoom: true, kind: "lock", icon: "lock", on: false, valueText: "locked", online: true, battery: null, hold: true, allowed: true };

describe("(1.3.4) a lock's key while its command is on its way", () => {
  it("is drawn in the Working colour, saying what is under way, its frame dashed", () => {
    const plain = renderControl(MODEL);
    const busy = renderControl({ ...MODEL, busy: { colour: BUSY_COLOUR, word: "Unlocking…" } });
    assert.ok(plain.includes("Locked") && !plain.includes("stroke-dasharray"), "as before without it");
    assert.ok(busy.includes("Unlocking…") && !busy.includes(">Locked<"), "the word");
    assert.ok(busy.includes(BUSY_COLOUR), "the colour");
    assert.ok(busy.includes('stroke-dasharray="10 7"'), "the dashed frame");
    // offline wins: no "Unlocking…" for a lock that cannot answer
    assert.ok(renderControl({ ...MODEL, online: false, busy: { colour: BUSY_COLOUR, word: "Unlocking…" } }).includes("Offline"));
  });

  it("the Working colour is a setting of its own, kept like the others", () => {
    assert.equal(normalizeAction({ accentBusy: "#12ab34" }).accentBusy, "#12AB34");
    assert.equal(normalizeAction({ accentBusy: "teal" }).accentBusy, "teal");
    assert.equal(normalizeAction({ accentBusy: "url(x)" }).accentBusy, undefined);
    assert.equal(normalizeAction({}).accentBusy, undefined);
  });

  it("where each command leaves the lock", () => {
    assert.equal(busyTarget("unlock", false), true);
    assert.equal(busyTarget("open", false), true);
    assert.equal(busyTarget("lock", true), false);
    assert.equal(busyTarget("toggle", false), true);
    assert.equal(busyTarget("toggle", null), null);
    assert.equal(busyTarget("refresh", false), null);
    assert.ok(BUSY_TIMEOUT_MS >= 20_000 && BUSY_TIMEOUT_MS <= 30_000);
  });

  it("press: working at once; the new state: drawn as it is; locked again: as before", async () => {
    const sent: Sent[] = [];
    const it0 = lockItem(false);
    const { hub, states } = stubHub([it0], sent);
    const { v, s } = view("control", hub, { item: it0.id, press: "unlock" });
    assert.ok(s.svg.includes("Locked"));
    first(v, s);
    assert.equal(sent.length, 0, "nothing sent to a ZIGMon that does not arm it");
    v.keyDown();
    // before ZIGMon has answered anything
    assert.ok(s.svg.includes("Unlocking…"), "working at once");
    assert.ok(s.svg.includes(BUSY_COLOUR), "in amber");
    v.keyUp();
    await until(() => sent.length === 1, 2000, "the unlock");
    await sleep(20);
    assert.ok(v.isBusy() && s.svg.includes("Unlocking…"), "still working after the answer, until the state");
    states.set(it0.id, lockItem(true).state);
    v.refresh();
    assert.ok(!v.isBusy());
    assert.ok(s.svg.includes("Unlocked") && !s.svg.includes("Unlocking…"), "unlocked");
    states.set(it0.id, lockItem(false).state);
    v.refresh();
    assert.ok(s.svg.includes(">Locked<") || s.svg.includes("Locked"), "locked again");
    assert.ok(!s.svg.includes(BUSY_COLOUR));
  });

  it("the user's Working colour, and every look says it", async () => {
    const it0 = lockItem(false);
    const { hub } = stubHub([it0], []);
    const k = view("control", hub, { item: it0.id, press: "unlock", accentBusy: "#12AB34" });
    first(k.v, k.s);
    k.v.keyDown();
    k.v.keyUp();
    assert.ok(k.s.svg.includes("#12AB34"));
    const h = view("control", hub, { item: it0.id, press: "lock", theme: "huge" });
    h.v.keyDown();
    h.v.keyUp();
    assert.equal(h.v.face().state, "Locking…");
    assert.equal(h.v.face().accent, BUSY_COLOUR);
    assert.equal(h.v.face().active, true);
  });

  it("no new state in time: the last one known again", async () => {
    const it0 = lockItem(false);
    const { hub } = stubHub([it0], []);
    const { v, s } = view("control", hub, { item: it0.id, press: "unlock" });
    v.busyMs = 150;
    first(v, s);
    v.keyDown();
    v.keyUp();
    assert.ok(s.svg.includes("Unlocking…"));
    await sleep(300);
    assert.ok(!v.isBusy());
    assert.ok(s.svg.includes("Locked") && !s.svg.includes("Unlocking…"));
  });

  it("refused: the wait ends and the error is shown", async () => {
    const it0 = lockItem(false);
    const { hub } = stubHub([it0], [], () => ({ ok: false, why: "net", message: "timed out" }));
    const { v, s } = view("control", hub, { item: it0.id, press: "unlock" });
    first(v, s);
    v.keyDown();
    v.keyUp();
    await until(() => !v.isBusy(), 2000, "the end of the wait");
    assert.ok(s.svg.includes("No answer"), "the error toast");
    assert.equal(s.alerts, 1);
  });

  it("already where the command leaves it: the answer ends the wait", async () => {
    const it0 = lockItem(false);
    const { hub } = stubHub([it0], []);
    const { v } = view("control", hub, { item: it0.id, press: "lock" });
    v.keyDown();
    v.keyUp();
    assert.ok(v.isBusy());
    await until(() => !v.isBusy(), 2000, "the answer");
  });

  it("held to confirm: working from the moment the hold fires", async () => {
    const sent: Sent[] = [];
    const it0 = lockItem(false, true);
    const { hub } = stubHub([it0], sent);
    const { v, s } = view("control", hub, { item: it0.id, press: "unlock" });
    first(v, s);
    v.keyDown();
    assert.ok(!v.isBusy(), "not before the hold");
    await sleep(1700);
    v.keyUp();
    await sleep(400);
    assert.ok(v.isBusy() && s.svg.includes("Unlocking…"));
    assert.equal(sent.length, 1);
  });

  it("a second press while working is sent as before, and a switch's key is never drawn as working", async () => {
    const sent: Sent[] = [];
    const it0 = lockItem(false);
    const { hub } = stubHub([it0], sent);
    // (1.3.6) locking: one press each (unlocking asks for two)
    const { v } = view("control", hub, { item: it0.id, press: "lock" });
    v.keyDown(); v.keyUp();
    v.keyDown(); v.keyUp();
    await until(() => sent.length === 2, 2000, "both presses");
    const lamp = parseItem(sampleItems().find((i) => i.id === "Lampa")!);
    const l = view("control", stubHub([lamp], []).hub, { item: "Lampa" });
    l.v.keyDown(); l.v.keyUp();
    assert.ok(!l.v.isBusy());
  });
});

describe("(1.3.4) Ignore repeated presses", () => {
  const lamp = () => parseItem(sampleItems().find((i) => i.id === "Lampa")!);

  it("is off unless switched on; its wait is kept only in range", () => {
    assert.equal(debounceOf(normalizeAction({})), null, "older settings: off");
    assert.equal(normalizeAction({}).debounce, undefined);
    assert.equal(debounceOf(normalizeAction({ debounceMs: 500 })), null, "a wait alone does not switch it on");
    assert.equal(debounceOf(normalizeAction({ debounce: true })), DEBOUNCE_DEFAULT);
    assert.equal(DEBOUNCE_DEFAULT, 800);
    assert.equal(debounceOf(normalizeAction({ debounce: true, debounceMs: 300 })), 300);
    for (const bad of [50, 20_000, 1.5, "x", -1]) assert.equal(normalizeAction({ debounce: true, debounceMs: bad }).debounceMs, undefined, String(bad));
    assert.equal(normalizeAction({ debounce: "yes" }).debounce, undefined);
  });

  it("off: two quick presses are both sent", async () => {
    const sent: Sent[] = [];
    const { v } = view("control", stubHub([lamp()], sent).hub, { item: "Lampa", press: "toggle" });
    v.keyDown(); v.keyUp();
    v.keyDown(); v.keyUp();
    await until(() => sent.length === 2, 2000, "two toggles");
  });

  it("on: a press within the wait is not sent (and no alert); one after it is", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("control", stubHub([lamp()], sent).hub, { item: "Lampa", press: "toggle", debounce: true, debounceMs: 800 });
    v.keyDown(); v.keyUp();
    v.keyDown(); v.keyUp();
    await sleep(100);
    assert.equal(sent.length, 1, "the second press ignored");
    assert.equal(s.alerts, 0, "no alert for it");
    const q: Sent[] = [];
    const k = view("control", stubHub([lamp()], q).hub, { item: "Lampa", press: "toggle", debounce: true, debounceMs: 150 });
    k.v.keyDown(); k.v.keyUp();
    await sleep(220);
    k.v.keyDown(); k.v.keyUp();
    await until(() => q.length === 2, 2000, "the press after the wait");
  });

  it("a hold let go too soon, or an unlock's first press, is not a press taken: the next one right after is not ignored", async () => {
    const sent: Sent[] = [];
    const { v, s } = view("control", stubHub([lamp()], sent).hub, { item: "Lampa", press: "toggle", hold: true, debounce: true, debounceMs: 2000 });
    v.keyDown(); v.keyUp();
    assert.ok(s.svg.includes("Hold to confirm"), "too short");
    v.keyDown();
    await until(() => sent.length === 1, 3000, "the held press right after");
    v.keyUp();
    const ls: Sent[] = [];
    const k = view("control", stubHub([lockItem(false)], ls).hub, { item: "esp:a1b2c3d4e5f6:yeelock.front", press: "unlock", debounce: true, debounceMs: 1000 });
    first(k.v, k.s);
    k.v.keyDown(); k.v.keyUp();
    await until(() => ls.length === 1, 1000, "the second press of the unlock, within the window");
    assert.equal(ls[0]!.action, "unlock");
  });

  it("each key on its own, and on other actions too (a scene)", async () => {
    const sent: Sent[] = [];
    const { hub } = stubHub([lamp()], sent);
    const a = view("control", hub, { item: "Lampa", press: "toggle", debounce: true });
    const b = view("control", hub, { item: "Lampa", press: "toggle", debounce: true });
    a.v.keyDown(); a.v.keyUp();
    b.v.keyDown(); b.v.keyUp();
    await until(() => sent.length === 2, 2000, "one from each key");
    const scene = parseItem(sampleItems().find((i) => i.kind === "scene")!);
    const ss: Sent[] = [];
    const sc = view("scene", stubHub([scene], ss).hub, { item: scene.id, debounce: true });
    sc.v.keyDown(); sc.v.keyUp();
    sc.v.keyDown(); sc.v.keyUp();
    await sleep(100);
    assert.equal(ss.length, 1);
  });
});

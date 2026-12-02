/**
 * (1.4, ZIGMon 5.67) The token rotated when ZIGMon asks: made here, sent only in X-Zigmon-Deck-Next beside the token in
 * use, kept encrypted until it is used, then the token; refused, the token in use goes on and nothing stops.
 * Ports 20330-20331 only.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import { NodeTransport } from "../src/core/http.js";
import { Hub } from "../src/core/hub.js";
import { newDeckToken, parseRotate } from "../src/core/protocol.js";
import { FakeProtector } from "../src/core/secrets.js";
import { normalizeGlobal } from "../src/core/settings.js";
import { FakeZigmon, MemoryStore, until } from "./fake-zigmon.js";

const DECKS = [{ id: "XL-1", type: 2, name: "Office XL", cols: 8, rows: 4 }];
const cleanups: (() => unknown)[] = [];
after(async () => {
  for (const c of cleanups.reverse()) await c();
});

async function paired(port: number, setup: (f: FakeZigmon) => void) {
  const fake = new FakeZigmon();
  setup(fake);
  await fake.start(port);
  cleanups.push(() => fake.stop());
  const store = new MemoryStore();
  const logs: string[] = [];
  const hub = new Hub({
    store, protector: new FakeProtector(), transport: (a) => new NodeTransport(a), decks: () => DECKS, computer: () => "OFFICE-PC",
    log: (m) => logs.push(m), minBackoffMs: 50, maxBackoffMs: 200,
  });
  cleanups.push(() => hub.stop());
  await hub.start();
  await hub.connect("http://localhost:" + port);
  await until(() => hub.pairCode !== null, 3000, "a pairing code");
  fake.approveAll();
  return { fake, store, hub, logs };
}

describe("the token rotated", () => {
  it("reads hello.rotate strictly and makes tokens of ZIGMon's shape", () => {
    assert.deepEqual(parseRotate(undefined), { everyDays: 0, due: false });
    assert.deepEqual(parseRotate({ every_days: 90, due: true }), { everyDays: 90, due: true });
    assert.deepEqual(parseRotate({ every_days: -1, due: "yes" }), { everyDays: 0, due: false });
    const a = newDeckToken((n) => Buffer.alloc(n, 7));
    assert.match(a, /^zsd_[A-Za-z0-9_-]{40}$/);
    assert.equal(normalizeGlobal({ nextTokenBlob: "fake:AAAAAAAAAA" }).nextTokenBlob, undefined, "never without a token");
  });

  it("changes it when due: in its own header, kept encrypted, then the token", async () => {
    const { fake, store, hub } = await paired(20330, (f) => { f.rotateDue = true; });
    await until(() => hub.currentPhase === "online" && fake.seen.some((s) => s.do === "rotate"), 5000, "the rotation");
    const rot = fake.seen.find((s) => s.do === "rotate")!;
    const next = String(rot.headers["x-zigmon-deck-next"]);
    const old = String(rot.headers["x-zigmon-deck"]);
    assert.match(next, /^zsd_[A-Za-z0-9_-]{40}$/);
    assert.notEqual(next, old);
    assert.equal(rot.method, "POST");
    assert.equal(JSON.stringify(rot.body).includes("zsd_"), false, "never in the body");
    for (const s of fake.seen) assert.ok(!s.query.toString().includes("zsd_"), "never in the address");
    await until(() => fake.seen.some((s) => s.do === "hello" && s.headers["x-zigmon-deck"] === next), 3000, "hello with the new token");
    assert.equal(fake.rotateDue, false, "ZIGMon made the new one the token");
    assert.equal(store.value.nextTokenBlob, undefined, "nothing on its way any more");
    assert.match(String(store.value.tokenBlob), /^fake:/);
    assert.equal(JSON.stringify(store.saved).includes("zsd_"), false, "the plain token is never stored");
    assert.equal(fake.seen.filter((s) => s.do === "rotate").length, 1, "once");
    assert.equal(hub.currentPhase, "online");
    assert.equal(String(fake.seen[fake.seen.length - 1]!.headers["x-zigmon-rotate"]), "1");
  });

  it("refused: the token in use goes on, the new one is dropped, nothing stops", async () => {
    const { fake, store, hub, logs } = await paired(20331, (f) => { f.rotateDue = true; f.rotateStatus = 409; });
    await until(() => hub.currentPhase === "online" && fake.seen.some((s) => s.do === "rotate"), 5000, "the rotation tried");
    await until(() => logs.some((l) => l.includes("did not work this time")), 3000, "said");
    assert.equal(store.value.nextTokenBlob, undefined);
    const used = new Set(fake.seen.filter((s) => s.do !== "pair" && s.do !== "pair_wait").map((s) => String(s.headers["x-zigmon-deck"])));
    assert.equal(used.size, 1, "one token used throughout");
    assert.equal(hub.currentPhase, "online");
  });
});

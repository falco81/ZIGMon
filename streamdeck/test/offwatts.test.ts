/**
 * (1.3.10) A socket or light switched off says 0 W at once - not the watts it drew until its next report (ZIGMon
 * reads a socket's power every so often; the key kept the old figure for a minute after the light went out).
 * Fails on 1.3.9.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import type { Hub } from "../src/core/hub.js";
import { parseItem, type Item } from "../src/core/protocol.js";
import { ActionView } from "../src/core/views.js";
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
const lamp = (on: boolean | null) =>
  parseItem({ ...sampleItems().find((i) => i.id === "Lampa")!, name: "Loznice DIM", state: st({ on, value: 3.2, value_text: "3.2 W", attrs: { power: 3.2 } }) });

function svgOf(item: Item, settings: Record<string, unknown> = {}): string {
  const s = new MockSurface("Keypad", "D");
  const v = new ActionView("control", stubHub([item]), s, { item: item.id, ...settings });
  v.draw(true);
  cleanups.push(() => v.dispose());
  return s.svg;
}

describe("(1.3.10) switched off is 0 W at once", () => {
  it("on: its watts as they come", () => {
    const svg = svgOf(lamp(true));
    assert.ok(svg.includes(">3.2<"), "3.2 W while on");
  });
  it("off, the old watts still in the state: 0", () => {
    for (const theme of [undefined, "glass", "minimal"]) {
      const svg = svgOf(lamp(false), theme ? { theme } : {});
      assert.ok(!svg.includes("3.2"), (theme ?? "classic") + ": the old watts after switching off");
      assert.ok(svg.includes(">0<"), (theme ?? "classic") + ": 0 W");
    }
  });
  it("not known whether on or off: as ZIGMon says", () => {
    assert.ok(svgOf(lamp(null)).includes(">3.2<"));
  });
});

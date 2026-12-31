/**
 * ZIGMon's gateway decks draw their tiles with src/render/tile.ts: the key must be exactly the plugin's - the same SVG
 * a key of that action, item and settings gets on a Stream Deck, in every one of the sixty looks; the inspector's Look
 * card's parts (every look's picture, lit and unlit, the size rows, the chips) the same as the plugin hands its
 * property inspector; a tile keeps only the settings that change how a key looks, by the plugin's own rules.
 */
import assert from "node:assert/strict";
import { describe, it } from "node:test";
import { parseItem, type Item } from "../src/core/protocol.js";
import { normalizeAction, THEME_IDS } from "../src/core/settings.js";
import { THEMES } from "../src/core/themes.js";
import { ActionView, type ActionKind } from "../src/core/views.js";
import { ACTION_WORDS, INFO } from "../src/core/look-words.js";
import { cleanSettings, kindFor, kindsFor, renderTile, svgOfUri, TILE_KEYS, tileLooks } from "../src/render/tile.js";
import { extendedItems, MockSurface, sampleItems } from "./fake-zigmon.js";
import type { Hub } from "../src/core/hub.js";

const NOW = 1_767_000_000_000;

function hubOf(items: Item[]): Hub {
  const map = new Map(items.map((i) => [i.id, i]));
  return {
    currentPhase: "online", pairCode: null, currentMessage: "",
    item: (id: string) => map.get(id), state: (id: string) => map.get(id)?.state, history: () => [],
    series: () => null, supports: () => true, sizeDefaults: () => null, countdownDefaults: () => ({ frame: true, text: true }),
    powerDefaults: () => ({}), smsBook: () => null, deckIsApproved: () => true, resubscribe: () => undefined, retryNow: () => undefined,
    openDashboard: () => false, command: async () => ({ ok: true, said: "", state: null }),
  } as unknown as Hub;
}

/** The key as the plugin draws it: an ActionView on a Stream Deck key. */
function pluginKey(kind: ActionKind, raw: unknown, settings: Record<string, unknown>): string {
  const real = Date.now;
  Date.now = () => NOW;
  try {
    const it = parseItem(raw);
    const s = new MockSurface("Keypad", "deck-1");
    const v = new ActionView(kind, hubOf([it]), s as never, { ...settings, item: it.id });
    v.draw(true);
    v.dispose();
    return s.svg;
  } finally {
    Date.now = real;
  }
}

const ALL = [...sampleItems(), ...extendedItems(NOW / 1000)];

describe("ZIGMon's gateway tiles: the plugin's own keys", () => {
  it("every item, as the key it would most likely be, in every look: the very SVG the plugin draws", () => {
    let n = 0;
    for (const raw of ALL) {
      const kind = kindFor(raw);
      for (const theme of THEME_IDS) {
        const set = { theme, accent: "teal", label: "Own name", showRoom: false };
        const want = pluginKey(kind, raw, set);
        const got = renderTile({ item: raw, kind, settings: set, now: NOW });
        assert.equal(got, want, `${(raw as { id: string }).id} as ${kind} in ${theme}`);
        assert.ok(got.startsWith("<svg") && got.includes('viewBox="0 0 144 144"'));
        n++;
      }
    }
    assert.ok(n >= ALL.length * 60);
  });

  it("every kind an item fits, with sizes, colours and what it shows", () => {
    for (const raw of ALL) {
      for (const kind of kindsFor(raw)) {
        const set = { theme: "neon", accentOff: "#123456", nameFit: "wrap", showIcon: false, textValue: 150, sizeIcon: 70, decimals: 1, warnAbove: 5 };
        assert.equal(renderTile({ item: raw, kind, settings: set, now: NOW }), pluginKey(kind, raw, cleanSettings(set)), `${(raw as { id: string }).id} as ${kind}`);
      }
    }
  });

  it("the Look card: every look, lit and unlit, from the plugin's previewSet; the chips and rows in the inspector's words", () => {
    const raw = sampleItems().find((i) => i.id === "Lampa")!;
    const L = tileLooks({ item: raw, kind: "control", settings: { theme: "glass" }, now: NOW });
    assert.equal(L.themes.length, 60);
    assert.deepEqual(L.themes.map((t) => t.id), THEMES.map((t) => t.id));
    const real = Date.now;
    Date.now = () => NOW;
    try {
      const it = parseItem(raw);
      const v = new ActionView("control", hubOf([it]), new MockSurface("Keypad", "d") as never, { item: it.id, theme: "glass" });
      const ps = v.previewSet()!;
      assert.deepEqual(L.themes.map((t) => t.svg), ps.themes.map((t) => svgOfUri(t.image)));
      assert.equal(L.on, svgOfUri(ps.on));
      assert.equal(L.off, svgOfUri(ps.off));
      assert.deepEqual(L.elems.map((e) => e.role), v.elems());
    } finally {
      Date.now = real;
    }
    assert.deepEqual(L.info.map((x) => x.key), INFO.control.map((x) => x[0]));
    assert.equal(ACTION_WORDS[L.kind], "Control");
    assert.ok(L.texts.some((t) => t.key === "textValue") && L.countdown && L.watts);
  });

  it("a tile keeps what changes how a key looks, and (5.96.3) a press's own options, by the plugin's rules; nothing else of what a press does", () => {
    const raw = { item: "x", press: "toggle", hold: true, byHand: true, debounce: true, theme: "neon", accent: "#ff0000", label: "  a\u202eb  ", textName: 150, textValue: 100,
      sizeBar: 53, showGraph: false, decimals: 2.5, warnBelow: "3", glyph: "bulb", heatLook: "4", tvKey: "KEY_MUTE", onPress: "app" };
    const c = cleanSettings(raw);
    assert.deepEqual(c, { theme: "neon", accent: "#FF0000", label: "a b", showGraph: false, decimals: 3, warnBelow: 3, glyph: "bulb", heatLook: 4, textName: 150,
      hold: true, byHand: true, debounce: true });
    const n = normalizeAction(raw);
    for (const k of Object.keys(c)) assert.deepEqual((c as Record<string, unknown>)[k], n[k]);
    for (const k of Object.keys(c)) assert.ok(TILE_KEYS.includes(k));
  });
});

/**
 * 1.3: element sizes - the icon, the badges, the graph, the gauge and the level bar each in its own
 * size, 50-200 % per key, and as the default of an action type (with the text sizes). Unset (100 %),
 * every key draws byte for byte as before; set, only that element changes size (what is beside it
 * may give way), nothing leaves the key and nothing runs into the words more than at 100 %.
 */
import assert from "node:assert/strict";
import { after, describe, it } from "node:test";
import { Hub } from "../src/core/hub.js";
import { NodeTransport } from "../src/core/http.js";
import { handlePi, sizeDefaultsMessage } from "../src/core/piapi.js";
import { FakeProtector } from "../src/core/secrets.js";
import { cleanSize, ELEM_KEYS, elemScaleOf, normalizeAction, normalizeGlobal, SIZE_KEYS, sizesOf } from "../src/core/settings.js";
import { boxOff, ELEM_ROLES, EONE, tagElems, tagRoles, withElems, type ElemRole } from "../src/core/svg.js";
import { ALL_INFO, renderLook, THEMES, type Face } from "../src/core/themes.js";
import { renderControl } from "../src/core/render.js";
import { iconPix } from "../src/core/strip.js";
import { ActionView } from "../src/core/views.js";
import { MemoryStore, MockSurface } from "./fake-zigmon.js";
import { CORPUS_SETTINGS, corpus, corpusHub, drawCase, hashCase, type CorpusCase } from "./sizes-corpus.js";
import { elemBoxes, wordOverlap } from "./elems-check.js";
import { overflow } from "./sizes-check.js";
import { wellFormed } from "./xml.js";

const cleanups: (() => unknown)[] = [];
after(() => {
  tagElems(false);
  tagRoles(false);
  for (const c of cleanups.reverse()) c();
});

const KEY = (r: ElemRole) => ELEM_KEYS[r]!;
const allAt = (v: number) => Object.fromEntries(ELEM_ROLES.map((r) => [KEY(r), v]));

/** Draws with the elements tagged (their boxes in data-box, their box at 100 % in data-base). */
function tagged<T>(fn: () => T): T {
  tagElems(true);
  try {
    return fn();
  } finally {
    tagElems(false);
  }
}

describe("element sizes (1.3): the settings", () => {
  it("normalizeAction: sizeIcon, sizeBadges, sizeGraph, sizeMeter, sizeBar - whole multiples of 5 from 50 to 200; 100 is not kept", () => {
    assert.deepEqual(ELEM_ROLES, ["icon", "badges", "graph", "meter", "bar"]);
    for (const r of ELEM_ROLES) {
      const k = KEY(r);
      for (const v of [50, 55, 95, 105, 160, 200]) assert.deepEqual(normalizeAction({ [k]: v }), { [k]: v }, k + " " + v);
      for (const bad of [100, 45, 0, -50, 205, 52, 150.5, NaN, Infinity, "150", "", null, true, [150], { v: 150 }]) {
        assert.deepEqual(normalizeAction({ [k]: bad }), {}, k + " " + JSON.stringify(bad));
      }
    }
    assert.deepEqual(normalizeAction({ sizeIcon: 160, sizeBadges: 100, sizeGraph: 60, sizeMeter: 200, sizeBar: 75, sizeFoo: 150, textValue: 150 }),
      { sizeIcon: 160, sizeGraph: 60, sizeMeter: 200, sizeBar: 75, textValue: 150 });
    assert.equal(cleanSize(100), undefined);
    assert.deepEqual(sizesOf({ sizeIcon: 120, textName: 70, bogus: 120 }), { textName: 70, sizeIcon: 120 });
    assert.equal(SIZE_KEYS.length, 12);
  });

  it("the factors: the key's own size, else its type's default, else 100 %", () => {
    assert.deepEqual(elemScaleOf({}), { ...EONE });
    assert.equal(elemScaleOf({ sizeIcon: 160 }).icon, 1.6);
    assert.equal(elemScaleOf({}, { sizeGraph: 60 }).graph, 0.6);
    assert.equal(elemScaleOf({ sizeGraph: 150 }, { sizeGraph: 60 }).graph, 1.5);
    assert.equal(elemScaleOf({ sizeMeter: 100 }, { sizeMeter: 200 }).meter, 2, "100 is not stored, so the default holds");
    assert.equal(elemScaleOf({}, { sizeBar: 33 }).bar, 1, "a bad default is no default");
  });

  it("normalizeGlobal: one default per action type for the texts and the elements; the text sizes kept as before are read too", () => {
    const g = normalizeGlobal({ sizes: { control: { sizeIcon: 150, textValue: 120, sizeBar: 100, sizeMeter: 7 }, bogus: { sizeIcon: 150 }, reading: { sizeGraph: 100 } } });
    assert.deepEqual(g.sizes, { control: { textValue: 120, sizeIcon: 150 } });
    // 1.3 before element sizes: textSizes - read as the sizes, a type in both taken from sizes
    const old = normalizeGlobal({ textSizes: { reading: { textValue: 150 }, dimmer: { textName: 70 } }, sizes: { dimmer: { sizeIcon: 160 } } });
    assert.deepEqual(old.sizes, { reading: { textValue: 150 }, dimmer: { sizeIcon: 160 } });
    assert.equal(old.textSizes, undefined);
    assert.equal(normalizeGlobal({ sizes: "x" }).sizes, undefined);
  });
});

describe("element sizes (1.3): unset, nothing changes", () => {
  it("every look x action x item x state x setting draws byte for byte the same with every element at 100 % (or a type default of 100 %)", () => {
    let n = 0;
    const hundreds = allAt(100);
    for (const c of corpus(undefined, [CORPUS_SETTINGS[0]!, CORPUS_SETTINGS[3]!], ["as-is", "offline", "locked", "hold"])) {
      const a = hashCase(c);
      assert.equal(hashCase(c, hundreds), a, c.name);
      assert.equal(hashCase(c, {}, () => hundreds), a, c.name + " (type default 100 %)");
      n++;
    }
    assert.ok(n > 10000, "drawn " + n);
  });

  it("a look or Classic given the factors of 100 % explicitly draws as one given none; outside a key nothing is held back", () => {
    const f: Face = {
      kind: "thermostat", name: "Bedroom radiator", room: "Bedroom", icon: "heat", accent: "#F0883E", active: true, state: "21.5", unit: "°C", stateColour: null,
      detail: "→ 22.0 °C", mode: "Comfort", level: 0.6, series: [20, 21, 21.5], target: 22, online: true, allowed: false, hold: true, battery: 8, badge: 3,
    };
    for (const t of THEMES) if (t.id !== "classic") assert.equal(renderLook(t.id, f, { info: ALL_INFO, fit: "fit", es: { ...EONE } }), renderLook(t.id, f, { info: ALL_INFO, fit: "fit" }), t.id);
    const m = { name: "Lampa", room: "Obývák", showRoom: true, kind: "socket", icon: "plug", on: true, valueText: "42 W", online: true, battery: 5, hold: true, allowed: false };
    assert.equal(withElems({ ...EONE }, () => renderControl(m)), renderControl(m));
    assert.ok(!renderLook("bigvalue", f, { info: ALL_INFO, fit: "fit", es: { ...EONE, icon: 1.6 } }).includes("\u0001"), "no placeholder left");
  });
});

/** The cases the role checks go through: every look, every action on each item it takes. */
function roleCases(variants = ["as-is", "offline"]): CorpusCase[] {
  return [...corpus(undefined, [CORPUS_SETTINGS[0]!, CORPUS_SETTINGS[3]!], variants)];
}

describe("element sizes (1.3): each element alone", () => {
  it("an element's size changes that element; the other elements keep their size (they may move over); the words never grow", () => {
    const grew = new Map<string, number>(), shrank = new Map<string, number>();
    let checks = 0;
    tagged(() => {
      for (const c of roleCases(["as-is", "offline", "hold"])) {
        const base = elemBoxes(drawCase(c, {}, undefined, true).svg);
        for (const r of ELEM_ROLES) {
          for (const v of [160, 60]) {
            const d = drawCase(c, { [KEY(r)]: v }, undefined, true);
            const now = elemBoxes(d.svg);
            const where = `${c.name} ${r}=${v}`;
            // what each element's size is: an icon's, the badges' or a gauge's box; a graph's height; a bar's thickness
            // (a bar's thickness: across it - a bar lying down, its height; standing, its width)
            const knob = (e: (typeof base)[number]) => (e.role === "graph" ? e.box.h : e.role === "bar" ? (e.base.w >= e.base.h ? e.box.h : e.box.w) : e.box.w * e.box.h);
            const size = (l: typeof base, role: string) => l.filter((e) => e.role === role).map((e) => Math.round(knob(e) * 10) / 10).sort((a, b) => a - b);
            for (const o of ELEM_ROLES) {
              if (o === r) continue;
              checks++;
              assert.deepEqual(size(now, o), size(base, o), `${where}: ${o} changed size`);
            }
            const area = (l: typeof base) => l.filter((e) => e.role === r).reduce((a, e) => a + Math.round(e.box.w * e.box.h * 10) / 10, 0);
            const a0 = area(base), a1 = area(now);
            if (!a0) continue;
            if (v > 100) {
              assert.ok(a1 >= a0 - 1, `${where}: smaller at 160 % (${a0} -> ${a1})`);
              if (a1 > a0 + 1) grew.set(r, (grew.get(r) ?? 0) + 1);
            } else {
              assert.ok(a1 < a0, `${where}: not smaller at 60 % (${a0} -> ${a1})`);
              shrank.set(r, (shrank.get(r) ?? 0) + 1);
            }
          }
        }
      }
    });
    assert.ok(checks > 50000, "checks " + checks);
    for (const r of ELEM_ROLES) {
      assert.ok((grew.get(r) ?? 0) > 200, r + " grew in " + (grew.get(r) ?? 0) + " cases");
      assert.ok((shrank.get(r) ?? 0) > 200, r + " shrank in " + (shrank.get(r) ?? 0) + " cases");
    }
  });

  it("the words give way to a bigger element but never grow for it (but for a rare size step where a look fits them to the room left)", () => {
    tagRoles(true);
    let n = 0, stepped = 0;
    try {
      for (const c of roleCases(["as-is"])) {
        const sizes = (svg: string) => [...svg.matchAll(/<text [^>]*font-size="([\d.]+)"[^>]*data-role="(\w+)/g)].map((m) => Number(m[1]));
        const base = Math.max(0, ...sizes(drawCase(c, {}, undefined, true).svg));
        for (const r of ELEM_ROLES) {
          const now = Math.max(0, ...sizes(drawCase(c, { [KEY(r)]: 200 }, undefined, true).svg));
          n++;
          if (now > base + 0.01) stepped++;
          assert.ok(now <= base * 1.2 + 0.01, `${c.name} ${r}=200: the biggest words grew (${base} -> ${now})`);
        }
      }
    } finally {
      tagRoles(false);
    }
    assert.ok(stepped <= n * 0.01, `the words grew a step in ${stepped} of ${n}`);
  });

  it("tagging is for the tests only: off, no element is marked", () => {
    const c = roleCases()[0]!;
    const svg = drawCase(c, allAt(160)).svg;
    assert.ok(!svg.includes("data-el") && !svg.includes("\u0001"));
  });
});

describe("element sizes (1.3): nothing off the key, nothing run into", () => {
  /** How much the elements run into the words, in all, against the same key at 100 %: no more (a little more where they already met). */
  const roomy = (was: number, now: number) => now <= Math.max(was * 1.6, was + 40);
  const check = (c: CorpusCase, base: string, extra: Record<string, unknown>, roles: readonly ElemRole[]) => {
    const d = drawCase(c, extra, undefined, true).svg;
    for (const e of elemBoxes(d)) assert.ok(boxOff(e.box) <= boxOff(e.base) + 0.5, `${c.name} ${JSON.stringify(extra)}: ${e.role} off the key (${JSON.stringify(e.box)})`);
    const t0 = overflow(base).px, t1 = overflow(d);
    assert.ok(t1.px <= Math.max(t0, 3), `${c.name} ${JSON.stringify(extra)}: ${t1.what} off by ${t1.px.toFixed(1)} px`);
    const was = roles.reduce((a, r) => a + wordOverlap(base, r), 0), now = roles.reduce((a, r) => a + wordOverlap(d, r), 0);
    assert.ok(roomy(was, now), `${c.name} ${JSON.stringify(extra)}: runs into the words (${was.toFixed(0)} -> ${now.toFixed(0)} px²)`);
    return d;
  };
  for (const v of [200, 50]) {
    it(`at ${v} %, each element alone and all of them together: every look and Classic, every action, state and setting - on the key, off the words`, () => {
      let n = 0;
      tagged(() => {
        for (const c of corpus(undefined, [CORPUS_SETTINGS[0]!, CORPUS_SETTINGS[2]!, CORPUS_SETTINGS[3]!], ["as-is", "offline", "hold"])) {
          const base = drawCase(c, {}, undefined, true).svg;
          for (const r of ELEM_ROLES) check(c, base, { [KEY(r)]: v }, [r]);
          const d = check(c, base, allAt(v), ELEM_ROLES);
          if (n % 97 === 0) wellFormed(d);
          n++;
        }
      });
      assert.ok(n > 20000, "drawn " + n);
    });
  }

  it("with the text at 200 % too: the elements still keep off the key's edge and the words off it", () => {
    tagged(() => {
      for (const c of corpus(undefined, [CORPUS_SETTINGS[0]!], ["as-is", "offline"])) {
        const t = { textValue: 200, textName: 200, textDetail: 200, textMode: 200, textUnit: 200, textRoom: 200, textBadge: 200 };
        const d = drawCase(c, { ...t, ...allAt(200) }).svg;
        for (const e of elemBoxes(d)) assert.ok(boxOff(e.box) <= boxOff(e.base) + 0.5, `${c.name}: ${e.role} off the key`);
        assert.ok(overflow(d).px <= Math.max(overflow(drawCase(c, t).svg).px, 3), `${c.name}: ${overflow(d).what}`);
      }
    });
  });

  it("the touch strip: the icon, the graph and the gauge at their sizes within their places; back to 100 %, as before", () => {
    const c = [...corpus(["classic"], [{}], ["as-is"])].find((x) => x.kind === "thermostat")!;
    const s = new MockSurface("Encoder", "D");
    const v = new ActionView("thermostat", corpusHub(c.items), s, { ...c.settings, sizeMeter: 200 });
    v.draw(true);
    const art = (fb: unknown) => Buffer.from(String((fb as { art: string }).art).split(",")[1]!, "base64").toString();
    assert.match(art(s.feedbacks.at(-1)), /stroke-width="12"/, "the arc held to what the strip holds");
    v.setSettings({ ...c.settings });
    v.draw(true);
    assert.doesNotMatch(art(s.feedbacks.at(-1)), /stroke-width="12"/);
    v.dispose();
    const big = withElems(undefined, () => iconPix("plug", "#fff", 40));
    assert.equal(big, iconPix("plug", "#fff", 40));
  });
});

describe("element sizes (1.3): the inspector's rows", () => {
  it("each key says which elements its look draws: the badges always, the icon where shown, a graph, a gauge or a level bar only where there is one", () => {
    const cs = [...corpus(["classic", "ring", "bigvalue", "huge", "gauge", "minimal"], [{}], ["as-is"])];
    const seen = new Map<string, Set<string>>();
    for (const c of cs) {
      const v = new ActionView(c.kind, corpusHub(c.items), new MockSurface("Keypad", "D"), c.settings);
      const e = v.elems();
      v.dispose();
      // (a key with nothing picked yet shows a notice: no rows)
      if (!e.length) continue;
      assert.ok(e.includes("badges"), c.name);
      for (const r of e) (seen.get(c.theme) ?? seen.set(c.theme, new Set()).get(c.theme)!).add(r);
      const off = new ActionView(c.kind, corpusHub(c.items), new MockSurface("Keypad", "D"), { ...c.settings, showIcon: false });
      assert.ok(!off.elems().includes("icon") || c.theme === "classic", c.name + ": no icon row without the icon");
      off.dispose();
    }
    assert.ok(seen.get("ring")!.has("meter") && seen.get("gauge")!.has("meter"), "the rings are gauges");
    assert.ok(seen.get("bigvalue")!.has("graph") && seen.get("bigvalue")!.has("bar"), "a graph and a level bar where the look has them");
    assert.ok(!seen.get("minimal")!.has("meter"), "no gauge where none is drawn");
    assert.ok(seen.get("classic")!.has("meter"), "Classic's thermostat arc");
  });
});

describe("element sizes (1.3): the default of an action type", () => {
  it("kept with the text sizes in the global settings, used by every key of the type without sizes of its own; a key's own size wins; cleared again", async () => {
    const store = new MemoryStore();
    const hub = new Hub({ store, protector: new FakeProtector(), transport: (a) => new NodeTransport(a), decks: () => [], computer: () => "PC" });
    cleanups.push(() => hub.stop());
    await hub.start();
    const c = [...corpus(["bigvalue"], [{}], ["as-is"])].find((x) => x.kind === "reading")!;
    const preview = () => "data:image/svg+xml;base64,AA==";
    const r = await handlePi(hub, "reading", { t: "sizeDefaults", sizes: { sizeIcon: 160, textValue: 120, sizeGraph: 100, sizeBar: 33, bogus: 1 } }, preview);
    assert.deepEqual(r[0], { t: "sizeDefaults", kind: "reading", sizes: { textValue: 120, sizeIcon: 160 } });
    assert.equal(r[1]?.t, "preview");
    assert.deepEqual((store.value as { sizes?: unknown }).sizes, { reading: { textValue: 120, sizeIcon: 160 } }, "saved");
    assert.deepEqual(normalizeGlobal(store.value).sizes, { reading: { textValue: 120, sizeIcon: 160 } });
    assert.equal(hub.sizeDefaults("dimmer"), null, "only that type");
    const defaults = (k: string) => hub.sizeDefaults(k);
    assert.equal(drawCase(c, {}, defaults).svg, drawCase(c, { sizeIcon: 160, textValue: 120 }).svg);
    assert.notEqual(drawCase(c, {}, defaults).svg, drawCase(c, { textValue: 120 }).svg, "the icon's default is used");
    assert.equal(drawCase(c, { sizeIcon: 70 }, defaults).svg, drawCase(c, { sizeIcon: 70, textValue: 120 }).svg, "the key's own wins");
    assert.deepEqual(sizeDefaultsMessage(hub, "reading"), { t: "sizeDefaults", kind: "reading", sizes: { textValue: 120, sizeIcon: 160 } });
    assert.ok((await handlePi(hub, "reading", { t: "hello" })).some((m) => m.t === "sizeDefaults"));
    await handlePi(hub, "reading", { t: "sizeDefaults", sizes: {} });
    assert.equal(hub.sizeDefaults("reading"), null);
    assert.equal((store.value as { sizes?: unknown }).sizes, undefined);
  });

  it("text sizes saved by 1.3 before the elements had sizes still apply, and are saved back as the sizes", async () => {
    const store = new MemoryStore();
    store.value = { textSizes: { control: { textName: 150 } } };
    const hub = new Hub({ store, protector: new FakeProtector(), transport: (a) => new NodeTransport(a), decks: () => [], computer: () => "PC" });
    cleanups.push(() => hub.stop());
    await hub.start();
    assert.deepEqual(hub.sizeDefaults("control"), { textName: 150 });
    await hub.setSizeDefaults("control", { textName: 150, sizeBadges: 130 });
    assert.deepEqual((store.value as { sizes?: unknown }).sizes, { control: { textName: 150, sizeBadges: 130 } });
    assert.equal((store.value as { textSizes?: unknown }).textSizes, undefined);
  });
});

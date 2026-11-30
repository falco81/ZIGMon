/**
 * (1.3.5) The property inspector's Icon section (src/pi/icon-picker.ts) and a Scene key's "Show in
 * the middle", driven on a small stand-in for the page's DOM: what it shows, and what it saves.
 * Every check here fails on 1.3.4 (there was no such section).
 */
import assert from "node:assert/strict";
import { before, describe, it } from "node:test";
import { GLYPH_GROUPS, GLYPHS } from "../src/core/glyphs.js";
import { ICONS } from "../src/core/icons.js";

/** Just enough of an element for the section: children, classes, attributes, events. */
class El {
  children: (El | Txt)[] = [];
  className = "";
  dataset: Record<string, string> = {};
  attrs: Record<string, string> = {};
  style = { props: {} as Record<string, string>, setProperty(k: string, v: string) { this.props[k] = v; } };
  hidden = false;
  innerHTML = "";
  type = "";
  placeholder = "";
  value = "";
  title = "";
  alt = "";
  src = "";
  private on: Record<string, (() => void)[]> = {};
  constructor(readonly tagName: string) {}
  get classList() {
    const list = () => this.className.split(/\s+/).filter(Boolean);
    return {
      contains: (c: string) => list().includes(c),
      add: (c: string) => { if (!list().includes(c)) this.className = [...list(), c].join(" "); },
      remove: (c: string) => { this.className = list().filter((x) => x !== c).join(" "); },
      toggle: (c: string, on?: boolean) => {
        const want = on ?? !list().includes(c);
        this.className = want ? [...list().filter((x) => x !== c), c].join(" ") : list().filter((x) => x !== c).join(" ");
        return want;
      },
    };
  }
  append(...k: (El | Txt)[]): void { this.children.push(...k); }
  setAttribute(k: string, v: string): void {
    this.attrs[k] = v;
    if (k === "class") this.className = v;
  }
  getAttribute(k: string): string | null { return this.attrs[k] ?? null; }
  addEventListener(ev: string, f: () => void): void { (this.on[ev] ??= []).push(f); }
  fire(ev: string): void { for (const f of this.on[ev] ?? []) f(); }
  get textContent(): string { return this.children.map((c) => c.textContent).join(""); }
  /** Every element under this one (itself first). */
  all(): El[] { return [this, ...this.children.flatMap((c) => (c instanceof El ? c.all() : []))]; }
  find(f: (e: El) => boolean): El[] { return this.all().filter(f); }
}
class Txt {
  constructor(readonly textContent: string) {}
}

let glyphSection: typeof import("../src/pi/icon-picker.js").glyphSection;
let sceneShowSection: typeof import("../src/pi/icon-picker.js").sceneShowSection;
before(async () => {
  (globalThis as Record<string, unknown>).document = {
    createElement: (t: string) => new El(t),
    createElementNS: (_ns: string, t: string) => new El(t),
    createTextNode: (s: string) => new Txt(s),
  };
  ({ glyphSection, sceneShowSection } = await import("../src/pi/icon-picker.js"));
});

function section(current: string | undefined, open = true, query = "") {
  const saved: Record<string, string | undefined>[] = [];
  const asked: (string | null)[] = [];
  let redrawn = 0;
  const state = { open, query, hover: null as string | null, preview: null as { glyph: string; on: string; off: string } | null };
  const root = glyphSection({
    current, auto: "scene", accent: "#A371F7", state, look: { on: "data:image/svg+xml;base64,T04=", off: "data:image/svg+xml;base64,T0ZG" },
    save: (p) => saved.push(p), ask: (g) => asked.push(g), redraw: () => redrawn++,
  }) as unknown as El;
  const tiles = root.find((e) => e.className.split(" ").includes("gl"));
  return { root, tiles, saved, asked, state, redrawn: () => redrawn };
}

describe("(1.3.5) the inspector's Icon section", () => {
  it("closed: says what is set, Automatic for a key set up before", () => {
    const { root, tiles } = section(undefined, false);
    assert.ok(root.textContent.includes("Icon") && root.textContent.includes("Automatic"));
    assert.equal(tiles.length, 0, "the grid only once opened");
    const set = section("plug", false).root;
    assert.ok(set.textContent.includes("Plug"));
  });

  it("opened: Automatic first, then every glyph in its group, the one set marked", () => {
    const { root, tiles } = section("tv");
    assert.equal(tiles[0]!.dataset.glyph, "auto");
    assert.ok(tiles[0]!.innerHTML === "" && tiles[0]!.children.some((c) => c instanceof El && c.innerHTML === ICONS.scene), "Automatic shows the key's own glyph");
    assert.deepEqual(tiles.slice(1).map((t) => t.dataset.glyph), GLYPHS.map((g) => g.id));
    const heads = root.find((e) => e.classList.contains("gh")).map((e) => e.textContent);
    assert.deepEqual(heads, GLYPH_GROUPS.map((g) => g.name));
    const sel = tiles.filter((t) => t.classList.contains("sel"));
    assert.deepEqual(sel.map((t) => t.dataset.glyph), ["tv"]);
    assert.equal(sel[0]!.getAttribute("aria-checked"), "true");
    assert.deepEqual(section(undefined).tiles.filter((t) => t.classList.contains("sel")).map((t) => t.dataset.glyph), ["auto"]);
    // the preview: the key as it is until another is pointed at
    const imgs = root.find((e) => e.tagName === "img");
    assert.deepEqual(imgs.map((i) => i.dataset.pic), ["glyph:on", "glyph:off"]);
    assert.ok(imgs[0]!.src.startsWith("data:image/svg+xml"));
  });

  it("a click saves the choice; Automatic saves none", () => {
    const { tiles, saved } = section("tv");
    tiles.find((t) => t.dataset.glyph === "bulb")!.fire("click");
    tiles.find((t) => t.dataset.glyph === "auto")!.fire("click");
    assert.deepEqual(saved, [{ glyph: "bulb" }, { glyph: undefined }]);
  });

  it("pointing at one asks the plugin for the key drawn with it", () => {
    const { tiles, asked, state } = section(undefined);
    tiles.find((t) => t.dataset.glyph === "powerstrip")!.fire("mouseenter");
    tiles.find((t) => t.dataset.glyph === "auto")!.fire("focus");
    assert.deepEqual(asked, ["powerstrip", null]);
    assert.equal(state.hover, "auto");
  });

  it("the search filters in place, by name, words and group", () => {
    const { root, tiles } = section(undefined);
    const q = root.find((e) => e.tagName === "input")[0]!;
    assert.equal(q.dataset.key, "glyphQuery");
    q.value = "lamp";
    q.fire("input");
    const shown = tiles.filter((t) => !t.hidden).map((t) => t.dataset.glyph);
    assert.deepEqual(shown, ["bulb", "tableLamp"]);
    const heads = root.find((e) => e.classList.contains("gh") && !e.hidden).map((e) => e.textContent);
    assert.deepEqual(heads, ["Lights"]);
    q.value = "zzz";
    q.fire("input");
    assert.equal(tiles.filter((t) => !t.hidden).length, 0);
    assert.ok(!root.find((e) => e.classList.contains("empty"))[0]!.classList.contains("hidden"), "says none is called that");
    q.value = "";
    q.fire("input");
    assert.equal(tiles.filter((t) => !t.hidden).length, GLYPHS.length + 1);
  });

  it("opens and closes, asking for the preview of the icon set", () => {
    const s = section("fan", false);
    const toggle = s.root.find((e) => e.dataset.key === "glyphToggle")[0]!;
    toggle.fire("click");
    assert.equal(s.state.open, true);
    assert.deepEqual(s.asked, ["fan"]);
    assert.equal(s.redrawn(), 1);
  });
});

describe("(1.3.5) a Scene key's \"Show in the middle\"", () => {
  it("the scene's own by default; Total power saves sceneShow, the default saves none", () => {
    const saved: Record<string, string | undefined>[] = [];
    const els = sceneShowSection(undefined, (p) => saved.push(p)) as unknown as El[];
    const chips = els.flatMap((e) => e.find((x) => x.className.split(" ").includes("chip")));
    assert.deepEqual(chips.map((c) => c.textContent), ["Scene name / state", "Total power of its devices"]);
    assert.ok(chips[0]!.classList.contains("on") && !chips[1]!.classList.contains("on"));
    chips[1]!.fire("click");
    chips[0]!.fire("click");
    assert.deepEqual(saved, [{ sceneShow: "power" }, { sceneShow: undefined }]);
    const on = (sceneShowSection("power", () => undefined) as unknown as El[]).flatMap((e) => e.find((x) => x.className.split(" ").includes("chip")));
    assert.ok(on[1]!.classList.contains("on"));
  });
});
